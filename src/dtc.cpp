#include "dtc.h"

void dtcToString(uint16_t code, char* out) {
  static const char SYS[] = "PCBU";
  static const char HEXDIG[] = "0123456789ABCDEF";
  out[0] = SYS[code >> 14];
  out[1] = '0' + ((code >> 12) & 3);
  out[2] = HEXDIG[(code >> 8) & 0xF];
  out[3] = HEXDIG[(code >> 4) & 0xF];
  out[4] = HEXDIG[code & 0xF];
  out[5] = 0;
}

static uint8_t systemOf(uint16_t c) { return c >> 14; }      // 0 P, 1 C, 2 B, 3 U
static uint8_t firstDigit(uint16_t c) { return (c >> 12) & 3; }

bool dtcIsManufacturer(uint16_t c) {
  uint8_t d = firstDigit(c);
  if (systemOf(c) == 0) return d == 1 || (d == 3 && ((c >> 8) & 0xF) <= 3);  // P1xxx, P30xx-P33xx
  return d == 1 || d == 2;                                                  // C/B/U 1xxx, 2xxx
}

const char* dtcArea(uint16_t c) {
  switch (systemOf(c)) {
    case 1: return "Chassis system";
    case 2: return "Body system";
    case 3: return "Network communication";
  }
  if (dtcIsManufacturer(c)) return "Powertrain (brand specific)";
  switch ((c >> 8) & 0xF) {  // P0 / P2: third character
    case 0x0: return "Fuel, air and emission control";
    case 0x1: case 0x2: return "Fuel and air metering";
    case 0x3: return "Ignition system or misfire";
    case 0x4: return "Auxiliary emission controls";
    case 0x5: return "Speed, idle control, inputs";
    case 0x6: return "Engine computer and outputs";
    case 0x7: case 0x8: case 0x9: return "Transmission";
    default: return "Hybrid or other powertrain";
  }
}

struct DtcText {
  uint16_t code;
  const char* text;
};

// Generic codes (same meaning on every car). B1 = bank 1, S1 = sensor 1.
static const DtcText TABLE[] = {
    {0x0010, "Intake cam actuator circuit B1"},
    {0x0011, "Intake cam timing over-advanced B1"},
    {0x0012, "Intake cam timing over-retarded B1"},
    {0x0013, "Exhaust cam actuator circuit B1"},
    {0x0014, "Exhaust cam timing over-advanced B1"},
    {0x0016, "Crank/cam position correlation B1"},
    {0x0030, "O2 heater control circuit B1 S1"},
    {0x0036, "O2 heater control circuit B1 S2"},
    {0x0087, "Fuel rail pressure too low"},
    {0x0088, "Fuel rail pressure too high"},
    {0x0100, "Mass air flow sensor circuit"},
    {0x0101, "Mass air flow sensor range/perf."},
    {0x0102, "Mass air flow sensor low"},
    {0x0103, "Mass air flow sensor high"},
    {0x0105, "MAP/baro sensor circuit"},
    {0x0106, "MAP/baro sensor range/perf."},
    {0x0107, "MAP/baro sensor low"},
    {0x0108, "MAP/baro sensor high"},
    {0x0110, "Intake air temp sensor circuit"},
    {0x0112, "Intake air temp sensor low"},
    {0x0113, "Intake air temp sensor high"},
    {0x0115, "Coolant temp sensor circuit"},
    {0x0116, "Coolant temp sensor range/perf."},
    {0x0117, "Coolant temp sensor low"},
    {0x0118, "Coolant temp sensor high"},
    {0x0120, "Throttle position sensor A circuit"},
    {0x0121, "Throttle position A range/perf."},
    {0x0122, "Throttle position sensor A low"},
    {0x0123, "Throttle position sensor A high"},
    {0x0128, "Coolant below thermostat temp"},
    {0x0130, "O2 sensor circuit B1 S1"},
    {0x0131, "O2 sensor low voltage B1 S1"},
    {0x0132, "O2 sensor high voltage B1 S1"},
    {0x0133, "O2 sensor slow response B1 S1"},
    {0x0134, "O2 sensor no activity B1 S1"},
    {0x0135, "O2 heater circuit B1 S1"},
    {0x0136, "O2 sensor circuit B1 S2"},
    {0x0137, "O2 sensor low voltage B1 S2"},
    {0x0138, "O2 sensor high voltage B1 S2"},
    {0x0140, "O2 sensor no activity B1 S2"},
    {0x0141, "O2 heater circuit B1 S2"},
    {0x0171, "System too lean B1"},
    {0x0172, "System too rich B1"},
    {0x0174, "System too lean B2"},
    {0x0175, "System too rich B2"},
    {0x0190, "Fuel rail pressure sensor circuit"},
    {0x0201, "Injector circuit cylinder 1"},
    {0x0202, "Injector circuit cylinder 2"},
    {0x0203, "Injector circuit cylinder 3"},
    {0x0204, "Injector circuit cylinder 4"},
    {0x0205, "Injector circuit cylinder 5"},
    {0x0206, "Injector circuit cylinder 6"},
    {0x0217, "Engine overtemperature"},
    {0x0219, "Engine overspeed"},
    {0x0230, "Fuel pump primary circuit"},
    {0x0234, "Turbo overboost"},
    {0x0235, "Boost sensor A circuit"},
    {0x0236, "Boost sensor A range/perf."},
    {0x0237, "Boost sensor A low"},
    {0x0238, "Boost sensor A high"},
    {0x0299, "Turbo underboost"},
    {0x0300, "Random/multiple cylinder misfire"},
    {0x0301, "Cylinder 1 misfire"},
    {0x0302, "Cylinder 2 misfire"},
    {0x0303, "Cylinder 3 misfire"},
    {0x0304, "Cylinder 4 misfire"},
    {0x0305, "Cylinder 5 misfire"},
    {0x0306, "Cylinder 6 misfire"},
    {0x0307, "Cylinder 7 misfire"},
    {0x0308, "Cylinder 8 misfire"},
    {0x0325, "Knock sensor 1 circuit B1"},
    {0x0326, "Knock sensor 1 range/perf. B1"},
    {0x0327, "Knock sensor 1 low B1"},
    {0x0328, "Knock sensor 1 high B1"},
    {0x0335, "Crankshaft position sensor A"},
    {0x0336, "Crank position A range/perf."},
    {0x0340, "Camshaft position sensor A B1"},
    {0x0341, "Cam position A range/perf. B1"},
    {0x0380, "Glow plug circuit A"},
    {0x0400, "EGR flow"},
    {0x0401, "EGR flow insufficient"},
    {0x0402, "EGR flow excessive"},
    {0x0403, "EGR control circuit"},
    {0x0404, "EGR range/performance"},
    {0x0410, "Secondary air injection system"},
    {0x0420, "Catalyst efficiency low B1"},
    {0x0430, "Catalyst efficiency low B2"},
    {0x0440, "EVAP system"},
    {0x0441, "EVAP incorrect purge flow"},
    {0x0442, "EVAP small leak detected"},
    {0x0443, "EVAP purge valve circuit"},
    {0x0446, "EVAP vent control circuit"},
    {0x0455, "EVAP large leak detected"},
    {0x0456, "EVAP very small leak detected"},
    {0x0460, "Fuel level sensor A circuit"},
    {0x0480, "Cooling fan 1 control circuit"},
    {0x0500, "Vehicle speed sensor A"},
    {0x0505, "Idle air control system"},
    {0x0506, "Idle speed lower than expected"},
    {0x0507, "Idle speed higher than expected"},
    {0x0520, "Oil pressure sensor/switch circuit"},
    {0x0560, "System voltage"},
    {0x0562, "System voltage low"},
    {0x0563, "System voltage high"},
    {0x0571, "Brake switch A circuit"},
    {0x0600, "Serial communication link"},
    {0x0601, "Engine computer memory checksum"},
    {0x0606, "Engine computer processor"},
    {0x0700, "Transmission control system"},
    {0x0705, "Transmission range sensor circuit"},
    {0x0715, "Input/turbine speed sensor A"},
    {0x0720, "Output speed sensor circuit"},
    {0x0730, "Incorrect gear ratio"},
    {0x0740, "Torque converter clutch circuit"},
    {0x0750, "Shift solenoid A"},
    {0x0755, "Shift solenoid B"},
    {0x2002, "Particulate filter efficiency B1"},
    {0x2096, "Post-cat fuel trim too lean B1"},
    {0x2097, "Post-cat fuel trim too rich B1"},
    {0x2135, "Throttle/pedal sensor A/B mismatch"},
    {0x2187, "System too lean at idle B1"},
    {0x2188, "System too rich at idle B1"},
    {0x2463, "Particulate filter soot buildup"},
    {0xC001, "High speed CAN bus"},
    {0xC100, "Lost comm. with engine computer"},
    {0xC101, "Lost comm. with transmission"},
    {0xC121, "Lost comm. with ABS module"},
    {0xC140, "Lost comm. with body module"},
    {0xC155, "Lost comm. with instrument panel"},
};

const char* dtcDescription(uint16_t code) {
  for (const DtcText& t : TABLE)
    if (t.code == code) return t.text;
  return nullptr;
}
