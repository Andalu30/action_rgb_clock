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

#include "esphome.h"
#include "esphome/components/time/posix_tz.h"
#include <esp_sntp.h>
#include <algorithm>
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

constexpr int NA = 68, NB = 45;   // logical chain lengths
constexpr int R1 = 36;            // R1 starts here in chain A
constexpr int R11 = 25;           // R11 starts here in chain B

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
inline void show_skipping(Frame &f, int skip_from, int skip_n, Strip *strip) {
  for (int i = 0; i < strip->size(); i++)
    (*strip)[i] = f[i < skip_from ? i : i + skip_n];
  strip->schedule_show();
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

// ---- rough horizontal position of every LED (0 = left edge, 1 = right edge), for effects
static float XA[NA], XB[NB];

inline void place(float *xs, const Pair m[7], float cx, float half) {
  static const int8_t SIDE[7] = {0, 1, 1, 0, -1, -1, 0};  // a b c d e f g: left/right half
  for (int s = 0; s < 7; s++)
    xs[m[s].first] = xs[m[s].second] = cx + SIDE[s] * half;
}
inline void place(float *xs, const uint8_t m[7], float cx, float half) {
  static const int8_t SIDE[7] = {0, 1, 1, 0, -1, -1, 0};
  for (int s = 0; s < 7; s++)
    xs[m[s]] = cx + SIDE[s] * half;
}
inline void init_geometry() {
  static bool done = false;
  if (done)
    return;
  done = true;
  for (auto &x : XA) x = 0.5f;
  for (auto &x : XB) x = 0.87f;
  place(XA, HOUR_TENS, 0.18f, 0.025f);
  place(XA, HOUR_ONES, 0.33f, 0.025f);
  place(XA, MIN_TENS, 0.53f, 0.025f);
  place(XA, MIN_ONES, 0.68f, 0.025f);
  XA[PM] = 0.18f;
  for (int d = 0; d < 7; d++) XA[WEEKDAY[d]] = 0.04f;
  XA[COLON_TOP] = XA[COLON_BOTTOM] = 0.43f;
  XA[ALARM1] = XA[ALARM2] = 0.78f;
  XB[MONTH_TENS_TOP] = XB[MONTH_TENS_BOTTOM] = 0.77f;
  place(XB, MONTH_ONES, 0.81f, 0.012f);
  XB[IND_M] = 0.845f;
  place(XB, DAY_TENS, 0.88f, 0.012f);
  place(XB, DAY_ONES, 0.93f, 0.012f);
  XB[IND_D] = 0.97f;
  XB[TEMP_HUNDREDS_TOP] = XB[TEMP_HUNDREDS_BOTTOM] = 0.82f;
  place(XB, TEMP_TENS, 0.87f, 0.012f);
  place(XB, TEMP_ONES, 0.92f, 0.012f);
  XB[DEG_C] = XB[DEG_F] = 0.96f;
  XB[DST] = 0.975f;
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
inline std::vector<uint8_t> to_glyphs(const std::string &s, bool *colon = nullptr) {
  std::vector<uint8_t> out;
  for (size_t i = 0; i < s.size(); i++) {
    const unsigned char ch = s[i];
    if (ch == ':') {
      if (colon != nullptr)
        *colon = true;
      continue;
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

// =============================================================== canvas: what is lit

enum Role : uint8_t { OFF = 0, MAIN = 1, ICON = 2 };

struct Canvas {
  uint8_t a[NA], b[NB];
  void clear() {
    memset(this->a, 0, sizeof(this->a));
    memset(this->b, 0, sizeof(this->b));
  }
};

inline void mark(Canvas &cv, const Pair m[7], uint8_t g, Role r = MAIN) {
  for (int s = 0; s < 7; s++)
    if (g & (1 << s))
      cv.a[m[s].first] = cv.a[m[s].second] = r;
}
inline void mark(Canvas &cv, const uint8_t m[7], uint8_t g, Role r = MAIN) {
  for (int s = 0; s < 7; s++)
    if (g & (1 << s))
      cv.b[m[s]] = r;
}

inline void put_glyph(Canvas &cv, int field, int pos, uint8_t g) {
  if (field == F_BIG)
    mark(cv, BIG_DIGITS[pos], g);
  else if (field == F_DATE)
    mark(cv, DATE_DIGITS[pos], g);
  else
    mark(cv, SMALL_DIGITS[pos], g);
}

/// The "1" in front of the date row (month tens) or the temperature row (hundreds).
inline void put_one(Canvas &cv, int field) {
  if (field == F_DATE)
    cv.b[MONTH_TENS_TOP] = cv.b[MONTH_TENS_BOTTOM] = MAIN;
  else if (field == F_SMALL)
    cv.b[TEMP_HUNDREDS_TOP] = cv.b[TEMP_HUNDREDS_BOTTOM] = MAIN;
}

inline void colon_on(Canvas &cv) { cv.a[COLON_TOP] = cv.a[COLON_BOTTOM] = ICON; }

constexpr uint32_t SCROLL_MS = 350;

/// Text in a field, left-aligned. Longer than the field: scrolls in from the right, looping;
/// `t_ms` is the time since the text appeared. A ':' in the big field lights the colon.
inline void put_text(Canvas &cv, int field, const std::string &s, uint32_t t_ms) {
  bool colon = false;
  const auto g = to_glyphs(s, &colon);
  const int w = FIELD_WIDTH[field], n = (int) g.size();
  if (n <= w) {
    for (int i = 0; i < n; i++)
      put_glyph(cv, field, i, g[i]);
    if (colon && field == F_BIG)
      colon_on(cv);
    return;
  }
  const int len = n + w;  // w blanks, then the text
  const int p = (int) ((t_ms / SCROLL_MS) % len);
  for (int i = 0; i < w; i++) {
    const int k = (p + i) % len - w;
    if (k >= 0 && k < n)
      put_glyph(cv, field, i, g[k]);
  }
}

// =============================================================== live screen

// What each area can show. Order = order of the options in ledclock.yaml.
enum BigContent { BIG_TIME, BIG_MMSS, BIG_COUNTDOWN, BIG_DATE, BIG_TEMP, BIG_TEXT, BIG_OFF };
enum DateContent { DATE_DATE, DATE_SECONDS, DATE_MILLIS, DATE_TEMP, DATE_TEXT, DATE_OFF, DATE_TZ };
enum SmallContent { SMALL_TEMP, SMALL_SECONDS, SMALL_TEXT, SMALL_OFF };
enum ColonMode { COLON_BLINK, COLON_ON, COLON_OFF };
enum DstIcon { DSTICON_OFF, DSTICON_DST, DSTICON_SYNCED };

/// A screen preset: content per area. "Custom" (index N_PRESETS) = whatever the area selects say.
struct Preset {
  uint8_t big, date, small;
  bool weekday;
};
static const Preset PRESETS[] = {
    {BIG_TIME, DATE_DATE, SMALL_SECONDS, true},     // Clock
    {BIG_TIME, DATE_DATE, SMALL_TEMP, true},        // Clock + temperature
    {BIG_TIME, DATE_MILLIS, SMALL_SECONDS, true},   // Precise
    {BIG_MMSS, DATE_DATE, SMALL_TEMP, true},        // Seconds
    {BIG_TIME, DATE_OFF, SMALL_OFF, false},         // Minimal
    {BIG_COUNTDOWN, DATE_DATE, SMALL_SECONDS, true},  // Countdown
};
constexpr int PRESET_COUNTDOWN = 5;
constexpr int N_PRESETS = sizeof(PRESETS) / sizeof(PRESETS[0]);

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

/// Countdown on the big digits: under an hour MM:SS (colon on), else H:MM (colon blinking).
/// Paused: blinks slowly. Done: "00:00" blinking fast for a minute, then steady.
inline void put_countdown(Canvas &cv, const Countdown &c, uint32_t set_ms, uint32_t now) {
  if (c.state == Countdown::DONE) {
    const uint32_t age = now - c.done_ms;
    if (age >= COUNTDOWN_BLINK_MS || (age / 250) % 2 == 0) {
      put_text(cv, F_BIG, "0000", 0);
      colon_on(cv);
    }
    return;
  }
  if (c.state == Countdown::PAUSED && (now / 500) % 2 == 1)
    return;
  const uint32_t ms = c.state == Countdown::IDLE ? set_ms : c.remaining(now);
  const uint32_t s = (ms + 999) / 1000;  // round up: shows 00:01 until it really is 0
  if (s >= 3600) {
    put_text(cv, F_BIG, fmt("%2d%02d", (int) std::min<uint32_t>(s / 3600, 99), (int) (s / 60 % 60)), 0);
    if ((now / 500) % 2 == 0)
      colon_on(cv);
  } else {
    put_text(cv, F_BIG, fmt("%02d%02d", (int) (s / 60), (int) (s % 60)), 0);
    colon_on(cv);
  }
}

struct Settings {
  int big{BIG_TIME}, date{DATE_DATE}, small{SMALL_SECONDS};
  bool weekday{true}, h12{false}, leading_zero{false}, fahrenheit{false};
  bool alarm1{false}, alarm2{false};
  int colon{COLON_BLINK}, dst_icon{DSTICON_OFF};
  std::string text;
  uint32_t countdown_ms{0};  // set duration, shown while the countdown is idle
  int timezone{0};           // index into timezone_preset()
};

inline std::string timezone_name(int i);  // below, with the timezones

struct Status {
  bool temp_valid{false};
  float temp_c{0};
  std::string message;      // shown on the big digits while not empty
  uint32_t message_age{0};  // ms since the message appeared
  uint32_t text_age{0};     // ms since the custom text changed (scroll start)
};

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

inline void render_live(Canvas &cv, const Settings &s, const Status &st, bool synced) {
  cv.clear();
  struct tm t;
  int ms;
  bool dst;
  synced = local_now(t, ms, dst) && synced;

  if (!st.message.empty()) {  // message overlay: big digits only
    put_text(cv, F_BIG, st.message, st.message_age);
    return;
  }

  const bool colon_lit = s.colon == COLON_ON || (s.colon == COLON_BLINK && ms < 500);
  // Until the time is synced: "--:--" on the big digits (colon blinking), "ntp" on the date
  // row whatever it is set to (so it shows on every screen), "--" for seconds on the small row.
  const uint32_t now = esphome::millis();
  const char unit = s.fahrenheit ? 'F' : 'C';
  const int temp = temp_in_unit(s, st);

  // ---- big digits
  switch (s.big) {
    case BIG_TIME:
      if (!synced) {
        put_text(cv, F_BIG, "----", 0);
      } else {
        int h = t.tm_hour;
        if (s.h12) {
          if (h >= 12)
            cv.a[PM] = ICON;
          h = h % 12 == 0 ? 12 : h % 12;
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
      put_countdown(cv, countdown(), s.countdown_ms, now);
      break;
    case BIG_DATE:
      put_text(cv, F_BIG, synced ? fmt("%2d%02d", t.tm_mday, t.tm_mon + 1) : "----", 0);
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
      put_text(cv, F_BIG, s.text, st.text_age);
      break;
    default:
      break;
  }

  // ---- date row: "1" + 3 digits, M and D icons
  switch (synced ? s.date : -1) {
    case -1:  // not synced yet
      put_text(cv, F_DATE, "ntp", 0);
      break;
    case DATE_DATE:
      if (t.tm_mon + 1 >= 10)
        put_one(cv, F_DATE);
      put_text(cv, F_DATE, fmt("%d%2d", (t.tm_mon + 1) % 10, t.tm_mday), 0);
      cv.b[IND_M] = cv.b[IND_D] = ICON;
      break;
    case DATE_SECONDS:
      put_text(cv, F_DATE, fmt(" %02d", t.tm_sec), 0);
      break;
    case DATE_MILLIS:
      put_text(cv, F_DATE, fmt("%03d", ms), 0);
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
      put_text(cv, F_DATE, s.text, st.text_age);
      break;
    case DATE_TZ:  // 3-letter name; summer time shows on the DST icon
      put_text(cv, F_DATE, timezone_name(s.timezone), now);
      break;
    default:
      break;
  }

  // ---- small row: "1" + 2 digits, °C/°F
  switch (s.small) {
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
      cv.b[s.fahrenheit ? DEG_F : DEG_C] = ICON;
      break;
    case SMALL_SECONDS:
      put_text(cv, F_SMALL, synced ? fmt("%02d", t.tm_sec) : "--", 0);
      break;
    case SMALL_TEXT:
      put_text(cv, F_SMALL, s.text, st.text_age);
      break;
    default:
      break;
  }

  // ---- icons
  if (s.weekday && synced)
    cv.a[WEEKDAY[t.tm_wday]] = ICON;
  if (s.alarm1)
    cv.a[ALARM1] = ICON;
  if (s.alarm2)
    cv.a[ALARM2] = ICON;
  if ((s.dst_icon == DSTICON_DST && synced && dst) || (s.dst_icon == DSTICON_SYNCED && synced))
    cv.b[DST] = ICON;
}

// =============================================================== colours and effects

enum Effect { E_SOLID, E_RAINBOW, E_WAVE, E_GRADIENT, E_BREATHE, E_TWINKLE };

struct Look {
  int effect{E_SOLID};
  int speed{5};            // 1..10
  Color main;              // Display light: colour x brightness
  Color accent;            // Accent light colour, at the Display brightness
  uint8_t level{255};      // Display brightness (0 = off)
  bool accent_icons{false};
};

inline Color scaled(const Color &c, float f) {
  return Color((uint8_t) (c.r * f), (uint8_t) (c.g * f), (uint8_t) (c.b * f));
}
inline Color mix(const Color &a, const Color &b, float t) {
  t = std::min(1.0f, std::max(0.0f, t));
  return Color((uint8_t) (a.r + (b.r - a.r) * t), (uint8_t) (a.g + (b.g - a.g) * t),
               (uint8_t) (a.b + (b.b - a.b) * t));
}

inline Color pick(const Look &L, uint8_t role, float x, int seed, uint32_t now) {
  if (role == ICON && L.accent_icons && L.effect != E_GRADIENT)
    return L.accent;
  const uint8_t base_hue = (uint8_t) ((uint64_t) now * 256 * L.speed / 40000);  // full turn: 40 s at speed 1
  switch (L.effect) {
    case E_RAINBOW:
      return ESPHSVColor(base_hue, 255, L.level).to_rgb();
    case E_WAVE:
      return ESPHSVColor((uint8_t) (base_hue + (int) (x * 255)), 255, L.level).to_rgb();
    case E_GRADIENT:
      return mix(L.main, L.accent, x);
    case E_BREATHE: {
      const float period = 12000.0f / L.speed;
      const float phase = fmodf((float) now, period) / period;
      return scaled(L.main, 0.15f + 0.85f * (0.5f - 0.5f * cosf(phase * 6.2832f)));
    }
    case E_TWINKLE: {
      uint32_t h = (uint32_t) seed * 2654435761u ^ (now / (600 / L.speed + 40)) * 40503u;
      h ^= h >> 15;
      h *= 2246822519u;
      h ^= h >> 13;
      return (h & 0xFF) < 10 ? L.accent : L.main;
    }
    default:
      return L.main;
  }
}

/// Colours for every lit LED of the canvas, into the frames.
inline void colourise(const Canvas &cv, const Look &L, Frame &fa, Frame &fb) {
  init_geometry();
  const uint32_t now = esphome::millis();
  for (int i = 0; i < NA; i++)
    fa[i] = cv.a[i] == OFF || L.level == 0 ? Color::BLACK : pick(L, cv.a[i], XA[i], i, now);
  for (int i = 0; i < NB; i++)
    fb[i] = cv.b[i] == OFF || L.level == 0 ? Color::BLACK : pick(L, cv.b[i], XB[i], NA + i, now);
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

/// Same order as the Timezone select in ledclock.yaml.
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

/// Use `custom` as the first NTP server (the other configured servers stay as fallbacks);
/// empty = back to the configured first server. Restarts SNTP, so it syncs right away.
/// ESP-IDF keeps only a pointer to the name, so it lives in a static buffer.
inline const char *apply_ntp_server(const std::string &custom) {
  static char buf[64];
  static const char *configured = nullptr;
  if (configured == nullptr)
    configured = esp_sntp_getservername(0);  // ESPHome's own (a string literal)
  const char *name = configured;
  if (!custom.empty()) {
    snprintf(buf, sizeof(buf), "%s", custom.c_str());
    name = buf;
  }
  if (esp_sntp_enabled())
    esp_sntp_stop();
  esp_sntp_setservername(0, name);
  esp_sntp_init();
  return name;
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
  const uint32_t t = esphome::millis();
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
  const Color &base = SEQ[(esphome::millis() / 1000) % 4];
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

}  // namespace ledclock
