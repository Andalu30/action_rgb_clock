# 11 — The light sensor

The clock's own ambient light sensor, read by the ESP32-C3 with one wire, for auto brightness. Traced, wired and first measured on our clock on 2026-12-29.

**Status (2026-12-30): done, apart from the final calibration.** The sensor reads from a dark room to daylight, foam keeps the clock's own LEDs out of it, and auto brightness runs on our clock. What is left waits until the clock hangs in its place: [below](#when-the-clock-hangs-in-its-place).

## In short

- **Wire:** ESP **GPIO3 → R3**, on the end at the sensor (not the GND end). The board already has the rest.
- **Clean the flux off.** R3 is 1 MΩ, so flux residue around the joint gave a false reading of 1.6–1.9 V in the dark.
- **The LEDs leak into it.** At high brightness they outshine the room, so shield the sensor from the sides. With foam between the smoked front and the PCB, no leak was left to measure.

## The circuit

| Part | What we found | How |
|---|---|---|
| Sensor, `+` (top) pad | On a steady 3.3 V line, shared with R13's left pad and the IR receiver's right leg (seen from the front, legs down) | continuity, voltage |
| R3 (`01E`) | 1 MΩ | meter |
| R3, lower end | GND | continuity |
| R3, upper end | The signal: more light, more voltage | voltage |
| R4 | Empty | |

The signal can't go above the 3.3 V line, so it is safe for an ESP pin. The pin must be able to read analogue values with Wi-Fi on: GPIO0–4 on the C3, and GPIO2 is a strapping pin.

**Not known:** the sensor's type and model, and what makes the 3.3 V line (Q1, between C5 and C6, sits next to it).

### Flux residue

With 1 MΩ, a leak of about 2 µA reads as 2 V. After soldering, the signal never went below 1.6 V, even covered or in a dark room, and switching the ceiling light only moved it from 1.91 to 2.19 V. After cleaning with isopropyl alcohol it fell to 0.03–0.05 V face down on a table, and 0.015 V in a dark room. If your sensor never reads dark, clean around R3, R4 and the sensor first.

## Foam

Without shielding, the LEDs outshine the room at high brightness, and auto brightness would follow its own light. Put foam between the smoked front and the PCB, around the sensor, and leave the sensor's front open. Check both: `tools/light_leak.py` shows no change with the display on, and **Light level** still rises in daylight.

## What it reads

R3 alone suits dim light, but reaches the ESP's limit (about 2.94 V) in bright light. So the firmware reads two ranges in turn, a second each:

| Range | Load | For |
|---|---|---|
| Dim | R3, 1 MΩ | up to about 2.6 V |
| Bright | R3 with the C3's own pull-down (about 45 kΩ, not precise) | about 20 times more light |

**Light level** joins the two: volts across 1 MΩ, so roughly the sensor's current in µA. It isn't lux.

Measured after cleaning, smoked front on, no shielding, display off unless noted:

| | Dim range | Bright range |
|---|---:|---:|
| Room dark | 0.015 V | – |
| Ceiling light on | 0.4–0.7 V | about 0.015 V |
| Ceiling light on, display white at 8% | 0.47 V | 0.014 V |
| Ceiling light on, display white at 30% | 0.93 V | 0.02 V |
| Ceiling light on, display red at 79% | at the limit | 0.09 V |
| Ceiling light on, display white at 100% | at the limit | 0.115 V |

One evening, one lamp, and the clock was moved between some readings, so take the room values as rough. The bright range is coarse below about 0.1 V; it is only used when the dim one is near its limit. A phone torch at the window, measured before cleaning, gave 0.8–1.7 V in the bright range and briefly reached its limit.

### With foam (2026-12-30)

Foam between the smoked front and the PCB, around the sensor; `tools/light_leak.py`, display off, white at 8, 30 and 70%, and full white:

| | Dim range | Bright range | LED light |
|---|---:|---:|---|
| Face down on a table | 0.03–0.06 V | 0.004–0.009 V | none seen |
| Face up, cloudy daylight through a window | at the limit | 0.122–0.134 V (Light level about 2.6) | none seen |

A third place, without the leak test: at the window, facing out, the same cloudy day: Light level 23.1–23.5 (bright range 1.17 V), steady.

In both tests, full white read the same as off. In the daylight test the bright range can't show a leak smaller than about 5% of the light there; the face-down test is the sensitive one.

## Auto brightness

In the board file, `action_rgb_clock/board-esp32c3.yaml`; the ESP8266 board doesn't have it. All under **Display** on the web page, and on their own card on the [editor page](../firmware/esphome/README.md#editor-page):

| Entity | What |
|---|---|
| **Auto brightness** | On/off, saved. Off by default |
| **Auto brightness minimum** | The share of the Display brightness left in the dark (15%) |
| **Auto brightness dark level**, **bright level** | The two calibration points, in the units of Light level. 0 = not set yet (the default) |
| **Set dark level**, **Set bright level** | Store the light now as that point. Without foam, turn the Display off first, so its own light doesn't count |
| **Auto brightness learns** | On/off, saved. On by default (it does nothing visible while Auto brightness is off). Finds the two points and moves them by itself |
| **Light level**, **Auto brightness now** | What it sees, and the share it uses |
| **Light sensor test** (Diagnostics) | Sends the two raw voltages every 2 s. Off after every restart; `tools/light_leak.py` turns it on while it runs |
| **Auto brightness status** | Off, On, Learning (hours so far), or Waiting for the levels |

**It doesn't dim until it knows the room.** Until both points are known, the clock stays at the full Display brightness. Points set by hand work at once. With none set, learning fills them in after its first 24 hours.

- The Display brightness is the maximum, reached at the bright level. In between it follows the ratio of light, not the difference, as eyes do.
- It reads every 2 s, smooths over about 6 s, ignores small changes and glides, so shadows don't show.
- **Light level** is only sent when it changes: clear changes at most every 10 s, small ones once a minute. Sent on every reading, it flooded Home Assistant's activity list.
- Live mode only. It never changes the Display light or a preset, and [Brightness while asleep](../firmware/esphome/README.md#sleep) still caps it.

**Learning** (`LightLearner` in `ledclock.h`) keeps a histogram of the light that fades over about 3 days. Once an hour it moves the points a tenth of the way (by ratio) to what it saw: dark is the darkest 5% of the time, bright the brightest 10%, and at least 8 times apart. A point that isn't set yet goes there at once. It moves points set by hand too: turn it off to keep them. It needs 24 hours after every restart before it moves anything; the points themselves are saved.

**Tested on the clock (2026-12-29):** both ranges, the switch, and the share it works out (19% at a light level of 0.03, with the display off).

**Tested on the clock (2026-12-30):** no LED leak with foam, daylight, and levels set by hand (0.04 and 2.6) used at once: 99% at a light level of 2.45.

**Not run again yet:** `tools/light_leak.py` with the new Light sensor test switch.

**Tested on a computer only:** the learning code, on 10 to 21 simulated days: a jump from winter to summer light, a torch 5 minutes a day, two weeks of closed shutters, and starting with no levels, one or both set.

**Not tested yet:** how it looks through an evening, direct sun, the lamp and a dark room with the foam in, and learning on the clock.

## When the clock hangs in its place

1. **Calibrate there:** **Set bright level** in the brightest normal light, **Set dark level** in the dark. Until then ours uses 2.6 and 0.04.
2. **Watch it for an evening:** it should dim as the room goes dark and come back, without hunting up and down.
3. **Learning, if wanted:** turn it on for a few days and check that the two levels stay sensible.
4. **Then tidy up:** the two raw "Light sensor voltage" entities are there for testing and can go (`tools/light_leak.py` uses them).
