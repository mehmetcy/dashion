#pragma once
#include <Arduino.h>

// Serial link to a BLE OBD adapter (GATT client), used like any other Stream.
//
// Works next to BluetoothSerial: call begin() after BluetoothSerial::begin(),
// which starts the shared Bluetooth stack. Every step has a timeout, so an
// adapter that is unplugged halfway can't block the OBD task.
//
// BLE has no standard serial port, so adapters use different services. connect()
// lists the possible notify/write pairs ("channels"); the caller tries them with
// useChannel() until an ELM327 answers.

struct BleDevice {
  uint8_t mac[6];
  uint8_t addrType;  // esp_ble_addr_type_t
  char name[24];     // "" if not advertised
  int rssi;
  bool obdService;   // advertises a service that only OBD adapters use
};

class BleSerial : public Stream {
 public:
  bool begin();

  // Active scan. Fills out[] with devices that have a name or an OBD service.
  // With `target` set, stops as soon as that address is seen.
  int scan(uint32_t ms, BleDevice* out, int max, const uint8_t* target = nullptr);

  bool connect(const uint8_t* mac, uint8_t addrType);
  void disconnect();
  bool connected() const;

  int channels() const;
  bool useChannel(int i);

  // Stream. Output is sent at '\r' (end of an ELM327 command).
  int available() override;
  int read() override;
  int peek() override;
  size_t write(uint8_t c) override;
  void flush() override;
  using Print::write;

 private:
  uint8_t tx_[20];  // fits the smallest BLE packet
  int txLen_ = 0;
  int peeked_ = -1;
};
