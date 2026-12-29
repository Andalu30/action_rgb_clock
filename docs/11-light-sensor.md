# 11 — The light sensor

The clock's own ambient light sensor, read by the ESP32-C3 with one wire, for auto brightness. Traced, wired and first measured on our clock on 2026-12-29.

**Status:** the sensor works and tells a lit room from a dark one. Auto brightness is in the firmware but **off by default and not yet judged in use**: the clock's own LEDs shine into the sensor. Still to do: [below](#still-to-do).

## In short

- **Wire:** ESP **GPIO3 → R3**, on the end at the sensor (not the GND end). The board already has the rest.
- **Clean the flux off.** R3 is 1 MΩ, so flux residue around the joint gave a false reading of 1.6–1.9 V in the dark.
- **The LEDs leak into it.** At high brightness they outshine the room, so the sensor needs shielding from the sides.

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

One evening, one lamp, and the clock was moved between some readings, so take the room values as rough. The bright range is coarse below about 0.1 V; it is only used when the dim one is near its limit. A phone torch at the window, measured before cleaning, gave 0.8–1.7 V in the bright range and briefly reached its limit. Daylight is not measured yet.

## Auto brightness

In the board file, `ledclock-esp32c3.yaml`; the ESP8266 board doesn't have it. All under **Display** on the web page, and on their own card on the [editor page](../firmware/esphome/README.md#editor-page):

| Entity | What |
|---|---|
| **Auto brightness** | On/off, saved. Off by default |
| **Auto brightness minimum** | The share of the Display brightness left in the dark (15%) |
| **Auto brightness dark level**, **bright level** | The two calibration points, in the units of Light level (0.03 and 0.5, from one evening) |
| **Set dark level**, **Set bright level** | Store the light now as that point. Turn the Display off first, so its own light doesn't count |
| **Auto brightness learns** | On/off, saved. Off by default. Moves the two points by itself |
| **Light level**, **Auto brightness now** | What it sees, and the share it uses |

- The Display brightness is the maximum, reached at the bright level. In between it follows the ratio of light, not the difference, as eyes do.
- It reads every 2 s, smooths over about 6 s, ignores small changes and glides, so shadows don't show.
- Live mode only. It never changes the Display light or a preset, and [Brightness while asleep](../firmware/esphome/README.md#sleep) still caps it.

**Learning** (`LightLearner` in `ledclock.h`) keeps a histogram of the light that fades over about 3 days. Once an hour it moves the points a tenth of the way (by ratio) to what it saw: dark is the darkest 5% of the time, bright the brightest 10%, and at least 8 times apart. It needs 24 hours after every restart before it moves anything; the points themselves are saved.

**Tested on the clock (2026-12-29):** both ranges, the switch, and the share it works out (19% at a light level of 0.03, with the display off).

**Tested on a computer only:** the learning code, on 2–3 simulated weeks: a jump from winter to summer light, a torch 5 minutes a day, two weeks of closed shutters.

**Not tested yet:** how it looks with the display on, daylight, and learning on the clock.

## Still to do

Planned for the morning of 2026-12-30, with sunlight, and perhaps black tape or foam between the smoked plastic and the PCB. Shield the sides of the sensor and leave its front open.

1. **How much LED light still gets in:** with Auto brightness off and the light steady, run `python tools/light_leak.py <clock>` (about a minute; it puts the display back). Before shielding, white at 30% added about 0.5 V to the dim range, as much as the ceiling light.
2. **Daylight:** note Light level in sun, in shade and with the lamp, display off. Check that the bright range isn't at its limit in full sun (Light level near 59).
3. **Calibrate:** display off, **Set dark level** in a dark room, **Set bright level** in normal daylight.
4. **Turn on Auto brightness** at the usual colour and brightness. Look for: dims when the room goes dark, comes back, no hunting up and down. If it stays bright in the dark, the LEDs still leak in too much.
5. **Then learning:** on for a few days, and check that the two points stay sensible.
6. **Clean up:** the two raw "Light sensor voltage" entities are for this testing and can go afterwards (`tools/light_leak.py` uses them).
