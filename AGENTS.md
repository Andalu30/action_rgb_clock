# AGENTS.md

A primer for AI agents (Claude, Codex, Copilot and the like) working in this repo. It's the one source: `CLAUDE.md` imports it. People should start at [README.md](README.md).

## What this is

ESPHome firmware and a write-up for the **Action "RGB Digital Wall Clock"** (113 WS2812 LEDs, 4 chains), with the original MCU cut off and an ESP driving the LEDs: an NTP clock with presets, effects, an editor page and Home Assistant actions.

- **It builds on [ThinkPadNL/ActionLEDClock](https://github.com/ThinkPadNL/ActionLEDClock)**, the hand-made original: the screws under the sticker, the 4 WS2812 chains, the resistors to lift and the first LED map all came from there. That repo has no licence: **never copy its code**; findings are credited in README and [docs/02](docs/02-prior-art.md). Keep that credit prominent when you edit docs.
- **This repo is AI-made** and says so ([README, "How this was made"](README.md#how-this-was-made)). The owner does the hardware and judges every build on the real clock. Several AI theories here were wrong before ([docs/our-build.md](docs/our-build.md)): treat analysis as a lab notebook, and prefer a test on the clock over a confident explanation.

## Layout

| Path | What |
|---|---|
| `firmware/esphome/action-rgb-clock-example.yaml` | The clock file to copy for a new clock: names only, Wi-Fi chosen on the hotspot |
| `firmware/esphome/action-rgb-clock.yaml` | **Our first clock**, node `action-rgb-clock`: names, two LEDs missing, Wi-Fi built in |
| `firmware/esphome/action_rgb_clock/board-esp32c3.yaml` | The ESP32-C3 board, included by the two above: platform, logger, pins, LED drivers, buzzer, sensors, remote |
| `firmware/esphome/action-rgb-clock-esp8266.yaml` | Board and clock in one: Wemos D1 mini, node `action-rgb-clock-esp8266`. Not yet run on a clock |
| `firmware/esphome/action_rgb_clock/ledclock-common.yaml` | Everything board-independent: entities, Home Assistant actions, the 20 ms display loop |
| `firmware/esphome/action_rgb_clock/ledclock.h` | Display engine: LED map, font, layers, effects, presets, ESP8266 flash store |
| `firmware/esphome/action_rgb_clock/editor.js` | The editor page the clock serves (`web_server: js_include`) |
| `firmware/esphome/requirements.txt` | The ESPHome version everything is built and tested with |
| `docs/01`–`14`, `docs/our-build.md` | Research, the conversion guide, display architecture, the flicker investigation, what is saved where, the buzzer, the light sensor, the remote, the temperature sensor, the ESPHome dashboard, our units' history |
| `tools/saved_settings.py` | Adds up what a board saves in ESPHome's store; the ESP8266's 128 words overflow silently ([docs/09](docs/09-saved-settings.md)) |
| `tools/light_leak.py` | Measures how much of the clock's own light reaches its light sensor ([docs/11](docs/11-light-sensor.md)) |
| `hardware/README.md` | Reference sheet: PCB, LED map, peripherals |
| `.claude/skills/` | Project skills: [flash and verify](.claude/skills/clock-flash-verify/SKILL.md), [dashboard upload](.claude/skills/clock-dashboard-upload/SKILL.md), and proposals ([index](.claude/skills/README.md)) |
| `.github/workflows/ci.yml` | CI: both boards compile, no warnings in our code, the saved settings fit, `editor.js` parses |

## Build and check

```bash
python3 -m venv .venv && . .venv/bin/activate     # once, at the repo root (git-ignored)
pip install -r firmware/esphome/requirements.txt
cd firmware/esphome
cp secrets.yaml.example secrets.yaml              # only if missing: placeholders compile fine
esphome config action-rgb-clock-example.yaml              # and every other action-rgb-clock*.yaml
esphome compile action-rgb-clock-example.yaml             # and action-rgb-clock.yaml, action-rgb-clock-esp8266.yaml
node --check action_rgb_clock/editor.js
python ../../tools/saved_settings.py action-rgb-clock-esp8266.yaml --no-generate   # after a compile
```

**Done means CI would pass:** every `action-rgb-clock*.yaml` validates, the example, `action-rgb-clock.yaml` and `action-rgb-clock-esp8266.yaml` compile, the ESP8266's saved settings fit (`tools/saved_settings.py`; run it whenever you add or remove a saved setting), and `grep -E "(src/main\.cpp|ledclock\.h):[0-9]+:[0-9]+: warning:"` on the compile log finds nothing (the YAML lambdas end up in `main.cpp`). Report RAM and flash for a firmware change (ESPHome 2026.12.3: C3 134,688 B RAM, 1,096,602 B flash; ESP8266 53,028 B / 553,708 B; CI lists them in each run's summary).

## Rules that protect the clock and the user

- **Flashing is the user's call.** Ask before any `esphome run`/`upload` to a real device, naming the branch and the host. Use the [flash-and-verify skill](.claude/skills/clock-flash-verify/SKILL.md): it snapshots settings, watches the boot and compares after.
- **Don't rename entities, or a clock in passing.** Home Assistant keeps a renamed clock (it goes by the hardware address), but its actions and events carry the node name, so automations break. A renamed entity loses its saved value: ESPHome keys each restored setting by a hash of the entity's name. Presets are keyed separately by `ledclock.h` (`fnv1_hash("ledclock_presets_v2")` + slot): don't change that string unless you migrate them. To check a change, compare the entity lines of the generated `main.cpp` (`.esphome/build/<node>/src/main.cpp`) before and after: `Application::configure_select(sel_preset, ESPHOME_PSTR("Preset"), 985407672, …)` carries the name and, as the number, the hash that keys its saved value (`grep -oE 'configure_[a-z_]*\([a-z_0-9]*, ESPHOME_PSTR\("[^"]*"\), [0-9]*' main.cpp`). Before ESPHome 2026.12 it was `App.register_select(…)` with another hash.
- **Bumping ESPHome** (`requirements.txt`): a version that changes how settings are keyed can reset every restored setting on the clock (not the presets). Read the release notes for preference/migration changes, and verify on the clock with the flash-and-verify skill before merging a bump. 2026.12 was such a change: on the ESP32 it copies each value from its old key at the first start, and both our clocks kept their settings (2027-01-01). ESPHome will drop that step some day, so **bring a clock that still runs 2026.11 or older to 2026.12.3 before anything newer**.
- **Don't go back to ESPHome 2026.11 or older** on a clock that has run 2026.12: it would read the old keys, with the values from before the update.
- **Keep the first clock's built-in Wi-Fi** (`wifi:` in `action-rgb-clock.yaml`). Without it, the next update takes the clock off the network until someone joins its hotspot.
- **Secrets:** the real `firmware/esphome/secrets.yaml` lives only in the user's main checkout. Never print it, commit it, or copy it into a tracked path. Build for flashing in a scratch copy outside the repo.
- **OTA rollback (C3):** after an OTA update the clock must stay powered until the log says `Boot seems successful` (~1 minute), or it rolls back silently.
- **Don't flood the clock's web server.** ~47 requests a second resets it by task watchdog on every firmware ([docs/08](docs/08-led-flicker.md#side-finding-a-flood-of-web-requests-resets-the-clock)). Load tests: 1–2 loops, short runs, and stop them when done.
- **No custom LED drivers.** Use ESPHome's maintained ones. A custom driver turned a missing ground into a week of plausible software theories ([our build](docs/our-build.md)).
- **Only the first clock's file is in the repo.** Other clocks' files, and their names, stay out of it, docs and commit messages included.
- **Hosts and URLs** come from the user or `.claude/clock.local.env` (git-ignored). Don't commit IPs.

## Hardware facts you'll need

| | ESP32-C3 (our clocks) | ESP8266 |
|---|---|---|
| Chain A: R6 → jumper → R1, 68 LEDs | GPIO10, `i2s_clockless_led_strip` (I2S + DMA) | GPIO3, `neopixelbus` DMA |
| Chain B: R2 → jumper → R11, 45 LEDs (43 on our unit) | GPIO5, `esp32_rmt_led_strip`, `rmt_symbols: 144` | GPIO2, `neopixelbus` UART1 |
| Buzzer: R9 (end away from Q3) | GPIO7, `ledc` + `rtttl`, passive, loudest ~4.15 kHz ([docs/10](docs/10-buzzer.md)) | not wired |
| Light sensor: R3 (end at the sensor) | GPIO3, `adc` in two ranges (with and without the pin's pull-down); auto brightness, off by default; needs foam against LED light ([docs/11](docs/11-light-sensor.md)) | not wired |
| IR receiver: left leg (from the front, legs down) | GPIO4, `remote_receiver`, `rmt_symbols: 48`. Shares the RMT interrupt with chain B: both must be cache-safe (`CONFIG_RMT_TX_ISR_CACHE_SAFE`, `CONFIG_RMT_RX_ISR_CACHE_SAFE`), or it fails at start-up ([docs/12](docs/12-remote.md)) | not wired |
| Thermistor `RT`: one leg to 3.3 V, the other to the pin | GPIO1, `adc` with the pin's pull-down; not calibrated yet ([docs/13](docs/13-temperature.md)) | not wired |
| Presets | ESPHome preferences (NVS) | Two flash sectors of our own at 0x100000 (`FlashPair`), with the schedule, the live settings presets cover and the NTP server |
| Other saved settings | ESPHome preferences (NVS), no practical limit | ESPHome's store: 512 bytes (128 words), nearly full; check with `tools/saved_settings.py` |

- WS2812, GRB. Big digits: 2 LEDs per segment; small digits and icons: 1.
- Our unit is missing the temperature hundreds "1": `temp_hundreds_removed: "2"`, `chain_b_leds: "43"`. An intact board: `"0"`, `"45"`.
- **Why I2S on chain A:** ESPHome's RMT driver refills its buffer from an interrupt; with small buffers, Wi-Fi load made refills late and the LEDs flickered green. Found and fixed by A/B on the clock: [docs/08](docs/08-led-flicker.md). Don't put both C3 chains back on RMT with small buffers.
- C3 pins: keep LED data off strapping pins 2/8/9 and GPIO21; GPIO0–4 are the only ADC pins with Wi-Fi on (GPIO3: the light sensor, GPIO1: the thermistor, GPIO4: the IR receiver).
- Time: ESPHome 2026 doesn't set libc's `TZ` on the ESP32. Use `epoch_to_local_tm()` with `get_global_tz()`, never `localtime()`.
- **Known open bug:** in the big digits, the effect positions (`place()` in `ledclock.h`) and the editor preview (`BIG` in `editor.js`) assume each segment's first LED is the top/left one; some aren't. The editor preview shares the mistake, so it can't be used to find them. See README "Plan".

## Conventions

- **Docs:** British spelling (colour, behaviour, licence), short direct sentences, tables for reference data, relative links. Numbered docs are `docs/NN-name.md` with `# NN — Title`. Say what was **tested on the clock** versus inferred from code; record test results with the date. History (`our-build.md`, test logs) is kept as history: add a dated note rather than rewriting it.
- **Firmware:** new settings go at the end of select option lists and into `PresetData`'s spare bytes (0 = the old meaning), so saved presets survive updates. Board-specific things go in board files, never in the common file; what is special about one clock goes in its clock file.
- **Open work** lives in README "Plan". Add to it rather than to a separate TODO file.
- **Git:** work on a branch, never on `main`; PRs are squash-merged. One concern per branch where possible (the owner reviews and merges them separately). Commits written with an AI end with a `Co-Authored-By:` line naming the model.
