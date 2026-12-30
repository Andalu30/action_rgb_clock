// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Juan Arteaga Carmona
#pragma once
// Display engine for the Action "RGB Digital Wall Clock" (EM3244 PCB).
//
// Pipeline, every 20 ms:
//   1. render_live() marks which LEDs are lit, and as what (digit or icon), on a Canvas.
//   2. colourise() turns that into colours with the selected effect, into two Frames.
//   3. show() / show_skipping() copy the Frames to ESPHome's LED strips.
// Test patterns (render_alive, render_colours, Find LED) draw straight into the Frames.
//
// Logical chains, in LED order: A = R6 (0..35) + R1 (36..67), B = R2 (0..24) + R11 (25..44).
// The LED order was first published by ThinkPadNL/ActionLEDClock and checked on our board;
// the hour-tens e/f segments are swapped there. The code here is our own.
//
// Boards: ESP32 (ESP-IDF; our ESP32-C3) and ESP8266 (Arduino). The few platform bits are
// marked USE_ESP32 / USE_ESP8266: SNTP and the uptime timer (time sync), GET /face (web server
// library) and where presets are stored (ESP8266: two flash sectors of our own, see PresetStore).

#include "esphome.h"
#include "esphome/components/time/posix_tz.h"
#ifdef USE_ESP32
#include <esp_sntp.h>
#include <esp_timer.h>
#elif defined(USE_ESP8266)
#include <Arduino.h>  // micros64()
#include <sntp.h>
#include "esphome/components/esp8266/preferences.h"
extern "C" {
#include <spi_flash.h>
}
extern "C" uint32_t _FS_start;  // from the linker script: where the filesystem area starts (see FlashPair)
#else
#error "ledclock.h: only ESP32 (ESP-IDF) and ESP8266 are supported"
#endif
#include <lwip/ip_addr.h>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>
#include <string>
#include <sys/time.h>
#include <time.h>
#include <vector>

namespace ledclock {

using esphome::Color;
using esphome::light::ESPHSVColor;
using Strip = esphome::light::AddressableLight;

/// esphome::millis(). ESPHome's ESP8266 build defines millis() as a macro for it, which would
/// turn the qualified name into esphome::esphome::millis(): the parentheses stop the macro.
inline uint32_t uptime_ms() { return (esphome::millis)(); }

constexpr int NA = 68, NB = 45;   // logical chain lengths
constexpr int R1 = 36;            // R1 starts here in chain A
constexpr int R11 = 25;           // R11 starts here in chain B
constexpr int N_LEDS = NA + NB;   // 0..112: chain A, then B (Canvas::led)

// =============================================================== frames and output

/// One logical chain's pixels, drawn before they go to the LED drivers.
struct Frame {
  explicit Frame(int n) : n(n) {}
  Color px[NA];
  int n;
  Color &operator[](int i) { return this->px[i]; }
  int size() const { return this->n; }
  void clear() {
    for (auto &p : this->px)
      p = Color::BLACK;
  }
  bool same_as(const Frame &o) const { return memcmp(this->px, o.px, sizeof(Color) * this->n) == 0; }
};

/// Copy frame[from, from + strip size) to an ESPHome addressable light and send it.
inline void show(Frame &f, int from, Strip *strip) {
  for (int i = 0; i < strip->size(); i++)
    (*strip)[i] = f[from + i];
  strip->schedule_show();
}

/// Same, but leaves out frame[skip_from, skip_from + skip_n): LEDs taken off the board.
/// `from` > 0: the strip starts further into the frame (one wire per resistor: R11 = from R11).
inline void show_skipping(Frame &f, int skip_from, int skip_n, Strip *strip, int from = 0) {
  for (int i = 0; i < strip->size(); i++) {
    const int k = from + i;
    (*strip)[i] = f[k < skip_from ? k : k + skip_n];
  }
  strip->schedule_show();
}

// =============================================================== power supply

/// What the LEDs of each chain may draw (mA, ESPHome's estimate), by the "Power supply" select's
/// order (new ones go last). The rest of the supply is for the ESP and some margin. The first is
/// the board files' max_current_ma, the limit until the display loop first runs.
struct SupplyLimit {
  float a, b;
};
constexpr SupplyLimit SUPPLY_LIMITS[] = {
    {900, 500},   // 2 A
    {700, 400},   // 1.5 A
    {380, 220},   // 1 A
};

/// ESPHome works out a strip's budget from max_current_ma once, at setup. This does it again for
/// a new limit, with ESPHome's own (protected) function, so it applies from the next frame on.
struct StripLimiter : public Strip {
  static void set(Strip *strip, float max_ma) {
    strip->set_max_current_ma(max_ma);
    (strip->*(&StripLimiter::setup_power_budget_))();
    strip->schedule_show();   // Calm may not send a frame for 10 s
  }
};

inline void apply_supply(size_t option, Strip *strip_a, Strip *strip_b) {
  if (option >= sizeof(SUPPLY_LIMITS) / sizeof(SUPPLY_LIMITS[0]))
    option = 0;
  const SupplyLimit &limit = SUPPLY_LIMITS[option];
  StripLimiter::set(strip_a, limit.a);
  StripLimiter::set(strip_b, limit.b);
  ESP_LOGI("power", "LED current limit: %.0f + %.0f mA", limit.a, limit.b);
}

// =============================================================== LED map

// 7-segment glyphs, bit 0..6 = segment a..g
static const uint8_t DIGIT[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};
static const uint8_t DASH = 0x40, DEGREE = 0x63;

// ---- chain A: big digits, 2 LEDs per segment (a..g) ----
struct Pair { uint8_t first, second; };
// e/f checked on our board: 27-28 = bottom left (e), 25-26 = top left (f). The prior art has them swapped.
static const Pair HOUR_TENS[7] = {{23, 24}, {14, 15}, {16, 17}, {18, 19}, {27, 28}, {25, 26}, {20, 21}};
static const Pair HOUR_ONES[7] = {{0, 1}, {2, 3}, {4, 5}, {8, 9}, {10, 11}, {12, 13}, {6, 7}};
static const Pair MIN_TENS[7] = {{R1 + 3, R1 + 4},   {R1 + 5, R1 + 6},   {R1 + 23, R1 + 24}, {R1 + 27, R1 + 28},
                                 {R1 + 29, R1 + 30}, {R1 + 1, R1 + 2},   {R1 + 25, R1 + 26}};
static const Pair MIN_ONES[7] = {{R1 + 9, R1 + 10},  {R1 + 11, R1 + 12}, {R1 + 15, R1 + 16}, {R1 + 17, R1 + 18},
                                 {R1 + 21, R1 + 22}, {R1 + 7, R1 + 8},   {R1 + 19, R1 + 20}};
constexpr int PM = 22;
static const uint8_t WEEKDAY[7] = {29, 35, 34, 33, 32, 31, 30};  // tm_wday: 0 = Sunday
constexpr int COLON_TOP = R1 + 0, COLON_BOTTOM = R1 + 31, ALARM2 = R1 + 13, ALARM1 = R1 + 14;

// ---- chain B: small digits, 1 LED per segment (a..g) ----
constexpr int IND_D = 0, IND_M = 15, MONTH_TENS_BOTTOM = 23, MONTH_TENS_TOP = 24;
static const uint8_t DAY_ONES[7] = {4, 3, 2, 1, 7, 5, 6};
static const uint8_t DAY_TENS[7] = {11, 10, 9, 8, 14, 12, 13};
static const uint8_t MONTH_ONES[7] = {19, 18, 17, 16, 22, 20, 21};
constexpr int TEMP_HUNDREDS_TOP = R11 + 0, TEMP_HUNDREDS_BOTTOM = R11 + 1;
static const uint8_t TEMP_TENS[7] = {R11 + 6, R11 + 7, R11 + 8, R11 + 3, R11 + 2, R11 + 5, R11 + 4};
static const uint8_t TEMP_ONES[7] = {R11 + 13, R11 + 14, R11 + 17, R11 + 10, R11 + 9, R11 + 12, R11 + 11};
constexpr int DEG_C = R11 + 15, DEG_F = R11 + 16, DST = R11 + 18;

// Display areas ("fields") and their digit slots, left to right.
enum FieldId { F_BIG = 0, F_DATE = 1, F_SMALL = 2 };
constexpr int FIELD_WIDTH[3] = {4, 3, 2};
static const Pair *const BIG_DIGITS[4] = {HOUR_TENS, HOUR_ONES, MIN_TENS, MIN_ONES};
static const uint8_t *const DATE_DIGITS[3] = {MONTH_ONES, DAY_TENS, DAY_ONES};
static const uint8_t *const SMALL_DIGITS[2] = {TEMP_TENS, TEMP_ONES};

// ---- position of every LED on the face, for effects: x (0 = left edge .. 1 = right edge) and
// y (0 = top .. 1 = bottom). Measured from hardware/photos/front-open-annotated.jpg (2000 x 666 px)
// in a 600 x 200 frame; editor.js draws its preview with the same numbers.
static float XA[NA], YA[NA], XB[NB], YB[NB];

struct Box {
  float x, y, w, h;  // a digit, in the 600 x 200 frame
};
static const Box BIG_BOX[4] = {{66, 26, 78, 148}, {156, 26, 78, 148}, {268, 26, 78, 148}, {348, 26, 78, 148}};
static const Box DATE_BOX[3] = {{458, 114, 33, 54}, {498, 114, 33, 54}, {537, 114, 33, 54}};
static const Box SMALL_BOX[2] = {{489, 36, 32, 50}, {525, 36, 32, 50}};
// Centre of segments a..g inside a digit box (fractions of its width and height)
static const float SEG_FX[7] = {0.5f, 0.92f, 0.92f, 0.5f, 0.08f, 0.08f, 0.5f};
static const float SEG_FY[7] = {0.04f, 0.27f, 0.73f, 0.96f, 0.73f, 0.27f, 0.5f};

inline void at(float *xs, float *ys, int i, float x, float y) {
  xs[i] = x / 600.0f;
  ys[i] = y / 200.0f;
}
inline void place(float *xs, float *ys, const Pair m[7], const Box &b) {
  for (int s = 0; s < 7; s++) {
    const float cx = b.x + SEG_FX[s] * b.w, cy = b.y + SEG_FY[s] * b.h;
    const bool across = s == 0 || s == 3 || s == 6;  // a, d, g: the two LEDs side by side
    at(xs, ys, m[s].first, across ? cx - b.w / 4 : cx, across ? cy : cy - b.h / 8);
    at(xs, ys, m[s].second, across ? cx + b.w / 4 : cx, across ? cy : cy + b.h / 8);
  }
}
inline void place(float *xs, float *ys, const uint8_t m[7], const Box &b) {
  for (int s = 0; s < 7; s++)
    at(xs, ys, m[s], b.x + SEG_FX[s] * b.w, b.y + SEG_FY[s] * b.h);
}
inline void init_geometry() {
  static bool done = false;
  if (done)
    return;
  done = true;
  for (int i = 0; i < NA; i++)
    at(XA, YA, i, 300, 100);
  for (int i = 0; i < NB; i++)
    at(XB, YB, i, 520, 100);
  for (int d = 0; d < 4; d++)
    place(XA, YA, BIG_DIGITS[d], BIG_BOX[d]);
  at(XA, YA, PM, 112, 62);
  for (int wd = 0; wd < 7; wd++)  // a column at the left edge, Monday at the top
    at(XA, YA, WEEKDAY[wd], 36, 40 + ((wd + 6) % 7) * 20.5f);
  at(XA, YA, COLON_TOP, 252, 72);
  at(XA, YA, COLON_BOTTOM, 252, 128);
  at(XA, YA, ALARM1, 449, 50);
  at(XA, YA, ALARM2, 449, 74);
  for (int d = 0; d < 3; d++)
    place(XB, YB, DATE_DIGITS[d], DATE_BOX[d]);
  at(XB, YB, MONTH_TENS_TOP, 449, 128);
  at(XB, YB, MONTH_TENS_BOTTOM, 449, 155);
  at(XB, YB, IND_M, 495, 180);
  at(XB, YB, IND_D, 576, 180);
  for (int d = 0; d < 2; d++)
    place(XB, YB, SMALL_DIGITS[d], SMALL_BOX[d]);
  at(XB, YB, TEMP_HUNDREDS_TOP, 480, 48);
  at(XB, YB, TEMP_HUNDREDS_BOTTOM, 480, 73);
  at(XB, YB, DEG_C, 576, 44);
  at(XB, YB, DEG_F, 576, 62);
  at(XB, YB, DST, 576, 82);
}

// ---- which area each LED belongs to (for overlays and animations), and which digit
constexpr uint8_t NO_FIELD = 0xFF;
static uint8_t FIELD_A[NA], FIELD_B[NB];  // digit LEDs (incl. the "1"s): their field; others NO_FIELD
static uint8_t AREA_A[NA], AREA_B[NB];    // field whose area the LED is in (digits + its icons), else NO_FIELD
static uint8_t DIGIT_A[NA], DIGIT_B[NB];  // digit slot 0..8 (big 0..3, date 4..6, small 7..8), else NO_FIELD
inline void init_fields() {
  static bool done = false;
  if (done)
    return;
  done = true;
  for (auto *t : {FIELD_A, AREA_A, DIGIT_A})
    memset(t, NO_FIELD, NA);
  for (auto *t : {FIELD_B, AREA_B, DIGIT_B})
    memset(t, NO_FIELD, NB);
  for (int d = 0; d < 4; d++)
    for (int s = 0; s < 7; s++)
      for (uint8_t i : {BIG_DIGITS[d][s].first, BIG_DIGITS[d][s].second}) {
        FIELD_A[i] = AREA_A[i] = F_BIG;
        DIGIT_A[i] = d;
      }
  for (int d = 0; d < 3; d++)
    for (int s = 0; s < 7; s++) {
      FIELD_B[DATE_DIGITS[d][s]] = AREA_B[DATE_DIGITS[d][s]] = F_DATE;
      DIGIT_B[DATE_DIGITS[d][s]] = 4 + d;
    }
  for (int d = 0; d < 2; d++)
    for (int s = 0; s < 7; s++) {
      FIELD_B[SMALL_DIGITS[d][s]] = AREA_B[SMALL_DIGITS[d][s]] = F_SMALL;
      DIGIT_B[SMALL_DIGITS[d][s]] = 7 + d;
    }
  FIELD_B[MONTH_TENS_TOP] = FIELD_B[MONTH_TENS_BOTTOM] = F_DATE;
  FIELD_B[TEMP_HUNDREDS_TOP] = FIELD_B[TEMP_HUNDREDS_BOTTOM] = F_SMALL;
  // Areas also own their icons: an overlay on the area hides them too
  AREA_B[MONTH_TENS_TOP] = AREA_B[MONTH_TENS_BOTTOM] = AREA_B[IND_M] = AREA_B[IND_D] = F_DATE;
  AREA_B[TEMP_HUNDREDS_TOP] = AREA_B[TEMP_HUNDREDS_BOTTOM] = AREA_B[DEG_C] = AREA_B[DEG_F] = F_SMALL;
  AREA_A[COLON_TOP] = AREA_A[COLON_BOTTOM] = AREA_A[PM] = F_BIG;
}

// ---- icons by name: messages on the icons area, and "Icons in digit colour". Each icon has a
// home area, the digits it sits next to: set to the digit colour, it takes that area's colour.
struct IconDef {
  const char *name;
  uint8_t led;   // 0..112 (Canvas::led)
  uint8_t home;  // F_BIG / F_DATE / F_SMALL
};
constexpr int N_ICONS = 17;  // fits the 3 bytes PresetData::icon_digits
static const IconDef ICONS[N_ICONS] = {
    {"MON", 35, F_BIG},  {"TUE", 34, F_BIG}, {"WED", 33, F_BIG}, {"THU", 32, F_BIG},
    {"FRI", 31, F_BIG},  {"SAT", 30, F_BIG}, {"SUN", 29, F_BIG},  // = WEEKDAY[]
    {"PM", PM, F_BIG},   {"COLON-TOP", COLON_TOP, F_BIG}, {"COLON-BOTTOM", COLON_BOTTOM, F_BIG},
    {"AL1", ALARM1, F_BIG}, {"AL2", ALARM2, F_BIG},
    {"C", NA + DEG_C, F_SMALL}, {"F", NA + DEG_F, F_SMALL}, {"DST", NA + DST, F_SMALL},
    {"M", NA + IND_M, F_DATE}, {"D", NA + IND_D, F_DATE},
};
constexpr int ICON_COLON_TOP = 8, ICON_COLON_BOTTOM = 9;
constexpr uint32_t ALL_ICONS = (1u << N_ICONS) - 1, ALL_WEEKDAYS = 0x7F;
static uint8_t ICON_OF[N_LEDS];  // LED -> its ICONS index, else NO_FIELD
inline void init_icons() {
  static bool done = false;
  if (done)
    return;
  done = true;
  memset(ICON_OF, NO_FIELD, sizeof(ICON_OF));
  for (int i = 0; i < N_ICONS; i++)
    ICON_OF[ICONS[i].led] = i;
}

/// Icon names -> a bit per ICONS entry. Case-insensitive, separated by spaces or commas. Also:
/// COLON or ":" (both dots), ALARM1 / ALARM2, °C / °F, DAYS (every weekday), ALL. Unknown: ignored.
inline uint32_t icon_mask(const std::string &names) {
  uint32_t m = 0;
  std::string w;
  auto flush = [&]() {
    for (auto &c : w)
      c = (char) toupper((unsigned char) c);
    if (w.size() > 2 && (unsigned char) w[0] == 0xC2 && (unsigned char) w[1] == 0xB0)
      w = w.substr(2);  // °C, °F
    if (w == "COLON" || w == ":")
      m |= 1u << ICON_COLON_TOP | 1u << ICON_COLON_BOTTOM;
    else if (w == "ALARM1")
      m |= 1u << 10;
    else if (w == "ALARM2")
      m |= 1u << 11;
    else if (w == "DAYS")
      m |= ALL_WEEKDAYS;
    else if (w == "ALL")
      m |= ALL_ICONS;
    for (int i = 0; i < N_ICONS; i++)
      if (w == ICONS[i].name)
        m |= 1u << i;
    w.clear();
  };
  for (char c : names) {
    if (c == ' ' || c == ',')
      flush();
    else
      w += c;
  }
  flush();
  return m;
}
/// "Icons in digit colour", parsed (the 20 ms loop reads this, not the text).
inline uint32_t &icon_digits() {
  static uint32_t m = 0;
  return m;
}
/// The other way: "COLON-TOP AL1 M", in ICONS order ("" = none).
inline std::string icon_names(uint32_t mask) {
  std::string s;
  for (int i = 0; i < N_ICONS; i++)
    if ((mask >> i) & 1)
      s += std::string(s.empty() ? "" : " ") + ICONS[i].name;
  return s;
}

// =============================================================== 7-segment font

/// Best-effort 7-segment glyph for an ASCII character; unknown characters are blank.
/// Some letters only exist in one case (b, d, n, r, t, ...), so case is a hint.
inline uint8_t glyph(char ch) {
  if (ch >= '0' && ch <= '9')
    return DIGIT[ch - '0'];
  //                                a     b     c     d     e     f     g     h     i     j     k     l     m
  static const uint8_t LOWER[26] = {0x77, 0x7C, 0x58, 0x5E, 0x79, 0x71, 0x3D, 0x74, 0x10, 0x1E, 0x75, 0x38, 0x37,
  //                                n     o     p     q     r     s     t     u     v     w     x     y     z
                                    0x54, 0x5C, 0x73, 0x67, 0x50, 0x6D, 0x78, 0x1C, 0x1C, 0x2A, 0x76, 0x6E, 0x5B};
  if (ch >= 'a' && ch <= 'z')
    return LOWER[ch - 'a'];
  if (ch >= 'A' && ch <= 'Z') {
    switch (ch) {  // capitals that look different from the lower-case form
      case 'C': return 0x39;
      case 'H': return 0x76;
      case 'I': return 0x30;
      case 'O': return 0x3F;
      case 'U': return 0x3E;
      case 'V': return 0x3E;
      default: return LOWER[ch - 'A'];
    }
  }
  switch (ch) {
    case '-': return DASH;
    case '_': return 0x08;
    case '.': return 0x08;  // no decimal points on this display: low bar, so IPs stay readable
    case '=': return 0x48;
    case '\'': return 0x02;
    case '"': return 0x22;
    case '*': return DEGREE;
    case '?': return 0x53;
    case '[': case '(': return 0x39;
    case ']': case ')': return 0x0F;
    case '/': return 0x52;
    default: return 0;
  }
}

/// Text to glyphs. "°" (UTF-8) becomes the degree glyph; ':' is dropped and reported.
/// Raw segments: "{abg}" is one digit with segments a, b and g lit ("{}" = blank digit), so any
/// text can draw any pattern: segments a (top), b (top right), c (bottom right), d (bottom),
/// e (bottom left), f (top left), g (middle).
inline std::vector<uint8_t> to_glyphs(const std::string &s, bool *colon = nullptr) {
  std::vector<uint8_t> out;
  for (size_t i = 0; i < s.size(); i++) {
    const unsigned char ch = s[i];
    if (ch == ':') {
      if (colon != nullptr)
        *colon = true;
      continue;
    }
    if (ch == '{') {
      const size_t end = s.find('}', i);
      if (end != std::string::npos) {
        uint8_t g = 0;
        for (size_t k = i + 1; k < end; k++) {
          const char c = (char) (s[k] | 0x20);
          if (c >= 'a' && c <= 'g')
            g |= 1 << (c - 'a');
        }
        out.push_back(g);
        i = end;
        continue;
      }
    }
    if (ch == 0xC2 && i + 1 < s.size() && (unsigned char) s[i + 1] == 0xB0) {
      out.push_back(DEGREE);
      i++;
      continue;
    }
    if (ch >= 0x80)
      continue;  // other non-ASCII: skip
    out.push_back(glyph((char) ch));
  }
  return out;
}

inline std::string fmt(const char *f, int a) {
  char buf[16];
  snprintf(buf, sizeof(buf), f, a);
  return buf;
}
inline std::string fmt(const char *f, int a, int b) {
  char buf[16];
  snprintf(buf, sizeof(buf), f, a, b);
  return buf;
}

inline uint32_t hash32(uint32_t a, uint32_t b) {
  uint32_t h = a * 2654435761u ^ b * 40503u;
  h ^= h >> 15;
  h *= 2246822519u;
  h ^= h >> 13;
  return h;
}

// =============================================================== canvas: what is lit, and by what

/// What lit an LED: decides its colour in colourise(). OFF = not lit.
/// P_OVERLAY + k: overlay k with its own colour.
enum Paint : uint8_t { OFF = 0, P_BIG, P_DATE, P_SMALL, P_ICON, P_DRAW, P_OVERLAY };
inline uint8_t field_paint(int field) { return (uint8_t) (P_BIG + field); }  // F_BIG/F_DATE/F_SMALL

// Digit slots of all fields in one row, for the animations: big 0..3, date 4..6, small 7..8.
constexpr int N_SLOTS = 9;
constexpr int SLOT_START[3] = {0, 4, 7};
inline int slot_field(int slot) { return slot < 4 ? F_BIG : slot < 7 ? F_DATE : F_SMALL; }

struct Canvas {
  uint8_t a[NA], b[NB];      // Paint per LED
  uint8_t glyph[N_SLOTS];    // what each digit slot shows (0 = blank)
  uint8_t slot_paint[N_SLOTS];
  uint8_t still;             // bit per field: content that must not animate (scrolling, blinking, milliseconds)
  uint8_t fast;              // bit per chain (1 = A, 2 = B): moves quickly, send every change even when Calm
  uint8_t alt;               // bit per field: showing its alternate view now
  void clear() {
    memset(this->a, 0, sizeof(this->a));
    memset(this->b, 0, sizeof(this->b));
    memset(this->glyph, 0, sizeof(this->glyph));
    memset(this->slot_paint, 0, sizeof(this->slot_paint));
    this->still = 0;
    this->fast = 0;
    this->alt = 0;
  }
  uint8_t &led(int k) { return k < NA ? this->a[k] : this->b[k - NA]; }  // 0..112: chain A, then B
};

inline void mark(Canvas &cv, const Pair m[7], uint8_t g, uint8_t paint) {
  for (int s = 0; s < 7; s++)
    if (g & (1 << s))
      cv.a[m[s].first] = cv.a[m[s].second] = paint;
}
inline void mark(Canvas &cv, const uint8_t m[7], uint8_t g, uint8_t paint) {
  for (int s = 0; s < 7; s++)
    if (g & (1 << s))
      cv.b[m[s]] = paint;
}

inline void put_glyph(Canvas &cv, int field, int pos, uint8_t g, uint8_t paint) {
  const int slot = SLOT_START[field] + pos;
  cv.glyph[slot] = g;
  cv.slot_paint[slot] = paint;
  if (field == F_BIG)
    mark(cv, BIG_DIGITS[pos], g, paint);
  else if (field == F_DATE)
    mark(cv, DATE_DIGITS[pos], g, paint);
  else
    mark(cv, SMALL_DIGITS[pos], g, paint);
}

/// The "1" in front of the date row (month tens) or the temperature row (hundreds).
inline void put_one(Canvas &cv, int field, uint8_t paint = 0) {
  paint = paint ? paint : field_paint(field);
  if (field == F_DATE)
    cv.b[MONTH_TENS_TOP] = cv.b[MONTH_TENS_BOTTOM] = paint;
  else if (field == F_SMALL)
    cv.b[TEMP_HUNDREDS_TOP] = cv.b[TEMP_HUNDREDS_BOTTOM] = paint;
}

inline void colon_on(Canvas &cv, uint8_t paint = P_ICON) { cv.a[COLON_TOP] = cv.a[COLON_BOTTOM] = paint; }

/// Turn off everything in a field's area: its digits, its "1" and its icons.
inline void clear_area(Canvas &cv, int field) {
  for (int i = 0; i < NA; i++)
    if (AREA_A[i] == field)
      cv.a[i] = OFF;
  for (int i = 0; i < NB; i++)
    if (AREA_B[i] == field)
      cv.b[i] = OFF;
  for (int s = SLOT_START[field]; s < SLOT_START[field] + FIELD_WIDTH[field]; s++)
    cv.glyph[s] = 0;
}

constexpr uint32_t SCROLL_MS = 350;

/// Text in a field, left-aligned. Longer than the field: scrolls in from the right, looping;
/// `t_ms` is the time since the text appeared. A ':' in the big field lights the colon.
inline void put_text(Canvas &cv, int field, const std::string &s, uint32_t t_ms, uint8_t paint = 0) {
  paint = paint ? paint : field_paint(field);
  bool colon = false;
  const auto g = to_glyphs(s, &colon);
  const int w = FIELD_WIDTH[field], n = (int) g.size();
  if (n <= w) {
    for (int i = 0; i < n; i++)
      put_glyph(cv, field, i, g[i], paint);
    if (colon && field == F_BIG)
      colon_on(cv, paint == field_paint(F_BIG) ? (uint8_t) P_ICON : paint);
    return;
  }
  cv.still |= 1 << field;  // scrolling: animating each step would only smear it
  const int len = n + w;   // w blanks, then the text
  const int p = (int) ((t_ms / SCROLL_MS) % len);
  for (int i = 0; i < w; i++) {
    const int k = (p + i) % len - w;
    if (k >= 0 && k < n)
      put_glyph(cv, field, i, g[k], paint);
  }
}

/// A number in a field, as large as fits: big "1234"/"-123", date row "1" + 3 digits (up to 1999),
/// small row "1" + 2 digits (up to 199); beyond that "Hi"/"Lo". `valid` false: dashes.
inline void put_number(Canvas &cv, int field, int v, bool valid, uint8_t paint = 0) {
  const int w = FIELD_WIDTH[field];
  if (!valid) {
    put_text(cv, field, std::string(w, '-'), 0, paint);
    return;
  }
  const int lo = w == 4 ? -999 : w == 3 ? -99 : -9;
  const int hi = w == 4 ? 9999 : w == 3 ? 1999 : 199;
  if (v < lo || v > hi) {
    put_text(cv, field, v < 0 ? "Lo" : "Hi", 0, paint);
    return;
  }
  const int ones_max = w == 4 ? 9999 : w == 3 ? 999 : 99;  // above: the "1" in front
  if (v > ones_max) {
    put_one(cv, field, paint);
    v -= ones_max + 1;
    put_text(cv, field, fmt(w == 3 ? "%03d" : "%02d", v), 0, paint);
    return;
  }
  put_text(cv, field, fmt(w == 4 ? "%4d" : w == 3 ? "%3d" : "%2d", v), 0, paint);
}

constexpr uint32_t SPIN_MS = 90;  // spinner: one step

/// A short snake running clockwise round the outer segments of a field's digits (the top
/// segments left to right, down the right, the bottom back, up the left), one step every
/// SPIN_MS. Its chain is sent on every step, even when Calm.
inline void put_spinner(Canvas &cv, int field, uint32_t now) {
  const int w = FIELD_WIDTH[field], n = 2 * w + 4;
  uint8_t g[4] = {};
  const int head = (int) ((now / SPIN_MS) % n);
  for (int k = 0; k < 3; k++) {  // the head and two behind it
    const int p = (head - k + n) % n;
    if (p < w)
      g[p] |= 1 << 0;                       // a, left to right
    else if (p < w + 2)
      g[w - 1] |= 1 << (p - w + 1);         // b, c of the last digit
    else if (p < 2 * w + 2)
      g[2 * w + 1 - p] |= 1 << 3;           // d, right to left
    else
      g[0] |= 1 << (p - 2 * w - 2 + 4);     // e, f of the first digit
  }
  for (int d = 0; d < w; d++)
    put_glyph(cv, field, d, g[d], field_paint(field));
  cv.still |= 1 << field;
  cv.fast |= field == F_BIG ? 1 : 2;
}

/// Milliseconds as they would look on a display fast enough to show them. At 50 frames a
/// second the real tens only ever show even digits and the ones hardly move, so only the
/// hundreds are real: the tens step by 3 or 4 each frame at random (every digit in turn, like a
/// fast counter, never in step with a fixed rate such as the preview's 10 frames), the ones are
/// random. Call once per frame.
inline int simulated_ms(int ms) {
  static uint32_t frame = 0, tens = 0;
  frame++;
  tens += 3 + (hash32(frame, 131) & 1);
  return ms / 100 * 100 + (int) (tens % 10) * 10 + (int) (hash32(frame, 977) % 10);
}

// =============================================================== live screen

// What each area can show. Order = order of the options in common/ledclock-common.yaml.
// New options go at the end: settings and presets store the position.
enum BigContent {
  BIG_TIME, BIG_MMSS, BIG_COUNTDOWN, BIG_DATE, BIG_TEMP, BIG_TEXT, BIG_OFF, BIG_ISO,
  BIG_DATE_MD, BIG_YEAR, BIG_WEEKDAY, BIG_VALUE,
};
enum DateContent {
  DATE_DATE, DATE_SECONDS, DATE_MILLIS, DATE_TEMP, DATE_TEXT, DATE_OFF, DATE_TZ,
  DATE_TIME12, DATE_WEEKDAY, DATE_DOY, DATE_WEEK, DATE_VALUE,
};
enum SmallContent {
  SMALL_TEMP, SMALL_SECONDS, SMALL_TEXT, SMALL_OFF,
  SMALL_MINUTES, SMALL_HOURS, SMALL_DAY, SMALL_MONTH, SMALL_YEAR, SMALL_WEEKDAY, SMALL_VALUE,
};
enum ColonMode { COLON_BLINK, COLON_ON, COLON_OFF };
enum DstIcon { DSTICON_OFF, DSTICON_DST, DSTICON_SYNCED };
enum IconMode { IM_AUTO, IM_ON, IM_OFF, IM_BLINK };            // PM, °C/°F and M/D icons
enum AreaColour { AC_EFFECT, AC_ACCENT, AC_PLAIN, AC_ACCENT2 };  // Display colour + effect / Accent / Display colour / Accent 2
enum CountdownArea { CDA_BIG, CDA_SMALL, CDA_DATE };           // the "Countdown shows on" select
enum Animation { ANIM_OFF, ANIM_FADE, ANIM_ROLL };
enum Hourly { HOURLY_OFF, HOURLY_FLASH, HOURLY_RAINBOW };
enum Millis { MS_REAL, MS_SIMULATED };                         // the "Milliseconds" select
constexpr int ALT_SAME = 0;  // alternate view selects: 0 = same as normal, else content + 1
inline int countdown_field(int area) { return area == CDA_SMALL ? F_SMALL : area == CDA_DATE ? F_DATE : F_BIG; }

static const char *const WEEKDAY3[7] = {"SUn", "Mon", "tUE", "UEd", "thU", "Fri", "SAt"};  // tm_wday order
static const char *const WEEKDAY2[7] = {"Su", "Mo", "tu", "UE", "th", "Fr", "SA"};

/// ISO 8601 week number (weeks start on Monday; week 1 has the year's first Thursday).
inline int iso_week(const struct tm &t) {
  auto days_in = [](int y) { return (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0)) ? 366 : 365; };
  const int wday = (t.tm_wday + 6) % 7;  // Monday = 0
  int week = (t.tm_yday - wday + 10) / 7;
  if (week < 1)
    week = (t.tm_yday + days_in(t.tm_year + 1900 - 1) - wday + 10) / 7;
  else if (week == 53 && t.tm_yday - wday + 3 >= days_in(t.tm_year + 1900))
    week = 1;
  return week;
}

// =============================================================== countdown

/// A countdown timer: idle (shows the set duration) -> running <-> paused -> done (at 0).
struct Countdown {
  enum State : uint8_t { IDLE, RUNNING, PAUSED, DONE };
  State state{IDLE};
  uint32_t end_ms{0};   // RUNNING: millis() when it reaches 0
  uint32_t left_ms{0};  // PAUSED: time left
  uint32_t done_ms{0};  // DONE: millis() when it reached 0

  uint32_t remaining(uint32_t now) const {
    if (this->state == RUNNING)
      return (int32_t) (this->end_ms - now) > 0 ? this->end_ms - now : 0;
    return this->state == PAUSED ? this->left_ms : 0;
  }
  void start(uint32_t now, uint32_t duration_ms) {
    if (duration_ms == 0)
      return;
    this->end_ms = now + duration_ms;
    this->state = RUNNING;
  }
  void pause(uint32_t now) {
    if (this->state != RUNNING)
      return;
    this->left_ms = this->remaining(now);
    this->state = PAUSED;
  }
  void resume(uint32_t now) {
    if (this->state != PAUSED)
      return;
    this->end_ms = now + this->left_ms;
    this->state = RUNNING;
  }
  void reset() { this->state = IDLE; }
  /// Call often; true exactly once, when it reaches 0.
  bool tick(uint32_t now) {
    if (this->state != RUNNING || this->remaining(now) > 0)
      return false;
    this->state = DONE;
    this->done_ms = now;
    return true;
  }
  const char *name() const {
    static const char *const NAMES[] = {"idle", "running", "paused", "done"};
    return NAMES[this->state];
  }
};
inline Countdown &countdown() {
  static Countdown c;
  return c;
}

constexpr uint32_t COUNTDOWN_BLINK_MS = 60000;  // after reaching 0: blink this long

/// The countdown in a field. Big digits: under an hour MM:SS (colon on), else H:MM (colon
/// blinking). Date row ("1" + 3 digits): M:SS up to 19:59, then minutes. Small row ("1" + 2
/// digits): seconds up to 199, then minutes. Paused: blinks slowly. Done: zeros blinking fast
/// for a minute, then steady.
inline void put_countdown(Canvas &cv, int field, const Countdown &c, uint32_t set_ms, uint32_t now) {
  if (c.state == Countdown::PAUSED || (c.state == Countdown::DONE && now - c.done_ms < COUNTDOWN_BLINK_MS))
    cv.still |= 1 << field;  // blinking: animating each blink would hide the digits
  if (c.state == Countdown::DONE) {
    const uint32_t age = now - c.done_ms;
    if (age >= COUNTDOWN_BLINK_MS || (age / 250) % 2 == 0) {
      put_text(cv, field, std::string(FIELD_WIDTH[field], '0'), 0);
      if (field == F_BIG)
        colon_on(cv);
    }
    return;
  }
  if (c.state == Countdown::PAUSED && (now / 500) % 2 == 1)
    return;
  const uint32_t ms = c.state == Countdown::IDLE ? set_ms : c.remaining(now);
  const uint32_t s = (ms + 999) / 1000;  // round up: shows 00:01 until it really is 0
  const uint32_t mins = (s + 59) / 60;
  if (field == F_BIG) {
    if (s >= 3600) {
      put_text(cv, F_BIG, fmt("%2d%02d", (int) std::min<uint32_t>(s / 3600, 99), (int) (s / 60 % 60)), 0);
      if ((now / 500) % 2 == 0)
        colon_on(cv);
    } else {
      put_text(cv, F_BIG, fmt("%02d%02d", (int) (s / 60), (int) (s % 60)), 0);
      colon_on(cv);
    }
  } else if (field == F_DATE) {
    if (s < 20 * 60) {
      if (s >= 10 * 60)
        put_one(cv, F_DATE);
      put_text(cv, F_DATE, fmt("%d%02d", (int) (s / 60 % 10), (int) (s % 60)), 0);
    } else {
      put_number(cv, F_DATE, (int) std::min<uint32_t>(mins, 9999), true);
    }
  } else {
    put_number(cv, F_SMALL, (int) std::min<uint32_t>(s < 200 ? s : mins, 9999), true);
  }
}

/// The countdown from an hour up is H:MM on the big digits: its seconds go top right.
inline void put_countdown_seconds(Canvas &cv, const Countdown &c, uint32_t ms, uint32_t now) {
  clear_area(cv, F_SMALL);
  if (c.state == Countdown::PAUSED) {
    cv.still |= 1 << F_SMALL;
    if ((now / 500) % 2 == 1)  // blinks with the big digits
      return;
  }
  put_text(cv, F_SMALL, fmt("%02d", (int) ((ms + 999) / 1000 % 60)), 0);
}

/// Setting the countdown with the remote, on the whole face: hours and minutes on the big digits,
/// seconds top right, and bottom right the part that + and - change ("Hr", "Min", "SEC"), which
/// blinks (`age`: ms since the last button, so it stays lit while you press).
enum CountdownPart : uint8_t { CP_HOURS, CP_MINUTES, CP_SECONDS };
inline void put_countdown_setting(Canvas &cv, uint32_t ms, int part, uint32_t age) {
  const uint32_t s = std::min<uint32_t>((ms + 999) / 1000, 359999);
  const bool hide = age % 1000 >= 700;
  auto two = [&](int p, uint32_t v) { return hide && part == p ? std::string("  ") : fmt("%02d", (int) v); };
  for (int field : {F_BIG, F_DATE, F_SMALL}) {
    clear_area(cv, field);
    cv.still |= 1 << field;  // blinking: no animation
  }
  put_text(cv, F_BIG, two(CP_HOURS, s / 3600) + two(CP_MINUTES, s / 60 % 60), 0);
  colon_on(cv);
  put_text(cv, F_SMALL, two(CP_SECONDS, s % 60), 0);
  put_text(cv, F_DATE, part == CP_HOURS ? "Hr" : part == CP_MINUTES ? "Min" : "SEC", 0);
}
/// One step of + or - on one part of a time in seconds; it goes around (99 h, 59 min, 59 s) without
/// touching the other parts.
inline uint32_t step_countdown(uint32_t s, int part, bool up) {
  s = std::min<uint32_t>(s, 359999);
  uint32_t v[3] = {s / 3600, s / 60 % 60, s % 60};
  const uint32_t size = part == CP_HOURS ? 100 : 60;
  v[part] = (v[part] + (up ? 1 : size - 1)) % size;
  return v[0] * 3600 + v[1] * 60 + v[2];
}

// =============================================================== the screen

struct Settings {
  int big{BIG_TIME}, date{DATE_DATE}, small{SMALL_SECONDS};
  bool weekday{true}, h12{false}, leading_zero{false}, fahrenheit{false};
  bool alarm1{false}, alarm2{false};
  int colon{COLON_BLINK}, dst_icon{DSTICON_OFF};
  int pm_icon{IM_AUTO}, unit_icons{IM_AUTO}, md_icons{IM_AUTO};
  int ms_style{MS_REAL};      // the date row's milliseconds: Millis
  bool sync_spinner{true};   // spinner on the top right until the time is synced
  bool force_spinner{false};  // spinner on the top right anyway (a manual sync running)
  std::string text;
  uint32_t countdown_ms{0};  // set duration, shown while the countdown is idle
  int timezone{0};           // index into timezone_preset()
  // Alternate view: for the last `alt_for` seconds of every `alt_every`, areas with an
  // alternate (ALT_SAME = none) show that instead.
  int alt_big{ALT_SAME}, alt_date{ALT_SAME}, alt_small{ALT_SAME};
  int alt_every{30}, alt_for{5};
};

/// Is the alternate view on now, and since how many ms? `sec` = a running seconds count.
inline bool alternate_on(const Settings &s, uint32_t sec, uint32_t ms, uint32_t *age_ms) {
  if (s.alt_big == ALT_SAME && s.alt_date == ALT_SAME && s.alt_small == ALT_SAME)
    return false;
  const uint32_t every = std::max(2, s.alt_every);
  const uint32_t start = every - std::min<uint32_t>(std::max(1, s.alt_for), every);  // the last seconds
  const uint32_t pos = sec % every;
  if (pos < start)
    return false;
  *age_ms = (pos - start) * 1000 + ms;
  return true;
}

inline std::string timezone_name(int i);  // below, with the timezones

struct Status {
  bool temp_valid{false};
  float temp_c{0};
  bool value_valid{false};  // a number from Home Assistant (set_value)
  float value{0};
  uint32_t text_age{0};     // ms since the custom text changed (scroll start)
};

/// Seconds since 1970 (UTC); small until the clock is synced.
inline uint32_t utc_seconds() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return (uint32_t) tv.tv_sec;
}

/// Local wall time (ESPHome's timezone, not libc's: libc TZ isn't set on the ESP32),
/// milliseconds and DST. Returns false while the clock isn't synced.
inline bool local_now(struct tm &t, int &ms, bool &dst) {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  ms = tv.tv_usec / 1000;
  const auto &tz = esphome::time::get_global_tz();
  dst = esphome::time::is_in_dst(tv.tv_sec, tz);
  return tv.tv_sec > 1700000000 && esphome::time::epoch_to_local_tm(tv.tv_sec, tz, &t);
}

inline int temp_in_unit(const Settings &s, const Status &st) {
  const float t = s.fahrenheit ? st.temp_c * 9.0f / 5.0f + 32.0f : st.temp_c;
  return (int) lroundf(t);
}

/// An icon by its mode: Auto = `automatic`, On, Off, Blink (once a second).
inline void put_icon(Canvas &cv, int led_b_or_a, bool chain_b, int mode, bool automatic, uint32_t now) {
  const bool lit = mode == IM_ON || (mode == IM_AUTO && automatic) || (mode == IM_BLINK && (now / 500) % 2 == 0);
  if (lit)
    (chain_b ? cv.b : cv.a)[led_b_or_a] = P_ICON;
}

/// The preset's screen: the three areas, the icons.
inline void render_live(Canvas &cv, const Settings &s, const Status &st, bool synced) {
  cv.clear();
  init_fields();
  struct tm t;
  int ms;
  bool dst;
  synced = local_now(t, ms, dst) && synced;

  const bool colon_lit = s.colon == COLON_ON || (s.colon == COLON_BLINK && ms < 500);
  // Until the time is synced: "--:--" on the big digits (colon blinking), "ntp" on the date
  // row and the spinner on the top right whatever they are set to (so it shows on every
  // screen), dashes for other clock values.
  const uint32_t now = uptime_ms();
  const char unit = s.fahrenheit ? 'F' : 'C';
  const int temp = temp_in_unit(s, st);
  const int value = (int) lroundf(st.value);
  const int h12 = !synced ? 12 : t.tm_hour % 12 == 0 ? 12 : t.tm_hour % 12;
  bool pm_auto = false, md_auto = false;

  // Alternate view, timed by the clock when synced (so it is the same every minute)
  uint32_t alt_age = 0;
  const bool alt = alternate_on(s, synced ? t.tm_hour * 3600 + t.tm_min * 60 + t.tm_sec : now / 1000,
                                synced ? ms : now % 1000, &alt_age);
  const int big = alt && s.alt_big != ALT_SAME ? s.alt_big - 1 : s.big;
  const int date = alt && s.alt_date != ALT_SAME ? s.alt_date - 1 : s.date;
  const int small = alt && s.alt_small != ALT_SAME ? s.alt_small - 1 : s.small;
  if (alt)
    cv.alt = (s.alt_big != ALT_SAME ? 1 << F_BIG : 0) | (s.alt_date != ALT_SAME ? 1 << F_DATE : 0) |
             (s.alt_small != ALT_SAME ? 1 << F_SMALL : 0);
  // Custom text shown by the alternate view scrolls from its start each time
  const uint32_t big_text_age = alt && s.alt_big != ALT_SAME ? alt_age : st.text_age;
  const uint32_t date_text_age = alt && s.alt_date != ALT_SAME ? alt_age : st.text_age;
  const uint32_t small_text_age = alt && s.alt_small != ALT_SAME ? alt_age : st.text_age;

  // ---- big digits
  // ISO date: the year here, and month + day on the date row, whatever it is set to:
  // 2026 11 30. The date row's half digit "1" is exactly a month's tens (blank or 1).
  const bool iso = big == BIG_ISO;
  switch (big) {
    case BIG_TIME:
      if (!synced) {
        put_text(cv, F_BIG, "----", 0);
      } else {
        int h = t.tm_hour;
        if (s.h12) {
          pm_auto = h >= 12;
          h = h12;
        }
        put_text(cv, F_BIG, fmt(s.leading_zero ? "%02d%02d" : "%2d%02d", h, t.tm_min), 0);
      }
      if (colon_lit)
        colon_on(cv);
      break;
    case BIG_MMSS:
      put_text(cv, F_BIG, synced ? fmt("%02d%02d", t.tm_min, t.tm_sec) : "----", 0);
      if (colon_lit)
        colon_on(cv);
      break;
    case BIG_COUNTDOWN:
      put_countdown(cv, F_BIG, countdown(), s.countdown_ms, now);
      break;
    case BIG_DATE:
      put_text(cv, F_BIG, synced ? fmt("%2d%02d", t.tm_mday, t.tm_mon + 1) : "----", 0);
      break;
    case BIG_DATE_MD:
      put_text(cv, F_BIG, synced ? fmt("%2d%02d", t.tm_mon + 1, t.tm_mday) : "----", 0);
      break;
    case BIG_TEMP:
      if (!st.temp_valid)
        put_text(cv, F_BIG, std::string("--\xC2\xB0") + unit, 0);
      else if (temp >= -9 && temp <= 99)
        put_text(cv, F_BIG, fmt("%2d\xC2\xB0%c", temp, unit), 0);
      else
        put_text(cv, F_BIG, fmt("%3d\xC2\xB0", temp), 0);
      break;
    case BIG_TEXT:
      put_text(cv, F_BIG, s.text, big_text_age);
      break;
    case BIG_ISO:
    case BIG_YEAR:
      put_text(cv, F_BIG, synced ? fmt("%04d", t.tm_year + 1900) : "----", 0);
      break;
    case BIG_WEEKDAY:
      put_text(cv, F_BIG, synced ? WEEKDAY3[t.tm_wday] : "----", 0);
      break;
    case BIG_VALUE:
      put_number(cv, F_BIG, value, st.value_valid);
      break;
    default:
      break;
  }

  // ---- date row (bottom right): "1" + 3 digits, M and D icons
  switch (synced ? (iso ? (int) DATE_DATE : date) : -1) {
    case -1:  // not synced yet
      put_text(cv, F_DATE, "ntp", 0);
      break;
    case DATE_DATE:
      if (t.tm_mon + 1 >= 10)
        put_one(cv, F_DATE);
      put_text(cv, F_DATE, fmt(iso ? "%d%02d" : "%d%2d", (t.tm_mon + 1) % 10, t.tm_mday), 0);  // ISO: day 05
      md_auto = true;
      break;
    case DATE_SECONDS:
      put_text(cv, F_DATE, fmt(" %02d", t.tm_sec), 0);
      break;
    case DATE_MILLIS:
      put_text(cv, F_DATE, fmt("%03d", s.ms_style == MS_SIMULATED ? simulated_ms(ms) : ms), 0);
      cv.still |= 1 << F_DATE;  // changes every frame: never animate
      break;
    case DATE_TEMP:
      if (!st.temp_valid) {
        put_text(cv, F_DATE, "--\xC2\xB0", 0);
      } else if (temp >= 100 && temp <= 199) {
        put_one(cv, F_DATE);
        put_text(cv, F_DATE, fmt("%02d\xC2\xB0", temp - 100), 0);
      } else if (temp >= -9 && temp <= 99) {
        put_text(cv, F_DATE, fmt("%2d\xC2\xB0", temp), 0);
      } else {
        put_text(cv, F_DATE, fmt("%3d", temp), 0);
      }
      break;
    case DATE_TEXT:
      put_text(cv, F_DATE, s.text, date_text_age);
      break;
    case DATE_TZ:  // 3-letter name; summer time shows on the DST icon
      put_text(cv, F_DATE, timezone_name(s.timezone), now);
      break;
    case DATE_TIME12:  // the half digit is exactly an hour's tens in 12-hour time
      if (h12 >= 10)
        put_one(cv, F_DATE);
      put_text(cv, F_DATE, fmt("%d%02d", h12 % 10, t.tm_min), 0);
      pm_auto = pm_auto || t.tm_hour >= 12;
      break;
    case DATE_WEEKDAY:
      put_text(cv, F_DATE, WEEKDAY3[t.tm_wday], 0);
      break;
    case DATE_DOY:
      put_text(cv, F_DATE, fmt("%3d", t.tm_yday + 1), 0);
      break;
    case DATE_WEEK:
      put_text(cv, F_DATE, fmt("%3d", iso_week(t)), 0);
      break;
    case DATE_VALUE:
      put_number(cv, F_DATE, value, st.value_valid);
      break;
    default:
      break;
  }

  // ---- small row (top right): "1" + 2 digits, °C/°F
  bool unit_auto = false;
  switch ((!synced && s.sync_spinner) || s.force_spinner ? -1 : small) {
    case -1:  // not synced yet, or a manual sync
      put_spinner(cv, F_SMALL, now);
      break;
    case SMALL_TEMP:
      if (!st.temp_valid)
        put_text(cv, F_SMALL, "--", 0);
      else if (temp >= 100 && temp <= 199) {
        put_one(cv, F_SMALL);
        put_text(cv, F_SMALL, fmt("%02d", temp - 100), 0);
      } else if (temp >= -9 && temp <= 99)
        put_text(cv, F_SMALL, fmt("%2d", temp), 0);
      else
        put_text(cv, F_SMALL, temp < 0 ? "Lo" : "Hi", 0);
      unit_auto = true;
      break;
    case SMALL_SECONDS:
      put_text(cv, F_SMALL, synced ? fmt("%02d", t.tm_sec) : "--", 0);
      break;
    case SMALL_TEXT:
      put_text(cv, F_SMALL, s.text, small_text_age);
      break;
    case SMALL_MINUTES:
      put_text(cv, F_SMALL, synced ? fmt("%02d", t.tm_min) : "--", 0);
      break;
    case SMALL_HOURS:
      put_text(cv, F_SMALL, synced ? fmt("%2d", s.h12 ? h12 : t.tm_hour) : "--", 0);
      pm_auto = pm_auto || (s.h12 && synced && t.tm_hour >= 12);
      break;
    case SMALL_DAY:
      put_text(cv, F_SMALL, synced ? fmt("%2d", t.tm_mday) : "--", 0);
      break;
    case SMALL_MONTH:
      put_text(cv, F_SMALL, synced ? fmt("%2d", t.tm_mon + 1) : "--", 0);
      break;
    case SMALL_YEAR:
      put_text(cv, F_SMALL, synced ? fmt("%02d", t.tm_year % 100) : "--", 0);
      break;
    case SMALL_WEEKDAY:
      put_text(cv, F_SMALL, synced ? WEEKDAY2[t.tm_wday] : "--", 0);
      break;
    case SMALL_VALUE:
      put_number(cv, F_SMALL, value, st.value_valid);
      break;
    default:
      break;
  }

  // ---- icons
  if (s.weekday && synced)
    cv.a[WEEKDAY[t.tm_wday]] = P_ICON;
  if (s.alarm1)
    cv.a[ALARM1] = P_ICON;
  if (s.alarm2)
    cv.a[ALARM2] = P_ICON;
  if ((s.dst_icon == DSTICON_DST && synced && dst) || (s.dst_icon == DSTICON_SYNCED && synced))
    cv.b[DST] = P_ICON;
  put_icon(cv, PM, false, s.pm_icon, pm_auto && synced, now);
  put_icon(cv, s.fahrenheit ? DEG_F : DEG_C, true, s.unit_icons, unit_auto, now);
  put_icon(cv, IND_M, true, s.md_icons, md_auto, now);
  put_icon(cv, IND_D, true, s.md_icons, md_auto, now);
}

// =============================================================== drawn segments

/// LEDs the preset lights on top of its screen (any segment or icon): bit k = LED k, chain A
/// 0..67 then chain B 0..44. As text (the "Drawn segments" entity): 29 hex digits, digit j
/// holding LEDs 4j (lowest bit) to 4j + 3; empty = none.
constexpr int DRAW_BYTES = (N_LEDS + 7) / 8;  // 15
struct Drawing {
  uint8_t bits[DRAW_BYTES]{};
  bool get(int k) const { return (this->bits[k / 8] >> (k % 8)) & 1; }
  void set(int k, bool on) {
    if (on)
      this->bits[k / 8] |= 1 << (k % 8);
    else
      this->bits[k / 8] &= ~(1 << (k % 8));
  }
  bool any() const {
    for (uint8_t b : this->bits)
      if (b)
        return true;
    return false;
  }
  static Drawing from_hex(const std::string &s) {
    Drawing d;
    int j = 0;
    for (char c : s) {
      int v = c >= '0' && c <= '9' ? c - '0' : (c | 0x20) >= 'a' && (c | 0x20) <= 'f' ? (c | 0x20) - 'a' + 10 : -1;
      if (v < 0)
        continue;  // spaces etc.
      for (int b = 0; b < 4; b++)
        if (4 * j + b < N_LEDS && ((v >> b) & 1))
          d.set(4 * j + b, true);
      j++;
    }
    return d;
  }
  std::string to_hex() const {
    if (!this->any())
      return "";
    std::string s;
    for (int j = 0; j * 4 < N_LEDS; j++) {
      int v = 0;
      for (int b = 0; b < 4; b++)
        if (4 * j + b < N_LEDS && this->get(4 * j + b))
          v |= 1 << b;
      s += "0123456789abcdef"[v];
    }
    return s;
  }
};
inline Drawing &drawing() {
  static Drawing d;
  return d;
}

inline void put_drawing(Canvas &cv, const Drawing &d) {
  for (int k = 0; k < N_LEDS; k++)
    if (d.get(k))
      cv.led(k) = P_DRAW;
}

// =============================================================== overlays
//
// Runtime layers over the preset's screen, not saved in presets: messages (Home Assistant's
// actions, the Message entities, the editor) and pop-ups (timezone name, preset name). Each
// covers one area (or the whole face, or adds icons) for a while; per area the highest
// priority wins, the newest among equals. The countdown is drawn just below them, on its area.

enum OverlayArea : uint8_t { OA_BIG, OA_SMALL, OA_DATE, OA_FACE, OA_ICONS };  // = the "Message area" select
enum OverlayColour : uint8_t { OC_AREA, OC_ACCENT, OC_RGB, OC_ACCENT2 };
enum OverlaySource : uint8_t { OS_MESSAGE, OS_EVENT, OS_KEY };
constexpr int N_OVERLAYS = 7;  // one message per area (5) + a pop-up + a remote button
constexpr int PRIORITY_MESSAGE = 20, PRIORITY_EVENT = 30, PRIORITY_KEY = 40;

inline int overlay_field(int area) { return area == OA_SMALL ? F_SMALL : area == OA_DATE ? F_DATE : F_BIG; }

/// "big", "top", "bottom", "face", "icons" (also "small"/"date", "all"); unknown: big digits.
inline uint8_t parse_area(std::string a) {
  for (auto &c : a)
    c = (char) tolower(c);
  if (a == "top" || a == "small" || a == "top right")
    return OA_SMALL;
  if (a == "bottom" || a == "date" || a == "bottom right")
    return OA_DATE;
  if (a == "face" || a == "all" || a == "whole face")
    return OA_FACE;
  if (a == "icons" || a == "icon")
    return OA_ICONS;
  return OA_BIG;
}

/// Icon names for icon overlays: "AL1 PM DST" (icon_mask()).
inline void put_icon_names(Canvas &cv, const std::string &names, uint8_t paint) {
  const uint32_t m = icon_mask(names);
  for (int i = 0; i < N_ICONS; i++)
    if ((m >> i) & 1)
      cv.led(ICONS[i].led) = paint;
}

struct Overlay {
  bool used{false};
  uint8_t area{OA_BIG}, source{OS_MESSAGE}, colour{OC_AREA};
  int priority{0};
  std::string text;
  uint32_t start{0}, length{0};  // ms; length 0 = until cleared
  uint32_t seq{0};               // newer wins among equal priorities
  Color rgb{};
  bool blink{false};
};

class Overlays {
 public:
  /// Show `text` on `area` for `seconds` (0 = until cleared; a text longer than the area gets
  /// at least one full scroll). Replaces the overlay from the same source on the same area.
  void show(uint8_t area, uint8_t source, int priority, const std::string &text, uint32_t seconds,
            uint8_t colour = OC_AREA, Color rgb = Color::BLACK, bool blink = false) {
    const uint32_t now = uptime_ms();
    int k = -1;
    for (int i = 0; i < N_OVERLAYS && k < 0; i++)
      if (this->slot_[i].used && this->slot_[i].area == area && this->slot_[i].source == source)
        k = i;
    for (int i = 0; i < N_OVERLAYS && k < 0; i++)
      if (!this->slot_[i].used)
        k = i;
    if (k < 0) {  // full: replace the lowest priority, oldest
      k = 0;
      for (int i = 1; i < N_OVERLAYS; i++)
        if (std::make_pair(this->slot_[i].priority, this->slot_[i].seq) <
            std::make_pair(this->slot_[k].priority, this->slot_[k].seq))
          k = i;
    }
    Overlay &o = this->slot_[k];
    o = Overlay{};
    o.used = true;
    o.area = area;
    o.source = source;
    o.priority = priority;
    o.text = text;
    o.start = now;
    o.seq = ++this->seq_;
    o.colour = colour;
    o.rgb = rgb;
    o.blink = blink;
    o.length = std::min<uint32_t>(seconds, 4000000) * 1000;  // ~46 days max: no wrap
    if (o.length > 0 && area != OA_ICONS) {
      const int n = (int) to_glyphs(text).size(), w = FIELD_WIDTH[overlay_field(area)];
      if (n > w)
        o.length = std::max<uint32_t>(o.length, (uint32_t) (n + w) * SCROLL_MS);
    }
    ESP_LOGI("overlay", "%s on area %d for %us: %s", source == OS_KEY ? "Button" : source == OS_EVENT ? "Pop-up" : "Message", area,
             (unsigned) (o.length / 1000), text.c_str());
  }

  /// Remove overlays from `source` on `area` (-1: any area).
  void clear(int area, uint8_t source = OS_MESSAGE) {
    for (auto &o : this->slot_)
      if (o.used && o.source == source && (area < 0 || o.area == area))
        o.used = false;
  }

  void tick(uint32_t now) {
    for (auto &o : this->slot_)
      if (o.used && o.length > 0 && now - o.start >= o.length)
        o.used = false;
  }

  int count(uint8_t source) const {
    int n = 0;
    for (const auto &o : this->slot_)
      n += o.used && o.source == source;
    return n;
  }

  /// Draw the overlays over the canvas, lowest priority first. `only`: just that source
  /// (OS_MESSAGE while asleep), -1 = all. Button feedback (OS_KEY) always shows: someone is there.
  void render(Canvas &cv, uint32_t now, int only = -1) const {
    int order[N_OVERLAYS], n = 0;
    for (int i = 0; i < N_OVERLAYS; i++)
      if (this->slot_[i].used && (only < 0 || this->slot_[i].source == only || this->slot_[i].source == OS_KEY))
        order[n++] = i;
    auto before = [this](int x, int y) {
      return std::make_pair(this->slot_[x].priority, this->slot_[x].seq) <
             std::make_pair(this->slot_[y].priority, this->slot_[y].seq);
    };
    for (int i = 1; i < n; i++)  // insertion sort: at most N_OVERLAYS entries
      for (int j = i; j > 0 && before(order[j], order[j - 1]); j--)
        std::swap(order[j], order[j - 1]);
    for (int j = 0; j < n; j++) {
      const int k = order[j];
      const Overlay &o = this->slot_[k];
      const uint8_t own = o.colour == OC_AREA ? 0 : (uint8_t) (P_OVERLAY + k);
      const bool hidden = o.blink && ((now - o.start) / 500) % 2 == 1;
      if (o.area == OA_ICONS) {
        if (!hidden)
          put_icon_names(cv, o.text, own ? own : (uint8_t) P_ICON);
        continue;
      }
      const int field = overlay_field(o.area);
      if (o.area == OA_FACE)
        cv.clear();
      else
        clear_area(cv, field);
      if (o.blink)
        cv.still |= 1 << field;
      if (!hidden)
        put_text(cv, field, o.text, now - o.start, own);
    }
  }

  const Overlay &slot(int k) const { return this->slot_[k]; }

 protected:
  Overlay slot_[N_OVERLAYS];
  uint32_t seq_{0};
};
inline Overlays &overlays() {
  static Overlays o;
  return o;
}

/// "#ff8000", "ff8000", "accent", "accent2" or "" (the area's colour) -> an overlay colour.
inline uint8_t parse_colour(const std::string &s, Color *rgb) {
  std::string c = s;
  for (auto &ch : c)
    ch = (char) tolower(ch);
  if (c.empty() || c == "area" || c == "normal")
    return OC_AREA;
  if (c == "accent" || c == "accent1" || c == "accent 1")
    return OC_ACCENT;
  if (c == "accent2" || c == "accent 2")
    return OC_ACCENT2;
  if (!c.empty() && c[0] == '#')
    c = c.substr(1);
  if (c.size() == 6 && c.find_first_not_of("0123456789abcdef") == std::string::npos) {
    const unsigned long v = strtoul(c.c_str(), nullptr, 16);
    *rgb = Color((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
    return OC_RGB;
  }
  static const struct {
    const char *name;
    uint32_t v;
  } NAMES[] = {{"red", 0xFF0000},   {"green", 0x00FF00}, {"blue", 0x0000FF},  {"white", 0xFFFFFF},
               {"yellow", 0xFFC000}, {"orange", 0xFF6000}, {"purple", 0x9000FF}, {"cyan", 0x00FFFF},
               {"pink", 0xFF2080}};
  for (const auto &n : NAMES)
    if (c == n.name) {
      *rgb = Color((n.v >> 16) & 0xFF, (n.v >> 8) & 0xFF, n.v & 0xFF);
      return OC_RGB;
    }
  return OC_AREA;
}

// =============================================================== the temperature

/// Where the shown temperature comes from (= the "Temperature from" select on boards with a sensor).
enum TempSource : uint8_t { TS_OWN, TS_HA, TS_HA_ELSE_OWN };
constexpr uint32_t HA_TEMP_MS = 30 * 60 * 1000;  // Home Assistant's value counts for this long

/// NAN = nothing to show. `ha_at`: when Home Assistant's came (0 = never).
inline float shown_temperature(int source, float own, float ha, uint32_t ha_at, uint32_t now) {
  const bool fresh = ha_at != 0 && now - ha_at <= HA_TEMP_MS && !std::isnan(ha);
  if (source == TS_OWN || (source == TS_HA_ELSE_OWN && !fresh))
    return own;
  return fresh ? ha : NAN;
}

/// A thermistor's temperature (°C): `ohm` now, `ohm25` at 25 °C, `beta` its curve.
inline float ntc_celsius(float ohm, float ohm25, float beta) {
  return 1.0f / (1.0f / 298.15f + logf(ohm / ohm25) / beta) - 273.15f;
}

// =============================================================== the clock's remote control

/// The nine buttons, left to right, top to bottom.
enum RemoteKey : uint8_t {
  K_POWER, K_BRIGHTNESS, K_ALARM, K_PLUS, K_SET, K_MINUS, K_COUNT, K_OK, K_COLOUR, N_KEYS, K_NONE = 255,
};
constexpr uint16_t REMOTE_ADDRESS = 0x5198;  // NEC, as ESPHome's remote_receiver decodes it
static const struct {
  uint16_t command;
  const char *name;  // in the Home Assistant event
  bool hold;         // holding does something else, so a short press only counts on release
} REMOTE_KEYS[N_KEYS] = {{0x0FF0, "power", false}, {0x8778, "brightness", true}, {0x4BB4, "alarm", false},
                         {0xC33C, "plus", false},  {0x2DD2, "set", false},       {0xA55A, "minus", false},
                         {0x6996, "count", true},  {0xE11E, "ok", false},        {0x1EE1, "colour", true}};

/// Turns the remote's codes into presses. A held button sends its code once, then a short repeat
/// frame every ~108 ms; there is no "released" code, only silence.
class RemoteKeys {
 public:
  // DOWN: at once, for the beep. PRESS: do it. HOLD: once, after HOLD_MS. REPEAT: + and - held.
  enum What : uint8_t { DOWN, PRESS, HOLD, REPEAT };
  struct Event {
    uint8_t key, what;
  };
  static constexpr uint32_t HOLD_MS = 700, REPEAT_MS = 400, RELEASE_MS = 250;

  /// A full code. False if it isn't a button of the clock's remote.
  bool code(uint16_t address, uint16_t command, uint32_t now) {
    this->release_();
    if (address != REMOTE_ADDRESS)
      return false;
    for (uint8_t k = 0; k < N_KEYS; k++) {
      if (REMOTE_KEYS[k].command != command)
        continue;
      this->key_ = k;
      this->start_ = this->last_ = now;
      this->held_ = false;
      this->pending_ = REMOTE_KEYS[k].hold;
      this->events_.push_back({k, DOWN});
      if (!this->pending_)
        this->events_.push_back({k, PRESS});
      return true;
    }
    return false;
  }
  /// Every raw frame: picks out the repeats (9 ms on, 2.25 ms off, 0.56 ms on).
  void raw(const std::vector<int32_t> &x, uint32_t now) {
    if (this->key_ == K_NONE || x.size() < 3 || x.size() > 4)
      return;
    if (abs(x[0] - 9000) > 1500 || abs(x[1] + 2250) > 500 || abs(x[2] - 560) > 300)
      return;
    this->last_ = now;
    if (!this->held_ && now - this->start_ >= HOLD_MS) {
      this->held_ = true;
      this->pending_ = false;
      this->events_.push_back({this->key_, HOLD});
    }
    if ((this->key_ == K_PLUS || this->key_ == K_MINUS) && now - this->start_ >= REPEAT_MS)
      this->events_.push_back({this->key_, REPEAT});
  }
  /// Call often: the events since the last call.
  std::vector<Event> take(uint32_t now) {
    if (this->key_ != K_NONE && now - this->last_ > RELEASE_MS)
      this->release_();
    std::vector<Event> e;
    e.swap(this->events_);
    return e;
  }

 protected:
  void release_() {
    if (this->key_ != K_NONE && this->pending_)
      this->events_.push_back({this->key_, PRESS});
    this->key_ = K_NONE;
    this->pending_ = false;
  }
  std::vector<Event> events_;
  uint32_t start_{0}, last_{0};
  uint8_t key_{K_NONE};
  bool held_{false}, pending_{false};
};
inline RemoteKeys &remote_keys() {
  static RemoteKeys k;
  return k;
}

/// The brightness (%) after one step of + or -: 5 at a time, 1 at a time below 10.
inline int step_brightness(int percent, bool up) {
  if (up)
    return percent < 10 ? percent + 1 : std::min(100, percent / 5 * 5 + 5);
  return percent <= 10 ? std::max(1, percent - 1) : std::max(10, (percent - 1) / 5 * 5);
}
/// The Brightness button: the next of 10, 25, 50, 75, 100, then around.
inline int next_brightness(int percent) {
  for (int b : {10, 25, 50, 75, 100})
    if (b > percent)
      return b;
  return 10;
}

// =============================================================== colours and effects

// Order = the Effect select; new effects go at the end. E_FLASH is internal (the hourly show).
enum Effect {
  E_SOLID, E_RAINBOW, E_WAVE, E_GRADIENT, E_BREATHE, E_TWINKLE,
  E_RAINBOW_V, E_RAINBOW_DIAG, E_RAINBOW_RADIAL, E_RAINBOW_DIGITS, E_PLASMA, E_FIRE, E_SCANNER, E_GRADIENT_V,
  E_FLASH = 100,
};

struct Look {
  int effect{E_SOLID};
  int speed{5};             // 1..10
  Color main;               // Display light: colour x brightness
  Color accent;             // Accent light colour, at the Display brightness
  Color accent2;            // Accent colour 2 light, the same way
  uint8_t level{255};       // Display brightness (0 = off)
  uint8_t icon_colour{AC_EFFECT};
  uint32_t icon_digits{0};  // bit per ICONS entry: takes its home area's colour instead
  uint8_t area_colour[3]{AC_EFFECT, AC_EFFECT, AC_EFFECT};  // per field (F_BIG, F_DATE, F_SMALL)
  uint8_t draw_colour{AC_EFFECT};
  bool effect_everywhere{false};  // the hourly show: every LED takes the effect
};

inline Color scaled(const Color &c, float f) {
  return Color((uint8_t) (c.r * f), (uint8_t) (c.g * f), (uint8_t) (c.b * f));
}
inline Color mix(const Color &a, const Color &b, float t) {
  t = std::min(1.0f, std::max(0.0f, t));
  return Color((uint8_t) (a.r + (b.r - a.r) * t), (uint8_t) (a.g + (b.g - a.g) * t),
               (uint8_t) (a.b + (b.b - a.b) * t));
}
/// sin() from a table of 256 steps per turn: the C3 has no FPU, and plasma needs a few per LED
/// per frame. `steps`: the angle in table steps (wraps).
inline float sin_steps(uint32_t steps) {
  static float table[256];
  static bool ready = false;
  if (!ready) {
    for (int i = 0; i < 256; i++)
      table[i] = sinf(i * 6.2831853f / 256.0f);
    ready = true;
  }
  return table[steps & 255];
}
/// Position 0..1 within a repeating period, from millis() in integers (a float of millis()
/// loses its milliseconds after a few days of uptime).
inline float phase(uint32_t now, uint32_t period_ms) { return (float) (now % period_ms) / (float) period_ms; }

/// The effect's colour for an LED at (x, y) (0..1 across and down the face).
inline Color effect_colour(const Look &L, float x, float y, int seed, uint8_t digit, uint32_t now) {
  const uint8_t base_hue = (uint8_t) ((uint64_t) now * 256 * L.speed / 40000);  // full turn: 40 s at speed 1
  auto hue = [&L](int h) { return ESPHSVColor((uint8_t) h, 255, L.level).to_rgb(); };
  switch (L.effect) {
    case E_RAINBOW:
      return hue(base_hue);
    case E_WAVE:
      return hue(base_hue + (int) (x * 255));
    case E_RAINBOW_V:
      return hue(base_hue + (int) (y * 255));
    case E_RAINBOW_DIAG:  // the face is 3x wider than tall
      return hue(base_hue + (int) ((x * 3 + y) * 64));
    case E_RAINBOW_RADIAL: {
      const float dx = (x - 0.5f) * 3, dy = y - 0.5f;
      return hue(base_hue - (int) (sqrtf(dx * dx + dy * dy) * 160));
    }
    case E_RAINBOW_DIGITS:  // one colour per digit (icons by position)
      return hue(base_hue + (digit != NO_FIELD ? digit * 28 : (int) (x * 255)));
    case E_PLASMA: {  // three sine waves across the face, moving at different speeds
      const uint64_t t = (uint64_t) now * L.speed * 256 / 25133;  // table steps: 2 pi per 4000 / speed ms
      constexpr float STEPS = 256.0f / 6.2831853f;
      const float v = sin_steps((uint32_t) (x * 9 * STEPS) + (uint32_t) t) +
                      sin_steps((uint32_t) (y * 7 * STEPS) - (uint32_t) (t * 13 / 10)) +
                      sin_steps((uint32_t) ((x * 3 + y) * 3 * STEPS) + (uint32_t) (t * 7 / 10));
      return hue((int) (v * 42) + base_hue / 4);
    }
    case E_FIRE: {  // hotter towards the bottom, flickering
      const uint32_t step = 420 / L.speed + 30, k = now / step;
      const float f = (float) (now % step) / step;
      const float n = ((hash32(seed, k) & 0xFF) * (1 - f) + (hash32(seed, k + 1) & 0xFF) * f) / 255.0f;
      const float heat = 0.2f + 0.6f * y + 0.5f * (n - 0.5f);
      Color c = heat < 0.4f   ? mix(Color(70, 0, 0), Color(255, 30, 0), heat / 0.4f)
                : heat < 0.75f ? mix(Color(255, 30, 0), Color(255, 140, 0), (heat - 0.4f) / 0.35f)
                               : mix(Color(255, 140, 0), Color(255, 230, 120), (heat - 0.75f) / 0.25f);
      return scaled(c, L.level / 255.0f);
    }
    case E_SCANNER: {  // a bright band sweeping across and back
      const float ph = phase(now, 6000 / L.speed);
      const float pos = ph < 0.5f ? ph * 2 : 2 - ph * 2;
      return scaled(L.main, std::max(0.12f, 1.0f - fabsf(x - pos) * 6));
    }
    case E_GRADIENT:
      return mix(L.main, L.accent, x);
    case E_GRADIENT_V:
      return mix(L.main, L.accent, y);
    case E_BREATHE:
      return scaled(L.main, 0.15f + 0.85f * (0.5f - 0.5f * cosf(phase(now, 12000 / L.speed) * 6.2832f)));
    case E_TWINKLE:
      return (hash32(seed, now / (600 / L.speed + 40)) & 0xFF) < 10 ? L.accent : L.main;
    case E_FLASH:  // accent colour, blinking 4x a second
      return (now / 125) % 2 ? Color::BLACK : L.accent;
    default:
      return L.main;
  }
}

/// The colour of LED `k` (0..112), lit by `paint`.
inline Color paint_colour(const Look &L, uint8_t paint, float x, float y, int k, uint8_t digit, uint32_t now) {
  if (L.effect_everywhere)
    return effect_colour(L, x, y, k, digit, now);
  uint8_t mode = AC_EFFECT;
  if (paint >= P_BIG && paint <= P_SMALL) {
    mode = L.area_colour[paint - P_BIG];
  } else if (paint == P_ICON) {
    const uint8_t icon = ICON_OF[k];
    mode = icon != NO_FIELD && ((L.icon_digits >> icon) & 1) ? L.area_colour[ICONS[icon].home] : L.icon_colour;
  } else if (paint == P_DRAW) {
    mode = L.draw_colour;
  } else if (paint >= P_OVERLAY && paint < P_OVERLAY + N_OVERLAYS) {
    const Overlay &o = overlays().slot(paint - P_OVERLAY);
    if (o.colour == OC_RGB)
      return scaled(o.rgb, L.level / 255.0f);
    mode = o.colour == OC_ACCENT ? AC_ACCENT : o.colour == OC_ACCENT2 ? AC_ACCENT2 : AC_EFFECT;
  }
  if (mode == AC_ACCENT)
    return L.accent;
  if (mode == AC_ACCENT2)
    return L.accent2;
  if (mode == AC_PLAIN)
    return L.main;
  return effect_colour(L, x, y, k, digit, now);
}

/// Colours for every lit LED of the canvas, into the frames.
inline void colourise(const Canvas &cv, const Look &L, Frame &fa, Frame &fb) {
  init_geometry();
  init_fields();
  init_icons();
  const uint32_t now = uptime_ms();
  for (int i = 0; i < NA; i++)
    fa[i] = cv.a[i] == OFF || L.level == 0 ? Color::BLACK : paint_colour(L, cv.a[i], XA[i], YA[i], i, DIGIT_A[i], now);
  for (int i = 0; i < NB; i++)
    fb[i] = cv.b[i] == OFF || L.level == 0 ? Color::BLACK
                                           : paint_colour(L, cv.b[i], XB[i], YB[i], NA + i, DIGIT_B[i], now);
}

/// The frames as text for the editor's live preview (GET /face, below): 6 characters per
/// LED, chain A then B: its colour as rrggbb, "000000" if lit but dark (Display off), "------"
/// if off. `cv` null (test patterns): from the colours only.
inline std::string face_string(const Canvas *cv, const Frame &fa, const Frame &fb) {
  std::string s;
  s.reserve(N_LEDS * 6);
  char buf[8];
  for (int k = 0; k < N_LEDS; k++) {
    const Color &c = k < NA ? fa.px[k] : fb.px[k - NA];
    const bool lit = cv != nullptr ? (k < NA ? cv->a[k] : cv->b[k - NA]) != OFF : false;
    if (c.r || c.g || c.b || lit) {
      snprintf(buf, sizeof(buf), "%02x%02x%02x", c.r, c.g, c.b);
      s += buf;
    } else {
      s += "------";
    }
  }
  return s;
}

/// The editor's live preview: the clock never sends it on its own. A browser asks with
/// GET /face and gets the latest face_string() back; only that browser, nothing goes to Home
/// Assistant or the event stream. The 20 ms loop builds the text only while someone asked in
/// the last 3 s (at most 5 times a second), so with no editor open it costs nothing.
/// The web server answers on its own task, hence the lock.
class FacePreview {
 public:
  /// 20 ms loop: true when the text should be rebuilt now.
  bool due(uint32_t now) {
    const uint32_t asked = asked_.load();
    if (asked == 0 || (int32_t) (now - asked) > 3000) {
      if (!idle_) {
        esphome::LockGuard g(lock_);
        text_.clear();   // no stale picture for the next browser
        idle_ = true;
      }
      return false;
    }
    return idle_ || now - built_ >= 200;
  }
  /// 20 ms loop: the new text.
  void set(std::string &&s, uint32_t now) {
    esphome::LockGuard g(lock_);
    text_ = std::move(s);
    built_ = now;
    idle_ = false;
  }
  /// Web server task: the latest text ("" until the loop has built one, within 20 ms).
  std::string get() {
    asked_.store(uptime_ms() | 1);
    esphome::LockGuard g(lock_);
    return text_;
  }

 private:
  esphome::Mutex lock_;
  std::string text_;
  std::atomic<uint32_t> asked_{0};
  uint32_t built_ = 0;   // loop task only
  bool idle_ = true;     // loop task only
};
inline FacePreview &face_preview() {
  static FacePreview f;
  return f;
}

#ifdef USE_WEBSERVER
/// GET /face on the clock's web server (same origin and login rules as the rest of it).
class FaceHandler : public AsyncWebHandler {
 public:
  bool canHandle(AsyncWebServerRequest *request) const override {
    if (request->method() != HTTP_GET)
      return false;
#ifdef USE_ESP32  // ESPHome's own web server (ESP-IDF)
    char url[AsyncWebServerRequest::URL_BUF_SIZE];
    return request->url_to(url) == "/face";
#else  // ESPAsyncWebServer (Arduino)
    return request->url() == "/face";
#endif
  }
  void handleRequest(AsyncWebServerRequest *request) override {
#ifdef USE_ESP32
    auto *res = request->beginResponse(200, "text/plain", face_preview().get());
#else
    auto *res = request->beginResponse(200, "text/plain", String(face_preview().get().c_str()));
#endif
    res->addHeader("Cache-Control", "no-store");
    request->send(res);
  }
};
inline void add_face_handler() {
  esphome::web_server_base::global_web_server_base->add_handler(new FaceHandler());   // NOLINT
}
#endif

// =============================================================== animations
//
// Animation (saved in the preset), when a digit changes:
//   Fade: digit LEDs ramp in/out (after colourise, on the colours).
//   Roll: the old digit moves up half a digit, the new one comes up from below (before
//         colourise, on the canvas): old -> old's lower half on top -> new's upper half
//         below -> new, a third of the time each.
// Fields marked `still` (scrolling text, blinking, milliseconds) and icons switch at once.

/// The glyph moved up by half a digit (its lower half on top). Segments a..g = bits 0..6.
inline uint8_t half_up(uint8_t g) {
  return (((g >> 6) & 1) << 0) | (((g >> 2) & 1) << 1) | (((g >> 4) & 1) << 5) | (((g >> 3) & 1) << 6);
}
/// The glyph moved down by half a digit (its upper half at the bottom).
inline uint8_t half_down(uint8_t g) {
  return (((g >> 0) & 1) << 6) | (((g >> 1) & 1) << 2) | (((g >> 5) & 1) << 4) | (((g >> 6) & 1) << 3);
}

/// Redraw one digit slot of the canvas with glyph `g`, in the paint the slot was drawn with.
/// LEDs lit by something else (drawn segments) are left alone.
inline void paint_slot(Canvas &cv, int slot, uint8_t g) {
  const int f = slot_field(slot), pos = slot - SLOT_START[f];
  const uint8_t paint = cv.slot_paint[slot] ? cv.slot_paint[slot] : field_paint(f);
  auto set = [paint](uint8_t &led, bool on) {
    if (on)
      led = paint;
    else if (led == paint)
      led = OFF;
  };
  for (int seg = 0; seg < 7; seg++) {
    const bool on = (g >> seg) & 1;
    if (f == F_BIG) {
      set(cv.a[BIG_DIGITS[pos][seg].first], on);
      set(cv.a[BIG_DIGITS[pos][seg].second], on);
    } else {
      set(cv.b[(f == F_DATE ? DATE_DIGITS[pos] : SMALL_DIGITS[pos])[seg]], on);
    }
  }
}


class Animator {
 public:
  /// Start of a frame: nothing animating yet.
  void begin() { this->busy_[0] = this->busy_[1] = false; }
  /// Chain 0 (A, big digits) or 1 (B, rows) is mid-animation: send it every frame.
  bool busy(int chain) const { return this->busy_[chain]; }

  /// Roll, on the canvas (before colourise).
  void roll(Canvas &cv, int anim, uint32_t length_ms, uint32_t now) {
    for (int s = 0; s < N_SLOTS; s++) {
      const uint8_t g = cv.glyph[s];
      if (!this->started_ || anim != ANIM_ROLL || ((cv.still >> slot_field(s)) & 1)) {
        this->to_[s] = g;  // follow along, so turning Roll on later doesn't animate everything
        this->rolling_[s] = false;
        continue;
      }
      if (g != this->to_[s]) {
        this->from_[s] = this->to_[s];
        this->to_[s] = g;
        this->since_[s] = now;
        this->rolling_[s] = true;
      }
      if (!this->rolling_[s])
        continue;
      const uint32_t age = now - this->since_[s];
      if (age >= length_ms) {
        this->rolling_[s] = false;
        continue;
      }
      if (age * 3 < length_ms)
        paint_slot(cv, s, half_up(this->from_[s]));
      else if (age * 3 < length_ms * 2)
        paint_slot(cv, s, half_down(g));
      this->busy_[slot_field(s) == F_BIG ? 0 : 1] = true;
    }
    this->started_ = true;
  }

  /// Fade, on the colours (after colourise). With another animation, LEDs switch at once.
  void fade(const Canvas &cv, Frame &fa, Frame &fb, int anim, uint32_t length_ms, uint32_t now) {
    init_fields();
    const uint32_t dt = now - this->last_ms_;
    this->last_ms_ = now;
    const float step = anim == ANIM_FADE ? (float) dt / (float) std::max<uint32_t>(length_ms, 1) : 1.0f;
    fade_chain_(cv.a, fa, FIELD_A, NA, this->lvl_a_, this->held_a_, cv.still, step, this->busy_[0]);
    fade_chain_(cv.b, fb, FIELD_B, NB, this->lvl_b_, this->held_b_, cv.still, step, this->busy_[1]);
  }

 protected:
  static void fade_chain_(const uint8_t *role, Frame &f, const uint8_t *field, int n, float *lvl, Color *held,
                          uint8_t still, float step, bool &busy) {
    for (int i = 0; i < n; i++) {
      const bool lit = role[i] != OFF;
      if (lit)
        held[i] = f[i];  // the colour it has (effects keep running while it fades in)
      float &l = lvl[i];
      if (step >= 1.0f || field[i] == NO_FIELD || ((still >> field[i]) & 1))
        l = lit ? 1.0f : 0.0f;
      else
        l = lit ? std::min(1.0f, l + step) : std::max(0.0f, l - step);
      if (l > 0.0f && l < 1.0f)
        busy = true;
      f[i] = l >= 1.0f ? held[i] : scaled(held[i], l * l);  // squared: looks even to the eye
    }
  }

  bool started_{false};
  bool busy_[2]{};
  uint8_t from_[N_SLOTS]{}, to_[N_SLOTS]{};
  uint32_t since_[N_SLOTS]{};
  bool rolling_[N_SLOTS]{};
  uint32_t last_ms_{0};
  float lvl_a_[NA]{}, lvl_b_[NB]{};
  Color held_a_[NA], held_b_[NB];
};

/// "On the hour": true for `length_ms` after the clock reaches hh:00. Counted in UTC hours, and
/// only when a new one starts: not at boot or first sync, not when a timezone change moves the
/// local hour, not twice when NTP steps the time back across hh:00.
class HourChime {
 public:
  bool active(uint32_t now, uint32_t length_ms) {
    struct tm t;
    int ms;
    bool dst;
    if (local_now(t, ms, dst)) {
      const uint32_t hour = utc_seconds() / 3600;
      if (hour > this->latest_) {
        if (this->latest_ != 0 && t.tm_min == 0) {
          this->start_ = now;
          this->on_ = true;
        }
        this->latest_ = hour;
      }
    }
    if (this->on_ && now - this->start_ >= length_ms)
      this->on_ = false;
    return this->on_;
  }

 protected:
  uint32_t latest_{0};  // latest UTC hour seen (0 = none yet)
  uint32_t start_{0};
  bool on_{false};
};

// =============================================================== sleep
//
// A daily window, "Sleep at" to "Wake at" (across midnight too), when the display goes dark
// or dims: the "While asleep" select. Worked out from the time every second, so a reboot in the
// window comes back asleep (a restart keeps the time; after a power cut, once it is synced). "Sleep now" and
// "Wake now" override the window until it next starts or ends. Only in Live mode; the settings
// themselves are never touched, so waking up is just drawing again. The ESP keeps running:
// the LEDs draw their idle current anyway (docs/07-display-architecture.md#sleep).

enum SleepShow : uint8_t { SLEEP_MESSAGES, SLEEP_DARK, SLEEP_DIMMED };  // = the "While asleep" select

class SleepWindow {
 public:
  void bind(esphome::switch_::Switch *enabled, esphome::datetime::TimeEntity *from,
            esphome::datetime::TimeEntity *to) {
    this->enabled_ = enabled;
    this->from_ = from;
    this->to_ = to;
  }

  /// Every second.
  void tick() {
    const bool window = this->in_window_();
    if (this->forced_ >= 0 && window != this->forced_window_) {
      this->forced_ = -1;  // the window started or ended (or its settings changed): follow it again
      ESP_LOGI("sleep", "Override ended");
    }
    this->set_(this->forced_ >= 0 ? this->forced_ == 1 : window, window ? "sleep window" : "outside the window");
  }

  /// "Sleep now" / "Wake now": until the window next starts or ends. With the schedule off,
  /// "Sleep now" lasts until "Wake now" (or a reboot).
  void force(bool asleep) {
    this->forced_ = asleep ? 1 : 0;
    this->forced_window_ = this->in_window_();
    this->set_(asleep, asleep ? "Sleep now" : "Wake now");
  }

  bool asleep() const { return this->asleep_; }

 protected:
  bool in_window_() const {
    if (this->enabled_ == nullptr || !this->enabled_->state || !this->from_->has_state() || !this->to_->has_state())
      return false;
    struct tm t;
    int ms;
    bool dst;
    if (!local_now(t, ms, dst))
      return false;  // no time yet: awake
    const int now = t.tm_hour * 60 + t.tm_min;
    const int a = this->from_->hour * 60 + this->from_->minute, b = this->to_->hour * 60 + this->to_->minute;
    if (a == b)
      return false;  // an empty window
    return a < b ? now >= a && now < b : now >= a || now < b;
  }
  void set_(bool asleep, const char *why) {
    if (asleep == this->asleep_)
      return;
    this->asleep_ = asleep;
    ESP_LOGI("sleep", "%s (%s)", asleep ? "Asleep" : "Awake", why);
  }

  esphome::switch_::Switch *enabled_{nullptr};
  esphome::datetime::TimeEntity *from_{nullptr}, *to_{nullptr};
  bool asleep_{false};
  int8_t forced_{-1};          // -1 = follow the window, else 0 awake / 1 asleep
  bool forced_window_{false};  // the window when the override began
};
inline SleepWindow &sleep_window() {
  static SleepWindow s;
  return s;
}

// =============================================================== presets
//
// Like WLED: the entities hold the live settings; a preset is a saved copy of them.
// Loading one sets the entities; changing any setting it covers makes the Preset select
// show "Custom" until it is saved (over the preset, or under a new name).
// Every preset sets the layout (areas, colon, icons) and the behaviour (animation,
// alternate view, on the hour). Optionally (flags) also colours + effect, brightness, and
// the custom text (saved automatically when an area shows it). A daily schedule can load
// presets at set times.
// Storage, ESP32: one NVS entry per slot via ESPHome's preferences (saving a preset writes
// only that slot), plus one small entry for the active preset and the schedule.
// Storage, ESP8266: ESPHome's saved settings there are 512 bytes in all, far too small, so the
// presets, the active preset, the schedule, the live settings presets cover and the NTP server
// go into two flash sectors of our own (FlashPair, below), and those entities aren't restored
// by ESPHome. What is stored where, on both boards: docs/09-saved-settings.md.
//
// Thread safety: the web server reads select options from its own task. The option tables
// therefore live as long as the store and are only ever repointed, never freed.

constexpr int MAX_PRESETS = 16;
constexpr int PRESET_NAME_LEN = 47;  // bytes (accented letters take 2) = max_length of "Preset name"
constexpr int PRESET_TEXT_LEN = 40;  // bytes = max_length of "Custom text"
constexpr int N_SCHEDULE = 8;        // schedule entries ("Off" = an empty one)
constexpr int N_SCHEDULE_META = 4;   // of those, kept in Meta (entries 1-4: its size is stored, keep it)
constexpr int NTP_LEN = 63;          // bytes = max_length of "NTP server"
constexpr uint8_t PRESET_FORMAT = 2;
// PF_ACCENT2: `accent2` holds a colour (presets saved before it existed have 0 there and leave
// Accent colour 2 alone). Set with PF_LOOK.
enum PresetFlag : uint8_t { PF_LOOK = 1, PF_BRIGHTNESS = 2, PF_TEXT = 4, PF_ACCENT2 = 8 };
// PresetData.look_bits. LB_ALT_DISPLAY: areas showing their alternate view take the Display
// colour + effect ("Area colour in alternate view" off).
enum LookBit : uint8_t { LB_ALT_DISPLAY = 1 };
static const char *const CUSTOM = "Custom";
static const char *const OFF_OPTION = "Off";  // schedule entry that loads nothing

/// One saved screen, stored byte for byte (bytes only: no padding, field order is stable).
/// New settings go into `spare`, where 0 must mean "as before", so saved presets stay valid.
struct PresetData {
  uint8_t format;                    // PRESET_FORMAT; 0 = empty slot
  char name[PRESET_NAME_LEN + 1];
  uint8_t flags;                     // PresetFlag
  // layout: always
  uint8_t big, date, small, colon, dst_icon, weekday;
  // PF_LOOK
  uint8_t effect, speed;
  uint8_t icon_colour;               // AreaColour (once the "accent on icons" switch: 0/1 mean the same)
  uint8_t main[3];                   // Display colour, normalised (brightest channel 255)...
  uint8_t main_cb;                   // ...times its colour brightness (Home Assistant sets it for dark colours)
  uint8_t accent[3];
  // PF_BRIGHTNESS
  uint8_t brightness;                // 1..255
  // PF_TEXT
  char text[PRESET_TEXT_LEN + 1];
  // behaviour: always
  uint8_t anim;                      // Animation
  uint8_t anim_10ms;                 // animation time in 10 ms
  uint8_t alt_big, alt_date, alt_small;  // ALT_SAME or content + 1
  uint8_t alt_every, alt_for;        // seconds
  uint8_t hourly;                    // Hourly
  // added later, in what were spare bytes (0 = as before)
  uint8_t area_colours;              // PF_LOOK: 2 bits each, big / date / small / drawn (AreaColour; drawn XOR 1)
  uint8_t icon_modes;                // always: 2 bits each, PM / °C°F / M+D (IconMode)
  uint8_t draw[DRAW_BYTES];          // always: drawn segments (Drawing)
  uint8_t icon_digits[3];            // PF_LOOK: icons in their area's colour, bit per ICONS entry (icon_mask)
  uint8_t ms_style;                  // always: Millis
  uint8_t accent2[3];                // PF_LOOK + PF_ACCENT2: Accent colour 2
  uint8_t look_bits;                 // PF_LOOK: LB_* (0 = as before it existed)
  uint8_t spare[7];
};
static_assert(sizeof(PresetData) == 148, "PresetData is stored in flash: add fields only through `spare`");

constexpr uint8_t DEFAULT_ANIM_10MS = 45, DEFAULT_ALT_EVERY = 30, DEFAULT_ALT_FOR = 5;

/// Fill in what 0 means for fields that can't be 0 (and future fields added from `spare`).
inline void normalise(PresetData &p) {
  if (p.anim_10ms == 0)
    p.anim_10ms = DEFAULT_ANIM_10MS;
  if (p.alt_every == 0)
    p.alt_every = DEFAULT_ALT_EVERY;
  if (p.alt_for == 0)
    p.alt_for = DEFAULT_ALT_FOR;
  if (p.main_cb == 0)
    p.main_cb = 255;
  if (p.brightness == 0)
    p.brightness = 1;
}

inline bool shows_text(const PresetData &p) {
  return p.big == BIG_TEXT || p.date == DATE_TEXT || p.small == SMALL_TEXT;
}

inline void copy_name(char *dst, size_t size, const std::string &src) {
  snprintf(dst, size, "%s", src.c_str());
}

inline PresetData layout_preset(const char *name, uint8_t big, uint8_t date, uint8_t small, bool weekday,
                                uint8_t colon = COLON_BLINK, uint8_t dst_icon = DSTICON_SYNCED) {
  PresetData p{};
  p.format = PRESET_FORMAT;
  copy_name(p.name, sizeof(p.name), name);
  p.big = big;
  p.date = date;
  p.small = small;
  p.weekday = weekday;
  p.colon = colon;
  p.dst_icon = dst_icon;
  p.speed = 4;
  normalise(p);
  return p;
}

/// The built-in presets: the old fixed screens, plus Night. They set the layout (areas,
/// weekday LEDs, colon blinking, DST icon on when synced) and no animations; only Night
/// also sets colours and brightness.
inline std::vector<PresetData> default_presets() {
  std::vector<PresetData> v = {
      layout_preset("Clock", BIG_TIME, DATE_DATE, SMALL_SECONDS, true),
      layout_preset("Clock + temperature", BIG_TIME, DATE_DATE, SMALL_TEMP, true),
      layout_preset("Precise", BIG_TIME, DATE_MILLIS, SMALL_SECONDS, true),
      layout_preset("Seconds", BIG_MMSS, DATE_DATE, SMALL_TEMP, true),
      layout_preset("Minimal", BIG_TIME, DATE_OFF, SMALL_OFF, false),
      layout_preset("Countdown", BIG_COUNTDOWN, DATE_DATE, SMALL_SECONDS, true),
  };
  // Night: time only, steady colon, dim red.
  PresetData night = layout_preset("Night", BIG_TIME, DATE_OFF, SMALL_OFF, false, COLON_ON, DSTICON_OFF);
  night.flags = PF_LOOK | PF_BRIGHTNESS;
  night.effect = E_SOLID;
  night.main[0] = night.accent[0] = 255;
  night.brightness = 20;  // ~8 %
  v.push_back(night);
  return v;
}

/// The entities a preset reads and sets; bound once at boot (on_boot in common/ledclock-common.yaml).
struct Controls {
  esphome::select::Select *preset{}, *big{}, *date{}, *small{}, *colon{}, *dst_icon{}, *effect{};
  esphome::select::Select *anim{}, *alt_big{}, *alt_date{}, *alt_small{}, *hourly{};
  esphome::select::Select *big_colour{}, *date_colour{}, *small_colour{}, *draw_colour{};
  esphome::select::Select *pm_icon{}, *unit_icons{}, *md_icons{}, *icon_colour{}, *ms_style{};
  esphome::switch_::Switch *weekday{}, *with_look{}, *with_brightness{}, *alt_colour{};
  esphome::number::Number *speed{}, *anim_ms{}, *alt_every{}, *alt_for{};
  esphome::light::LightState *display{}, *accent{}, *accent2{};
  esphome::text::Text *text{}, *name{}, *draw{}, *icon_digits{};
  esphome::text::Text *ntp{};  // the NTP server: kept by PresetStore on the ESP8266 (no room in ESPHome's store)
  esphome::text_sensor::TextSensor *status{};
  esphome::select::Select *sched_preset[N_SCHEDULE]{};
  esphome::datetime::TimeEntity *sched_time[N_SCHEDULE]{};
};
inline Controls &controls() {
  static Controls c;
  return c;
}

inline uint8_t to_u8(float v) { return (uint8_t) lroundf(std::min(1.0f, std::max(0.0f, v)) * 255.0f); }
inline uint8_t num_u8(esphome::number::Number *n, float scale = 1.0f) {
  return (uint8_t) std::min(255L, std::max(0L, lroundf(n->state / scale)));
}
inline uint8_t index_of(esphome::select::Select *s) { return (uint8_t) s->active_index().value_or(0); }

/// The live settings, as a preset with every part included.
inline PresetData capture() {
  const Controls &c = controls();
  PresetData p{};
  p.format = PRESET_FORMAT;
  p.big = index_of(c.big);
  p.date = index_of(c.date);
  p.small = index_of(c.small);
  p.colon = index_of(c.colon);
  p.dst_icon = index_of(c.dst_icon);
  p.weekday = c.weekday->state;
  p.effect = index_of(c.effect);
  p.speed = num_u8(c.speed);
  p.icon_colour = index_of(c.icon_colour);
  p.anim = index_of(c.anim);
  p.anim_10ms = num_u8(c.anim_ms, 10.0f);
  p.alt_big = index_of(c.alt_big);
  p.alt_date = index_of(c.alt_date);
  p.alt_small = index_of(c.alt_small);
  p.alt_every = num_u8(c.alt_every);
  p.alt_for = num_u8(c.alt_for);
  p.hourly = index_of(c.hourly);
  // Drawn colour stored XOR 1, so 0 (presets saved before it existed) = Accent, the default
  p.area_colours = (uint8_t) (index_of(c.big_colour) | index_of(c.date_colour) << 2 | index_of(c.small_colour) << 4 |
                              (index_of(c.draw_colour) ^ 1) << 6);
  p.icon_modes = (uint8_t) (index_of(c.pm_icon) | index_of(c.unit_icons) << 2 | index_of(c.md_icons) << 4);
  p.look_bits = c.alt_colour->state ? 0 : LB_ALT_DISPLAY;
  memcpy(p.draw, Drawing::from_hex(c.draw->state).bits, DRAW_BYTES);
  const uint32_t icons = icon_mask(c.icon_digits->state);
  for (int b = 0; b < 3; b++)
    p.icon_digits[b] = (uint8_t) (icons >> (8 * b));
  p.ms_style = index_of(c.ms_style);
  // remote_values = where the light is going (not mid-transition)
  const auto &dv = c.display->remote_values;
  p.main[0] = to_u8(dv.get_red());
  p.main[1] = to_u8(dv.get_green());
  p.main[2] = to_u8(dv.get_blue());
  p.main_cb = to_u8(dv.get_color_brightness());
  p.brightness = to_u8(dv.get_brightness());  // 0 when switched off by brightness: normalise() makes it 1
  const auto &av = c.accent->remote_values;
  p.accent[0] = to_u8(av.get_red());
  p.accent[1] = to_u8(av.get_green());
  p.accent[2] = to_u8(av.get_blue());
  const auto &a2 = c.accent2->remote_values;
  p.accent2[0] = to_u8(a2.get_red());
  p.accent2[1] = to_u8(a2.get_green());
  p.accent2[2] = to_u8(a2.get_blue());
  copy_name(p.text, sizeof(p.text), c.text->state);
  normalise(p);
  return p;
}

/// Do the live settings still match everything preset `p` sets?
inline bool matches(const PresetData &p, const PresetData &live) {
  if (p.big != live.big || p.date != live.date || p.small != live.small || p.colon != live.colon ||
      p.dst_icon != live.dst_icon || p.weekday != live.weekday)
    return false;
  if (p.anim != live.anim || p.anim_10ms != live.anim_10ms || p.alt_big != live.alt_big ||
      p.alt_date != live.alt_date || p.alt_small != live.alt_small || p.alt_every != live.alt_every ||
      p.alt_for != live.alt_for || p.hourly != live.hourly || p.icon_modes != live.icon_modes ||
      memcmp(p.draw, live.draw, DRAW_BYTES) != 0 || p.ms_style != live.ms_style)
    return false;
  if ((p.flags & PF_LOOK) &&
      (p.effect != live.effect || p.speed != live.speed || p.icon_colour != live.icon_colour ||
       memcmp(p.main, live.main, 3) != 0 || p.main_cb != live.main_cb || memcmp(p.accent, live.accent, 3) != 0 ||
       p.area_colours != live.area_colours || memcmp(p.icon_digits, live.icon_digits, 3) != 0 ||
       p.look_bits != live.look_bits))
    return false;
  if ((p.flags & PF_LOOK) && (p.flags & PF_ACCENT2) && memcmp(p.accent2, live.accent2, 3) != 0)
    return false;
  if ((p.flags & PF_BRIGHTNESS) && p.brightness != live.brightness)
    return false;
  if ((p.flags & PF_TEXT) && strcmp(p.text, live.text) != 0)
    return false;
  return true;
}

/// Set the entities to preset `p` (the light on/off state is left alone). `live`: the stored
/// live settings (ESP8266, at boot): everything but the lights (ESPHome restores those), the
/// "Preset includes" switches and the preset name.
inline void apply(const PresetData &p, bool live = false) {
  const Controls &c = controls();
  c.big->make_call().set_index(p.big).perform();
  c.date->make_call().set_index(p.date).perform();
  c.small->make_call().set_index(p.small).perform();
  c.colon->make_call().set_index(p.colon).perform();
  c.dst_icon->make_call().set_index(p.dst_icon).perform();
  p.weekday ? c.weekday->turn_on() : c.weekday->turn_off();
  c.anim->make_call().set_index(p.anim).perform();
  c.anim_ms->make_call().set_value(p.anim_10ms * 10.0f).perform();
  c.alt_big->make_call().set_index(p.alt_big).perform();
  c.alt_date->make_call().set_index(p.alt_date).perform();
  c.alt_small->make_call().set_index(p.alt_small).perform();
  c.alt_every->make_call().set_value(p.alt_every).perform();
  c.alt_for->make_call().set_value(p.alt_for).perform();
  c.hourly->make_call().set_index(p.hourly).perform();
  c.pm_icon->make_call().set_index(p.icon_modes & 3).perform();
  c.unit_icons->make_call().set_index((p.icon_modes >> 2) & 3).perform();
  c.md_icons->make_call().set_index((p.icon_modes >> 4) & 3).perform();
  Drawing d;
  memcpy(d.bits, p.draw, DRAW_BYTES);
  c.draw->make_call().set_value(d.to_hex()).perform();
  c.ms_style->make_call().set_index(p.ms_style).perform();
  if (p.flags & PF_LOOK) {
    c.big_colour->make_call().set_index(p.area_colours & 3).perform();
    c.date_colour->make_call().set_index((p.area_colours >> 2) & 3).perform();
    c.small_colour->make_call().set_index((p.area_colours >> 4) & 3).perform();
    c.draw_colour->make_call().set_index(((p.area_colours >> 6) & 3) ^ 1).perform();
    (p.look_bits & LB_ALT_DISPLAY) ? c.alt_colour->turn_off() : c.alt_colour->turn_on();
    c.effect->make_call().set_index(p.effect).perform();
    c.speed->make_call().set_value(p.speed).perform();
    c.icon_colour->make_call().set_index(std::min<uint8_t>(p.icon_colour, AC_ACCENT2)).perform();
    c.icon_digits->make_call()
        .set_value(icon_names(p.icon_digits[0] | p.icon_digits[1] << 8 | (uint32_t) p.icon_digits[2] << 16))
        .perform();
    if (!live)
      c.accent->make_call().set_rgb(p.accent[0] / 255.0f, p.accent[1] / 255.0f, p.accent[2] / 255.0f).perform();
    // Also from the live settings: on the ESP8266 ESPHome doesn't keep this light (no room), they do
    if (p.flags & PF_ACCENT2)
      c.accent2->make_call().set_rgb(p.accent2[0] / 255.0f, p.accent2[1] / 255.0f, p.accent2[2] / 255.0f).perform();
  }
  if (p.flags & PF_TEXT)
    c.text->make_call().set_value(p.text).perform();
  if (live)
    return;
  if (p.flags & (PF_LOOK | PF_BRIGHTNESS)) {
    auto call = c.display->make_call();
    if (p.flags & PF_LOOK) {
      call.set_rgb(p.main[0] / 255.0f, p.main[1] / 255.0f, p.main[2] / 255.0f);
      call.set_color_brightness(p.main_cb / 255.0f);
    }
    if (p.flags & PF_BRIGHTNESS)
      call.set_brightness(p.brightness / 255.0f);
    call.perform();
  }
  // What it includes, so Save keeps that
  (p.flags & PF_LOOK) ? c.with_look->turn_on() : c.with_look->turn_off();
  (p.flags & PF_BRIGHTNESS) ? c.with_brightness->turn_on() : c.with_brightness->turn_off();
  c.name->make_call().set_value(p.name).perform();
}

#ifdef USE_ESP8266
/// The live settings as stored on the ESP8266: what a preset with colours and text holds, minus
/// the Display and Accent lights (ESPHome restores those; leaving them out spares the flash on
/// every dimming). Accent colour 2 stays in: ESPHome doesn't keep it there (docs/09).
inline PresetData live_record() {
  PresetData p = capture();
  p.flags = PF_LOOK | PF_TEXT | PF_ACCENT2;
  memset(p.main, 0, sizeof(p.main));
  memset(p.accent, 0, sizeof(p.accent));
  p.main_cb = p.brightness = 0;
  return p;
}

/// ESP8266: two flash sectors, written alternately; the newest intact one counts, so a power
/// cut while writing loses at most that change. Each holds a header (written last), then the
/// parts. Where: 1 MB into the flash, past the largest firmware the ESP8266 can run (1 MB) and
/// below where an OTA update is staged (the 1 MB just under the filesystem area, which the D1
/// mini's 4 MB layout leaves empty: it starts at 0x3FB000, with ESPHome's own saved settings,
/// RF calibration and Wi-Fi data above it). A smaller layout: nothing is stored (logged).
/// Changing the parts' sizes makes old contents invalid (they are checked): load the old layout
/// too (PresetStore::flash_load_ does, for the first layout).
class FlashPair {
 public:
  struct Part {
    void *data;     // 4-byte aligned
    uint32_t size;  // a multiple of 4
  };
  static constexpr uint32_t SECTOR = 0x1000, BASE = 0x100000, MAX_FIRMWARE = 0x100000;
  static constexpr uint32_t MAGIC = 0x3150434C;  // "LCP1"

  /// Is there room between the firmware and the OTA staging area?
  static bool usable() {
    const uint32_t fs_start = (uint32_t) (uintptr_t) &_FS_start - 0x40200000u;
    return fs_start >= BASE + 2 * SECTOR + MAX_FIRMWARE;
  }
  /// Read the newest intact copy into the parts; false = none (the parts then hold garbage).
  bool load(const Part *parts, int n) {
    if (!usable())
      return false;
    Header h[2];
    bool ok[2];
    for (int k = 0; k < 2; k++) {
      ok[k] = spi_flash_read(addr_(k), reinterpret_cast<uint32_t *>(&h[k]), sizeof(Header)) == SPI_FLASH_RESULT_OK &&
              h[k].magic == MAGIC && h[k].size == total_(parts, n);
    }
    const int newest = ok[0] && ok[1] ? ((int32_t) (h[1].seq - h[0].seq) > 0 ? 1 : 0) : (ok[1] ? 1 : 0);
    for (int k : {newest, 1 - newest}) {
      if (!ok[k])
        continue;
      uint32_t at = addr_(k) + sizeof(Header);
      bool read = true;
      for (int i = 0; i < n && read; i++) {
        read = spi_flash_read(at, static_cast<uint32_t *>(parts[i].data), parts[i].size) == SPI_FLASH_RESULT_OK;
        at += parts[i].size;
      }
      if (read && checksum_(parts, n) == h[k].sum) {
        this->seq_ = h[k].seq;
        this->next_ = 1 - k;
        return true;
      }
    }
    return false;
  }
  /// Write the parts over the older copy.
  bool save(const Part *parts, int n) {
    if (!usable())
      return false;
    const uint32_t a = addr_(this->next_);
    Header h{MAGIC, this->seq_ + 1, checksum_(parts, n), total_(parts, n)};
    if (spi_flash_erase_sector(a / SECTOR) != SPI_FLASH_RESULT_OK)
      return false;
    uint32_t at = a + sizeof(Header);
    for (int i = 0; i < n; i++) {
      if (spi_flash_write(at, static_cast<uint32_t *>(parts[i].data), parts[i].size) != SPI_FLASH_RESULT_OK)
        return false;
      at += parts[i].size;
    }
    if (spi_flash_write(a, reinterpret_cast<uint32_t *>(&h), sizeof(h)) != SPI_FLASH_RESULT_OK)
      return false;
    this->seq_ = h.seq;
    this->next_ ^= 1;
    return true;
  }

 protected:
  struct Header {
    uint32_t magic, seq, sum, size;
  };
  static uint32_t addr_(int k) { return BASE + (uint32_t) k * SECTOR; }
  static uint32_t total_(const Part *parts, int n) {
    uint32_t t = 0;
    for (int i = 0; i < n; i++)
      t += parts[i].size;
    return t;
  }
  static uint32_t checksum_(const Part *parts, int n) {  // FNV-1a
    uint32_t h = 2166136261u;
    for (int i = 0; i < n; i++)
      for (uint32_t j = 0; j < parts[i].size; j++)
        h = (h ^ static_cast<const uint8_t *>(parts[i].data)[j]) * 16777619u;
    return h;
  }
  uint32_t seq_{0};
  int next_{0};
};
#endif

/// ESP8266: how much of ESPHome's own flash store for saved settings is taken (on_boot logs
/// it). A setting that no longer fits is silently not saved.
inline void log_saved_settings() {
#ifdef USE_ESP8266
  const unsigned used = esphome::esp8266::get_preferences()->current_flash_offset;
  if (used + 8 > ESP8266_PREFERENCES_FLASH_WORDS)
    ESP_LOGW("preset", "ESPHome's saved settings: %u of %u flash words, nearly full", used,
             (unsigned) ESP8266_PREFERENCES_FLASH_WORDS);
  else
    ESP_LOGI("preset", "ESPHome's saved settings: %u of %u flash words", used, (unsigned) ESP8266_PREFERENCES_FLASH_WORDS);
#endif
}

/// The preset slots, the Preset and schedule selects' options, the active preset, the schedule.
class PresetStore {
 public:
  void setup() {
#ifdef USE_ESP8266
    if (!FlashPair::usable())
      ESP_LOGE("preset", "No room for presets in this flash layout (needs 4 MB): they last until a reboot");
    const bool loaded = this->flash_load_();
    for (int i = 0; i < MAX_PRESETS; i++) {
      if (!loaded || this->slot_[i].format != PRESET_FORMAT)
        this->slot_[i] = PresetData{};
      this->slot_[i].name[PRESET_NAME_LEN] = this->slot_[i].text[PRESET_TEXT_LEN] = '\0';
      if (this->used(i))
        normalise(this->slot_[i]);
    }
    this->ntp_[NTP_LEN] = '\0';
    if (loaded && this->ntp_[0] != '\0')
      controls().ntp->make_call().set_value(this->ntp_).perform();  // on_boot applies it, after this
    this->live_ok_ = loaded && this->live_.format == PRESET_FORMAT;
    if (!this->live_ok_)
      this->live_ = PresetData{};  // none yet: check() stores the live settings a few seconds after boot
    if (this->live_ok_) {
      this->live_.text[PRESET_TEXT_LEN] = '\0';
      apply(this->live_, true);  // the settings from before the reboot
    }
    if (!loaded || !this->meta_.seeded) {
#else
    // Format 1 (one day of development, 24-byte names) used "ledclock_presets"; not migrated.
    const uint32_t base = esphome::fnv1_hash("ledclock_presets_v2");
    for (int i = 0; i < MAX_PRESETS; i++) {
      this->pref_[i] = esphome::global_preferences->make_preference<PresetData>(base + i);
      if (!this->pref_[i].load(&this->slot_[i]) || this->slot_[i].format != PRESET_FORMAT)
        this->slot_[i] = PresetData{};
      this->slot_[i].name[PRESET_NAME_LEN] = this->slot_[i].text[PRESET_TEXT_LEN] = '\0';
      if (this->used(i))
        normalise(this->slot_[i]);
    }
    this->pref_meta_ = esphome::global_preferences->make_preference<Meta>(base - 1);
    this->pref_more_ = esphome::global_preferences->make_preference<SchedMore>(base - 2);
    if (!this->pref_more_.load(&this->more_))
      memset(this->more_.sched, -1, sizeof(this->more_.sched));  // none yet: entries 5-8 off
    if (!this->pref_meta_.load(&this->meta_) || !this->meta_.seeded) {
#endif
      // First boot: the built-in presets, once (deleting them all later sticks)
      this->meta_ = Meta{};
      memset(this->meta_.sched, -1, sizeof(this->meta_.sched));
      memset(this->more_.sched, -1, sizeof(this->more_.sched));
      this->meta_.seeded = 1;
      this->restore_defaults(false);
      this->meta_.active = 0;
      this->save_meta_(true);
    }
    for (int k = 0; k < N_SCHEDULE; k++)
      if (!this->used(this->sched_(k)))
        this->sched_(k) = -1;
    if (!this->used(this->meta_.active))
      this->meta_.active = -1;
    this->rebuild_options();
    // Live settings restored from before the reboot: show the active preset only if they match it
    const int active = this->meta_.active;
    this->show(active >= 0 && matches(this->slot_[active], capture()) ? active : -1);
    if (active >= 0)
      controls().name->make_call().set_value(this->slot_[active].name).perform();
    ESP_LOGI("preset", "%d presets, active: %s", this->count(), active >= 0 ? this->slot_[active].name : "none");
  }

  /// Preset select changed to option `index` (by the user, Home Assistant or the schedule).
  /// Returns the name of the preset it loaded, or nullptr (our own update, or "Custom").
  const char *on_select(size_t index) {
    if (this->quiet_)
      return nullptr;
    if (index >= this->order_.size()) {
      this->shown_ = -1;  // "Custom": nothing to load
      return nullptr;
    }
    const int slot = this->order_[index];
    this->shown_ = slot;
    this->set_active_(slot);
    apply(this->slot_[slot]);
    this->status_(std::string("Loaded ") + this->slot_[slot].name);
    return this->slot_[slot].name;
  }

  /// Load preset `slot` through the select, as if picked there.
  void load(int slot) {
    for (size_t k = 0; k < this->order_.size(); k++)
      if (this->order_[k] == slot)
        controls().preset->make_call().set_index(k).perform();
  }

  // ---- schedule: entry k loads a preset at a time of day (daily)

  /// Schedule entry k's preset select changed to option `index` (0 = Off).
  void on_schedule_select(int k, size_t index) {
    if (this->quiet_ || k < 0 || k >= N_SCHEDULE)
      return;
    this->sched_(k) = index >= 1 && index <= this->order_.size() ? this->order_[index - 1] : -1;
    this->save_meta_(false);
  }

  /// Every second: entries whose time is this minute load their preset (once per minute).
  void tick_schedule() {
    struct tm t;
    int ms;
    bool dst;
    if (!local_now(t, ms, dst))
      return;  // no time yet
    // Once per new UTC minute: a time stepped back by NTP doesn't load a preset twice.
    // (The repeated hour of the autumn DST change can still match an entry at 02:xx twice.)
    const uint32_t minute = utc_seconds() / 60;
    if (minute <= this->latest_minute_)
      return;
    this->latest_minute_ = minute;
    for (int k = 0; k < N_SCHEDULE; k++) {
      const auto *te = controls().sched_time[k];
      const int slot = this->sched_(k);
      if (this->used(slot) && te->has_state() && te->hour == t.tm_hour && te->minute == t.tm_min) {
        ESP_LOGI("preset", "Schedule %d: %02d:%02d, loading %s", k + 1, t.tm_hour, t.tm_min, this->slot_[slot].name);
        this->load(slot);
      }
    }
  }

  /// Every second: a setting changed away from the active preset -> show "Custom".
  void check() {
    if (this->shown_ >= 0 && !matches(this->slot_[this->shown_], capture()))
      this->show(-1);
#ifdef USE_ESP8266
    // The live settings: stored 5 s after the last change (at most a minute late), to spare the flash
    const uint32_t now = uptime_ms();
    const PresetData live = live_record();
    if (!this->live_ok_ || memcmp(&live, &this->live_, sizeof(live)) != 0) {
      this->live_ = live;
      this->live_ok_ = true;
      this->mark_dirty_(now);
    }
    const std::string &ntp = controls().ntp->state;
    if (ntp.size() <= NTP_LEN && ntp != this->ntp_) {
      copy_name(this->ntp_, sizeof(this->ntp_), ntp);
      this->mark_dirty_(now);
    }
    if (this->dirty_ && (now - this->dirty_last_ >= 5000 || now - this->dirty_first_ >= 60000))
      this->commit_();
#endif
  }

  /// Save the live settings as `name`: over the preset with that name, else into a free slot.
  void save(std::string name) {
    name = trimmed_(name);
    if (name.empty())
      name = this->meta_.active >= 0 ? this->slot_[this->meta_.active].name : "Preset";
    if (!this->valid_name_(name))
      return;
    int slot = this->find(name);
    if (slot < 0)
      slot = this->free_slot_();
    if (slot < 0) {
      this->status_("Not saved: all " + std::to_string(MAX_PRESETS) + " presets used (delete one)");
      return;
    }
    const Controls &c = controls();
    PresetData p = capture();
    copy_name(p.name, sizeof(p.name), name);
    p.flags = (c.with_look->state ? PF_LOOK | PF_ACCENT2 : 0) | (c.with_brightness->state ? PF_BRIGHTNESS : 0) |
              (shows_text(p) ? PF_TEXT : 0);
    const bool existed = this->used(slot);
    this->set_active_(slot);  // before write_(): its sync() stores both
    this->write_(slot, p);
    this->rebuild_options();
    this->show(slot);
    c.name->make_call().set_value(p.name).perform();
    this->status_(std::string(existed ? "Saved over " : "Saved new preset ") + p.name);
  }

  /// Rename the active preset to `name`.
  void rename(std::string name) {
    name = trimmed_(name);
    const int slot = this->meta_.active;
    if (slot < 0) {
      this->status_("Not renamed: no preset loaded");
      return;
    }
    const std::string old = this->slot_[slot].name;
    if (name == old) {
      this->status_("Not renamed: type the new name first");
      return;
    }
    if (!this->valid_name_(name))
      return;
    if (this->find(name) >= 0) {
      this->status_("Not renamed: " + name + " already exists");
      return;
    }
    PresetData p = this->slot_[slot];
    copy_name(p.name, sizeof(p.name), name);
    this->write_(slot, p);
    this->rebuild_options();
    this->show(this->shown_);
    this->status_("Renamed " + old + " to " + name);
  }

  /// Delete the preset called `name`.
  void erase(std::string name) {
    name = trimmed_(name);
    const int slot = this->find(name);
    if (slot < 0) {
      this->status_("Not deleted: no preset called " + name);
      return;
    }
    for (int k = 0; k < N_SCHEDULE; k++)  // schedule entries that loaded it: off
      if (this->sched_(k) == slot)
        this->sched_(k) = -1;
    if (this->meta_.active == slot)
      this->meta_.active = -1;
    this->save_meta_(false);
    this->write_(slot, PresetData{});  // syncs both
    const int shown = this->shown_ == slot ? -1 : this->shown_;
    this->rebuild_options();
    this->show(shown);
    this->status_("Deleted " + name);
  }

  /// Put the built-in presets back (over presets with the same name); others are kept.
  void restore_defaults(bool report = true) {
    int done = 0;
    std::string skipped;
    this->batch_ = true;  // ESP8266: one flash write for all of them
    for (const auto &d : default_presets()) {
      int slot = this->find(d.name);
      if (slot < 0)
        slot = this->free_slot_();
      if (slot < 0) {
        skipped += std::string(skipped.empty() ? "" : ", ") + d.name;
        continue;
      }
      this->write_(slot, d);
      done++;
    }
    this->batch_ = false;
#ifdef USE_ESP8266
    this->commit_();
#endif
    if (!report)
      return;
    this->rebuild_options();
    this->show(this->shown_ >= 0 && matches(this->slot_[this->shown_], capture()) ? this->shown_ : -1);
    this->status_("Restored " + std::to_string(done) + " built-in presets" +
                  (skipped.empty() ? "" : "; no free slot for " + skipped));
  }

  bool used(int i) const { return i >= 0 && i < MAX_PRESETS && this->slot_[i].format == PRESET_FORMAT; }
  int count() const {
    int n = 0;
    for (int i = 0; i < MAX_PRESETS; i++)
      n += this->used(i);
    return n;
  }
  int find(const std::string &name) const {
    for (int i = 0; i < MAX_PRESETS; i++)
      if (this->used(i) && name == this->slot_[i].name)
        return i;
    return -1;
  }

  /// Options: Preset = used slots in slot order, then "Custom"; schedule = "Off", then the
  /// same presets. The selects keep an index, so every select is re-shown afterwards.
  void rebuild_options() {
    this->order_.clear();
    for (int i = 0; i < MAX_PRESETS; i++)
      if (this->used(i))
        this->order_.push_back(i);
    const size_t n = this->order_.size();
    // Unused entries stay valid strings too (see thread safety above)
    for (int i = 0; i <= MAX_PRESETS; i++) {
      this->preset_opts_[i] = i < (int) n ? this->slot_[this->order_[i]].name : CUSTOM;
      this->sched_opts_[i] = i >= 1 && i <= (int) n ? this->slot_[this->order_[i - 1]].name : OFF_OPTION;
    }
    controls().preset->traits.set_options_static(this->preset_opts_, n + 1);
    for (int k = 0; k < N_SCHEDULE; k++) {
      auto *sel = controls().sched_preset[k];
      sel->traits.set_options_static(this->sched_opts_, n + 1);
      size_t index = 0;
      for (size_t j = 0; j < n; j++)
        if (this->order_[j] == this->sched_(k))
          index = j + 1;
      this->quiet_ = true;
      sel->publish_state(index);
      this->quiet_ = false;
    }
  }

  /// Show preset `slot` on the select (-1 = Custom) without loading it.
  void show(int slot) {
    size_t index = this->order_.size();  // Custom
    for (size_t k = 0; k < this->order_.size(); k++)
      if (this->order_[k] == slot)
        index = k;
    this->shown_ = index < this->order_.size() ? slot : -1;
    this->quiet_ = true;
    controls().preset->publish_state(index);
    this->quiet_ = false;
  }

 protected:
  struct Meta {
    uint8_t seeded;             // built-ins written (first boot done)
    int8_t active;              // last loaded/saved preset (what Save and Rename act on), -1 = none
    int8_t sched[N_SCHEDULE_META];  // preset slot schedule entries 1-4 load, -1 = off
  };
  /// Schedule entries 5-8 (added later, stored on their own so Meta keeps its size)
  struct SchedMore {
    int8_t sched[N_SCHEDULE - N_SCHEDULE_META];
  };
  /// The preset slot schedule entry k loads (-1 = off), wherever it is stored.
  int8_t &sched_(int k) { return k < N_SCHEDULE_META ? this->meta_.sched[k] : this->more_.sched[k - N_SCHEDULE_META]; }

  static std::string trimmed_(const std::string &s) {
    const size_t a = s.find_first_not_of(' '), b = s.find_last_not_of(' ');
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
  }
  bool valid_name_(const std::string &name) {
    if (name.empty() || name == CUSTOM || name == OFF_OPTION) {
      this->status_(name.empty() ? "Type a name first" : "\"" + name + "\" is reserved; pick another name");
      return false;
    }
    return true;
  }
  int free_slot_() const {
    for (int i = 0; i < MAX_PRESETS; i++)
      if (!this->used(i))
        return i;
    return -1;
  }
  void write_(int slot, const PresetData &p) {
    this->slot_[slot] = p;
#ifdef USE_ESP8266
    if (!this->batch_)
      this->commit_();  // everything, meta included
#else
    this->pref_[slot].save(&this->slot_[slot]);
    esphome::global_preferences->sync();  // now, not at the next periodic flush
#endif
  }
  void save_meta_(bool sync) {
#ifdef USE_ESP8266
    if (sync)
      this->commit_();
    else
      this->mark_dirty_(uptime_ms());  // with the next write, or by check() a few seconds later
#else
    this->pref_meta_.save(&this->meta_);
    this->pref_more_.save(&this->more_);
    if (sync)
      esphome::global_preferences->sync();
#endif
  }
#ifdef USE_ESP8266
  // The image: meta (8 bytes), the 16 slots, the live settings, then (added 2026-12-22) the NTP
  // server (64 bytes) and schedule entries 5-8 (4 bytes). An image from before those (the first
  // 3 parts only) still loads: the size in its header tells them apart. docs/09-saved-settings.md
  static constexpr int PARTS = 5, PARTS_V1 = 3;
  bool flash_load_() {
    static_assert(sizeof(Meta) <= 8, "Meta is stored in 8 bytes on the ESP8266");
    static_assert(sizeof(ntp_) % 4 == 0 && sizeof(more_) % 4 == 0, "FlashPair parts are whole words");
    uint32_t meta[2] = {0, 0};
    const FlashPair::Part parts[PARTS] = {{meta, sizeof(meta)},
                                          {this->slot_, sizeof(this->slot_)},
                                          {&this->live_, sizeof(this->live_)},
                                          {this->ntp_, sizeof(this->ntp_)},
                                          {&this->more_, sizeof(this->more_)}};
    bool ok = this->flash_.load(parts, PARTS), all = ok;
    if (!ok && (ok = this->flash_.load(parts, PARTS_V1)))
      ESP_LOGI("preset", "Presets in the first layout (no NTP server, 4 schedule entries): loaded");
    if (!all || this->ntp_[sizeof(this->ntp_) - 1] != '\0')
      memset(this->ntp_, 0, sizeof(this->ntp_));  // not in the image (or garbage from a failed read)
    if (!all)
      memset(this->more_.sched, -1, sizeof(this->more_.sched));
    memcpy(&this->meta_, meta, sizeof(Meta));
    return ok;
  }
  void commit_() {
    this->dirty_ = false;
    uint32_t meta[2] = {0, 0};
    memcpy(meta, &this->meta_, sizeof(Meta));
    const FlashPair::Part parts[PARTS] = {{meta, sizeof(meta)},
                                          {this->slot_, sizeof(this->slot_)},
                                          {&this->live_, sizeof(this->live_)},
                                          {this->ntp_, sizeof(this->ntp_)},
                                          {&this->more_, sizeof(this->more_)}};
    if (FlashPair::usable() && !this->flash_.save(parts, PARTS))
      ESP_LOGE("preset", "Writing the presets to flash failed");
  }
  void mark_dirty_(uint32_t now) {
    if (!this->dirty_)
      this->dirty_first_ = now;
    this->dirty_last_ = now;
    this->dirty_ = true;
  }
#endif
  void set_active_(int slot) {
    this->meta_.active = (int8_t) slot;
    this->save_meta_(false);  // loads: the periodic flush is enough
  }
  void status_(const std::string &s) {
    ESP_LOGI("preset", "%s", s.c_str());
    controls().status->publish_state(s);
  }

  alignas(4) PresetData slot_[MAX_PRESETS]{};  // 4-byte aligned for the ESP8266's flash API
#ifdef USE_ESP8266
  FlashPair flash_;
  alignas(4) PresetData live_{};  // the live settings as stored (live_record())
  alignas(4) char ntp_[NTP_LEN + 1]{};  // the NTP server as stored ("" = the servers in the YAML)
  bool live_ok_{false};
  bool dirty_{false};  // meta_ or live_ changed since the last write
  uint32_t dirty_first_{0}, dirty_last_{0};
#else
  esphome::ESPPreferenceObject pref_[MAX_PRESETS];
  esphome::ESPPreferenceObject pref_meta_;
  esphome::ESPPreferenceObject pref_more_;  // SchedMore, key base - 2
#endif
  bool batch_{false};  // restore_defaults(): write once at the end
  Meta meta_{0, -1, {-1, -1, -1, -1}};
  alignas(4) SchedMore more_{{-1, -1, -1, -1}};
  const char *preset_opts_[MAX_PRESETS + 1]{};
  const char *sched_opts_[MAX_PRESETS + 1]{};
  std::vector<int> order_;   // option index -> slot
  uint32_t latest_minute_{0};  // latest UTC minute the schedule looked at
  int shown_{-1};            // preset the select shows (-1 = Custom)
  bool quiet_{false};
};

inline PresetStore &presets() {
  static PresetStore s;
  return s;
}

// =============================================================== timezones

struct Zone {
  const char *name;  // 3-letter standard-time abbreviation; summer time shows on the DST icon
  esphome::time::ParsedTimezone tz;
};

inline esphome::time::DSTRule mwd(int month, int week, int dow, int hours) {
  esphome::time::DSTRule r{};
  r.time_seconds = hours * 3600;
  r.type = esphome::time::DSTRuleType::MONTH_WEEK_DAY;
  r.month = month;
  r.week = week;
  r.day_of_week = dow;
  return r;
}
/// utc_h = offset from UTC in hours (CET = +1); POSIX stores it negated.
inline Zone zone(const char *name, int utc_h, int dst_utc_h, esphome::time::DSTRule start,
                 esphome::time::DSTRule end) {
  Zone z{name, {}};
  z.tz.std_offset_seconds = -utc_h * 3600;
  z.tz.dst_offset_seconds = -dst_utc_h * 3600;
  z.tz.dst_start = start;
  z.tz.dst_end = end;
  return z;
}
inline Zone zone(const char *name, int utc_h) { return zone(name, utc_h, utc_h, {}, {}); }

/// Same order as the Timezone select in common/ledclock-common.yaml.
inline const Zone &timezone_preset(int i) {
  static const Zone ZONES[] = {
      zone("CET", 1, 2, mwd(3, 5, 0, 2), mwd(10, 5, 0, 3)),     // Madrid, Paris, Berlin
      zone("GMt", 0, 1, mwd(3, 5, 0, 1), mwd(10, 5, 0, 2)),     // London, Dublin
      zone("WEt", 0, 1, mwd(3, 5, 0, 1), mwd(10, 5, 0, 2)),     // Lisbon, Canary Islands
      zone("EEt", 2, 3, mwd(3, 5, 0, 3), mwd(10, 5, 0, 4)),     // Athens, Helsinki
      zone("UtC", 0),
      zone("ESt", -5, -4, mwd(3, 2, 0, 2), mwd(11, 1, 0, 2)),   // New York
      zone("CSt", -6, -5, mwd(3, 2, 0, 2), mwd(11, 1, 0, 2)),   // Chicago
      zone("MSt", -7, -6, mwd(3, 2, 0, 2), mwd(11, 1, 0, 2)),   // Denver
      zone("PSt", -8, -7, mwd(3, 2, 0, 2), mwd(11, 1, 0, 2)),   // Los Angeles
      zone("JSt", 9),                                            // Tokyo
      zone("AEt", 10, 11, mwd(10, 1, 0, 2), mwd(4, 1, 0, 3)),   // Sydney
  };
  constexpr int n = sizeof(ZONES) / sizeof(ZONES[0]);
  return ZONES[i >= 0 && i < n ? i : 0];
}

/// The 3-letter name of timezone preset `i` (fits the date row).
inline std::string timezone_name(int i) { return timezone_preset(i).name; }

/// Switch ESPHome's timezone; returns its name (for a message).
inline std::string apply_timezone(int i) {
  esphome::time::set_global_tz(timezone_preset(i).tz);
  return timezone_name(i);
}

// =============================================================== NTP server

/// The lwIP SNTP client ESPHome's sntp uses: ESP-IDF wraps it as esp_sntp_*, the ESP8266
/// core has the plain lwIP names. Same client, same behaviour.
namespace sntp_api {
#ifdef USE_ESP32
inline bool enabled() { return esp_sntp_enabled(); }
inline void stop() { esp_sntp_stop(); }
inline void init() { esp_sntp_init(); }
inline void set_server_name(uint8_t i, const char *name) { esp_sntp_setservername(i, name); }
inline const char *server_name(uint8_t i) { return esp_sntp_getservername(i); }
inline const ip_addr_t *server(uint8_t i) { return esp_sntp_getserver(i); }
inline uint8_t reachability(uint8_t i) { return esp_sntp_getreachability(i); }
/// Monotonic microseconds since boot: the timer the system time is counted from.
inline int64_t uptime_us() { return esp_timer_get_time(); }
#else
inline bool enabled() { return sntp_enabled(); }
inline void stop() { sntp_stop(); }
inline void init() { sntp_init(); }
inline void set_server_name(uint8_t i, const char *name) { sntp_setservername(i, name); }
inline const char *server_name(uint8_t i) { return sntp_getservername(i); }
inline const ip_addr_t *server(uint8_t i) { return sntp_getserver(i); }
inline uint8_t reachability(uint8_t i) { return sntp_getreachability(i); }
inline int64_t uptime_us() { return (int64_t) micros64(); }
#endif
}  // namespace sntp_api

/// Which server SNTP asks first. lwIP moves on to the next server when one doesn't answer and then
/// stays there while it does: stop() and init() don't go back to the first, and the position isn't
/// readable. At boot SNTP starts before Wi-Fi, so it has usually moved on already, and a server set
/// only in slot 0 is never asked. The server that answered the last poll shows the position, so
/// the preferred server goes in that slot, and the others, as fallbacks, in the slots after it.
class NtpServers {
 public:
  /// Prefer `custom` ("" = the first configured server) and ask it now.
  const char *apply(const std::string &custom) {
    this->capture_();
    const int slot = answered();  // before stop(), which clears it
    if (sntp_api::enabled())
      sntp_api::stop();
    snprintf(this->custom_, sizeof(this->custom_), "%s", custom.c_str());
    this->arrange_(slot < 0 ? 0 : slot);
    this->ask_again_ = !custom.empty();
    sntp_api::init();
    return this->preferred_();
  }
  /// After every sync (and after ntp_source(), which reads the names this moves): the next poll
  /// starts at the preferred server. If a fallback answered the first sync since apply(), ask the
  /// preferred one now, once: the position wasn't known until this sync.
  void on_sync() {
    this->capture_();
    const int slot = answered();
    if (slot < 0)
      return;
    const bool fallback = sntp_api::server_name(slot) != this->preferred_();
    this->arrange_(slot);
    if (fallback && this->ask_again_) {
      sntp_api::stop();
      sntp_api::init();
    }
    this->ask_again_ = false;
  }
  /// The slot that answered the last poll, -1 if none. A failed DNS lookup clears the address but
  /// not the reachability, hence both.
  static int answered() {
    for (int i = 0; i < SNTP_MAX_SERVERS; i++)
      if (sntp_api::server_name(i) != nullptr && (sntp_api::reachability(i) & 1) &&
          !ip_addr_isany(sntp_api::server(i)))
        return i;
    return -1;
  }

 protected:
  void capture_() {  // ESPHome's own servers (string literals), before the first change
    if (this->configured_[0] == nullptr)
      for (int i = 0; i < SNTP_MAX_SERVERS; i++)
        this->configured_[i] = sntp_api::server_name(i);
  }
  const char *preferred_() const { return this->custom_[0] != '\0' ? this->custom_ : this->configured_[0]; }
  void arrange_(int first) {
    for (int i = 0; i < SNTP_MAX_SERVERS; i++) {
      const char *name = i == 0 ? this->preferred_() : this->configured_[i];
      sntp_api::set_server_name((first + i) % SNTP_MAX_SERVERS, name != nullptr ? name : this->preferred_());
    }
  }
  const char *configured_[SNTP_MAX_SERVERS]{};
  char custom_[NTP_LEN + 1]{};  // lwIP keeps only a pointer to the name
  bool ask_again_{false};
};
inline NtpServers &ntp_servers() {
  static NtpServers n;
  return n;
}

// =============================================================== time sync
//
// ESPHome's sntp syncs on its own every update_interval (15 min) and at "Sync time now"
// (NtpServers::apply() restarts SNTP); both end in on_time_sync. Only a manual sync shows on
// the face. Neither ESP-IDF nor the ESP8266 core says how far a sync moved the clock, so it is
// measured: between syncs the system time is the uptime timer (esp_timer / micros64) plus a fixed
// offset (both step it, never slew it here), so the offset's change at a sync is the correction. The drift is averaged since the
// first sync: NTP's own jitter (a few ms) would swamp it between two syncs minutes apart.

enum ManualSyncShows { MSS_SCREEN, MSS_SPINNER, MSS_NOTHING };  // the "Manual sync shows" select
constexpr uint32_t MANUAL_SYNC_GIVE_UP_MS = 30000;

class SyncWatch {
 public:
  /// on_time_sync (main loop, after SNTP has set the clock).
  void on_sync() {
    const int64_t mono = sntp_api::uptime_us(), offset = offset_us_();
    this->first_ = this->syncs_ == 0;
    if (this->first_) {
      this->offset_first_ = offset;
      this->mono_first_ = mono;
    } else {
      this->correction_ms_ = (float) (offset - this->offset_) / 1000.0f;  // > 0: the clock was behind
      const int64_t span = mono - this->mono_first_;  // corrections since the first sync, over this time
      this->drift_ppm_ = span >= DRIFT_MIN_US ? -(float) (offset - this->offset_first_) * 1e6f / (float) span : NAN;
    }
    this->offset_ = offset;
    this->syncs_++;
    if (this->manual_)
      this->manual_synced_ = true;
  }
  /// "Sync time now" pressed: show it for at least `min_ms`, until the sync comes (30 s at most).
  void start_manual(uint32_t now, uint32_t min_ms) {
    this->manual_ = true;
    this->manual_synced_ = false;
    this->manual_start_ = now;
    this->manual_min_ = min_ms;
  }
  /// 20 ms loop: is a manual sync on show? `failed` true once, when it gives up.
  bool manual(uint32_t now, bool *failed) {
    *failed = false;
    if (!this->manual_)
      return false;
    const uint32_t age = now - this->manual_start_;
    if (age < this->manual_min_ || (!this->manual_synced_ && age < MANUAL_SYNC_GIVE_UP_MS))
      return true;
    *failed = !this->manual_synced_;
    this->manual_ = false;
    return false;
  }
  bool first() const { return this->first_; }          // the last sync set the clock from scratch
  float correction_ms() const { return this->correction_ms_; }  // NAN until a second sync
  float drift_ppm() const { return this->drift_ppm_; }          // NAN: < 10 min since the first sync
  uint32_t syncs() const { return this->syncs_; }

 protected:
  static int64_t offset_us_() {
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return (int64_t) tv.tv_sec * 1000000 + tv.tv_usec - sntp_api::uptime_us();
  }
  static constexpr int64_t DRIFT_MIN_US = 600000000;  // 10 min
  int64_t offset_{0}, offset_first_{0}, mono_first_{0};
  uint32_t syncs_{0};
  bool first_{true};
  float correction_ms_{NAN}, drift_ppm_{NAN};
  bool manual_{false}, manual_synced_{false};
  uint32_t manual_start_{0}, manual_min_{0};
};
inline SyncWatch &sync_watch() {
  static SyncWatch w;
  return w;
}

/// The server that answered the last poll: "name (address)", "" if none has yet.
inline std::string ntp_source() {
  const int slot = NtpServers::answered();
  if (slot < 0)
    return "";
  char ip[IPADDR_STRLEN_MAX];
  ipaddr_ntoa_r(sntp_api::server(slot), ip, sizeof(ip));
  return std::string(sntp_api::server_name(slot)) + " (" + ip + ")";
}

// =============================================================== test patterns

inline void draw(Frame &s, const Pair map[7], uint8_t g, Color c) {
  for (int seg = 0; seg < 7; seg++)
    if (g & (1 << seg)) {
      s[map[seg].first] = c;
      s[map[seg].second] = c;
    }
}
inline void draw(Frame &s, const uint8_t map[7], uint8_t g, Color c) {
  for (int seg = 0; seg < 7; seg++)
    if (g & (1 << seg))
      s[map[seg]] = c;
}

/// Hang check: all 4 chains count the same uptime seconds, so a row that stops or
/// disagrees with the others is hung, and wrong segments are glitches.
///   hours digits (R6) SS, minutes digits (R1) SS with the colon blinking,
///   date row (R2) SS + tenths, temperature row (R11) SS.
/// Plus one weekday LED stepping each second (the far end of R6).
/// Uses millis(), so it runs without Wi-Fi or NTP.
inline void render_alive(Frame &a, Frame &b, Color c) {
  a.clear();
  b.clear();
  const uint32_t t = uptime_ms();
  const int s = (t / 1000) % 60, tenths = (t / 100) % 10;
  draw(a, HOUR_TENS, DIGIT[s / 10], c);
  draw(a, HOUR_ONES, DIGIT[s % 10], c);
  a[WEEKDAY[(t / 1000) % 7]] = c;
  draw(a, MIN_TENS, DIGIT[s / 10], c);
  draw(a, MIN_ONES, DIGIT[s % 10], c);
  if (tenths < 5) {
    a[COLON_TOP] = c;
    a[COLON_BOTTOM] = c;
  }
  draw(b, MONTH_ONES, DIGIT[s / 10], c);
  draw(b, DAY_TENS, DIGIT[s % 10], c);
  draw(b, DAY_ONES, DIGIT[tenths], c);
  draw(b, TEMP_TENS, DIGIT[s / 10], c);
  draw(b, TEMP_ONES, DIGIT[s % 10], c);
}

/// Load test: every LED on, all the same colour, changing each second: white, red, green,
/// blue. A row left in the previous colour is hung; an LED in a different colour is a glitch.
inline void render_colours(Frame &a, Frame &b, uint8_t level) {
  static const Color SEQ[4] = {Color(255, 255, 255), Color(255, 0, 0), Color(0, 255, 0), Color(0, 0, 255)};
  const Color &base = SEQ[(uptime_ms() / 1000) % 4];
  const Color c(base.r * level / 255, base.g * level / 255, base.b * level / 255);
  for (int i = 0; i < a.size(); i++)
    a[i] = c;
  for (int i = 0; i < b.size(); i++)
    b[i] = c;
}

/// "A #40 = R1 #4" style label for an index on chain 0 (A) or 1 (B).
inline std::string describe(int chain, int idx) {
  static const char *PART[2][2] = {{"R6", "R1"}, {"R2", "R11"}};
  const int split = chain == 0 ? R1 : R11;
  const bool second = idx >= split;
  char buf[32];
  snprintf(buf, sizeof(buf), "%s #%d = %s #%d", chain == 0 ? "A" : "B", idx, PART[chain][second],
           second ? idx - split : idx);
  return buf;
}

// ---------------------------------------------------------------- auto brightness (boards with a light sensor)

// Learns the two calibration points of auto brightness from the light of the last days: a
// histogram of the light level (logarithmic bins) whose old samples fade away. Dark is the level
// it is below 5% of the time, bright the one it is above 10% of the time (~2.4 h a day), so a
// torch or a minute in the dark doesn't count, and the points follow the seasons.
class LightLearner {
 public:
  static constexpr int BINS = 48;
  static constexpr float LOWEST = 0.005f, HIGHEST = 60.0f;
  static constexpr int SAMPLES_PER_HOUR = 1800;  // one every 2 s
  static constexpr int FIRST_HOURS = 24;         // see a whole day before changing anything
  static constexpr float FADE = 0.9862f;         // per hour: a sample's weight falls to 1/e in 3 days
  static constexpr float STEP = 0.1f;            // per hour: how far the points move to what was seen
  static constexpr float MIN_RATIO = 8.0f;       // bright / dark, at least: weeks of dark stay dark

  /// One sample. True once an hour, after the first day: call step().
  bool add(float light) {
    const float x = std::log(std::min(HIGHEST, std::max(LOWEST, light)) / LOWEST) / width_();
    weight_[std::min(BINS - 1, (int) x)] += 1.0f;
    if (++samples_ < SAMPLES_PER_HOUR)
      return false;
    samples_ = 0;
    for (float &w : weight_)
      w *= FADE;
    if (hours_ < FIRST_HOURS)
      hours_++;
    return hours_ >= FIRST_HOURS;
  }

  /// Move both points a little towards the light seen; one not set yet (0) goes there at once.
  void step(float &dark, float &bright) const {
    const float seen_dark = level_at_(0.05f);
    const float seen_bright = std::min(HIGHEST, std::max(level_at_(0.90f), seen_dark * MIN_RATIO));
    dark = towards_(dark, seen_dark);
    bright = towards_(bright, seen_bright);
  }

  int hours() const { return hours_; }

 protected:
  static float width_() { return std::log(HIGHEST / LOWEST) / BINS; }
  static float towards_(float from, float to) { return from > 0 ? from * std::pow(to / from, STEP) : to; }
  float level_at_(float share) const {
    float total = 0;
    for (float w : weight_)
      total += w;
    float left = total * share;
    for (int i = 0; i < BINS; i++) {
      if (weight_[i] > 0 && left <= weight_[i])
        return LOWEST * std::exp((i + left / weight_[i]) * width_());
      left -= weight_[i];
    }
    return HIGHEST;
  }

  float weight_[BINS]{};
  int samples_{0}, hours_{0};
};

}  // namespace ledclock
