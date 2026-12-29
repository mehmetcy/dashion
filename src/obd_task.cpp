// OBD task: runs on core 0, next to the Bluetooth stack.
//
//  0. Adapters can be Bluetooth Classic (bt) or BLE (ble), found by the same search.
//  1. Plug and play: connect to the remembered adapter; if there is none (or it
//     is gone) scan, try every device that looks like an OBD adapter, and
//     remember the first one that answers like an ELM327.
//  2. Ask the car which PIDs it supports, read the VIN for the car's name.
//  3. Poll only the metrics on screen, each at its own rate. On CAN cars up to
//     6 PIDs go in one request, which is several times faster.
//  4. Read trouble codes (stored, pending, permanent). Read only: nothing is
//     ever cleared or written (elm327.cpp refuses such requests).

#include "obd_task.h"

#include <Arduino.h>
#include <math.h>

#include "config.h"
#include "dtc.h"
#include "metrics.h"

static volatile bool forgetRequested = false;
void obdForgetAdapter() { forgetRequested = true; }

static Status status;
static void publish(LinkState s) {
  status.state = s;
  store::setStatus(status);
}

#if DEMO_MODE
// ================================================================= demo

static float approach(float v, float target, float k) { return v + (target - v) * k; }

static void demoTask(void*) {
  strlcpy(status.car, "Demo Car", sizeof(status.car));
  strlcpy(status.adapter, "simulated", sizeof(status.adapter));
  publish(LinkState::Scanning);
  vTaskDelay(pdMS_TO_TICKS(1500));  // pretend to search
  publish(LinkState::Demo);

  // sample trouble codes, enough to fill more than one screen
  DtcReport r;
  const DtcEntry sample[] = {{0x0301, DtcKind::Stored},  {0x0171, DtcKind::Stored},
                             {0x1336, DtcKind::Stored},  {0x0420, DtcKind::Pending},
                             {0xC121, DtcKind::Pending}, {0x0301, DtcKind::Permanent}};
  for (const DtcEntry& e : sample) r.list[r.count++] = e;
  r.valid = true;
  r.mil = true;
  r.milCount = r.stored = 3;
  r.pending = 2;
  r.permanent = 1;
  store::setDtc(r);

  float pedalTarget = 0, pedal = 0, boost = 0, load = 20, oil = 22, coolant = 24, iat = 18;
  float speed = 0, fuel = 64, rpm = 850;
  uint32_t nextChange = 0, last = millis(), count = 0, rateT = millis();

  for (;;) {
    uint32_t now = millis();
    float dt = (now - last) / 1000.0f;
    last = now;

    if (now >= nextChange) {  // idle, cruise or full throttle
      int kind = random(100);
      pedalTarget = kind < 25 ? 0 : kind < 75 ? random(15, 45) : random(70, 101);
      nextChange = now + random(1500, 5000);
    }
    pedal = approach(pedal, pedalTarget, min(1.0f, dt * 6));
    float boostTarget = pedal < 20 ? -0.6f + pedal * 0.03f : (pedal - 20) / 80.0f * 1.7f;
    boost = approach(boost, boostTarget, min(1.0f, dt * 1.8f));  // turbo lag
    load = approach(load, 18 + pedal * 0.8f, min(1.0f, dt * 3));
    rpm = approach(rpm, 850 + pedal * 55, min(1.0f, dt * 2.5f));
    speed = approach(speed, pedal * 1.6f, min(1.0f, dt * 0.4f));
    oil = approach(oil, 95 + load * 0.15f, min(1.0f, dt * 0.012f));
    coolant = approach(coolant, 90, min(1.0f, dt * 0.02f));
    iat = approach(iat, 22 + boost * 18, min(1.0f, dt * 0.3f));
    fuel = max(0.0f, fuel - dt * 0.002f);

    auto noise = [](float a) { return random(-100, 101) / 100.0f * a; };
    store::set(M_BOOST, boost + noise(0.02f));
    store::set(M_PEDAL, constrain(pedal + noise(1), 0.0f, 100.0f));
    store::set(M_THROTTLE, constrain(pedal * 0.9f + 5 + noise(1), 0.0f, 100.0f));
    store::set(M_LOAD, constrain(load + noise(1.5f), 0.0f, 100.0f));
    store::set(M_RPM, rpm + noise(20));
    store::set(M_SPEED, speed);
    store::set(M_MAF, 2.5f + rpm * load / 4000.0f);
    store::set(M_TIMING, 12 - boost * 4 + noise(0.5f));
    if (count % 50 == 0) {  // slow values about once a second
      store::set(M_OIL, oil);
      store::set(M_COOLANT, coolant);
      store::set(M_IAT, iat);
      store::set(M_BATTERY, 14.1f + noise(0.1f));
      store::set(M_FUEL, fuel);
      store::set(M_RUNTIME, now / 1000.0f);
      store::set(M_AMBIENT, 17);
    }
    count++;
    if (now - rateT >= 1000) {
      status.rate = 8 * 50;  // simulated
      rateT = now;
      store::setStatus(status);
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

void obdTaskStart() { xTaskCreatePinnedToCore(demoTask, "demo", 4096, nullptr, 2, nullptr, 0); }

#else
// ================================================================= real car

#include <BluetoothSerial.h>
#include <Preferences.h>

#include "ble_serial.h"
#include "elm327.h"
#include "vin.h"

static BluetoothSerial bt;
static BleSerial ble;
static bool bleOk = false;   // BLE started
static bool viaBle = false;  // which of the two carries the current link
static Elm327 elm(bt);
static Preferences prefs;

// ---- what to poll ----
struct Poll {
  MetricId id;
  uint8_t pid;       // 0 = ATRV (adapter voltage)
  uint8_t len;       // data bytes
  uint16_t period;   // ms
  bool on;           // supported by this car
  uint32_t last;
  uint8_t misses;
};

static const uint8_t PID_BARO = 0x33;
static Poll polls[] = {
    {M_BOOST, 0x0B, 1, POLL_FAST},  {M_RPM, 0x0C, 2, POLL_FAST},
    {M_PEDAL, 0x49, 1, POLL_FAST},  {M_THROTTLE, 0x11, 1, POLL_FAST},
    {M_LOAD, 0x04, 1, POLL_FAST},   {M_SPEED, 0x0D, 1, POLL_FAST},
    {M_TIMING, 0x0E, 1, POLL_FAST}, {M_MAF, 0x10, 2, POLL_FAST},
    {M_OIL, 0x5C, 1, POLL_TEMP},    {M_COOLANT, 0x05, 1, POLL_TEMP},
    {M_IAT, 0x0F, 1, POLL_TEMP},    {M_AMBIENT, 0x46, 1, POLL_RARE},
    {M_BATTERY, 0x42, 2, POLL_SLOW},{M_FUEL, 0x2F, 1, POLL_RARE},
    {M_RUNTIME, 0x1F, 2, POLL_TEMP},
};
static const int NPOLLS = sizeof(polls) / sizeof(polls[0]);

static uint8_t supported[12];
static float baroKpa = 101.3f;
static bool baroOn = false;
static uint32_t baroLast = 0;
static bool useMulti = false;
static int multiFails = 0;
static int linkFails = 0;
static uint32_t valuesThisSecond = 0, rateT = 0;

static bool isSupported(uint8_t pid) {
  if (pid == 0 || pid > 0x60) return false;
  int bit = pid - 1;
  return supported[bit / 8] & (0x80 >> (bit % 8));
}

static float decode(MetricId id, const uint8_t* d) {
  switch (id) {
    case M_BOOST: return (d[0] - baroKpa) / 100.0f;          // kPa -> bar
    case M_RPM: return (d[0] * 256 + d[1]) / 4.0f;
    case M_PEDAL: case M_THROTTLE: case M_LOAD: case M_FUEL: return d[0] * 100.0f / 255.0f;
    case M_SPEED: return d[0];
    case M_TIMING: return d[0] / 2.0f - 64;
    case M_MAF: return (d[0] * 256 + d[1]) / 100.0f;
    case M_OIL: case M_COOLANT: case M_IAT: case M_AMBIENT: return d[0] - 40.0f;
    case M_BATTERY: return (d[0] * 256 + d[1]) / 1000.0f;
    case M_RUNTIME: return d[0] * 256 + d[1];
    default: return NAN;
  }
}

static void gotValue(Poll& p, const uint8_t* d) {
  store::set(p.id, decode(p.id, d));
  p.misses = 0;
  valuesThisSecond++;
}

static void setupPolls() {
  memset(supported, 0, sizeof(supported));
  for (int block = 0; block < 3; block++) {  // PID 00, 20, 40 bitmaps
    uint8_t d[4];
    if (!elm.query01(block * 0x20, d, 4, 2000)) break;
    memcpy(&supported[block * 4], d, 4);
    if (!(d[3] & 0x01)) break;
  }
  Serial.print("  supported PIDs:");
  for (int p = 1; p <= 0x60; p++)
    if (isSupported(p)) Serial.printf(" %02X", p);
  Serial.println();

  store::markAllUnsupported();
  status.oilIsCoolant = false;
  for (Poll& p : polls) {
    p.last = 0;
    p.misses = 0;
    if (p.id == M_PEDAL && !isSupported(0x49)) p.pid = 0x11;  // pedal D -> throttle
    if (p.id == M_OIL && !isSupported(0x5C) && OIL_FALLBACK_TO_COOLANT) {
      p.pid = 0x05;
      status.oilIsCoolant = true;
    }
    if (p.id == M_BATTERY && !isSupported(0x42)) p.pid = 0;  // adapter voltage instead
    p.on = p.pid == 0 || isSupported(p.pid);
    store::setSupported(p.id, p.on);
  }
  baroOn = isSupported(PID_BARO);
  baroLast = 0;

  // Multi-PID requests: CAN only, and only if the adapter handles them
  useMulti = false;
  multiFails = 0;
  if (elm.isCan()) {
    const uint8_t pids[2] = {0x0C, 0x0D};
    const uint8_t lens[2] = {2, 1};
    uint8_t out[2][4];
    useMulti = elm.queryMulti(pids, lens, 2, out) == 0x03;
  }
  Serial.printf("  multi-PID requests: %s\n", useMulti ? "yes" : "no");
}

// ---- trouble codes (read only) ----

static uint32_t dtcFullLast = 0, dtcMilLast = 0;

static bool readMil(bool& mil, uint8_t& count) {
  uint8_t d[4];
  if (!elm.query01(0x01, d, 4)) return false;
  mil = d[0] & 0x80;
  count = d[0] & 0x7F;
  return true;
}

static void readAllDtcs() {
  DtcReport r;
  readMil(r.mil, r.milCount);
  struct {
    uint8_t mode;
    DtcKind kind;
    uint8_t* counter;
  } modes[] = {{0x03, DtcKind::Stored, &r.stored},
               {0x07, DtcKind::Pending, &r.pending},
               {0x0A, DtcKind::Permanent, &r.permanent}};
  for (auto& m : modes) {
    uint16_t codes[20];
    int n = elm.readDtcs(m.mode, codes, 20);
    if (n < 0) {  // e.g. old cars without mode 0A
      Serial.printf("  DTC mode %02X: %s\n", m.mode, elm.lastError().c_str());
      continue;
    }
    r.valid = true;
    for (int i = 0; i < n && r.count < 20; i++) {
      r.list[r.count++] = {codes[i], m.kind};
      (*m.counter)++;
    }
  }
  store::setDtc(r);
  Serial.printf("  DTC: lamp %s, %u stored, %u pending, %u permanent:", r.mil ? "ON" : "off",
                r.stored, r.pending, r.permanent);
  for (int i = 0; i < r.count; i++) {
    char s[6];
    dtcToString(r.list[i].code, s);
    Serial.printf(" %s", s);
  }
  Serial.println();
}

// Codes change rarely: read them all when connecting and every few seconds
// while the DTC page is open. Otherwise only the lamp status, every 30 s
// (one short request), plus a full read every 5 minutes or when it changes.
static void checkDtcs(uint32_t now, bool pageOpen) {
  if (dtcFullLast == 0 || now - dtcFullLast >= (pageOpen ? 10000u : 300000u)) {
    dtcFullLast = dtcMilLast = now;
    readAllDtcs();
    return;
  }
  if (now - dtcMilLast < 30000) return;
  dtcMilLast = now;
  bool mil;
  uint8_t count;
  DtcReport last = store::dtc();
  if (readMil(mil, count) && (mil != last.mil || count != last.milCount)) {
    dtcFullLast = now;
    readAllDtcs();
  }
}

static void handleMiss(Poll& p) {
  // NO DATA a few times in a row: the car doesn't really have it
  if (elm.lastError() == "NODATA") {
    if (++p.misses >= 5) {
      p.on = false;
      store::setSupported(p.id, false);
      Serial.printf("  %s: no data, dropped\n", METRICS[p.id].label);
    }
  } else {
    linkFails++;
  }
}

// One polling round. Returns false when the link looks dead.
static bool pollOnce() {
  uint32_t now = millis();
  uint32_t want = store::wanted();

  if (baroOn && (baroLast == 0 || now - baroLast >= POLL_BARO)) {
    baroLast = now;
    uint8_t d;
    if (elm.query01(PID_BARO, &d, 1) && d > 50) baroKpa = d;
  }

  checkDtcs(now, want & WANT_DTC);

  Poll* due[NPOLLS];
  int n = 0;
  for (Poll& p : polls) {
    if (!p.on || !(want & (1u << p.id))) continue;
    if (p.last && now - p.last < p.period) continue;
    p.last = now;
    if (p.pid == 0) {  // ATRV
      float v = elm.readVoltage();
      if (!isnan(v)) {
        store::set(p.id, v);
        valuesThisSecond++;
      }
      continue;
    }
    due[n++] = &p;
  }
  if (n == 0) {
    vTaskDelay(pdMS_TO_TICKS(5));
    return true;
  }

  for (int start = 0; start < n;) {
    int count = useMulti ? min(6, n - start) : 1;
    if (count == 1) {
      Poll& p = *due[start];
      uint8_t d[4];
      if (elm.query01(p.pid, d, p.len)) {
        gotValue(p, d);
        linkFails = 0;
      } else {
        handleMiss(p);
      }
    } else {
      uint8_t pids[6], lens[6], out[6][4];
      for (int k = 0; k < count; k++) {
        pids[k] = due[start + k]->pid;
        lens[k] = due[start + k]->len;
      }
      uint8_t got = elm.queryMulti(pids, lens, count, out);
      if (got) {
        linkFails = 0;
        multiFails = 0;
      } else if (elm.lastError() != "NODATA" && ++multiFails >= 3) {
        useMulti = false;  // adapter can't do it: back to one PID per request
        Serial.println("  multi-PID failed repeatedly, using single requests");
      }
      for (int k = 0; k < count; k++) {
        if (got & (1 << k))
          gotValue(*due[start + k], out[k]);
        else if (got)
          handleMiss(*due[start + k]);  // others answered, this one didn't
      }
      if (!got) linkFails++;
    }
    start += count;
  }

  if (now - rateT >= 1000) {
    status.rate = valuesThisSecond * 1000 / max(1u, now - rateT);
    valuesThisSecond = 0;
    rateT = now;
    store::setStatus(status);
  }
  return linkFails < 8;
}

// ---- connection ----

struct Adapter {
  uint8_t mac[6];
  char name[24];
  uint8_t link;  // 0 = Bluetooth Classic, 1 + address type = BLE
  int rssi;
  bool preferred;
  bool isBle() const { return link != 0; }
};

static bool linkUp() { return viaBle ? ble.connected() : bt.connected(); }
static void linkClose() {
  if (viaBle)
    ble.disconnect();
  else
    bt.disconnect();
}

static bool looksLikeObd(const String& name, bool isBle) {
  if (strlen(ELM_BT_NAME) > 0 && name == ELM_BT_NAME) return true;
  String n = name;
  n.toUpperCase();
  const char* keys[] = {"OBD", "ELM", "V-LINK", "VLINK", "VEEPEAK", "KONNWEI", "VGATE", "ICAR",
                        "CARISTA", "327"};
  for (const char* k : keys)
    if (n.indexOf(k) >= 0) return true;
  // Too common among BLE devices (printers, scanners...)
  return !isBle && (n.indexOf("SCAN") >= 0 || n.indexOf("CAN") >= 0);
}

// Finds the serial port of a connected BLE adapter: the one where an ELM327 answers
static bool openBleElm() {
  int n = ble.channels();
  Serial.printf("  BLE connected, %d possible serial channel(s)\n", n);
  for (int round = 0; round < 2; round++)
    for (int i = 0; i < n && ble.connected(); i++)
      if (ble.useChannel(i) && elm.reset(1)) return true;
  return false;
}

// Bluetooth connect + ELM327 reset. Leaves the link open on success.
static bool openAdapter(const Adapter& a, LinkState shown) {
  strlcpy(status.adapter, a.name, sizeof(status.adapter));
  publish(shown);
  Serial.printf("Trying %s (%02X:%02X:%02X:%02X:%02X:%02X, %s)\n", a.name, a.mac[0], a.mac[1],
                a.mac[2], a.mac[3], a.mac[4], a.mac[5], a.isBle() ? "BLE" : "Classic");
  viaBle = a.isBle();
  bool up;
  if (viaBle) {
    elm.setStream(ble);
    up = ble.connect(a.mac, a.link - 1);
  } else {
    elm.setStream(bt);
    uint8_t mac[6];  // connect() wants a non-const address
    memcpy(mac, a.mac, 6);
    up = bt.connect(mac);
  }
  if (!up) {
    Serial.println("  Bluetooth connect failed");
    return false;
  }
  if (!(viaBle ? openBleElm() : elm.reset())) {
    Serial.println("  not an ELM327");
    linkClose();
    return false;
  }
  Serial.printf("  %s answered\n", elm.version().c_str());
  return true;
}

static bool loadSaved(Adapter& a) {
  if (!prefs.isKey("mac") || prefs.getBytes("mac", a.mac, 6) != 6) return false;
  strlcpy(a.name, prefs.getString("name", "OBD adapter").c_str(), sizeof(a.name));
  a.link = prefs.getUChar("link", 0);  // missing: saved by a version without BLE
  return true;
}

static void save(const Adapter& a) {
  prefs.putBytes("mac", a.mac, 6);
  prefs.putString("name", a.name);
  prefs.putUChar("link", a.link);
}

// Failed attempts to reach the saved adapter; at SAVED_GIVE_UP scan again
static const int SAVED_GIVE_UP = 4;
static int savedFails = 0;

static bool openSaved(const Adapter& a) {
  if (a.isBle()) {
    // Look first: connecting to a BLE device that isn't there takes much longer
    strlcpy(status.adapter, a.name, sizeof(status.adapter));
    publish(LinkState::Connecting);
    BleDevice d[16];
    int n = bleOk ? ble.scan(4000, d, 16, a.mac) : 0;
    bool seen = false;
    for (int i = 0; i < n; i++) seen |= !memcmp(d[i].mac, a.mac, 6);
    if (!seen) {
      Serial.printf("Saved adapter %s not in range\n", a.name);
      savedFails = SAVED_GIVE_UP;  // the full scan would find it too
      return false;
    }
  }
  bool open = openAdapter(a, LinkState::Connecting);
  // An adapter that is there but refuses may still hold the previous link (the
  // ESP32 restarted): give BLE a few more tries, it lets go after some seconds
  savedFails = open ? 0 : savedFails + (a.isBle() ? 1 : 2);
  return open;
}

static const int MAX_CANDS = 8;

static int findClassic(Adapter* out, int max) {
  Serial.println("Scanning for OBD adapters: Classic (8 s)...");
  BTScanResults* found = bt.discover(8000);
  int count = found ? found->getCount() : 0;
  int nc = 0;
  for (int i = 0; i < count && nc < max; i++) {
    BTAdvertisedDevice* d = found->getDevice(i);
    String name = d->haveName() ? d->getName().c_str() : "";
    Serial.printf("  %-22s %s rssi %d\n", name.c_str(), d->getAddress().toString().c_str(),
                  d->getRSSI());
    if (!looksLikeObd(name, false)) continue;
    Adapter& c = out[nc++];
    memcpy(c.mac, *d->getAddress().getNative(), 6);
    strlcpy(c.name, name.c_str(), sizeof(c.name));
    c.link = 0;
    c.rssi = d->getRSSI();
  }
  return nc;
}

static int findBle(Adapter* out, int max) {
  if (!bleOk || max <= 0) return 0;
  Serial.println("Scanning for OBD adapters: BLE (4 s)...");
  BleDevice d[16];
  int count = ble.scan(4000, d, 16);
  int nc = 0;
  for (int i = 0; i < count; i++) {
    bool match = d[i].obdService || looksLikeObd(d[i].name, true);
    Serial.printf("  %-22s %02x:%02x:%02x:%02x:%02x:%02x rssi %d%s\n", d[i].name, d[i].mac[0],
                  d[i].mac[1], d[i].mac[2], d[i].mac[3], d[i].mac[4], d[i].mac[5], d[i].rssi,
                  match ? "  <- OBD?" : "");
    if (!match || nc >= max) continue;
    Adapter& c = out[nc++];
    memcpy(c.mac, d[i].mac, 6);
    strlcpy(c.name, d[i].name[0] ? d[i].name : "BLE adapter", sizeof(c.name));
    c.link = 1 + d[i].addrType;
    c.rssi = d[i].rssi;
  }
  return nc;
}

static bool scanAndOpen() {
  publish(LinkState::Scanning);
  Adapter cands[MAX_CANDS];
  int nc = findClassic(cands, MAX_CANDS / 2);
  nc += findBle(cands + nc, MAX_CANDS - nc);
  for (int i = 0; i < nc; i++)
    cands[i].preferred = strlen(ELM_BT_NAME) > 0 && !strcmp(cands[i].name, ELM_BT_NAME);

  // configured name first, then Classic before BLE (adapters with both are
  // faster on Classic), then by signal strength
  auto better = [](const Adapter& a, const Adapter& b) {
    if (a.preferred != b.preferred) return a.preferred;
    if (a.isBle() != b.isBle()) return !a.isBle();
    return a.rssi > b.rssi;
  };
  for (int i = 1; i < nc; i++)  // sort
    for (int j = i; j > 0 && better(cands[j], cands[j - 1]); j--) {
      Adapter t = cands[j];
      cands[j] = cands[j - 1];
      cands[j - 1] = t;
    }

  for (int i = 0; i < nc; i++) {
    if (openAdapter(cands[i], LinkState::Testing)) {
      save(cands[i]);
      Serial.printf("Saved %s as this car's adapter\n", cands[i].name);
      return true;
    }
  }
  return false;
}

static void readCarName() {
  String vin = elm.readVin();
  const char* maker = makerFromVin(vin);
  Serial.printf("  VIN: %s (%s)\n", vin.length() ? vin.c_str() : "not available",
                *maker ? maker : "unknown maker");
  if (strlen(CAR_NAME)) {
    strlcpy(status.car, CAR_NAME, sizeof(status.car));
  } else if (*maker) {
    strlcpy(status.car, maker, sizeof(status.car));
    prefs.putString("car", maker);
  } else {
    strlcpy(status.car, prefs.getString("car", "OBD-II").c_str(), sizeof(status.car));
  }
}

static void obdTask(void*) {
  prefs.begin("dashion", false);
  strlcpy(status.car, strlen(CAR_NAME) ? CAR_NAME : prefs.getString("car", "").c_str(),
          sizeof(status.car));
  if (!bt.begin(ESP_BT_NAME, true)) {  // master
    Serial.println("ERROR: Bluetooth could not start");
    publish(LinkState::NoAdapter);
    vTaskDelete(nullptr);
  }
  bt.setPin(ELM_BT_PIN);
  bleOk = ble.begin();
  if (!bleOk) Serial.println("WARNING: BLE could not start, Bluetooth Classic only");

  for (;;) {
    if (forgetRequested) {
      forgetRequested = false;
      prefs.remove("mac");
      prefs.remove("name");
      prefs.remove("link");
      Serial.println("Adapter forgotten");
    }

    // 1. adapter: remembered one first, scan if it keeps failing
    Adapter saved;
    bool open = false;
    if (loadSaved(saved) && savedFails < SAVED_GIVE_UP) {
      open = openSaved(saved);
    } else {
      open = scanAndOpen();
      savedFails = 0;
    }
    if (!open) {
      publish(LinkState::NoAdapter);
      vTaskDelay(pdMS_TO_TICKS(3000));
      continue;
    }

    // 2. car: keep trying while the adapter stays connected (ignition may be off)
    bool car = false;
    while (linkUp() && !forgetRequested) {
      if (elm.connectCar()) {
        car = true;
        break;
      }
      Serial.printf("  car: %s\n", elm.lastError().c_str());
      publish(LinkState::NoCar);
      vTaskDelay(pdMS_TO_TICKS(3000));
    }
    if (!car) {
      linkClose();
      continue;
    }

    readCarName();
    setupPolls();
    store::clearDtc();
    dtcFullLast = 0;  // read the codes right away
    linkFails = 0;
    rateT = millis();
    publish(LinkState::Live);
    Serial.println("Live");

    // 3. poll until the link breaks
    while (linkUp() && !forgetRequested && pollOnce()) {
    }
    Serial.println("Link lost");
    linkClose();
    status.rate = 0;
    publish(LinkState::Connecting);
    vTaskDelay(pdMS_TO_TICKS(500));
  }
}

void obdTaskStart() { xTaskCreatePinnedToCore(obdTask, "obd", 8192, nullptr, 2, nullptr, 0); }

#endif
