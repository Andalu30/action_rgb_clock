# Our build: quirks and detours

What happened converting *our* unit, kept apart from the research (01–05) and the [conversion guide](06-led-conversion.md) on purpose. Read this if your build misbehaves, or to see what not to do.

## Our unit

| | |
|---|---|
| Clock | order no. PODK1085520, PCB EM3244 VER:1.2 (2026.01.29) |
| Board | ESP32-C3 "Super Mini" (C3FH4, 4 MB flash, native USB): on hand, not chosen. An ESP32-S3 would have saved the jumpers. |
| ESPHome | 2026.12.3 (2026.11.1 until 2027-01-01), ESP-IDF; clock file [`action-rgb-clock.yaml`](../firmware/esphome/action-rgb-clock.yaml) (node `action-rgb-clock`, until 2027-01 `ledclock`) |

## Quirks of this unit

| Quirk | Effect | Fix |
|---|---|---|
| **Minutes (R1) and temperature (R11) chains had no continuity to ground.** Cause unknown: factory or our rework. | Without ground, those LEDs returned current through their data lines: garbled data, the *other* chains scrambled too, worse with brightness, frozen until a power cycle, ESP brownouts. Looked exactly like a software problem. | Ground restored. Found only after the jumpers went in, by checking continuity. |
| **Temperature hundreds "1" removed** (5B and 5C, R11 #0/#1). 5B's input got shorted to ground while fixing the above. | Chain B is 43 LEDs instead of 45; the "1" (only needed at 100°+) can't light. | Jumper from 8B feeds the third temperature LED. Firmware: `temp_hundreds_removed: "2"`, `chain_b_leds: "43"` in `ledclock-esp32c3.yaml`. |
| R6 pad lifted during an early rework. | None now; hours work. | — |
| GPIO6/GPIO7 carried minutes/temperature data in the earlier 4-wire wiring. | None: the jumpers feed those chains now. | Firmware holds GPIO6 low as a spare pin; GPIO7 drives the buzzer since 2026-12-29 ([10](10-buzzer.md)). |
| **Bad connection on the buzzer wire** (GPIO7 → R9), found 2026-12-30. | Faint random clicks and short buzzing from an idle buzzer. Wi-Fi was the first theory, and wrong. | Reconnected ([10](10-buzzer.md#clicks-and-buzzing-a-bad-connection)). |

## Detours, and what they taught us

All of these were chasing the missing ground without knowing it.

1. **`neopixelbus`, 2 chains on RMT + 2 bit-banged:** doesn't compile on ESPHome 2026.11, deprecated on ESP32. (On the ESP8266 it is the right driver: the [second-clock build](../firmware/esphome/README.md#esp8266) uses its DMA and UART methods.)
2. **Our own driver (`split_led_strip`)**: one ESPHome light = an RMT chain followed by a bit-banged chain, so 4 data wires from the C3. Clean at low brightness; at higher brightness garbage that often froze until a power cycle. We fixed real but minor things along the way (Wi-Fi interrupt latency, a stuck-update bug, periodic full re-sends), none of which touched the actual cause.
3. **Series resistors, weaker pad drive:** worse. Confounded by rework damage, so this says little about resistors in general.
4. **74AHCT125 level shifter:** designed with a full wiring guide, never built. Not needed.
5. **The brightness cap was wrong:** `color_correct` 30 % is applied before gamma, so "100 %" was ~3.4 %. Every failure so far had happened at about 0.1 A.
6. **Driver rewrites** (ESPHome's timing, switching one RMT channel between two pins): hours broke outright.
7. **Restart with ESPHome's own driver only, one change at a time.** Hours + date alone: fine. Adding the minutes/temperature lines by *any* means, including ESPHome's own driver on those two alone: broken. That pointed at those two chains, not the code.
8. **Jumpers** (the plan we'd dropped early because the pads are small): everything scrambled and the ESP dropped off Wi-Fi. That symptom, power collapsing rather than data going wrong, led to the continuity check and the missing ground.

**Lessons**

- **Check power and ground continuity on every chain before writing any driver code.** A floating ground looks like a timing, level or interrupt problem.
- **Use maintained components.** A custom driver turns every hardware fault into a plausible software theory.
- **Change one thing at a time, and test it on the hardware** before the next.
- A tiny reference firmware with only the stock driver is the best A/B tool there is.
- **Then read the stock driver's own warnings.** Once the ground was fixed, the residual flicker was the RMT driver's refill interrupt coming late under Wi-Fi load, which ESPHome documents. Calm refresh had been hiding it ([08](08-led-flicker.md)).

## The second clock

Converted on 2027-01-01. Its file is the [example](../firmware/esphome/action-rgb-clock-example.yaml) with its own names. The same PCB version, VER:1.2, and also an ESP32-C3, with an intact board: 45 LEDs on chain B.

| What | State |
|---|---|
| Wi-Fi | Chosen on its hotspot. It came back by itself after a power cut and after updates |
| Settings | Copied from the first clock over the network, with its *Clock* preset. What is in the other presets can't be read that way |
| Light sensor | Works: 1.2–1.3 V in the room, 0.02–0.04 V covered, at the limit under a torch |
| Temperature sensor | Believable, not calibrated. It went from 17.1 to 18.4 °C while held, then the recording stopped |
| **Remote** | **Doesn't work: GPIO4 isn't connected to anything.** With the case closed, a temporary firmware measured the pin: 0 V with the chip's pull-down, 2.88 V with its pull-up, drifting with neither, and no dips with a TV remote. So a broken wire or joint. Left as it is |
| LEDs, buzzer | Not checked yet |

Worth knowing for the next one:

- **Test the remote and the sensors before closing the case.** We tested the sensors only.
- **3.3 V and GPIO3 got mixed up** while soldering, and were put right before the test. It did no harm.
- **After the first flash over USB the ESP sat in its bootloader** (`waiting for download`). esptool's `--after watchdog-reset` started it; unplugging it should too.
- **The editor was missing at first:** with no network built in, ESPHome serves its own embedded page, which leaves our script out. Hence `local: false` in the common file.

## Timeline

**2026-11-27**

- USB: no enumeration with three cables, one verified on a phone. Power-only ([01](01-usb-investigation.md)).
- Product identified from the box label; prior art found ([02](02-prior-art.md)); MCU researched ([03](03-mcu-m9f6820.md)).
- Opened ([05](05-disassembly.md)): 8 front screws under the sticker, PCB out, every peripheral found, photos.
- C3 flashed over USB, then OTA. R6/R1/R2/R11 removed, ESP wired to all four pads. LED map verified (hour-tens e/f swapped vs prior art). Basic NTP clock.
- Detours 1–6 above.

**2026-11-28**

- Detour 7: restart, step by step. Jumpers fitted (detour 8).
- **Missing ground on the minutes/temperature chains found and fixed.** 5B/5C removed. All four rows running on ESPHome's own driver.
- Docs cleaned up.
- Firmware rework: Live/Test/Off modes, screen presets + custom layout, 7-segment text, effects, timezones, Home Assistant actions, countdown. **Calm refresh** (send a chain only when it changes) visibly cut the flicker, so it became the default, per chain. Found that the clock had been showing **UTC**: ESPHome 2026 no longer sets libc's `TZ` on the ESP32, so our `localtime_r()` ignored the timezone. Now uses ESPHome's own `epoch_to_local_tm()`.
- Per-chain refresh (*Calm digits, fast rows* for milliseconds), `ntp` on the date row while syncing, NTP server settable from Home Assistant, timezone on the date row. Added to an ESPHome dashboard on another subnet (`use_address` + fixed DHCP lease).

**2026-11-30**

- Presets like WLED (save, load, 7 built-ins, daily schedule) and a layered display: screen, drawn segments, countdown, overlays (messages on any area from Home Assistant), icon modes, colour per area, effects that use each LED's position. Editor page served by the clock ([07](07-display-architecture.md)).
- The editor's live preview first published a hidden *Face* entity four times a second while an editor was open, which also went to Home Assistant. More LED interference was seen while testing, so it became `GET /face`: built and sent only while an editor on screen asks, to that browser only.

**2026-12-22**

- Icon colours (per icon, or in the colour of the digits next to it), simulated milliseconds, a spinner while syncing, and time-sync diagnostics with a manual sync button.
- Docs: the credit to [ThinkPadNL](02-prior-art.md) made explicit, and an honest [How this was made](../README.md#how-this-was-made).
- The residual flicker, found: ESPHome's RMT LED driver refills a 48-symbol buffer from an interrupt once per LED, and under Wi-Fi load the refill comes late (ESPHome's docs warn about it). Tested on the clock by A/B: under the same web load the chain with the smaller buffer flickered, mostly green, and swapping firmware moved the flicker with the buffer. **Fix:** chain A on the I2S driver (DMA), chain B on RMT with twice the buffer, refills kept running during flash writes. No flicker under load ([08](08-led-flicker.md)).
- Side finding: a flood of web requests (~47 a second) resets the clock by the task watchdog, whatever the LED driver ([08](08-led-flicker.md#side-finding-a-flood-of-web-requests-resets-the-clock)).
- The firmware was split into a shared `common/ledclock-common.yaml` and one file per board: `ledclock.yaml` became `ledclock-esp32c3.yaml` (same node name, entities and saved settings, so the clock updates over OTA with its presets kept), and `ledclock-esp8266.yaml` (Wemos D1 mini, node `ledclock-2`) was added for a second clock. It builds; not yet tried on a clock. CI now compiles both boards.
- The vertical rainbow, visible now that the flicker is gone, shows some big-digit LEDs out of place: the order of the 2 LEDs inside a segment was never checked. Next on the [Plan](../README.md#plan).

**2026-12-29**

- Opened again for the parts the conversion left behind. Buzzer first: traced to R9 → Q3 → R5, wired to GPIO7, and it worked first time. A first test tune sounded wrong and looked like an active buzzer; a recording showed a passive one that mostly plays overtones near 4 kHz. A sweep put its loudest pitch around 4.15 kHz ([10](10-buzzer.md)).
- Then the light sensor: wired to GPIO3 at R3 (1 MΩ). It never read dark, not even covered, until the flux around the new joint was cleaned off: the residue leaked about 2 µA. After that a dark room and a lit one read about 30 times apart. The LEDs still shine into it, so auto brightness is built but off until it is shielded and tested in daylight ([11](11-light-sensor.md)).

**2026-12-30**

- Foam between the smoked front and the PCB, around the light sensor: no LED light left to measure, and it still sees daylight (2.6 in the room, 23 at the window). Auto brightness now runs, with its levels set by hand; it stays at full brightness until the levels are set or learned ([11](11-light-sensor.md)).
- The buzzer clicked and buzzed at random while idle. Wi-Fi traffic and LED redraws made no difference, and one buzz came and went at a fixed brightness; with its wire moved from GPIO7 to ground it was silent, and reconnecting it fixed it. Again a contact fault that looked like firmware ([10](10-buzzer.md#clicks-and-buzzing-a-bad-connection)).
- Then the IR receiver, wired to GPIO4. It failed at start-up with "out of RMT symbol memory", which was misleading: it couldn't share the LED driver's cache-safe interrupt until its own was made the same. All nine buttons of the original remote read at once. The rows had shown some green flashes that day, so their chain got the RMT memory that was left ([12](12-remote.md)).
- The buttons took three rounds on the clock: Count first started the countdown without showing it, then set only minutes, and now uses the whole face for hours, minutes and seconds. The light sensor's readings were flooding Home Assistant, every 2 s; they are now sent when they change.
- Last, the temperature sensor. The board didn't power it, so nothing there could be read as it was. A first try with the C3's pull-up read too close to the ADC's limit; turned around, with 3.3 V on one leg and the C3's pull-down, it reads well with two wires and no extra part. Still to calibrate ([13](13-temperature.md)).
