#include "metrics.h"

#include <math.h>

#define NONE NAN

// label, unit, barMin, barMax, warn, crit, cold, decimals, fast
const MetricInfo METRICS[M_COUNT] = {
    {"BOOST", "bar", 0.0f, 2.0f, 1.6f, 1.9f, NONE, 2, true},
    {"OIL TEMP", "°C", 40, 140, 110, 125, 60, 0, false},
    {"INTAKE AIR", "°C", -10, 80, 50, 65, NONE, 0, false},
    {"PEDAL", "%", 0, 100, NONE, NONE, NONE, 0, true},
    {"RPM", "rpm", 0, 7000, 5500, 6300, NONE, 0, true},
    {"LOAD", "%", 0, 100, NONE, NONE, NONE, 0, true},
    {"COOLANT", "°C", 40, 130, 105, 115, 60, 0, false},
    {"THROTTLE", "%", 0, 100, NONE, NONE, NONE, 0, true},
    {"TIMING", "°", -10, 40, NONE, NONE, NONE, 1, true},
    {"MAF", "g/s", 0, 200, NONE, NONE, NONE, 1, true},
    {"SPEED", "km/h", 0, 220, NONE, NONE, NONE, 0, true},
    {"BATTERY", "V", 10, 15, NONE, NONE, NONE, 1, false},  // custom colors in the UI
    {"FUEL", "%", 0, 100, NONE, NONE, NONE, 0, false},
    {"RUN TIME", "", 0, 0, NONE, NONE, NONE, 0, false},
    {"OUTSIDE", "°C", -20, 45, NONE, NONE, NONE, 0, false},
};

namespace store {

struct Slot {
  float v;
  float maxV, minV;
  uint32_t t;
  bool has;
  bool supported;
};

static Slot slots[M_COUNT];
static Status st;
static volatile uint32_t wantedMask = 0;
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

void set(MetricId id, float v) {
  portENTER_CRITICAL(&mux);
  Slot& s = slots[id];
  if (!s.has) {
    s.maxV = s.minV = v;
  } else {
    if (v > s.maxV) s.maxV = v;
    if (v < s.minV) s.minV = v;
  }
  s.v = v;
  s.t = millis();
  s.has = true;
  s.supported = true;
  portEXIT_CRITICAL(&mux);
}

void setSupported(MetricId id, bool supported) {
  portENTER_CRITICAL(&mux);
  slots[id].supported = supported;
  portEXIT_CRITICAL(&mux);
}

void markAllUnsupported() {
  portENTER_CRITICAL(&mux);
  for (auto& s : slots) {
    s.supported = false;
    s.has = false;
  }
  portEXIT_CRITICAL(&mux);
}

bool get(MetricId id, float& v, bool& supported, uint32_t& ageMs) {
  portENTER_CRITICAL(&mux);
  Slot s = slots[id];
  portEXIT_CRITICAL(&mux);
  v = s.v;
  supported = s.supported;
  ageMs = s.has ? millis() - s.t : UINT32_MAX;
  return s.has;
}

float peakMax(MetricId id) {
  portENTER_CRITICAL(&mux);
  float v = slots[id].has ? slots[id].maxV : NAN;
  portEXIT_CRITICAL(&mux);
  return v;
}

float peakMin(MetricId id) {
  portENTER_CRITICAL(&mux);
  float v = slots[id].has ? slots[id].minV : NAN;
  portEXIT_CRITICAL(&mux);
  return v;
}

void resetPeaks() {
  portENTER_CRITICAL(&mux);
  for (auto& s : slots) s.maxV = s.minV = s.v;
  portEXIT_CRITICAL(&mux);
}

void setStatus(const Status& s) {
  portENTER_CRITICAL(&mux);
  st = s;
  portEXIT_CRITICAL(&mux);
}

Status status() {
  portENTER_CRITICAL(&mux);
  Status s = st;
  portEXIT_CRITICAL(&mux);
  return s;
}

static DtcReport dtcReport;

void setDtc(const DtcReport& r) {
  portENTER_CRITICAL(&mux);
  dtcReport = r;
  portEXIT_CRITICAL(&mux);
}

DtcReport dtc() {
  portENTER_CRITICAL(&mux);
  DtcReport r = dtcReport;
  portEXIT_CRITICAL(&mux);
  return r;
}

void clearDtc() { setDtc(DtcReport{}); }

void setWanted(uint32_t mask) { wantedMask = mask; }
uint32_t wanted() { return wantedMask; }

}  // namespace store
