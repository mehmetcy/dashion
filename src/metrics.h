#pragma once
#include <Arduino.h>

// Everything the gauges can show. The OBD task (core 0) writes values,
// the UI (core 1) reads them; the store below keeps them consistent.
enum MetricId : uint8_t {
  M_BOOST,     // bar above atmosphere
  M_OIL,       // C (or coolant, see Status::oilIsCoolant)
  M_IAT,       // intake air C
  M_PEDAL,     // %
  M_RPM,
  M_LOAD,      // %
  M_COOLANT,   // C
  M_THROTTLE,  // %
  M_TIMING,    // deg before TDC
  M_MAF,       // g/s
  M_SPEED,     // km/h
  M_BATTERY,   // V
  M_FUEL,      // %
  M_RUNTIME,   // s since engine start
  M_AMBIENT,   // C
  M_COUNT
};

struct MetricInfo {
  const char* label;
  const char* unit;
  float barMin, barMax;  // bar range
  float warn, crit;      // value colors (above), NAN = none
  float cold;            // blue below this (temperatures), NAN = none
  uint8_t decimals;
  bool fast;             // changes quickly: update the display often
};
extern const MetricInfo METRICS[M_COUNT];

enum class LinkState : uint8_t {
  Starting,
  Connecting,    // to the saved adapter
  Scanning,      // looking for adapters
  Testing,       // trying a found device
  NoAdapter,     // nothing found, retrying
  NoCar,         // adapter ok, car does not answer (ignition off?)
  Live,
  Demo,
};

struct Status {
  LinkState state = LinkState::Starting;
  char car[24] = "";       // from the VIN, or config
  char adapter[24] = "";   // Bluetooth name of the adapter
  uint16_t rate = 0;       // values per second
  bool oilIsCoolant = false;
};

// Trouble codes, read only (see elm327.h)
enum class DtcKind : uint8_t { Stored, Pending, Permanent };
struct DtcEntry {
  uint16_t code;  // raw 2 bytes, see dtc.h
  DtcKind kind;
};
struct DtcReport {
  bool valid = false;    // read at least once since connecting
  bool mil = false;      // check engine lamp on
  uint8_t milCount = 0;  // codes behind the lamp, as the ECU reports
  uint8_t stored = 0, pending = 0, permanent = 0;
  uint8_t count = 0;
  DtcEntry list[20];
};

// Wanted-mask bit for the DTC page (metric bits are 0..M_COUNT-1)
static const uint32_t WANT_DTC = 1u << 31;

namespace store {
void set(MetricId id, float v);
void setSupported(MetricId id, bool supported);
void markAllUnsupported();
// Returns false if never received. ageMs = time since the last update.
bool get(MetricId id, float& v, bool& supported, uint32_t& ageMs);
float peakMax(MetricId id);
float peakMin(MetricId id);
void resetPeaks();

void setStatus(const Status& s);
Status status();

void setDtc(const DtcReport& r);
DtcReport dtc();
void clearDtc();  // forget the last report (new connection); does NOT touch the car

// The UI says which metrics are on screen; the OBD task polls only those.
void setWanted(uint32_t mask);
uint32_t wanted();
}  // namespace store
