#include "elm327.h"

#include <math.h>

static int hexVal(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static bool hexByte(const String& s, int i, uint8_t& out) {
  if (i + 1 >= (int)s.length()) return false;
  int hi = hexVal(s[i]), lo = hexVal(s[i + 1]);
  if (hi < 0 || lo < 0) return false;
  out = (uint8_t)(hi * 16 + lo);
  return true;
}

static const unsigned MAX_REPLY = 512;  // longest real reply (VIN) is ~100 chars

// The only requests this firmware may send to the car (see elm327.h)
static bool isReadOnly(const char* cmd) {
  if (toupper(cmd[0]) == 'A' && toupper(cmd[1]) == 'T') return true;  // adapter settings
  static const char* const READ_SERVICES[] = {"01", "02", "03", "07", "09", "0A"};
  for (const char* s : READ_SERVICES)
    if (toupper(cmd[0]) == s[0] && toupper(cmd[1]) == s[1]) return true;
  return false;
}

bool Elm327::transact(const char* cmd, String& reply, uint32_t timeoutMs) {
  reply = "";
  if (!isReadOnly(cmd)) {
    lastError_ = "blocked (read only)";
    Serial.printf("  BLOCKED %s: not a read request\n", cmd);
    return false;
  }
  while (io_->available()) io_->read();  // drop anything left over
  io_->print(cmd);
  io_->print('\r');

  reply = "";
  uint32_t t0 = millis();
  while (millis() - t0 < timeoutMs) {
    if (!io_->available()) {
      delay(1);
      continue;
    }
    char c = io_->read();
    if (c == '>') return true;  // prompt: reply complete
    if (c == '\r' || c == '\n') {
      if (reply.length() && reply[reply.length() - 1] != '\n') reply += '\n';
      continue;
    }
    if (c == ' ' || c == 0) continue;
    if (reply.length() >= MAX_REPLY) continue;  // garbage without a prompt: don't grow forever
    reply += (char)toupper(c);
  }
  lastError_ = "timeout";
  return false;
}

String Elm327::joinFrames(const String& raw) {
  // CAN multi-frame:  "014\n0:490201314E34\n1:414C33...\n"
  // single frame:     "410C1AF8\n"
  String out;
  int start = 0;
  while (start < (int)raw.length()) {
    int end = raw.indexOf('\n', start);
    if (end < 0) end = raw.length();
    String line = raw.substring(start, end);
    start = end + 1;
    if (line.length() == 0) continue;
    if (line.length() >= 2 && line[1] == ':') {
      out += line.substring(2);  // "0:...." -> "...."
    } else if (line.length() == 3 && hexVal(line[0]) >= 0 && raw.indexOf("0:") >= 0) {
      continue;  // byte count line of a multi-frame reply
    } else {
      out += line;
    }
  }
  out.replace("SEARCHING...", "");
  return out;
}

String Elm327::at(const char* cmd, uint32_t timeoutMs) {
  String reply;
  transact(cmd, reply, timeoutMs);
  reply.replace("\n", " ");
  reply.trim();
  Serial.printf("  %s -> %s\n", cmd, reply.c_str());
  return reply;
}

bool Elm327::reset(int attempts) {
  for (int attempt = 0; attempt < attempts; attempt++) {
    version_ = at("ATZ", 3000);  // reset; replies "ELM327 v1.5"
    if (version_.indexOf("ELM") >= 0) break;
    delay(300);
  }
  if (version_.indexOf("ELM") < 0) {
    lastError_ = "no ELM327 reply";
    return false;
  }
  int i = version_.indexOf("ELM");
  version_ = version_.substring(i);
  at("ATE0");   // echo off
  at("ATL0");   // no line feeds
  at("ATS0");   // no spaces
  at("ATH0");   // no headers
  at("ATAT1");  // adaptive timing
  at("ATSP0");  // automatic protocol
  return true;
}

bool Elm327::connectCar() {
  uint8_t d[4];
  if (!query01(0x00, d, 4, 10000)) {
    if (lastError_.length() == 0) lastError_ = "car did not answer";
    return false;
  }
  String dpn = at("ATDPN");  // "A6" = auto, ISO 15765-4 CAN 11 bit 500k
  char p = dpn.length() ? dpn[dpn.length() - 1] : '0';
  isCan_ = (p >= '6' && p <= '9') || p == 'A' || p == 'B' || p == 'C';
  Serial.printf("  protocol %s (%s)\n", dpn.c_str(), isCan_ ? "CAN" : "not CAN");
  return true;
}

bool Elm327::query01(uint8_t pid, uint8_t* data, int n, uint32_t timeoutMs) {
  char cmd[8];
  snprintf(cmd, sizeof(cmd), "01%02X", pid);
  String raw;
  lastError_ = "";
  if (!transact(cmd, raw, timeoutMs)) return false;
  String r = joinFrames(raw);

  char hdr[5];
  snprintf(hdr, sizeof(hdr), "41%02X", pid);
  int i = r.indexOf(hdr);
  if (i < 0) {
    lastError_ = r.length() ? r : String("empty reply");
    return false;
  }
  i += 4;
  for (int k = 0; k < n; k++, i += 2) {
    if (!hexByte(r, i, data[k])) {
      lastError_ = "short reply";
      return false;
    }
  }
  return true;
}

uint8_t Elm327::queryMulti(const uint8_t* pids, const uint8_t* lens, int count, uint8_t out[][4],
                           uint32_t timeoutMs) {
  if (count > 6) count = 6;  // ELM327 limit, and the size of cmd[]
  for (int k = 0; k < count; k++)
    if (lens[k] > 4) return 0;  // out[][4]
  char cmd[16] = "01";
  for (int k = 0; k < count; k++) snprintf(cmd + 2 + k * 2, 3, "%02X", pids[k]);
  String raw;
  lastError_ = "";
  if (!transact(cmd, raw, timeoutMs)) return 0;
  String r = joinFrames(raw);

  // "41" pid data pid data ... (another "41" if a second ECU answers)
  uint8_t got = 0;
  int i = r.indexOf("41");
  if (i < 0) {
    lastError_ = r.length() ? r : String("empty reply");
    return 0;
  }
  i += 2;
  while (i + 1 < (int)r.length()) {
    uint8_t pid;
    if (!hexByte(r, i, pid)) break;
    int k = 0;
    while (k < count && pids[k] != pid) k++;
    if (k == count) {
      if (pid == 0x41) {  // next ECU's message
        i += 2;
        continue;
      }
      break;  // unknown PID: can't know its length, stop
    }
    i += 2;
    bool ok = true;
    for (int b = 0; b < lens[k] && ok; b++, i += 2) ok = hexByte(r, i, out[k][b]);
    if (!ok) break;
    got |= 1 << k;
  }
  return got;
}

String Elm327::readVin() {
  String raw;
  if (!transact("0902", raw, 3000)) return "";
  String vin;
  if (raw.indexOf("0:") >= 0) {
    // CAN: 49 02 01 + 17 ASCII bytes
    String r = joinFrames(raw);
    int i = r.indexOf("4902");
    if (i < 0) return "";
    for (i += 6; i + 1 < (int)r.length(); i += 2) {
      uint8_t b;
      if (hexByte(r, i, b) && isalnum(b)) vin += (char)b;
    }
  } else {
    // older protocols: lines of "49 02 <seq> <4 bytes>"
    int start = 0;
    while (start < (int)raw.length()) {
      int end = raw.indexOf('\n', start);
      if (end < 0) end = raw.length();
      String line = raw.substring(start, end);
      start = end + 1;
      int i = line.indexOf("4902");
      if (i < 0) continue;
      for (i += 6; i + 1 < (int)line.length(); i += 2) {
        uint8_t b;
        if (hexByte(line, i, b) && isalnum(b)) vin += (char)b;
      }
    }
  }
  if (vin.length() > 17) vin = vin.substring(vin.length() - 17);
  return vin.length() == 17 ? vin : String("");
}

float Elm327::readVoltage() {
  String r;
  if (!transact("ATRV", r, 1000)) return NAN;  // "12.6V"
  r.replace("\n", "");
  float v = r.toFloat();
  return v > 5 && v < 20 ? v : NAN;
}

int Elm327::readDtcs(uint8_t mode, uint16_t* codes, int max, uint32_t timeoutMs) {
  char cmd[4];
  snprintf(cmd, sizeof(cmd), "%02X", mode);
  String raw;
  lastError_ = "";
  if (!transact(cmd, raw, timeoutMs)) return -1;
  raw.replace("SEARCHING...", "");
  if (raw.indexOf("NODATA") >= 0) return 0;  // some cars answer this when there are no codes

  char hdr[3];
  snprintf(hdr, sizeof(hdr), "%02X", mode + 0x40);
  int n = 0;
  auto add = [&](uint8_t a, uint8_t b) {
    uint16_t c = (a << 8) | b;
    if (c == 0) return;  // padding
    for (int k = 0; k < n; k++)
      if (codes[k] == c) return;  // two ECUs reporting the same code
    if (n < max) codes[n++] = c;
  };
  bool any = false;

  if (isCan_) {
    // one message per ECU: 43 <count> <code> <code> ...
    String r = joinFrames(raw);
    int i = 0;
    while ((i = r.indexOf(hdr, i)) >= 0) {
      uint8_t count;
      if (!hexByte(r, i + 2, count)) break;
      any = true;
      int p = i + 4;
      for (int k = 0; k < count; k++, p += 4) {
        uint8_t a, b;
        if (!hexByte(r, p, a) || !hexByte(r, p + 2, b)) break;
        add(a, b);
      }
      i = p;
    }
    if (!any) lastError_ = r.length() ? r : String("empty reply");
  } else {
    // one line per message: 43 <code> <code> <code>  (0000 = padding)
    int start = 0;
    while (start < (int)raw.length()) {
      int end = raw.indexOf('\n', start);
      if (end < 0) end = raw.length();
      String line = raw.substring(start, end);
      start = end + 1;
      if (!line.startsWith(hdr)) continue;
      any = true;
      for (int p = 2; p + 3 < (int)line.length(); p += 4) {
        uint8_t a, b;
        if (!hexByte(line, p, a) || !hexByte(line, p + 2, b)) break;
        add(a, b);
      }
    }
    if (!any) lastError_ = raw.length() ? raw : String("empty reply");
  }
  return any ? n : -1;
}
