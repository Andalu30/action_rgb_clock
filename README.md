# ledclock

![The clock, as sold](hardware/photos/box-front.jpg)

Reverse-engineering the **Action "RGB Digital Wall Clock"** (item 108779 / 3224328, Schou Company A/S) and replacing its brain with an **ESP32 running ESPHome**:

1. **An NTP clock**: always right, DST included, no buttons to fiddle with.
2. **Using everything it has**: 113 individually addressable RGB LEDs, the temperature sensor, the ambient light sensor, the IR remote, 4 buttons and the buzzer.

## Status

| Item | Status | Details |
|---|---|---|
| USB data | ❌ power-only (6-pin USB-C, no D+/D−) | [01](docs/01-usb-investigation.md) |
| Prior art | ✅ [ThinkPadNL/ActionLEDClock](https://github.com/ThinkPadNL/ActionLEDClock) converted the same clock (ESP8266) | [02](docs/02-prior-art.md) |
| Original MCU | ✅ M9F6820 (MassesChip, PIC18-derived), bypassed | [03](docs/03-mcu-m9f6820.md) |
| Disassembly | ✅ 8 front-cover screws under the sticker + 8 PCB screws | [05](docs/05-disassembly.md) |
| LEDs | ✅ 4 WS2812 chains (36 + 32 + 25 + 20), map verified | [hardware](hardware/README.md#led-chains) |
| ESP32-C3 driving all LEDs | ✅ ESPHome's own `esp32_rmt_led_strip`, chains joined in pairs by 2 jumpers | [06](docs/06-led-conversion.md) |
| Clock firmware | ✅ Layered display: presets you save and load (like WLED; 7 built in) with a daily schedule, segment-level control (raw segments, drawn segments, icon modes), colour per area and per icon (each colon dot can follow the digits or the icons), simulated milliseconds, a spinner while syncing (and on demand, with time-sync diagnostics), 14 position-aware effects, messages on any area from Home Assistant, an editor page with a live preview, animations, alternate views, countdown, scrolling text, effects, timezones, calm (low-flicker) refresh, Home Assistant actions; separate test mode | [firmware](firmware/esphome/README.md) |
| Temperature, light sensor, IR, buttons, buzzer | 🔍 found on the PCB; pins still to trace | [hardware](hardware/README.md#peripherals-status) |

## Docs

- **Research**, in order: [01 USB](docs/01-usb-investigation.md) · [02 prior art](docs/02-prior-art.md) · [03 MCU](docs/03-mcu-m9f6820.md) · [04 options](docs/04-options.md) · [05 disassembly](docs/05-disassembly.md) · [hardware reference](hardware/README.md)
- **How to convert it:** [06 LED conversion](docs/06-led-conversion.md) (wiring, jumpers, checks, testing) · [firmware](firmware/esphome/README.md) · [07 display architecture](docs/07-display-architecture.md)
- **Our build:** [quirks of our unit and the detours we took](docs/our-build.md). Kept separate so the guide stays the clean path.

## Wiring (ESP32-C3)

Remove R6/R1/R2/R11, check every chain has ground and 5 V, then:

| From | To | Chain |
|---|---|---|
| GPIO10 | R6 pad, LED side | A: hours, PM, weekdays (36) |
| Mon LED DOUT | R1 data (pad, J7 or `COL-1` DIN) | A: minutes, colon, alarm icons (32) |
| GPIO5 | R2 pad, LED side | B: date row (25) |
| 8B LED DOUT | R11 data (pad, J6 or first temperature LED) | B: temperature row, °C/°F, DST (20) |
| 5V / G | `POWER/+` / GND | don't plug the ESP's USB in at the same time |

With an ESP32-S3 or classic ESP32 (4+ RMT channels), wire all four pads directly instead. Details: [06](docs/06-led-conversion.md).

## Quick start (firmware)

```sh
cd firmware/esphome
cp secrets.yaml.example secrets.yaml     # Wi-Fi + passwords, git-ignored
python3 -m venv ../../.venv && . ../../.venv/bin/activate   # once (git-ignored)
pip install -r requirements.txt          # ESPHome, the tested version (2026.11.1)
esphome run ledclock.yaml --device /dev/ttyACM0   # first time, over USB
esphome run ledclock.yaml --device <ip>          # afterwards, over Wi-Fi
```

On an intact board set `temp_hundreds_removed: "0"` and `chain_b_leds: "45"` in `ledclock.yaml` (ours is missing two LEDs). Then open `http://<ip>/` (the editor: `http://<ip>/#editor`). After an update over Wi-Fi, **leave it powered ~1 minute** before unplugging, or it rolls back to the previous firmware. Details: [firmware/esphome/README.md](firmware/esphome/README.md), including [adding it to an ESPHome dashboard](firmware/esphome/README.md#esphome-device-builder-dashboard).

## Repo layout

```
docs/
  01-usb-investigation.md   does the USB carry data? (no)
  02-prior-art.md           existing ESPHome conversion of this exact clock
  03-mcu-m9f6820.md         the original MCU: specs, pinout, can we reflash it?
  04-options.md             prior-art claims checked, options, board decision
  05-disassembly.md         opening it up
  06-led-conversion.md      how to convert the LEDs: wiring, jumpers, checks, testing
  07-display-architecture.md how the display is built: layers, overlays, presets, compatibility rules
  08-led-flicker.md         why the LEDs flickered (late RMT refills) and the fix, tested on the clock
  our-build.md              our unit: quirks, detours, lessons, timeline
hardware/
  README.md                 reference sheet: product, PCB, LED map, peripherals
  photos/                   photos (cropped, EXIF/GPS stripped)
firmware/esphome/
  ledclock.yaml             the firmware: entities, Home Assistant actions, display loop
  ledclock.h                display engine: LED map, font, screens, animations, effects, presets, test patterns
  editor.js                 editor page served by the clock (http://<ip>/#editor)
  requirements.txt          the ESPHome version it's built with (local venv and CI)
tools/
  usb_probe.sh              USB enumeration test
.github/workflows/
  ci.yml                    CI: the firmware compiles (no warnings in our code), the editor parses
```

## Plan

- [x] USB data? No: power-only
- [x] Identify product, MCU, prior art
- [x] Open it, photograph both PCB sides, find every peripheral
- [x] All 4 LED chains on ESPHome's driver; LED map verified
- [x] NTP clock: presets (save/load), countdown, text, effects, timezones, calm refresh, Home Assistant actions, test mode
- [x] Presets: save/load, schedule, editor page on the clock, animations, alternate view, hourly show
- [ ] Trace temperature sensor, light sensor, IR receiver, buttons, buzzer to MCU pins; measure the NTC divider
- [ ] Add them to ESPHome: temperature on its row, auto-brightness, remote, buttons, alarm
- [ ] Reinforce the USB-C daughterboard, reassemble

## How this was made

This project was researched, written and coded with an AI assistant (Claude, by Anthropic). The assistant dug through datasheets and the prior art, wrote these docs and the ESPHome firmware, and proposed the tests. Everything on the real hardware was done by hand and checked on the clock itself: the USB tests, opening it up, the photos, desoldering, wiring and jumpers, multimeter work, and flashing and judging every firmware build.

Not every idea worked. Several of the assistant's theories and custom drivers turned out to be wrong turns; the actual fault was a missing ground. That story is written up honestly in [our build](docs/our-build.md). Treat the analysis here as a carefully checked lab notebook, not as gospel, and verify on your own unit.
