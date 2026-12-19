#pragma once
#include <Arduino.h>

constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

// Drawing-command driver: the HMI page is empty, the ESP32 draws everything
// (xstr, fill, line, cir, cirs) and reads raw touch coordinates (sendxy).
//
// Flow control: every command waits for the display's answer to the previous
// one (see nextion.cpp). Without it, fast updates lose bytes on the display
// side and broken commands print junk.
class Nextion {
 public:
  struct Stats {
    uint32_t sent, acks, errors, overflows, timeouts;
    uint8_t lastError;
  };

  void begin(HardwareSerial& port, int rxPin, int txPin, uint32_t baud);

  void cmd(const char* c);
  void cmdf(const char* fmt, ...);

  void clear(uint16_t color);
  void fill(int x, int y, int w, int h, uint16_t color);
  void rect(int x, int y, int w, int h, uint16_t color);  // outline
  void line(int x1, int y1, int x2, int y2, uint16_t color);
  void circle(int x, int y, int r, uint16_t color);
  void circleFilled(int x, int y, int r, uint16_t color);
  // xcen: 0 left, 1 center, 2 right. The box is filled with bg (no flicker).
  void text(int x, int y, int w, int h, uint8_t font, uint16_t fg, uint16_t bg, uint8_t xcen,
            const char* utf8);

  // Non-blocking: true when a touch press arrived.
  bool pollTouch(int& x, int& y);

  // Waits until the display has run everything sent so far.
  void sync(uint32_t timeoutMs = 500);

  Stats stats() const { return stats_; }

 private:
  HardwareSerial* port_ = nullptr;
  bool answers_ = false;  // display answers every command (after bkcmd=3)
  bool pending_ = false;  // a command is waiting for its answer

  uint8_t rx_[12];
  int rxLen_ = 0;
  bool touchPending_ = false;
  int touchX_ = 0, touchY_ = 0;

  Stats stats_{};

  bool probe(uint32_t baud);
  void send(const char* data, size_t len);  // one complete command, without FF FF FF
  void waitIdle(uint32_t timeoutMs);
  void pump();
  void onFrame(const uint8_t* f, int len);
};

// UTF-8 -> ISO-8859-9 (Turkish letters, degree sign)
String toIso88599(const char* utf8);
