# Action's RGB Clock but its an NTP clock!

**Making a simple clock depend on the internet just for the fun of it.**

The Action "RGB Digital Wall Clock" (item 108779 / 3224328, Schou Company A/S) is a cheap, bright, RGB LED clock with a temperature sensor, an ambient light sensor, an IR remote and a buzzer. It has no Wi-Fi and no NTP support. 

This project replaces its brain with an ESP32-C3 (or an ESP8266, not tested tho, had more ESP32s around) running ESPHome, so it can be an NTP clock with nice Home Assistant integration.

![The clock, as sold](hardware/photos/box-front.jpg)

## Features
1. **An NTP clock**: always right, DST included, no buttons to fiddle with. As long as it can reach the internet!

2. **Trying to use everything it has**: 113 individually addressable RGB LEDs, the temperature sensor, the ambient light sensor, the IR receiver and the buzzer. (Buttons honestly not even worried about but it should be simple to implement in an afternoon?)

## Standing on ThinkPadNL's shoulders

This project exists because [ThinkPadNL](https://github.com/ThinkPadNL) got there first. He bought the same clock, opened it up, worked out how the display is driven, turned it into an ESPHome clock and published it in October 2026: **[ThinkPadNL/ActionLEDClock](https://github.com/ThinkPadNL/ActionLEDClock)**. That is the original, worked out by hand. If you're here for this clock, read his README first, and give it a star while you're there.

What we owe him:

- **The way in.** The screws are hidden under the front-plate sticker.
- **The call on the MCU.** The M9F6820 is obscure, so he left it alone and reverse-engineered the display instead. Everything here follows from that decision.
- **The display itself.** With a logic analyser on the lines between the MCU and the LEDs, he found WS2812 LEDs, not a multiplexed display, in four separate chains: R6 (36 LEDs), R1 (32), R2 (25) and R11 (20).
- **Where to cut.** Desolder R6, R1, R2 and R11 and the chains are yours.
- **The LED map.** He lit every LED one at a time with an Arduino sketch and wrote down which segment or icon it is. Our map started from his and only needed one fix (two hour segments swapped, see [02](docs/02-prior-art.md)).
- **Proof that 3.3 V data is enough.** His D1 Mini drives the LEDs directly, below the WS2812 spec on paper, and it works.
- **Proof that it can be done at all**, with a cheap board and ESPHome.

His repository has no licence, so we didn't copy his code: the firmware here is our own. We checked his findings on our unit before building on them ([04](docs/04-options.md)), and they held up. What this repo adds is mostly software on top (presets, colours, effects, an editor) and, still to come, the clock's own sensors and buttons. The hard part, finding out how the thing works, he had already done. More in [02 the original](docs/02-prior-art.md).

## Status

| Item | Status | Details |
|---|---|---|
| USB data | ❌ power-only (6-pin USB-C, no D+/D−) | [01](docs/01-usb-investigation.md) |
| Prior art | ✅ [ThinkPadNL/ActionLEDClock](https://github.com/ThinkPadNL/ActionLEDClock) converted the same clock first, by hand (ESP8266); this builds on it | [credit](#standing-on-thinkpadnls-shoulders) · [02](docs/02-prior-art.md) |
| Original MCU | ✅ M9F6820 (MassesChip, PIC18-derived), bypassed | [03](docs/03-mcu-m9f6820.md) |
| Disassembly | ✅ 8 front-cover screws under the sticker + 8 PCB screws | [05](docs/05-disassembly.md) |
| LEDs | ✅ 4 WS2812 chains (36 + 32 + 25 + 20), map verified (the LED order inside big-digit segments is still to check: [Plan](#plan)) | [hardware](hardware/README.md#led-chains) |
| ESP32-C3 driving all LEDs | ✅ ESPHome's own drivers (I2S + DMA for chain A, RMT for chain B), chains joined in pairs by 2 jumpers; no flicker under load | [06](docs/06-led-conversion.md) · [08](docs/08-led-flicker.md) |
| Clock firmware | ✅ Layered display: presets you save and load (like WLED; 7 built in) with a daily schedule, a nightly sleep window (dark except messages, configurable), segment-level control (raw segments, drawn segments, icon modes), colour per area and per icon (each colon dot can follow the digits or the icons), simulated milliseconds, a spinner while syncing (and on demand, with time-sync diagnostics), 14 position-aware effects, messages on any area from Home Assistant, an editor page with a live preview, animations, alternate views, countdown, scrolling text, timezones, calm (low-flicker) refresh, Home Assistant actions; separate test mode | [firmware](firmware/esphome/README.md) |
| Buzzer | ✅ on the ESP32-C3 (GPIO7 → R9): countdown beep, tunes from Home Assistant | [10](docs/10-buzzer.md) |
| Light sensor | ✅ on the ESP32-C3 (GPIO3 → R3): auto brightness; final calibration once it hangs in its place | [11](docs/11-light-sensor.md) |
| Remote control | ✅ on the ESP32-C3 (GPIO4 → the IR receiver): all nine buttons, with feedback on the display, a beep and Home Assistant events | [12](docs/12-remote.md) |
| Temperature sensor | ✅ on the ESP32-C3 (GPIO1 and 3.3 V → `RT`); not calibrated yet | [13](docs/13-temperature.md) |
| Buttons | 🔍 found on the PCB; still to trace | [hardware](hardware/README.md#peripherals-status) |
| ESP8266 | 🔧 builds from the same code: Wemos D1 mini, 2 jumpers, `neopixelbus` (DMA + UART1); not yet tried on a clock | [firmware](firmware/esphome/README.md#esp8266) · [06](docs/06-led-conversion.md#esp8266-wemos-d1-mini) |

## Docs

- **Research, in order:** [01 USB](docs/01-usb-investigation.md) · [02 ThinkPadNL's original](docs/02-prior-art.md) · [03 MCU](docs/03-mcu-m9f6820.md) · [04 options](docs/04-options.md) · [05 disassembly](docs/05-disassembly.md) · [hardware reference](hardware/README.md)
- **How to convert it:** [06 LED conversion](docs/06-led-conversion.md) (wiring, jumpers, checks, testing) · [firmware](firmware/esphome/README.md) · [07 display architecture](docs/07-display-architecture.md) · [09 saved settings](docs/09-saved-settings.md) · [10 buzzer](docs/10-buzzer.md) · [11 light sensor](docs/11-light-sensor.md) · [12 remote control](docs/12-remote.md) · [13 temperature](docs/13-temperature.md) · [14 ESPHome dashboard](docs/14-esphome-dashboard.md)
- **Our build:** [quirks of our unit and the detours we took](docs/our-build.md). Kept separate so the guide stays the clean path.
- **LED flicker:** [08 why the LEDs flickered and the fix](docs/08-led-flicker.md), tested on the clock.
- **Working with AI agents:** [AGENTS.md](AGENTS.md), the primer for AI coding agents; also [CLAUDE.md](CLAUDE.md) and the project skills in [`.claude/skills/`](.claude/skills/).

## Wiring (ESP32-C3)

Remove R6/R1/R2/R11, check every chain has ground and 5 V, then:

| From | To | Chain |
|---|---|---|
| GPIO10 | R6 pad, LED side | A: hours, PM, weekdays (36) |
| Mon LED DOUT | R1 data (pad, J7 or `COL-1` DIN) | A: minutes, colon, alarm icons (32) |
| GPIO5 | R2 pad, LED side | B: date row (25) |
| 8B LED DOUT | R11 data (pad, J6 or first temperature LED) | B: temperature row, °C/°F, DST (20) |
| GPIO7 | R9, the end away from Q3 | the buzzer, optional ([10](docs/10-buzzer.md)) |
| GPIO3 | R3, the end at the light sensor | the light sensor, optional ([11](docs/11-light-sensor.md)) |
| GPIO4 | the IR receiver's left leg (from the front, legs down) | the remote, optional ([12](docs/12-remote.md)) |
| GPIO1, and 3.3 V | one leg each of `RT` | the temperature sensor, optional ([13](docs/13-temperature.md)) |
| 5V / G | `POWER/+` / GND | don't plug the ESP's USB in at the same time |

With an ESP32-S3 or classic ESP32 (4+ RMT channels), you could wire all four pads directly instead, with a board file of your own (no ready-made one here). Details: [06](docs/06-led-conversion.md#choose-the-wiring).

**ESP8266 (Wemos D1 mini):** the same, with RX (GPIO3) instead of GPIO10 and D4 (GPIO2) instead of GPIO5. Details: [06](docs/06-led-conversion.md#esp8266-wemos-d1-mini).

## Quick start (firmware)

One small file per clock; everything else is shared. For an ESP32-C3:

```sh
cd firmware/esphome
python3 -m venv ../../.venv && . ../../.venv/bin/activate   # once (git-ignored)
pip install -r requirements.txt          # ESPHome, the tested version (2026.12.3)
cp secrets.yaml.example secrets.yaml     # set fallback_password and ota_password (git-ignored)
cp action-rgb-clock-example.yaml action-rgb-clock-kitchen.yaml            # your clock: change the three names in it
esphome run action-rgb-clock-kitchen.yaml --device /dev/ttyACM0   # first time, over USB
```

Then join the hotspot `action-rgb-clock-kitchen` with a phone, choose your Wi-Fi, and open `http://action-rgb-clock-kitchen.local/` (the editor: `/#editor`). Later updates go over Wi-Fi: `--device <ip>`. After one, **leave the clock powered ~1 minute** before unplugging, or it rolls back to the previous firmware.

- **All the steps,** missing LEDs, Wi-Fi built in, renaming: [a new clock](firmware/esphome/README.md#a-new-clock).
- **From the ESPHome dashboard** or Home Assistant instead: [14](docs/14-esphome-dashboard.md).
- **ESP8266 (Wemos D1 mini):** `action-rgb-clock-esp8266.yaml`, with the Wi-Fi from `secrets.yaml` (first flash: `--device /dev/ttyUSB0`).

## Repo layout

```text
README.md                     this file
AGENTS.md                     primer for AI coding agents: build, flash, conventions
CLAUDE.md                     imports AGENTS.md, plus Claude Code specifics (skills, local settings)
.claude/skills/               project skills (index: README.md), shared; .claude/clock.local.env is local
  clock-flash-verify/         flash a build to the clock over Wi-Fi and check nothing broke
  clock-dashboard-upload/     put the firmware files on an ESPHome dashboard (Device Builder)
docs/
  01-usb-investigation.md     does the USB carry data? (no)
  02-prior-art.md             ThinkPadNL's original conversion, which this builds on
  03-mcu-m9f6820.md           the original MCU: specs, pinout, can we reflash it?
  04-options.md               prior-art claims checked, options, board decision
  05-disassembly.md           opening it up
  06-led-conversion.md        how to convert the LEDs: wiring, jumpers, checks, testing
  07-display-architecture.md  how the display is built: layers, overlays, presets, compatibility rules
  08-led-flicker.md           why the LEDs flickered (late RMT refills) and the fix, tested on the clock
  09-saved-settings.md        what is saved where on each board, and how full the ESP8266's store is
  10-buzzer.md                the clock's own buzzer: wiring, response curve, firmware
  11-light-sensor.md          the clock's own light sensor: wiring, readings, auto brightness
  12-remote.md                the clock's own remote: codes, what the buttons do, settings
  13-temperature.md           the clock's own temperature sensor: wiring, settings, calibration
  14-esphome-dashboard.md     building and updating a clock from the ESPHome dashboard
  our-build.md                our unit: quirks, detours, lessons, timeline
hardware/
  README.md                   reference sheet: product, PCB, LED map, peripherals
  buzzer-response.csv/.svg    the buzzer's measured response, 2 to 5 kHz
  photos/                     photos (cropped, EXIF/GPS stripped)
firmware/esphome/
  README.md                   the firmware: build, flash, features, entities, dashboard
  action-rgb-clock-example.yaml       copy this for a clock of your own (ESP32-C3)
  action-rgb-clock.yaml       our first clock (node "action-rgb-clock"): two LEDs missing, Wi-Fi built in
  action-rgb-clock-esp8266.yaml       a clock on an ESP8266 / Wemos D1 mini (node "action-rgb-clock-esp8266")
  action_rgb_clock/           what the clocks share:
    board-esp32c3.yaml        the ESP32-C3 board: platform, pins, LED strips, buzzer, sensors, remote
    ledclock-common.yaml      every clock: entities, Home Assistant actions, Wi-Fi, display loop
    ledclock.h                display engine: LED map, font, screens, animations, effects, presets, test patterns
    editor.js                 editor page served by the clock (http://<ip>/#editor)
  requirements.txt            the ESPHome version it's built with (local venv and CI)
  secrets.yaml.example        copy to secrets.yaml (git-ignored) and fill in
tools/
  usb_probe.sh                USB enumeration test
.github/workflows/
  ci.yml                      CI: the firmware compiles for both boards (no warnings in our code), the editor parses
```

## Plan

- [x] USB data? No: power-only
- [x] Identify product, MCU, prior art
- [x] Open it, photograph both PCB sides, find every peripheral
- [x] All 4 LED chains on ESPHome's driver; LED map verified
- [x] NTP clock: presets (save/load), countdown, text, effects, timezones, calm refresh, Home Assistant actions, test mode
- [x] Presets: save/load, schedule, editor page on the clock, animations, alternate view, hourly show
- [x] LED flicker: late RMT refills, fixed with I2S + DMA on chain A; tested on the clock ([08](docs/08-led-flicker.md))
- [x] **Sleep window** (dark except messages by default, configurable; [firmware](firmware/esphome/README.md#sleep)) and an 8-entry schedule where *Off* = empty. Tested on the C3 clock 2026-12-22: Sleep now / Wake now, a dim message while asleep, a window starting and ending on its own, a restart inside it (back asleep at once), settings and presets kept through the update
- [x] **Power supply** setting (2 A, 1.5 A, 1 A; [firmware](firmware/esphome/README.md#power-supply)). Tested on the C3 clock 2026-12-30: it applies at once and dims a bright white screen
- [ ] Power supply setting: measure a full white screen at each with a USB-C meter; its limits are estimates
- [ ] Measure the clock's draw with a USB-C meter: Dark, Night, Clock. Decides whether switching the LEDs' 5 V at night (a MOSFET; the 2-pin power header is being replaced anyway) is worth it; sleeping the ESP itself isn't ([07](docs/07-display-architecture.md#sleep))
- [x] Firmware builds for an ESP8266 too, from shared code
- [ ] **Fix the LED order inside big-digit segments.** The vertical rainbow (visible now that the flicker is gone) shows some LEDs out of place: the 28 big-digit segments have 2 LEDs each, and the position map assumes the first LED of each pair is the top one (left in a, d, g). That was never checked; the [LED map](docs/06-led-conversion.md#the-led-chains) check only confirmed which segment each LED is in. Plan: a test pattern lighting each pair's first LED red and second blue (red should be top/left everywhere), one look at the clock, then swap the reversed pairs in `ledclock.h` (`HOUR_TENS` … `MIN_ONES`) **and** `editor.js` (`BIG`), which share the mistake, so the editor preview can't show it. Only effect positions and the preview change; digits, Roll and Fade light both LEDs together
- [x] Second clock, on an ESP32-C3 too (the example file with its own names): wired and running since 2027-01-01, Wi-Fi chosen on its hotspot. Its remote doesn't work: the wire to the IR receiver makes no contact ([our build](docs/our-build.md#the-second-clock))
- [x] One small file per clock on top of a shared board file: runs on both clocks since 2027-01-01, under their new names, with all settings kept
- [x] ESPHome 2026.12.3: both clocks run it since 2027-01-01, settings kept
- [ ] Follow "A new clock" from an erased ESP
- [ ] Second clock: confirm all LEDs, calibrate its temperature and auto brightness, try its buzzer
- [ ] ESP8266 (D1 mini), if a clock gets one: wire, flash, test presets across power cuts and OTA, heap and loop time
- [ ] Test: Bluetooth proxy on the C3 clock only (`esp32_ble_tracker` + `bluetooth_proxy`, passive scanning first; the ESP8266 has no BLE). Re-run the [08](docs/08-led-flicker.md) flicker check watching chain B (the rows, still on RMT), watch free heap and loop time for a day, check RAM and flash headroom. Chain B already has all the RMT memory the IR receiver leaves (144 symbols), so if the rows glitch: the proxy behind a switch
- [ ] Light sensor: calibrate once the clock hangs in its place, then try learning ([steps](docs/11-light-sensor.md#when-the-clock-hangs-in-its-place))
- [x] Buzzer: clicks and buzzing when it should be quiet: a bad connection on its wire ([10](docs/10-buzzer.md#clicks-and-buzzing-a-bad-connection))
- [x] Temperature sensor: wired and on the display ([13](docs/13-temperature.md))
- [ ] Temperature sensor: [calibrate](docs/13-temperature.md#calibrate) with the case closed, then watch it for a day
- [ ] Buttons: trace and wire them, if wanted (the remote does the same)
- [x] Buzzer: traced, wired and measured, countdown beep and tunes ([10](docs/10-buzzer.md))
- [x] Light sensor: traced, wired, shielded with foam; auto brightness, with levels set by hand or learned ([11](docs/11-light-sensor.md))
- [x] Remote control: IR receiver wired, all nine buttons read and in use ([12](docs/12-remote.md))
- [ ] Remote control, a first version: refine it with use. Give the Alarm button an alarm (a time, the buzzer, the AL icons), and test [what is left](docs/12-remote.md#tested)
- [x] NTP server set by hand is the one used ([firmware](firmware/esphome/README.md#time-sync)). Tested on the C3 clock 2026-12-30: after a reboot a pool server answered first and the set one 2 s later, and *Sync time now* asks it. An outage of that server was only simulated
- [x] NTP pool: our own [vendor zone](https://www.ntppool.org/en/vendors.html), `esp-action-clock.pool.ntp.org`, which the pool wants from software that ships with it as the default. Assigned 2027-01-02, the bare name only (`0.`–`3.` don't exist)
- [ ] NTP pool zone: flash it and check on the clocks that **Time source** shows it
- [ ] Watch the date and temperature rows for green flashes over some days, with Refresh on *Smooth* (chain B has 144 RMT symbols since 2026-12-30)
- [ ] Add the rest to ESPHome: buttons, alarm
- [ ] Reinforce the USB-C daughterboard, reassemble

## How this was made

To be honest about it: this repo is AI slop. Good slop, I'd like to think, but slop, and built on a person's hand-made work ([ThinkPadNL's](#standing-on-thinkpadnls-shoulders)).

An AI assistant (Claude, by Anthropic) did the research and the writing. It read the datasheets and ThinkPadNL's README, wrote these docs and all of the firmware, and proposed the tests. I did the hands-on part: the USB tests, opening the clock, the photos, desoldering, wiring and jumpers, the multimeter work, and flashing and judging every build on the real clock. Nothing counted as working until it ran on the clock and looked right.

The AI was wrong plenty of times. Several of its theories, and the custom LED drivers it wrote, went nowhere; the actual fault was a missing ground, found with a continuity check. That story is in [our build](docs/our-build.md). Treat the analysis here as a lab notebook, not gospel, and check things on your own unit. If you want to see how this clock was worked out by a person with a logic analyser and some patience, [ThinkPadNL's README](https://github.com/ThinkPadNL/ActionLEDClock) is the one to read.

## Licence

Split the way ESPHome does it; full texts in [LICENSE](LICENSE):

| What | Licence |
|---|---|
| C++ code: [`ledclock.h`](firmware/esphome/action_rgb_clock/ledclock.h) | GPLv3 |
| Everything else: YAML, editor page, tools, docs, photos | MIT |

Compiled firmware contains ESPHome's GPLv3 code, so if you share a firmware binary, the GPLv3 applies to it: offer the source too.

[ThinkPadNL's original](https://github.com/ThinkPadNL/ActionLEDClock) is his own work and isn't covered by this licence. We use his findings about the hardware, with credit, and none of his code.
