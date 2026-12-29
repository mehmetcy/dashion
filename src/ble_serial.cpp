#include "ble_serial.h"

#include "config.h"

#if !DEMO_MODE

#include <esp_bt_main.h>
#include <esp_gap_ble_api.h>
#include <esp_gatt_common_api.h>
#include <esp_gattc_api.h>
#include <freertos/event_groups.h>
#include <freertos/stream_buffer.h>

// The Bluetooth callbacks run in the stack's own task. They only store results
// and set event bits; the OBD task waits for the bits.
enum : EventBits_t {
  EV_REG = 1 << 0,
  EV_SCAN_READY = 1 << 1,
  EV_SCAN_DONE = 1 << 2,
  EV_OPEN = 1 << 3,    // open finished (see openOk)
  EV_CLOSED = 1 << 4,
  EV_MTU = 1 << 5,
  EV_SERVICES = 1 << 6,
  EV_NOTIFY_REG = 1 << 7,
  EV_DESCR = 1 << 8,
};

struct Service {
  esp_bt_uuid_t uuid;
  uint16_t start, end;
};
struct Channel {
  uint16_t notify, write;  // characteristic handles
  bool indicate;           // indications only
  bool writeNoRsp;
  int score;
};

static EventGroupHandle_t ev;
static StreamBufferHandle_t rx;
static esp_gatt_if_t gattIf = ESP_GATT_IF_NONE;
static volatile bool isOpen = false, openOk = false, wantOpen = false;
static volatile uint16_t connId = 0;
static esp_bd_addr_t peer;

static const int MAX_SERVICES = 16, MAX_CHANNELS = 6;
static Service services[MAX_SERVICES];
static volatile int nServices = 0;
static Channel chans[MAX_CHANNELS];
static int nChans = 0;
static int cur = -1;
static volatile uint16_t rxHandle = 0;
static volatile int descrStatus = 0, openStatus = 0;

// scan results, written by the callback while a scan runs
static const int MAX_FOUND = 16;
static BleDevice found[MAX_FOUND];
static volatile int nFound = 0;
static volatile bool scanning = false;
static bool hasTarget = false;
static uint8_t targetMac[6];

static bool waitFor(EventBits_t bit, uint32_t ms) {
  return xEventGroupWaitBits(ev, bit, pdTRUE, pdFALSE, pdMS_TO_TICKS(ms)) & bit;
}

// Waits for `bit`, gives up early if the link drops
static bool waitLinked(EventBits_t bit, uint32_t ms) {
  uint32_t t0 = millis();
  while (isOpen && millis() - t0 < ms)
    if (waitFor(bit, 50)) return true;
  return false;
}

// ---- known serial services ----

// 128-bit UUIDs, least significant byte first
static const uint8_t UUID_VLINK[16] = {0xF2, 0xC3, 0xF0, 0xAE, 0xA9, 0xFA, 0x15, 0x8C,
                                       0x9D, 0x49, 0xAE, 0x73, 0x71, 0x0A, 0x81, 0xE7};
static const uint8_t UUID_NUS[16] = {0x9E, 0xCA, 0xDC, 0x24, 0x0E, 0xE5, 0xA9, 0xE0,
                                     0x93, 0xF3, 0xA3, 0xB5, 0x01, 0x00, 0x40, 0x6E};
static const uint8_t UUID_ISSC[16] = {0x55, 0xE4, 0x05, 0xD2, 0xAF, 0x9F, 0xA9, 0x8F,
                                      0xE5, 0x4A, 0x7D, 0xFE, 0x43, 0x53, 0x53, 0x49};

static bool isKnownSerial(const esp_bt_uuid_t& u) {
  if (u.len == ESP_UUID_LEN_16)
    return u.uuid.uuid16 == 0xFFF0 || u.uuid.uuid16 == 0xFFE0 || u.uuid.uuid16 == 0x18F0;
  if (u.len == ESP_UUID_LEN_128)
    return !memcmp(u.uuid.uuid128, UUID_VLINK, 16) || !memcmp(u.uuid.uuid128, UUID_NUS, 16) ||
           !memcmp(u.uuid.uuid128, UUID_ISSC, 16);
  return false;
}

// Generic Access, Generic Attribute, Device Information, Battery
static bool isStandard(const esp_bt_uuid_t& u) {
  return u.len == ESP_UUID_LEN_16 && (u.uuid.uuid16 == 0x1800 || u.uuid.uuid16 == 0x1801 ||
                                      u.uuid.uuid16 == 0x180A || u.uuid.uuid16 == 0x180F);
}

// ---- callbacks (Bluetooth task) ----

static void onScanResult(const esp_ble_gap_cb_param_t::ble_scan_result_evt_param& r) {
  char name[sizeof(BleDevice::name)] = "";
  bool obd = false;
  int len = min((int)r.adv_data_len + r.scan_rsp_len, (int)sizeof(r.ble_adv));
  for (int i = 0; i + 1 < len;) {
    int n = r.ble_adv[i];  // length of type + data
    if (n == 0) {
      i++;  // padding
      continue;
    }
    if (i + 1 + n > len) break;
    uint8_t type = r.ble_adv[i + 1];
    const uint8_t* d = &r.ble_adv[i + 2];
    int dl = n - 1;
    if (type == ESP_BLE_AD_TYPE_NAME_CMPL || type == ESP_BLE_AD_TYPE_NAME_SHORT) {
      int k = min(dl, (int)sizeof(name) - 1);
      memcpy(name, d, k);
      name[k] = 0;
    } else if (type == ESP_BLE_AD_TYPE_16SRV_CMPL || type == ESP_BLE_AD_TYPE_16SRV_PART) {
      for (int k = 0; k + 1 < dl; k += 2)
        if ((d[k] | d[k + 1] << 8) == 0x18F0) obd = true;
    } else if (type == ESP_BLE_AD_TYPE_128SRV_CMPL || type == ESP_BLE_AD_TYPE_128SRV_PART) {
      for (int k = 0; k + 15 < dl; k += 16)
        if (!memcmp(d + k, UUID_VLINK, 16)) obd = true;
    }
    i += 1 + n;
  }

  bool isTarget = hasTarget && !memcmp(r.bda, targetMac, 6);
  int slot = -1;
  for (int i = 0; i < nFound; i++)
    if (!memcmp(found[i].mac, r.bda, 6)) slot = i;
  if (slot < 0) {
    if (!name[0] && !obd && !isTarget) return;
    if (nFound < MAX_FOUND) {
      slot = nFound;
    } else {  // full: replace the weakest, the adapter is close by
      slot = 0;
      for (int i = 1; i < MAX_FOUND; i++)
        if (found[i].rssi < found[slot].rssi) slot = i;
      if (!isTarget && found[slot].rssi >= r.rssi) return;
    }
    memset(&found[slot], 0, sizeof(found[slot]));
    memcpy(found[slot].mac, r.bda, 6);
    if (slot == nFound) nFound = nFound + 1;
  }
  BleDevice& f = found[slot];
  f.addrType = r.ble_addr_type;
  f.rssi = r.rssi;
  f.obdService |= obd;
  if (name[0]) strlcpy(f.name, name, sizeof(f.name));  // may come in a second packet
  if (isTarget) xEventGroupSetBits(ev, EV_SCAN_DONE);
}

static void onGap(esp_gap_ble_cb_event_t e, esp_ble_gap_cb_param_t* p) {
  switch (e) {
    case ESP_GAP_BLE_SCAN_PARAM_SET_COMPLETE_EVT:
      xEventGroupSetBits(ev, EV_SCAN_READY);
      break;
    case ESP_GAP_BLE_SCAN_RESULT_EVT:
      if (!scanning) break;
      if (p->scan_rst.search_evt == ESP_GAP_SEARCH_INQ_RES_EVT) onScanResult(p->scan_rst);
      break;
    case ESP_GAP_BLE_SEC_REQ_EVT:  // adapter asks for encryption: accept
      esp_ble_gap_security_rsp(p->ble_security.ble_req.bd_addr, true);
      break;
    default:
      break;
  }
}

static void onGattc(esp_gattc_cb_event_t e, esp_gatt_if_t gif, esp_ble_gattc_cb_param_t* p) {
  if (e == ESP_GATTC_REG_EVT) {
    if (p->reg.status == ESP_GATT_OK) gattIf = gif;
    xEventGroupSetBits(ev, EV_REG);
    return;
  }
  switch (e) {
    case ESP_GATTC_OPEN_EVT:
      openStatus = p->open.status;
      openOk = p->open.status == ESP_GATT_OK;
      if (openOk && !wantOpen) {  // we already gave up on this one
        esp_ble_gattc_close(gif, p->open.conn_id);
        break;
      }
      if (openOk) {
        connId = p->open.conn_id;
        isOpen = true;
      }
      xEventGroupSetBits(ev, EV_OPEN);
      break;
    case ESP_GATTC_DISCONNECT_EVT:
      if (!isOpen || p->disconnect.conn_id != connId) break;
      isOpen = false;
      xEventGroupSetBits(ev, EV_CLOSED);
      break;
    case ESP_GATTC_CFG_MTU_EVT:
      xEventGroupSetBits(ev, EV_MTU);
      break;
    case ESP_GATTC_SEARCH_RES_EVT:
      if (nServices < MAX_SERVICES) {
        Service& s = services[nServices];
        s.uuid = p->search_res.srvc_id.uuid;
        s.start = p->search_res.start_handle;
        s.end = p->search_res.end_handle;
        nServices = nServices + 1;
      }
      break;
    case ESP_GATTC_SEARCH_CMPL_EVT:
      xEventGroupSetBits(ev, EV_SERVICES);
      break;
    case ESP_GATTC_REG_FOR_NOTIFY_EVT:
      xEventGroupSetBits(ev, EV_NOTIFY_REG);
      break;
    case ESP_GATTC_WRITE_DESCR_EVT:
      descrStatus = p->write.status;
      xEventGroupSetBits(ev, EV_DESCR);
      break;
    case ESP_GATTC_NOTIFY_EVT:
      if (isOpen && p->notify.conn_id == connId && p->notify.handle == rxHandle)
        xStreamBufferSend(rx, p->notify.value, p->notify.value_len, 0);
      break;
    default:
      break;
  }
}

// ---- setup and scan ----

bool BleSerial::begin() {
  if (gattIf != ESP_GATT_IF_NONE) return true;
  if (esp_bluedroid_get_status() != ESP_BLUEDROID_STATUS_ENABLED) return false;
  if (!ev) ev = xEventGroupCreate();
  if (!rx) rx = xStreamBufferCreate(1024, 1);
  if (!ev || !rx) return false;
  if (esp_ble_gap_register_callback(onGap) != ESP_OK) return false;
  if (esp_ble_gattc_register_callback(onGattc) != ESP_OK) return false;
  if (esp_ble_gattc_app_register(0) != ESP_OK) return false;
  waitFor(EV_REG, 2000);
  esp_ble_gatt_set_local_mtu(185);
  return gattIf != ESP_GATT_IF_NONE;
}

int BleSerial::scan(uint32_t ms, BleDevice* out, int max, const uint8_t* target) {
  if (gattIf == ESP_GATT_IF_NONE) return 0;
  nFound = 0;
  hasTarget = target != nullptr;
  if (target) memcpy(targetMac, target, 6);

  esp_ble_scan_params_t sp = {};
  sp.scan_type = BLE_SCAN_TYPE_ACTIVE;  // many adapters send the name only on request
  sp.own_addr_type = BLE_ADDR_TYPE_PUBLIC;
  sp.scan_filter_policy = BLE_SCAN_FILTER_ALLOW_ALL;
  sp.scan_interval = 0x60;  // 60 ms
  sp.scan_window = 0x50;    // 50 ms
  sp.scan_duplicate = BLE_SCAN_DUPLICATE_DISABLE;
  xEventGroupClearBits(ev, EV_SCAN_READY | EV_SCAN_DONE);
  if (esp_ble_gap_set_scan_params(&sp) != ESP_OK || !waitFor(EV_SCAN_READY, 1000)) return 0;

  scanning = true;
  if (esp_ble_gap_start_scanning(ms / 1000 + 2) == ESP_OK) waitFor(EV_SCAN_DONE, ms);
  esp_ble_gap_stop_scanning();
  scanning = false;
  vTaskDelay(pdMS_TO_TICKS(150));  // let the last callback and the stop finish

  int n = min((int)nFound, max);
  memcpy(out, found, n * sizeof(BleDevice));
  return n;
}

// ---- connection ----

static void addChannel(const Channel& c) {
  if (nChans < MAX_CHANNELS) {
    chans[nChans++] = c;
    return;
  }
  int worst = 0;
  for (int i = 1; i < nChans; i++)
    if (chans[i].score < chans[worst].score) worst = i;
  if (chans[worst].score < c.score) chans[worst] = c;
}

// Every notify + write pair inside one service is a possible serial port
static void findChannels() {
  nChans = 0;
  bool known = false;
  for (int s = 0; s < nServices; s++) known |= isKnownSerial(services[s].uuid);

  for (int s = 0; s < nServices; s++) {
    const Service& sv = services[s];
    // Unknown services could be firmware update ports: only if there is nothing better
    if (isStandard(sv.uuid) || (known && !isKnownSerial(sv.uuid))) continue;
    static esp_gattc_char_elem_t ch[8];
    uint16_t n = 8;
    if (esp_ble_gattc_get_all_char(gattIf, connId, sv.start, sv.end, ch, &n, 0) != ESP_GATT_OK)
      continue;
    const int NOTIFY = ESP_GATT_CHAR_PROP_BIT_NOTIFY, INDICATE = ESP_GATT_CHAR_PROP_BIT_INDICATE;
    const int WRITE = ESP_GATT_CHAR_PROP_BIT_WRITE, WRITE_NR = ESP_GATT_CHAR_PROP_BIT_WRITE_NR;
    for (int a = 0; a < n; a++) {
      if (!(ch[a].properties & (NOTIFY | INDICATE))) continue;
      for (int b = 0; b < n; b++) {
        if (!(ch[b].properties & (WRITE | WRITE_NR))) continue;
        Channel c;
        c.notify = ch[a].char_handle;
        c.write = ch[b].char_handle;
        c.indicate = !(ch[a].properties & NOTIFY);
        c.writeNoRsp = ch[b].properties & WRITE_NR;
        c.score = a != b ? 1 : 0;  // separate RX and TX is the usual layout
        addChannel(c);
      }
    }
  }
  for (int i = 1; i < nChans; i++)  // best first
    for (int j = i; j > 0 && chans[j].score > chans[j - 1].score; j--) {
      Channel t = chans[j];
      chans[j] = chans[j - 1];
      chans[j - 1] = t;
    }
}

bool BleSerial::connect(const uint8_t* mac, uint8_t addrType) {
  if (gattIf == ESP_GATT_IF_NONE) return false;
  if (isOpen) disconnect();
  memcpy(peer, mac, 6);
  nServices = 0;
  nChans = 0;
  cur = -1;
  rxHandle = 0;
  txLen_ = 0;
  xEventGroupClearBits(ev, EV_OPEN | EV_CLOSED | EV_MTU | EV_SERVICES);

  // short connection interval (15-30 ms): every request waits for a reply
  esp_ble_gap_set_prefer_conn_params(peer, 12, 24, 0, 400);
  wantOpen = true;
  if (esp_ble_gattc_open(gattIf, peer, (esp_ble_addr_type_t)addrType, true) != ESP_OK) {
    wantOpen = false;
    return false;
  }
  bool answered = waitFor(EV_OPEN, 12000);
  if (!answered || !isOpen) {
    wantOpen = false;
    if (!answered) esp_ble_gap_disconnect(peer);  // cancel the attempt
    Serial.printf("  BLE: %s (0x%02X)\n", answered ? "refused" : "no answer", answered ? openStatus : 0);
    return false;
  }

  esp_ble_gattc_send_mtu_req(gattIf, connId);
  waitLinked(EV_MTU, 1500);  // optional: 20-byte packets work too
  if (!isOpen || esp_ble_gattc_search_service(gattIf, connId, nullptr) != ESP_OK ||
      !waitLinked(EV_SERVICES, 8000)) {
    disconnect();
    return false;
  }
  findChannels();
  return isOpen;
}

void BleSerial::disconnect() {
  wantOpen = false;
  rxHandle = 0;
  if (isOpen) {
    xEventGroupClearBits(ev, EV_CLOSED);
    esp_ble_gattc_close(gattIf, connId);
    waitFor(EV_CLOSED, 2000);
    isOpen = false;
  }
}

bool BleSerial::connected() const { return isOpen; }
int BleSerial::channels() const { return nChans; }

bool BleSerial::useChannel(int i) {
  if (!isOpen || i < 0 || i >= nChans) return false;
  if (cur >= 0 && chans[cur].notify != chans[i].notify)
    esp_ble_gattc_unregister_for_notify(gattIf, peer, chans[cur].notify);
  cur = i;
  txLen_ = 0;
  const Channel& c = chans[i];
  rxHandle = c.notify;

  xEventGroupClearBits(ev, EV_NOTIFY_REG | EV_DESCR);
  if (esp_ble_gattc_register_for_notify(gattIf, peer, c.notify) != ESP_OK ||
      !waitLinked(EV_NOTIFY_REG, 1000))
    return false;

  // switch notifications on in the adapter
  esp_bt_uuid_t cccd;
  cccd.len = ESP_UUID_LEN_16;
  cccd.uuid.uuid16 = ESP_GATT_UUID_CHAR_CLIENT_CONFIG;
  esp_gattc_descr_elem_t d;
  uint16_t n = 1;
  if (esp_ble_gattc_get_descr_by_char_handle(gattIf, connId, c.notify, cccd, &d, &n) ==
          ESP_GATT_OK &&
      n > 0) {
    uint8_t on[2] = {(uint8_t)(c.indicate ? 2 : 1), 0};
    if (esp_ble_gattc_write_char_descr(gattIf, connId, d.handle, sizeof(on), on,
                                       ESP_GATT_WRITE_TYPE_RSP, ESP_GATT_AUTH_REQ_NONE) != ESP_OK ||
        !waitLinked(EV_DESCR, 2000))
      return false;
    if (descrStatus != ESP_GATT_OK) {
      Serial.printf("  BLE: notifications refused (0x%02X)\n", descrStatus);
      return false;
    }
  }
  while (read() >= 0) {
  }
  return isOpen;
}

// ---- Stream ----

int BleSerial::available() {
  return (peeked_ >= 0 ? 1 : 0) + (rx ? (int)xStreamBufferBytesAvailable(rx) : 0);
}

int BleSerial::read() {
  if (peeked_ >= 0) {
    int c = peeked_;
    peeked_ = -1;
    return c;
  }
  uint8_t c;
  return rx && xStreamBufferReceive(rx, &c, 1, 0) == 1 ? c : -1;
}

int BleSerial::peek() {
  if (peeked_ < 0) peeked_ = read();
  return peeked_;
}

size_t BleSerial::write(uint8_t c) {
  if (!isOpen || cur < 0) return 0;
  tx_[txLen_++] = c;
  if (c == '\r' || txLen_ == (int)sizeof(tx_)) flush();
  return 1;
}

void BleSerial::flush() {
  if (txLen_ && isOpen && cur >= 0) {
    const Channel& c = chans[cur];
    esp_ble_gattc_write_char(gattIf, connId, c.write, txLen_, tx_,
                             c.writeNoRsp ? ESP_GATT_WRITE_TYPE_NO_RSP : ESP_GATT_WRITE_TYPE_RSP,
                             ESP_GATT_AUTH_REQ_NONE);
  }
  txLen_ = 0;
}

#endif
