---
name: clock-flash-verify
description: Build a branch of this repo's ESPHome LED-clock firmware with the real secrets, flash it to a clock over Wi-Fi (OTA), and prove nothing broke - boot log, LED drivers, saved settings and presets, a few minutes of normal running, decoded crash backtraces. Use this whenever someone wants to flash, update, deploy, OTA, "put this branch on the clock", try a firmware change on the real hardware, roll back, or check the clock after an update, and also when settings or presets went missing after a flash, even if they don't say "verify". Also use it to compare two firmwares on the clock (A/B), since each side is a flash plus a verify.
---

# Flash and verify the LED clock

The clock is a real device on the user's LAN running `firmware/esphome/` from this repo. A flash is cheap to undo (flash the previous firmware again), but it is the user's clock on their wall: a bad build can lose their saved presets, and an OTA that is power-cycled too early rolls back silently. This skill is the routine that makes a flash safe and its result trustworthy.

## Before you start

- **Ask before flashing** unless the user already asked for it in this conversation. Name the branch and the host: "Flash `fix/x` to the clock at 192.168.1.50?"
- **Host:** the clock's IP or `<node>.local`. Take it from the user, or from `.claude/clock.local.env` in the main checkout (`CLOCK_HOST=...`, git-ignored; template `.claude/clock.local.env.example`). Never commit a host or IP.
- **Scripts** are in `scripts/` next to this file: call them by that full path, from anywhere in the repo. Run them with the repo venv active: `.venv/` at the **main** checkout (a worktree has none). Put snapshots and notes in a scratch folder (`$CLAUDE_JOB_DIR/tmp/` if set), never in the repo.
- **What builds:** `build.sh` builds a committed ref (`git archive`), so commit first; uncommitted changes don't reach the clock.

## Secrets

The real `firmware/esphome/secrets.yaml` exists only in the user's main checkout (git-ignored). A worktree may hold a `secrets.yaml` too, but that's a copy of the example. **Never print, cat or grep secrets files**, and never copy the real one into a tracked path. `build.sh` copies it into a scratch build folder outside the repo; those folders hold a copy of it until deleted, so say where they are in your report.

## The routine

0. **Know what's on the clock, and what you'd roll back to:**
   ```bash
   scripts/snapshot.py info <host>      # node, ESPHome version, build time; read-only
   ```
   - The node must match the clock file you'll flash: `action-rgb-clock` → `action-rgb-clock.yaml`, `action-rgb-clock-esp8266` → `action-rgb-clock-esp8266.yaml`. Another node name: a clock whose file isn't in this repo; ask for it. ESPHome's OTA doesn't check this.
   - The ESPHome version should equal `firmware/esphome/requirements.txt`. If the new build would change it, stop and say so: a version that changes how settings are keyed resets every restored setting.
   - **The rollback target** is the firmware running now, not "main": find its commit from the build time (`git log --all --before=…`), the last build you flashed, or ask. Local `main` can be stale (fetch first and use `origin/main`), and refs from before the board split have one `ledclock.yaml` instead of the board files. Build the rollback now too, so it's ready.

1. **Check the change can't lose settings**, before building:
   ```bash
   git diff <running-ref> <new-ref> -- firmware/esphome/ | grep -n -E 'ledclock_presets_v2|struct PresetData|struct Meta|PRESET_FORMAT|^[-+] *name:|options:|restore_value'
   ```
   What keys what: each restored entity's value is keyed by the hash of its name, so a **renamed entity** loses only its own value. Presets are keyed by `fnv1_hash("ledclock_presets_v2")` in `ledclock.h`: a changed string, or a changed `PresetData`/`Meta` size, makes the firmware find nothing and write the built-ins again (the ESP8266 rewrites its own flash sectors within seconds). Options added anywhere but the end of a select list shift saved choices. The node name doesn't key anything on the ESP32, but a new one is a new device to Home Assistant. Any of these: stop and tell the user before flashing.

2. **Build** the new ref (and the rollback), in a scratch copy:
   ```bash
   scripts/build.sh <git-ref> <board-file>          # prints BUILD_DIR=…, RAM/flash, warnings
   ```
   Anything above 0 warnings in our code fails CI: stop and fix first.

3. **Snapshot** the clock's settings before touching it:
   ```bash
   scripts/snapshot.py save <host> $SCRATCH/before.json
   ```
   It records the preset list (the user's own presets live only on the clock), the active preset, layout, colours, brightness, timezone, the schedule (times and presets), the sleep window and custom text. Every entity should be saved (`saved N/N`); one this firmware doesn't have yet (the schedule slots 5–8 and the sleep window came with #5) shows as missing, and is reported as *not compared* later. Preset contents aren't readable over the web API, only names. If the clock doesn't answer, say so and stop: you can't verify against nothing.

4. **Flash and watch the boot:**
   ```bash
   scripts/flash.sh <build-dir> <board-file> <host>
   ```
   OTA upload, then ~80 s of log. Read the summary for: the LED driver lines (C3: `i2s_clockless_led_strip` on pin 10 and `esp32_rmt_led_strip` pin 5 with its `RMT Symbols`; ESP8266: `neopixelbus`), any `[E]` line, `no free tx channels`, a `CRASH DETECTED` report, and **`Boot seems successful`**. On the C3, until that line appears (about a minute after boot), a reset rolls the firmware back: tell the user not to unplug it, and if the summary says not yet validated, watch longer (`watch.sh … 60`). The log connects after the clock has booted, so the very first boot lines may be missing: step 5 is what checks settings. `snapshot.py info` again confirms the new build time (not a silent rollback).

5. **Compare settings:**
   ```bash
   scripts/snapshot.py save <host> $SCRATCH/after.json && scripts/snapshot.py compare $SCRATCH/before.json $SCRATCH/after.json
   ```
   Everything should be identical, and nothing *not compared*. A difference is a regression even if the clock looks fine (step 1 lists the causes): report it and offer the rollback. A schedule switching presets during the window also shows here, so check the time against the schedules before blaming the firmware.

6. **Watch normal running** (default 300 s; one log connection, the same load Home Assistant puts on it):
   ```bash
   scripts/watch.sh <build-dir> <board-file> <host> 300
   ```
   Expect: no reset (uptime keeps growing), no `CRASH`, at most a few "took a long time" warnings under ~100 ms (a settings save to flash takes ~80 ms). Seconds-long stalls are a problem.

7. **Ask the user to look at the clock** while 6 runs: you can't see the LEDs. Ask about flicker (which digits, what colour), frozen digits, and whatever the change was meant to fix. To show a test pattern, use **Mode → Test**: Mode isn't saved (always Live at boot). Changing Effect, Preset or colours changes saved settings: put back anything you changed.

## When settings are already gone

If the user reports lost presets or settings after a flash that didn't go through this routine (no `before.json`):

- **Change nothing on the clock** first: on the C3 the old values are almost always still in flash under the old keys, and saving presets now can overwrite slots.
- Find the cause with the step 1 diff between the firmware before and the one now on the clock.
- The fix is to **flash the previous firmware back** (with the user's go-ahead: they said what they want touched), then `snapshot.py save` and check the preset list and settings are back. Make the change again with the keys kept, or with a migration.
- What doesn't come back: on the ESP8266 the presets live in two flash sectors that the new firmware rewrites within seconds of booting, and if the preset size kept its key but changed, the built-ins were written over the first slots. Say so plainly rather than promise a full recovery.

## Reading crashes

ESPHome reports the previous boot's crash once the log connects, and decodes the backtrace when the build directory has `firmware.elf` (the scripts run from the build directory for this reason). `Reason: Task wdt` means something held the CPU for ~5 s. Where the backtrace points tells you who:

| Backtrace in | Meaning |
|---|---|
| lwIP (`tcp_input`, `tcpip_thread`, `inet_chksum`) or the HTTP server (`httpd_*`, `http_parser_*`) | Network flood. Known: ~47 web requests a second resets the clock on every firmware (docs/08). Was something hammering `/face`? |
| `ledclock.h` / `main.cpp` | Our code. Read the frame, it is probably a loop or a blocking call |
| LED drivers (`rmt_*`, `i2s_*`) | A driver problem: compare with docs/08 before changing driver settings |

Decode by hand if needed, with the ELF of the build that crashed:

| Board | ELF | addr2line |
|---|---|---|
| ESP32-C3 (ESP-IDF) | `<build-dir>/.esphome/build/<node>/build/firmware.elf` | `~/.cache/esphome/idf/tools/riscv32-esp-elf/*/riscv32-esp-elf/bin/riscv32-esp-elf-addr2line` |
| ESP8266 (Arduino) | `<build-dir>/.esphome/build/action-rgb-clock-esp8266/.pioenvs/action-rgb-clock-esp8266/firmware.elf` | `~/.cache/esphome/arduino8266/toolchains/*/bin/xtensa-lx106-elf-addr2line` |

```bash
<addr2line> -pfiaC -e <elf> 0x42058DCA 0x4204F970
```

## Rolling back

Flash the rollback build from step 0 with step 4, then steps 5–6. Ask first, unless the user already said to roll back on failure; if the new firmware boot-loops, tell them at once (an unvalidated C3 rolls back by itself after a reset).

## Reporting

Finish with a short table: build (ref, RAM, flash, warnings), boot (drivers, boot validated?), settings (N/N identical, differences, not compared), normal running (minutes, resets, worst stall), what the user saw, the rollback build's folder. Say plainly what you could not check (the LEDs themselves, unless the user looked; preset contents).

## Don'ts, and why

- Don't run load tests here (`curl` loops on `/face`): they reset the clock by watchdog and prove nothing about a normal update. Flicker A/B tests follow docs/08 and are their own job.
- Don't flash one board's firmware to the other clock, and don't rename a clock in passing: Home Assistant keeps the device, but its actions and events carry the name, so automations that use them stop working.
- Don't leave background log watchers or loops running when you finish: stop the ones you started.
