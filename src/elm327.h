#pragma once
#include <Arduino.h>

// ELM327 over any Stream (BluetoothSerial in the car).
// Every command waits for the '>' prompt, so replies never mix.
class Elm327 {
 public:
  explicit Elm327(Stream& io) : io_(io) {}

  // Reset and configure the adapter. True if an ELM327 answered.
  bool reset();
  // Wake up the car's ECU (protocol search, can take seconds). True if the car answered.
  bool connectCar();

  // Sends an AT command, returns the cleaned reply.
  String at(const char* cmd, uint32_t timeoutMs = 1000);

  // Mode 01, one PID: fills `data` with `n` bytes.
  bool query01(uint8_t pid, uint8_t* data, int n, uint32_t timeoutMs = 600);

  // Mode 01, up to 6 PIDs in one request (CAN cars only, much faster).
  // lens[i] = data bytes of pids[i]. out[i] gets up to 4 bytes.
  // Returns a bit mask of the PIDs that were answered.
  uint8_t queryMulti(const uint8_t* pids, const uint8_t* lens, int count, uint8_t out[][4],
                     uint32_t timeoutMs = 800);

  // Vehicle identification number (mode 09 PID 02), "" if not available
  String readVin();
  // Supply voltage measured by the adapter (ATRV), NAN on failure
  float readVoltage();

  bool isCan() const { return isCan_; }
  const String& lastError() const { return lastError_; }
  const String& version() const { return version_; }

 private:
  Stream& io_;
  String lastError_;
  String version_;
  bool isCan_ = false;

  // Raw reply: lines separated by '\n', spaces removed, upper case.
  bool transact(const char* cmd, String& reply, uint32_t timeoutMs);
  // Joins CAN multi-frame lines ("0:..","1:..") into one hex string.
  static String joinFrames(const String& raw);
};
