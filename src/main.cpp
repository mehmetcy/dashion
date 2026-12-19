// Dashion v2: OBD-II sport gauges on ESP32 + ELM327 (Bluetooth) + Nextion
//
// Core 0: OBD task (Bluetooth, ELM327 requests)       -> obd_task.cpp
// Core 1: UI (Arduino loop, Nextion drawing, touch)    -> ui.cpp
// They share values through a small locked store       -> metrics.cpp
//
// Build env "dashion_demo" runs without a car (simulated values).
//
// Serial console (115200): n / p = next / previous page,
//                          s = display link stats, t = time three page draws

#include <Arduino.h>

#include "config.h"
#include "nextion.h"
#include "obd_task.h"
#include "ui.h"

static Nextion nx;

static void printDisplayStats() {
  Nextion::Stats s = nx.stats();
  Serial.printf("display: sent %lu ok %lu | errors %lu (last 0x%02X) overflows %lu timeouts %lu\n",
                (unsigned long)s.sent, (unsigned long)s.acks, (unsigned long)s.errors, s.lastError,
                (unsigned long)s.overflows, (unsigned long)s.timeouts);
}

static void serialCommands() {
  while (Serial.available()) {
    switch (Serial.read()) {
      case 'n': uiStep(1); break;
      case 'p': uiStep(-1); break;
      case 's': printDisplayStats(); break;
      case 't':
        for (int i = 0; i < 3; i++) {
          uint32_t t0 = millis();
          uiStep(1);
          uiLoop();
          nx.sync();
          Serial.printf("page draw %lu ms\n", (unsigned long)(millis() - t0));
        }
        break;
    }
  }
}

// Report display link problems (should stay at zero)
static void watchDisplayLink() {
  static uint32_t lastCheck = 0, lastProblems = 0;
  if (millis() - lastCheck < 10000) return;
  lastCheck = millis();
  Nextion::Stats s = nx.stats();
  uint32_t problems = s.errors + s.overflows + s.timeouts;
  if (problems != lastProblems) {
    lastProblems = problems;
    printDisplayStats();
  }
}

void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.printf("\nDashion %s starting (%s)\n", FW_VERSION, DEMO_MODE ? "DEMO MODE" : "car mode");
  pinMode(BOOT_BUTTON_PIN, INPUT_PULLUP);
  randomSeed(esp_random());

  nx.begin(Serial2, NEXTION_RX_PIN, NEXTION_TX_PIN, NEXTION_BAUD);
  obdTaskStart();  // starts searching for the adapter while the splash plays
  uiSplash(nx);
  uiBegin(nx);
}

void loop() {
  uiLoop();
  serialCommands();
  watchDisplayLink();
  delay(2);
}
