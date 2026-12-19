#include "nextion.h"

#include <stdarg.h>

static const uint8_t TERM[3] = {0xFF, 0xFF, 0xFF};
static const uint32_t REPLY_TIMEOUT_MS = 250;

// ---------------------------------------------------------------- flow control
//
// One command at a time: the next command goes out only after the display has
// answered the previous one (bkcmd=3 makes it answer every command).
// Measured on the NX4024T032: bytes that arrive while it is drawing are
// sometimes dropped even when its buffer is far from full, and a dropped quote
// or terminator merges two commands into junk text. Waiting for each answer
// removes that completely and, without the lost-answer stalls, is also faster.

void Nextion::onFrame(const uint8_t* f, int len) {
  uint8_t code = f[0];
  if (code == 0x67 && len == 9) {  // touch: 67 xH xL yH yL state FF FF FF
    if (f[5] == 1) {
      touchX_ = (f[1] << 8) | f[2];
      touchY_ = (f[3] << 8) | f[4];
      touchPending_ = true;
    }
    return;
  }
  if (len != 4) return;  // not an answer we use
  if (code == 0x01) {    // command ran
    stats_.acks++;
    pending_ = false;
  } else if (code == 0x24) {  // input buffer overflow
    stats_.overflows++;
    pending_ = false;
  } else if (code <= 0x23) {  // command failed (syntax, font, ...)
    stats_.errors++;
    stats_.lastError = code;
    pending_ = false;
  }
  // 0x88 ready, 0x86/0x87 sleep and others: not an answer
}

void Nextion::pump() {
  while (port_->available()) {
    uint8_t c = port_->read();
    if (rxLen_ >= (int)sizeof(rx_)) rxLen_ = 0;  // garbage: resync
    rx_[rxLen_++] = c;
    if (rx_[0] == 0x67) {  // touch frames are fixed length (coordinates may contain FF)
      if (rxLen_ == 9) {
        onFrame(rx_, 9);
        rxLen_ = 0;
      }
    } else if (rxLen_ >= 4 && rx_[rxLen_ - 1] == 0xFF && rx_[rxLen_ - 2] == 0xFF &&
               rx_[rxLen_ - 3] == 0xFF) {
      onFrame(rx_, rxLen_);
      rxLen_ = 0;
    }
  }
}

void Nextion::waitIdle(uint32_t timeoutMs) {
  uint32_t t0 = millis();
  pump();
  while (pending_) {
    if (millis() - t0 > timeoutMs) {
      stats_.timeouts++;
      pending_ = false;
      break;
    }
    delayMicroseconds(100);
    pump();
  }
}

void Nextion::send(const char* data, size_t len) {
  if (answers_) waitIdle(REPLY_TIMEOUT_MS);
  port_->write((const uint8_t*)data, len);
  port_->write(TERM, 3);
  stats_.sent++;
  pending_ = answers_;
}

void Nextion::sync(uint32_t timeoutMs) {
  if (answers_) waitIdle(timeoutMs);
}

// ---------------------------------------------------------------- commands

void Nextion::cmd(const char* c) { send(c, strlen(c)); }

void Nextion::cmdf(const char* fmt, ...) {
  char buf[128];
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  if (n < 0) return;
  send(buf, min<size_t>(n, sizeof(buf) - 1));
}

void Nextion::clear(uint16_t color) { cmdf("cls %u", color); }

void Nextion::fill(int x, int y, int w, int h, uint16_t color) {
  if (w > 0 && h > 0) cmdf("fill %d,%d,%d,%d,%u", x, y, w, h, color);
}

void Nextion::rect(int x, int y, int w, int h, uint16_t color) {
  cmdf("draw %d,%d,%d,%d,%u", x, y, x + w - 1, y + h - 1, color);
}

void Nextion::line(int x1, int y1, int x2, int y2, uint16_t color) {
  cmdf("line %d,%d,%d,%d,%u", x1, y1, x2, y2, color);
}

void Nextion::circle(int x, int y, int r, uint16_t color) { cmdf("cir %d,%d,%d,%u", x, y, r, color); }

void Nextion::circleFilled(int x, int y, int r, uint16_t color) {
  cmdf("cirs %d,%d,%d,%u", x, y, r, color);
}

void Nextion::text(int x, int y, int w, int h, uint8_t font, uint16_t fg, uint16_t bg,
                   uint8_t xcen, const char* utf8) {
  String s = toIso88599(utf8);
  if (s.length() > 60) s.remove(60);  // keep commands short
  // xstr x,y,w,h,font,pco,bco,xcen,ycen,sta,"text"   (sta=1: solid background)
  char buf[128];
  int n = snprintf(buf, sizeof(buf), "xstr %d,%d,%d,%d,%u,%u,%u,%u,1,1,\"%s\"", x, y, w, h, font,
                   fg, bg, xcen, s.c_str());
  send(buf, min<size_t>(n, sizeof(buf) - 1));
}

bool Nextion::pollTouch(int& x, int& y) {
  pump();
  if (!touchPending_) return false;
  touchPending_ = false;
  x = touchX_;
  y = touchY_;
  return true;
}

// ---------------------------------------------------------------- setup

bool Nextion::probe(uint32_t baud) {
  port_->updateBaudRate(baud);
  delay(30);
  while (port_->available()) port_->read();
  port_->write(TERM, 3);
  port_->print("connect");
  port_->write(TERM, 3);
  String resp;
  uint32_t t0 = millis();
  while (millis() - t0 < 250) {
    while (port_->available()) resp += (char)port_->read();
    if (resp.indexOf("comok") >= 0) return true;
  }
  return false;
}

void Nextion::begin(HardwareSerial& port, int rxPin, int txPin, uint32_t baud) {
  port_ = &port;
  port_->setRxBufferSize(1024);
  port_->begin(baud, SERIAL_8N1, rxPin, txPin);
  const uint32_t others[] = {9600, 115200, 57600, 38400, 19200};
  bool found = probe(baud);
  uint32_t at = baud;
  for (uint32_t b : others) {
    if (found) break;
    if (b != baud && probe(b)) {
      found = true;
      at = b;
    }
  }
  if (!found) {
    Serial.println("WARNING: Nextion did not answer (wiring? power? .tft uploaded?)");
  } else if (at != baud) {
    Serial.printf("Nextion found at %lu baud, switching to %lu\n", (unsigned long)at,
                  (unsigned long)baud);
    cmdf("baud=%lu", (unsigned long)baud);
    port_->flush();
    delay(100);
  } else {
    Serial.printf("Nextion found at %lu baud\n", (unsigned long)baud);
  }
  port_->updateBaudRate(baud);
  delay(50);
  while (port_->available()) port_->read();

  cmd("bkcmd=3");  // reply to every command: needed for flow control
  delay(50);
  while (port_->available()) port_->read();
  answers_ = true;
  pending_ = false;

  // Count the fonts in the HMI (a missing font answers 0x05)
  int fonts = 0;
  for (int f = 0; f < 8; f++) {
    uint32_t errs = stats_.errors;
    cmdf("xstr 0,0,1,1,%d,0,0,0,0,3,\"0\"", f);
    sync(200);
    if (stats_.errors != errs) break;
    fonts++;
  }
  Serial.printf("Nextion fonts: %d\n", fonts);
  stats_ = Stats{};

  cmd("thsp=0");    // never sleep
  cmd("sendxy=1");  // raw touch coordinates
  sync();
}

String toIso88599(const char* in) {
  String out;
  const uint8_t* p = (const uint8_t*)in;
  while (*p) {
    uint32_t cp;
    if (*p < 0x80) {
      cp = *p++;
    } else if ((*p & 0xE0) == 0xC0 && p[1]) {
      cp = ((p[0] & 0x1F) << 6) | (p[1] & 0x3F);
      p += 2;
    } else if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) {
      cp = ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
      p += 3;
    } else {
      p++;
      out += '?';
      continue;
    }
    char c;
    switch (cp) {
      case 0x011E: c = (char)0xD0; break;  // Ğ
      case 0x011F: c = (char)0xF0; break;  // ğ
      case 0x0130: c = (char)0xDD; break;  // İ
      case 0x0131: c = (char)0xFD; break;  // ı
      case 0x015E: c = (char)0xDE; break;  // Ş
      case 0x015F: c = (char)0xFE; break;  // ş
      case '"': c = '\''; break;   // would end the xstr text
      case '\\': c = '/'; break;   // would start an escape
      default:
        c = (cp < 0x100 && cp != 0xD0 && cp != 0xDD && cp != 0xDE && cp != 0xF0 && cp != 0xFD &&
             cp != 0xFE)
                ? (char)cp
                : '?';
    }
    out += c;
  }
  return out;
}
