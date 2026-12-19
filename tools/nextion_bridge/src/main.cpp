// Nextion upload bridge: PC (USB, 115200) <-> ESP32 <-> Nextion (GPIO16/17)
//
// Flash this, then run tools/nextion_upload.py. On boot the bridge finds the
// display's current baud rate; when the uploader sends "whmi-wri ..." it follows
// the display to the new baud rate. All other bytes are passed through as-is.

#include <Arduino.h>

static const int NX_RX_PIN = 16;
static const int NX_TX_PIN = 17;
static const uint32_t HOST_BAUD = 115200;
static const int LED = 2;

static void sendEnd() {
  Serial2.write(0xFF);
  Serial2.write(0xFF);
  Serial2.write(0xFF);
}

static bool probe(uint32_t baud) {
  Serial2.updateBaudRate(baud);
  delay(20);
  while (Serial2.available()) Serial2.read();
  sendEnd();
  Serial2.print("connect");
  sendEnd();
  String resp;
  uint32_t t0 = millis();
  while (millis() - t0 < 250) {
    while (Serial2.available()) resp += (char)Serial2.read();
    if (resp.indexOf("comok") >= 0) return true;
  }
  return false;
}

static uint32_t findDisplayBaud() {
  const uint32_t bauds[] = {115200, 9600, 57600, 38400, 19200, 230400, 250000, 256000, 512000,
                            921600, 4800, 2400};
  for (uint32_t b : bauds) {
    if (probe(b)) return b;
  }
  return 9600;  // not found: factory default
}

void setup() {
  pinMode(LED, OUTPUT);
  Serial.setRxBufferSize(8192);
  Serial.begin(HOST_BAUD);
  Serial2.setRxBufferSize(1024);
  Serial2.begin(9600, SERIAL_8N1, NX_RX_PIN, NX_TX_PIN);
  uint32_t b = findDisplayBaud();
  Serial2.updateBaudRate(b);
  while (Serial2.available()) Serial2.read();
  digitalWrite(LED, HIGH);  // ready
}

void loop() {
  static char cmd[64];
  static size_t len = 0;
  static int ffCount = 0;
  static bool uploading = false;

  while (Serial.available()) {
    uint8_t c = Serial.read();
    Serial2.write(c);
    if (uploading) continue;

    if (c == 0xFF) {
      if (++ffCount == 3) {  // end of command
        cmd[len] = 0;
        if (strncmp(cmd, "whmi-wri", 8) == 0) {
          // "whmi-wri <size>,<baud>,<x>" or "whmi-wris ..."
          const char* comma = strchr(cmd, ',');
          uint32_t newBaud = comma ? strtoul(comma + 1, nullptr, 10) : 0;
          if (newBaud >= 2400) {
            Serial2.flush();
            delay(5);
            Serial2.updateBaudRate(newBaud);
          }
          uploading = true;
        }
        len = 0;
        ffCount = 0;
      }
    } else {
      ffCount = 0;
      if (len < sizeof(cmd) - 1) cmd[len++] = (char)c;
    }
  }

  while (Serial2.available()) Serial.write(Serial2.read());
}
