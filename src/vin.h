#pragma once
#include <Arduino.h>

// Car maker from the first characters of the VIN (world manufacturer identifier).
// Returns "" when unknown.
const char* makerFromVin(const String& vin);
