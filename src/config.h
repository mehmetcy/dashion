#pragma once
#include <stdint.h>

#ifndef DEMO_MODE
#define DEMO_MODE 0
#endif

#define FW_VERSION "v0.2"

// ---- Car / adapter (plug and play) ----
// Leave empty: the car name comes from the VIN (maker), the adapter is found by
// scanning and remembered in flash. Fill in only to override.
#define CAR_NAME      ""             // e.g. "Golf GTI"
#define ELM_BT_NAME   ""             // e.g. "OBDII": tried first while scanning
#define ELM_BT_PIN    "1234"         // legacy pairing PIN (1234, 0000, 6789...)
#define ESP_BT_NAME   "Dashion"

// ---- Nextion ----
static const int NEXTION_RX_PIN = 16;   // Nextion TX -> GPIO16
static const int NEXTION_TX_PIN = 17;   // Nextion RX -> GPIO17
static const uint32_t NEXTION_BAUD = 115200;

// ---- Nextion font IDs (order in nextion/dashion_v2.HMI) ----
static const uint8_t F16 = 0;   // labels, status bar
static const uint8_t F24 = 1;   // titles
static const uint8_t F32 = 2;   // small tile values
static const uint8_t F48 = 3;   // grid tile values, splash title
static const uint8_t F72 = 4;   // big boost number (digits only)

// ---- Board ----
static const int BOOT_BUTTON_PIN = 0;

// ---- Polling periods (ms) ----
// 0 = as fast as the adapter allows. Temperatures change slowly: once a second.
static const uint16_t POLL_FAST = 0;
static const uint16_t POLL_TEMP = 1000;
static const uint16_t POLL_SLOW = 2000;
static const uint16_t POLL_RARE = 5000;
static const uint32_t POLL_BARO = 60000;

// If the car does not report oil temperature (PID 5C, many cars don't),
// show coolant temperature on the OIL TEMP gauge (it is relabeled COOLANT).
static const bool OIL_FALLBACK_TO_COOLANT = true;
