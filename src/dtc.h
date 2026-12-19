#pragma once
#include <Arduino.h>

// OBD-II trouble codes (SAE J2012). A code comes from the car as 2 bytes:
//   bits 15-14: system  P / C / B / U
//   bits 13-12: first digit (0 = generic, 1 = manufacturer, ...)
//   bits 11-0 : three hex digits
// e.g. 0x0301 -> "P0301"

// "P0301" (out needs 6 chars)
void dtcToString(uint16_t code, char* out);

// Short English description of a generic code, or nullptr if not in the table.
const char* dtcDescription(uint16_t code);

// Always available: the area the code belongs to, from its structure,
// e.g. "Ignition system or misfire", "Network communication".
const char* dtcArea(uint16_t code);

// True for manufacturer specific codes (meaning differs by brand)
bool dtcIsManufacturer(uint16_t code);
