// Dashion UI (landscape 400x240), runs on core 1.
//
//  status bar (20 px): car name | page title | link state
//  pages: SPORT (boost, oil, intake air, pedal), ENGINE, DRIVE, DTC (trouble codes)
//  touch: left third = previous page, elsewhere = next page
//  BOOT button: short = next page, 1.5 s = reset peaks, 6 s = forget adapter

#include "ui.h"

#include <math.h>

#include "config.h"
#include "dtc.h"
#include "metrics.h"
#include "obd_task.h"

namespace col {
constexpr uint16_t BG = rgb(5, 7, 11);
constexpr uint16_t BAR_BG = rgb(11, 13, 19);
constexpr uint16_t TILE = rgb(16, 20, 28);
constexpr uint16_t EDGE = rgb(34, 42, 56);
constexpr uint16_t LABEL = rgb(130, 140, 156);
constexpr uint16_t DIM = rgb(80, 88, 100);
constexpr uint16_t WHITE = rgb(240, 244, 250);
constexpr uint16_t ACCENT = rgb(255, 90, 30);
constexpr uint16_t CYAN = rgb(0, 190, 255);
constexpr uint16_t GREEN = rgb(60, 220, 110);
constexpr uint16_t AMBER = rgb(255, 176, 32);
constexpr uint16_t RED = rgb(255, 55, 45);
constexpr uint16_t COLD = rgb(80, 160, 255);
constexpr uint16_t SEG_OFF = rgb(30, 36, 46);
}  // namespace col

static Nextion* nx;

// ================================================================ splash

static const int LOGO_CX = 200, LOGO_CY = 76, LOGO_R = 46;

static void polar(int cx, int cy, float deg, float r, int& x, int& y) {
  float a = deg * (float)M_PI / 180.0f;
  x = cx + (int)lroundf(r * sinf(a));
  y = cy - (int)lroundf(r * cosf(a));
}

static void drawNeedle(float deg, uint16_t color) {
  int x, y;
  polar(LOGO_CX, LOGO_CY, deg, LOGO_R - 15, x, y);
  nx->line(LOGO_CX, LOGO_CY, x, y, color);
  nx->line(LOGO_CX + 1, LOGO_CY, x + 1, y, color);
  nx->line(LOGO_CX, LOGO_CY + 1, x, y + 1, color);
}

static void drawHub() {
  nx->circleFilled(LOGO_CX, LOGO_CY, 7, col::WHITE);
  nx->circleFilled(LOGO_CX, LOGO_CY, 3, col::BG);
}

// The logo: a 270 degree gauge, cyan -> amber -> red, with an orange needle
static void drawLogo(float needleDeg) {
  const int ticks = 28;
  for (int i = 0; i < ticks; i++) {
    float f = i / (float)(ticks - 1);
    float deg = -135 + f * 270;
    uint16_t c = f < 0.6f ? col::CYAN : f < 0.82f ? col::AMBER : col::RED;
    bool major = i % 3 == 0;
    int x1, y1, x2, y2;
    polar(LOGO_CX, LOGO_CY, deg, LOGO_R - (major ? 11 : 7), x1, y1);
    polar(LOGO_CX, LOGO_CY, deg, LOGO_R, x2, y2);
    nx->line(x1, y1, x2, y2, c);
    nx->line(x1 + 1, y1, x2 + 1, y2, c);
    if (major) nx->line(x1, y1 + 1, x2, y2 + 1, c);
  }
  drawNeedle(needleDeg, col::ACCENT);
  drawHub();
}

void uiSplash(Nextion& n) {
  nx = &n;
  nx->clear(col::BG);
  drawLogo(-135);
  nx->text(0, 132, 400, 50, F48, col::WHITE, col::BG, 1, "DASHION");
  nx->fill(165, 184, 70, 2, col::ACCENT);
  nx->text(0, 190, 400, 20, F16, col::LABEL, col::BG, 1, FW_VERSION);
  nx->text(0, 216, 400, 20, F16, col::DIM, col::BG, 1, "created by: mehmetcy");

  // startup sweep, like a real gauge cluster
  uint32_t t0 = millis();
  float prev = -135;
  for (int step = 0; step <= 60; step++) {
    float f = step <= 30 ? step / 30.0f : (60 - step) / 30.0f;
    float deg = -135 + f * 270;
    drawNeedle(prev, col::BG);
    drawNeedle(deg, col::ACCENT);
    drawHub();
    prev = deg;
    delay(28);
  }
  while (millis() - t0 < 3000) delay(10);
}

// ================================================================ tiles

enum Style : uint8_t { BIG, SMALL, GRID };
static const uint8_t INFO = 255;  // special tile: adapter info

struct Tile {
  uint8_t id;  // MetricId or INFO
  Style style;
  int16_t x, y, w, h;
  uint8_t segs;  // bar segments, 0 = no bar
};

struct Page {
  const char* title;
  const Tile* tiles;
  uint8_t count;
};

// grid: 3 x 2 tiles of 130 x 107
#define GX(c) (2 + (c) * 133)
#define GY(r) (22 + (r) * 109)

static const Tile SPORT[] = {
    {M_BOOST, BIG, 2, 22, 236, 216, 20},
    {M_OIL, SMALL, 242, 22, 156, 70, 0},
    {M_IAT, SMALL, 242, 94, 156, 70, 0},
    {M_PEDAL, SMALL, 242, 166, 156, 72, 10},
};
static const Tile ENGINE[] = {
    {M_RPM, GRID, GX(0), GY(0), 130, 107, 12},      {M_LOAD, GRID, GX(1), GY(0), 130, 107, 12},
    {M_COOLANT, GRID, GX(2), GY(0), 130, 107, 0},   {M_THROTTLE, GRID, GX(0), GY(1), 130, 107, 12},
    {M_TIMING, GRID, GX(1), GY(1), 130, 107, 0},    {M_MAF, GRID, GX(2), GY(1), 130, 107, 0},
};
static const Tile DRIVE[] = {
    {M_SPEED, GRID, GX(0), GY(0), 130, 107, 0},     {M_BATTERY, GRID, GX(1), GY(0), 130, 107, 0},
    {M_FUEL, GRID, GX(2), GY(0), 130, 107, 12},     {M_RUNTIME, GRID, GX(0), GY(1), 130, 107, 0},
    {M_AMBIENT, GRID, GX(1), GY(1), 130, 107, 0},   {INFO, GRID, GX(2), GY(1), 130, 107, 0},
};
static const Page PAGES[] = {
    {"SPORT", SPORT, sizeof(SPORT) / sizeof(Tile)},
    {"ENGINE", ENGINE, sizeof(ENGINE) / sizeof(Tile)},
    {"DRIVE", DRIVE, sizeof(DRIVE) / sizeof(Tile)},
    {"DTC", nullptr, 0},  // drawn by the DTC section below
};
static const int DTC_PAGE = 3;
static const int NPAGES = sizeof(PAGES) / sizeof(Page);

// what is currently on screen, to redraw only changes
struct TileCache {
  char value[16];
  uint16_t color;
  int8_t lit;
  char extra[48];  // info tile keeps "adapter|rate" here
  const char* label;
  uint32_t nextCheck;
};
static TileCache cache[8];
static int page = 0;

static bool linkLive() {
  LinkState s = store::status().state;
  return s == LinkState::Live || s == LinkState::Demo;
}

static const char* labelOf(uint8_t id) {
  if (id == INFO) return "ADAPTER";
  if (id == M_OIL && store::status().oilIsCoolant) return "COOLANT";
  return METRICS[id].label;
}

static uint16_t valueColor(MetricId id, float v) {
  if (id == M_BATTERY) return v < 11.8f ? col::RED : v < 12.2f || v > 14.9f ? col::AMBER : col::WHITE;
  if (id == M_FUEL) return v < 10 ? col::RED : v < 20 ? col::AMBER : col::WHITE;
  const MetricInfo& m = METRICS[id];
  if (!isnan(m.crit) && v >= m.crit) return col::RED;
  if (!isnan(m.warn) && v >= m.warn) return col::AMBER;
  if (!isnan(m.cold) && v < m.cold) return col::COLD;
  return col::WHITE;
}

static uint16_t segmentColor(MetricId id, float segValue) {
  const MetricInfo& m = METRICS[id];
  if (!isnan(m.crit) && segValue > m.crit) return col::RED;
  if (!isnan(m.warn) && segValue > m.warn) return col::AMBER;
  if (id == M_BOOST || id == M_RPM) return col::GREEN;
  return col::CYAN;
}

static void formatValue(MetricId id, float v, char* out, size_t len) {
  if (id == M_RUNTIME) {
    int s = (int)v;
    if (s >= 3600)
      snprintf(out, len, "%d:%02d", s / 3600, (s / 60) % 60);
    else
      snprintf(out, len, "%d:%02d", s / 60, s % 60);
    return;
  }
  snprintf(out, len, "%.*f", METRICS[id].decimals, v);
  if (strcmp(out, "-0") == 0 || strcmp(out, "-0.0") == 0 || strcmp(out, "-0.00") == 0)
    memmove(out, out + 1, strlen(out));
}

// geometry of the parts of a tile
struct Parts {
  int lx, ly, lw, lh;  // label
  uint8_t lfont;
  int vx, vy, vw, vh;  // value
  uint8_t vfont;
  int bx, by, bw, bh;  // bar
  int ex, ey, ew, eh;  // extra line
};

static Parts partsOf(const Tile& t) {
  Parts p{};
  switch (t.style) {
    case BIG:
      p = {t.x + 10, t.y + 8, t.w - 20, 26, F24,
           t.x + 4, t.y + 44, t.w - 8, 82, F72,
           t.x + 10, t.y + 138, t.w - 20, 28,
           t.x + 10, t.y + 184, t.w - 20, 20};
      break;
    case SMALL:
      p = {t.x + 8, t.y + 5, t.w - 16, 18, F16,
           t.x + 4, t.y + 24, t.w - 8, 36, F32,
           t.x + 8, t.y + t.h - 11, t.w - 16, 6,
           0, 0, 0, 0};
      break;
    case GRID:
      p = {t.x + 8, t.y + 6, t.w - 16, 18, F16,
           t.x + 4, t.y + 30, t.w - 8, 52, F48,
           t.x + 8, t.y + t.h - 17, t.w - 16, 9,
           t.x + 8, t.y + t.h - 22, t.w - 16, 18};
      break;
  }
  return p;
}

static void drawFrame(const Tile& t, TileCache& c) {
  Parts p = partsOf(t);
  nx->fill(t.x + 1, t.y + 1, t.w - 2, t.h - 2, col::TILE);
  nx->rect(t.x, t.y, t.w, t.h, col::EDGE);
  c.label = labelOf(t.id);
  const char* unit = t.id == INFO ? "" : METRICS[t.id].unit;
  nx->text(p.lx, p.ly, p.lw * 2 / 3, p.lh, p.lfont, col::LABEL, col::TILE, 0, c.label);
  nx->text(p.lx + p.lw * 2 / 3, p.ly, p.lw - p.lw * 2 / 3, p.lh, p.lfont, col::LABEL, col::TILE, 2,
           unit);
  c.value[0] = 0;
  c.extra[0] = 0;
  c.color = 0xFFFF;
  c.lit = -1;
  c.nextCheck = 0;
}

static void drawBar(const Tile& t, const Parts& p, TileCache& c, MetricId id, float v, bool ok) {
  const MetricInfo& m = METRICS[id];
  int n = t.segs;
  int lit = 0;
  if (ok) {
    float f = (v - m.barMin) / (m.barMax - m.barMin);
    lit = constrain((int)lroundf(f * n), 0, n);
  }
  if (lit == c.lit) return;
  int gap = n > 12 ? 3 : 2;
  float segW = (p.bw - gap * (n - 1)) / (float)n;
  int from = c.lit < 0 ? 0 : min<int>(lit, c.lit);
  int to = c.lit < 0 ? n : max<int>(lit, c.lit);
  for (int i = from; i < to; i++) {
    int x = p.bx + (int)lroundf(i * (segW + gap));
    float segValue = m.barMin + (i + 1) * (m.barMax - m.barMin) / n;
    nx->fill(x, p.by, (int)segW, p.bh, i < lit ? segmentColor(id, segValue) : col::SEG_OFF);
  }
  c.lit = lit;
}

static void updateInfoTile(const Tile& t, TileCache& c) {
  Parts p = partsOf(t);
  Status s = store::status();
  char line1[24], line2[24];
  strlcpy(line1, s.adapter[0] ? s.adapter : "-", sizeof(line1));
  snprintf(line2, sizeof(line2), "%u values/s", s.rate);
  char key[48];
  snprintf(key, sizeof(key), "%s|%s", line1, line2);
  if (strcmp(key, c.extra) == 0) return;
  strlcpy(c.extra, key, sizeof(c.extra));
  nx->text(p.vx + 4, p.vy, p.vw - 8, 26, F24, col::WHITE, col::TILE, 0, line1);
  nx->text(p.vx + 4, p.vy + 30, p.vw - 8, 20, F16, col::LABEL, col::TILE, 0, line2);
}

static void updateTile(const Tile& t, TileCache& c, uint32_t now) {
  if (now < c.nextCheck) return;
  if (t.id == INFO) {
    c.nextCheck = now + 500;
    updateInfoTile(t, c);
    return;
  }
  MetricId id = (MetricId)t.id;
  c.nextCheck = now + (METRICS[id].fast ? 40 : 250);

  if (labelOf(id) != c.label) drawFrame(t, c);  // OIL TEMP <-> COOLANT
  Parts p = partsOf(t);

  float v;
  bool supported;
  uint32_t age;
  bool has = store::get(id, v, supported, age);
  bool live = linkLive();
  bool ok = has && supported && live && age < 3000;

  char text[16];
  uint16_t color;
  if (live && !supported) {  // the car doesn't report it
    strlcpy(text, "N/A", sizeof(text));
    color = col::DIM;
  } else if (!has || !live) {
    strlcpy(text, "--", sizeof(text));
    color = col::DIM;
  } else {
    formatValue(id, v, text, sizeof(text));
    color = ok ? valueColor(id, v) : col::DIM;  // stale: grey
  }
  if (strcmp(text, c.value) != 0 || color != c.color) {
    nx->text(p.vx, p.vy, p.vw, p.vh, p.vfont, color, col::TILE, 1, text);
    strlcpy(c.value, text, sizeof(c.value));
    c.color = color;
  }

  if (t.segs) drawBar(t, p, c, id, v, ok);

  if (t.style == BIG) {  // peak line
    char extra[32] = "";
    float mx = store::peakMax(id), mn = store::peakMin(id);
    if (has && !isnan(mx)) snprintf(extra, sizeof(extra), "MAX %.2f    MIN %.2f", mx, mn);
    if (strcmp(extra, c.extra) != 0) {
      nx->text(p.ex, p.ey, p.ew, p.eh, F16, col::LABEL, col::TILE, 1, extra);
      strlcpy(c.extra, extra, sizeof(c.extra));
    }
  }
}

// ================================================================ DTC page
//
//  summary:  CHECK ENGINE ON/OFF          3 stored  2 pending
//                                         1 permanent    1-4/6
//  list:     P0301  Cylinder 1 misfire
//                   STORED      Powertrain
//  More than 4 codes: the list turns to the next 4 every 4 seconds.

static const int DTC_ROWS = 4, DTC_ROW_H = 42;
static const int DS_X = 3, DS_Y = 22, DS_H = 44, DL_Y = 68, DL_H = 170;
static bool rowsNeedFrame = false;  // list area showed a message instead of rows

static char dtcSumL[24], dtcSumR1[32], dtcSumR2[32];
static char dtcRow[DTC_ROWS][64];
static int dtcOffset = 0;
static uint32_t dtcNextTurn = 0, dtcNextCheck = 0;

static const char* kindLabel(DtcKind k) {
  return k == DtcKind::Stored ? "STORED" : k == DtcKind::Pending ? "PENDING" : "PERMANENT";
}
static uint16_t kindColor(DtcKind k) {
  return k == DtcKind::Stored ? col::RED : k == DtcKind::Pending ? col::AMBER : col::COLD;
}

static void drawDtcFrame() {
  nx->fill(DS_X, DS_Y + 1, 394, DS_H - 2, col::TILE);
  nx->rect(2, DS_Y, 396, DS_H, col::EDGE);
  nx->fill(DS_X, DL_Y + 1, 394, DL_H - 2, col::TILE);
  nx->rect(2, DL_Y, 396, DL_H, col::EDGE);
  for (int i = 1; i < DTC_ROWS; i++)
    nx->fill(10, DL_Y + 1 + i * DTC_ROW_H, 380, 1, col::EDGE);
  dtcSumL[0] = dtcSumR1[0] = dtcSumR2[0] = '~';
  for (auto& r : dtcRow) r[0] = '~';
  dtcOffset = 0;
  dtcNextTurn = millis() + 4000;
  dtcNextCheck = 0;
  rowsNeedFrame = false;
}

static void dtcSummary(const char* left, uint16_t color, const char* r1, const char* r2) {
  if (strcmp(left, dtcSumL) != 0) {
    nx->text(12, DS_Y + 9, 220, 26, F24, color, col::TILE, 0, left);
    strlcpy(dtcSumL, left, sizeof(dtcSumL));
  }
  if (strcmp(r1, dtcSumR1) != 0) {
    nx->text(236, DS_Y + 4, 154, 18, F16, col::LABEL, col::TILE, 2, r1);
    strlcpy(dtcSumR1, r1, sizeof(dtcSumR1));
  }
  if (strcmp(r2, dtcSumR2) != 0) {
    nx->text(236, DS_Y + 23, 154, 18, F16, col::LABEL, col::TILE, 2, r2);
    strlcpy(dtcSumR2, r2, sizeof(dtcSumR2));
  }
}

// One list row. key = what is shown, to redraw only on change.
static void dtcRowDraw(int i, const DtcEntry* e) {
  char key[64] = "";
  char code[6] = "";
  const char* desc = "";
  const char* area = "";
  if (e) {
    dtcToString(e->code, code);
    desc = dtcDescription(e->code);
    area = dtcIsManufacturer(e->code) ? "brand specific" : "generic";
    if (!desc) desc = dtcArea(e->code);
    snprintf(key, sizeof(key), "%s%d", code, (int)e->kind);
  }
  if (strcmp(key, dtcRow[i]) == 0) return;
  strlcpy(dtcRow[i], key, sizeof(dtcRow[i]));

  int y = DL_Y + 2 + i * DTC_ROW_H;
  if (!e) {
    nx->fill(8, y, 384, DTC_ROW_H - 3, col::TILE);
    return;
  }
  nx->text(10, y + 7, 84, 26, F24, kindColor(e->kind), col::TILE, 0, code);
  nx->text(100, y + 1, 290, 18, F16, col::WHITE, col::TILE, 0, desc);
  nx->text(100, y + 19, 110, 18, F16, kindColor(e->kind), col::TILE, 0, kindLabel(e->kind));
  nx->text(210, y + 19, 180, 18, F16, col::DIM, col::TILE, 2, area);
}

static void dtcMessage(const char* big, uint16_t color) {
  // whole list area: one centered message
  char key[64];
  snprintf(key, sizeof(key), "#%s", big);
  if (strcmp(key, dtcRow[0]) == 0) return;
  nx->fill(DS_X, DL_Y + 1, 394, DL_H - 2, col::TILE);
  nx->text(10, DL_Y + 70, 380, 30, F24, color, col::TILE, 1, big);
  strlcpy(dtcRow[0], key, sizeof(dtcRow[0]));
  for (int i = 1; i < DTC_ROWS; i++) dtcRow[i][0] = '~';  // separators are gone: redraw rows
  rowsNeedFrame = true;
}

static void updateDtcPage(uint32_t now) {
  if (now < dtcNextCheck) return;
  dtcNextCheck = now + 250;

  if (!linkLive()) {
    dtcSummary("--", col::DIM, "not connected", "");
    dtcMessage("", col::DIM);
    return;
  }
  DtcReport r = store::dtc();
  if (!r.valid) {
    dtcSummary("READING...", col::DIM, "", "");
    dtcMessage("", col::DIM);
    return;
  }

  char r1[32], r2[32];
  snprintf(r1, sizeof(r1), "%u stored  %u pending", r.stored, r.pending);
  if (r.count > DTC_ROWS) {
    if (now >= dtcNextTurn) {
      dtcNextTurn = now + 4000;
      dtcOffset += DTC_ROWS;
    }
    if (dtcOffset >= r.count) dtcOffset = 0;
    int last = min<int>(dtcOffset + DTC_ROWS, r.count);
    snprintf(r2, sizeof(r2), "%u permanent  %d-%d/%u", r.permanent, dtcOffset + 1, last, r.count);
  } else {
    dtcOffset = 0;
    snprintf(r2, sizeof(r2), "%u permanent", r.permanent);
  }
  dtcSummary(r.mil ? "CHECK ENGINE ON" : "CHECK ENGINE OFF", r.mil ? col::RED : col::GREEN, r1, r2);

  if (r.count == 0) {
    dtcMessage("NO TROUBLE CODES", col::GREEN);
    return;
  }
  if (rowsNeedFrame) {  // coming back from a message: restore the row separators
    nx->fill(DS_X, DL_Y + 1, 394, DL_H - 2, col::TILE);
    for (int i = 1; i < DTC_ROWS; i++)
      nx->fill(10, DL_Y + 1 + i * DTC_ROW_H, 380, 1, col::EDGE);
    for (auto& row : dtcRow) row[0] = '~';
    rowsNeedFrame = false;
  }
  for (int i = 0; i < DTC_ROWS; i++) {
    int k = dtcOffset + i;
    dtcRowDraw(i, k < r.count ? &r.list[k] : nullptr);
  }
}

// ================================================================ status bar

static char barCar[24] = "~";
static char barTitle[24] = "~";
static char barState[24] = "~";
static uint16_t barDot = 0xFFFF;
static char toast[24] = "";
static uint32_t toastUntil = 0;

static void drawStatusBar(uint32_t now) {
  Status s = store::status();

  const char* car = s.car[0] ? s.car : "DASHION";
  if (strcmp(car, barCar) != 0) {
    nx->text(4, 1, 130, 18, F16, col::WHITE, col::BAR_BG, 0, car);
    strlcpy(barCar, car, sizeof(barCar));
  }

  // trouble code alert: alternates with the page title (not on the DTC page)
  static DtcReport dtc;
  static uint32_t dtcRead = 0;
  if (now - dtcRead >= 500) {
    dtcRead = now;
    dtc = store::dtc();
  }
  bool alert = page != DTC_PAGE && linkLive() && dtc.valid && (dtc.mil || dtc.stored || dtc.pending);

  char title[24];
  uint16_t titleColor = col::LABEL;
  if (toastUntil && now < toastUntil) {
    strlcpy(title, toast, sizeof(title));
    titleColor = col::AMBER;
  } else if (alert && (now / 2000) % 2) {
    if (dtc.mil || dtc.stored) {
      snprintf(title, sizeof(title), "CHECK ENGINE (%u)", dtc.stored);
      titleColor = col::RED;
    } else {
      snprintf(title, sizeof(title), "DTC PENDING (%u)", dtc.pending);
      titleColor = col::AMBER;
    }
  } else {
    snprintf(title, sizeof(title), "%s  %d/%d", PAGES[page].title, page + 1, NPAGES);
  }
  if (strcmp(title, barTitle) != 0) {
    nx->text(134, 1, 132, 18, F16, titleColor, col::BAR_BG, 1, title);
    strlcpy(barTitle, title, sizeof(barTitle));
  }

  char state[24];
  uint16_t dot;
  bool blink = (now / 500) % 2;
  switch (s.state) {
    case LinkState::Live: snprintf(state, sizeof(state), "LIVE %u/s", s.rate); dot = col::GREEN; break;
    case LinkState::Demo: strlcpy(state, "DEMO", sizeof(state)); dot = col::CYAN; break;
    case LinkState::Connecting: strlcpy(state, "CONNECTING", sizeof(state)); dot = blink ? col::AMBER : col::BAR_BG; break;
    case LinkState::Scanning: strlcpy(state, "SCANNING", sizeof(state)); dot = blink ? col::AMBER : col::BAR_BG; break;
    case LinkState::Testing: snprintf(state, sizeof(state), "TRY %.8s", s.adapter); dot = blink ? col::AMBER : col::BAR_BG; break;
    case LinkState::NoCar: strlcpy(state, "NO ECU", sizeof(state)); dot = col::RED; break;
    case LinkState::NoAdapter: strlcpy(state, "NO ADAPTER", sizeof(state)); dot = col::RED; break;
    default: strlcpy(state, "STARTING", sizeof(state)); dot = col::DIM; break;
  }
  if (dot != barDot) {
    nx->circleFilled(280, 10, 4, dot);
    barDot = dot;
  }
  if (strcmp(state, barState) != 0) {
    nx->text(288, 1, 108, 18, F16, col::WHITE, col::BAR_BG, 0, state);
    strlcpy(barState, state, sizeof(barState));
  }
}

static void showToast(const char* msg) {
  strlcpy(toast, msg, sizeof(toast));
  toastUntil = millis() + 2000;
}

// ================================================================ pages

static void enterPage(int p) {
  page = (p + NPAGES) % NPAGES;
  const Page& pg = PAGES[page];
  uint32_t mask = 0;
  for (int i = 0; i < pg.count; i++)
    if (pg.tiles[i].id != INFO) mask |= 1u << pg.tiles[i].id;
  if (page == DTC_PAGE) mask = WANT_DTC;
  store::setWanted(mask);  // the OBD task now polls only these

  nx->fill(0, 20, 400, 220, col::BG);
  if (page == DTC_PAGE) drawDtcFrame();
  for (int i = 0; i < pg.count; i++) drawFrame(pg.tiles[i], cache[i]);
  barTitle[0] = '~';
}

void uiStep(int dir) { enterPage(page + dir); }

void uiBegin(Nextion& n) {
  nx = &n;
  nx->clear(col::BG);
  nx->fill(0, 0, 400, 20, col::BAR_BG);
  barCar[0] = barTitle[0] = barState[0] = '~';
  barDot = 0xFFFF;
  enterPage(0);
}

static void handleBoot(uint32_t now) {
  static bool wasDown = false;
  static uint32_t downAt = 0;
  bool down = digitalRead(BOOT_BUTTON_PIN) == LOW;
  if (down && !wasDown) downAt = now;
  if (!down && wasDown) {
    uint32_t held = now - downAt;
    if (held >= 6000) {
      obdForgetAdapter();
      showToast("ADAPTER FORGOTTEN");
    } else if (held >= 1500) {
      store::resetPeaks();
      showToast("PEAKS RESET");
    } else if (held >= 30) {
      enterPage(page + 1);
    }
  }
  wasDown = down;
}

void uiLoop() {
  uint32_t now = millis();
  int tx, ty;
  if (nx->pollTouch(tx, ty)) enterPage(tx < 133 ? page - 1 : page + 1);
  handleBoot(now);

  drawStatusBar(now);
  if (page == DTC_PAGE) {
    updateDtcPage(now);
    return;
  }
  const Page& pg = PAGES[page];
  for (int i = 0; i < pg.count; i++) updateTile(pg.tiles[i], cache[i], now);
}
