# ESPHome firmware

ESPHome firmware for the clock, tested with **ESPHome 2026.11.1**. One shared configuration, and a small file per board:

| Board | File | Node name | Status |
|---|---|---|---|
| **ESP32-C3** (C3 "Super Mini": ESP32-C3FH4, 4 MB flash, native USB), ESP-IDF | [`ledclock-esp32c3.yaml`](ledclock-esp32c3.yaml) | `ledclock` | ✅ our clock |
| **ESP8266** (Wemos D1 mini, 4 MB flash), Arduino | [`ledclock-esp8266.yaml`](ledclock-esp8266.yaml) | `ledclock-2` | 🔧 builds; not yet tried on a clock ([ESP8266](#esp8266)) |

| File | What |
|---|---|
| `ledclock-<board>.yaml` | The board: platform, logger, the two LED strips (`strip_a`, `strip_b`) and their pins and current limits, node name, which LEDs the unit is missing. **Build this one.** |
| [`common/ledclock-common.yaml`](common/ledclock-common.yaml) | Everything else, the same on every board: entities, Home Assistant actions, Wi-Fi/API/OTA/web server, NTP, the 20 ms display loop. Pulled in by the board file (`packages:`), not built on its own |
| [`ledclock.h`](ledclock.h) | Display engine: LED map, 7-segment font, screen renderer, animations, effects, presets + schedule, timezones, test patterns. Board differences are marked `USE_ESP32` / `USE_ESP8266` |
| [`editor.js`](editor.js) | The [editor page](#editor-page), served by the clock (`web_server: js_include`) |
| `secrets.yaml.example` | Copy to `secrets.yaml` (git-ignored) |

**Which file to edit:** pins, LED driver, number of LEDs, node name, logger, platform options: the board file. Anything you see on the clock or in Home Assistant (entities, actions, the display loop): the common file or `ledclock.h`, and it changes on every board. A new board: copy the nearest board file, keep the ids `strip_a` and `strip_b`, give it its own `name`.

## Build and flash

```sh
python3 -m venv ../../.venv && . ../../.venv/bin/activate   # once; the repo ignores .venv/
pip install -r requirements.txt           # ESPHome, the tested version
cp secrets.yaml.example secrets.yaml      # fill in Wi-Fi + passwords

# ESP32-C3 (our clock)
esphome run ledclock-esp32c3.yaml --device /dev/ttyACM0   # first time: USB
esphome run ledclock-esp32c3.yaml --device <ip>          # then: Wi-Fi (OTA)
esphome logs ledclock-esp32c3.yaml --device <ip>         # live log

# ESP8266 (D1 mini)
esphome run ledclock-esp8266.yaml --device /dev/ttyUSB0  # first time: USB
esphome run ledclock-esp8266.yaml --device <ip>          # then: Wi-Fi (OTA)
```

`esphome compile ledclock-<board>.yaml` only builds. The first ESP8266 build downloads its toolchain (much smaller than ESP-IDF).

Missing LEDs: our C3 unit lacks the temperature hundreds "1", so its file has `temp_hundreds_removed: "2"` and `chain_b_leds: "43"` ([our build](../../docs/our-build.md)); an intact board (the ESP8266 file's default) has `"0"` and `"45"`.

The C3 file used to be `ledclock.yaml`. The node name (`ledclock`), entity names and saved settings are unchanged, so the clock updates over OTA as before, presets included.

**CI** ([`.github/workflows/ci.yml`](../../.github/workflows/ci.yml)) runs on every pull request and push to `main`: for each board file, `esphome config` and `esphome compile` with the version in `requirements.txt` and the example secrets, failing on any compiler warning in `ledclock.h` or the YAML lambdas; plus `node --check editor.js`. To bump ESPHome, change `requirements.txt` and let CI build it. CI also lists each board's RAM and flash use in the run's summary.

Build size with ESPHome 2026.11.1 (as of 2026-12-22, as `esphome compile` reports it):

| Board file | RAM | Flash |
|---|---:|---:|
| `ledclock-esp32c3.yaml` | 125,802 B | 1,102,168 B |
| `ledclock-esp8266.yaml` | 53,380 B | 563,220 B |

### Gotchas

- **OTA rollback (ESP32-C3):** after an update over Wi-Fi, leave the clock powered **~1 minute** until the log says `Boot seems successful`. A reset before that makes the bootloader roll back to the previous firmware.
- **Don't flood the web server:** dozens of requests a second (a script, a scanner) can starve the main loop until the watchdog resets the clock ([docs/08](../../docs/08-led-flicker.md#side-finding-a-flood-of-web-requests-resets-the-clock)). The editor (2 a second) and Home Assistant are fine. Seen on the C3; expect the same or worse on the ESP8266.
- **Two 5 V sources:** the ESP board is powered from the clock's 5 V. Don't plug its USB in at the same time unless the board has a diode on VBUS.
- **C3 pins:** keep LED data off the strapping pins (GPIO2/8/9) and GPIO21 (boot log). GPIO0–4 are the only ADC pins usable with Wi-Fi on: GPIO3 reads the light sensor, GPIO1 the thermistor.
- **Time:** ESPHome 2026 doesn't set libc's `TZ` on the ESP32, so `localtime()` returns UTC. Use ESPHome's `epoch_to_local_tm()` with `get_global_tz()` (as `ledclock.h` does, on every board).
- The editor may flag `!secret` / `!lambda` as unknown YAML tags; ESPHome handles them fine.

## ESP8266

For a second clock on a **Wemos D1 mini** (4 MB). Same wiring idea as the C3: the chains joined in pairs by 2 jumpers, 2 data wires. It builds; it hasn't run on a clock yet.

| From | To | Driver (`neopixelbus`) |
|---|---|---|
| GPIO3 (RX, pin "RX") | R6 pad, LED side (chain A) | `esp8266_dma`: I2S DMA, only on GPIO3 |
| GPIO2 (pin "D4") | R2 pad, LED side (chain B) | `esp8266_uart` bus 1: UART1 TX, only on GPIO2 |
| 5V / G | `POWER/+` / GND | as on the C3 |

Both are the ESP8266's hardware ways to send WS2812 data: no CPU timing, so Wi-Fi interrupts can't garble a frame (bit-bang on other pins would). Wiring and the jumpers: [docs/06](../../docs/06-led-conversion.md#esp8266-wemos-d1-mini).

- **GPIO3** is also the USB serial chip's TX line (through a resistor on the D1 mini). Logs still go out on GPIO1 (`logger: hardware_uart: UART0`); nothing can be typed in, which ESPHome doesn't need. While flashing over USB, chain A shows noise.
- **GPIO2** is a strapping pin (must be high at boot: the D1 mini pulls it up, and an LED input doesn't pull it down) and carries the board's blue LED, which flickers with the data. The logger must not use UART1.
- **Saved settings:** ESPHome keeps an ESP8266's saved settings in 512 bytes of flash in all (`restore_from_flash: true`), far less than this firmware's (presets alone: 16 × 148 bytes). So on the ESP8266 the presets, the schedule, the active preset, the live settings a preset covers (layout, behaviour, colour choices, effect, custom text, drawn segments) and the NTP server go into **two flash sectors of the clock's own** (at 0x100000, 1 MB into the flash, between the firmware and where an OTA update is staged; `FlashPair` in `ledclock.h`; written alternately, so a power cut loses at most the last change). The live settings are written 5 s after the last change (at most a minute later). The rest (lights, timezone, the sleep window, the clock-wide settings) is ESPHome's as usual: 122 of its 128 words. Not kept across a reboot: the **Message** text. The full map, and the tool that checks the fit (CI runs it): [docs/09](../../docs/09-saved-settings.md).
- **RAM and speed:** about 80 KB of RAM for everything, and an 80 MHz CPU without floating point. The **Free heap**, **Largest free block** and **Loop time** sensors (Diagnostics, ESP8266 only) show how it copes; watch them with the editor open and an animated effect on.
- **No OTA rollback** as on the C3: a firmware that boots but misbehaves stays until the next upload (ESPHome's safe mode still catches boot loops).

Everything else (editor and live preview, time-sync diagnostics, presets, effects, Home Assistant actions) is the same code on both boards.

## Modes

**Mode** (always **Live** after a reboot):

- **Live:** the clock, built in layers (details: [docs/07](../../docs/07-display-architecture.md)):
  1. **the screen:** what each area shows, the icons, the behaviour (animations, alternate view, on the hour) and the colours per area;
  2. **drawn segments:** any LEDs lit on top, down to a single segment or icon;
  3. **the countdown**, on its area while it runs;
  4. **messages and pop-ups** ([overlays](#messages-overlays)), each on one area for a while.

  The first two are what **presets** save and load, like WLED's (see [Presets](#presets)); a [schedule](#schedule) can load them at set times. All of it can be edited on the [editor page](#editor-page), which shows what the LEDs show, live.

  | Area | Where | Can show |
  |---|---|---|
  | Big digits | left and centre, HH:MM | time, minutes:seconds, countdown, day+month, temperature, custom text, off, **ISO date**, month+day, year, weekday, value |
  | Small row | top right ("1" + 2 digits, °C/°F) | temperature, seconds, custom text, off, minutes, hours, day, month, year (2 digits), weekday (2 letters), value |
  | Date row | bottom right ("1" + 3 digits, M and D) | month/day, seconds, milliseconds (real or simulated, below), temperature, custom text, timezone, off, 12-hour time (`1259`: the half digit is exactly an hour's tens), weekday (3 letters), day of year, ISO week number, value |

  **Value** is a number Home Assistant sends (`set_value`: humidity, CO₂, a count…), as large as the area fits (big digits −999..9999, bottom right up to 1999, top right up to 199; beyond: `Hi`/`Lo`; none yet: dashes).

  **ISO date** uses both: the year on the big digits and month + day on the date row, whatever the date row is set to, so the face reads `2026 11 30` (the date row's half digit "1" is exactly a month's tens; day zero-padded: `3 05`). Handy as an alternate view: the time, with the ISO date for a few seconds every half minute.

  Also: the weekday column at the left edge (Mon at the top), PM inside the hour tens, the colon, AL1/AL2 right of the minutes, DST under °C/°F.

  **Icons:** PM, °C/°F and M/D each have a mode: *Auto* (PM with 12-hour time after noon; °C/°F with the temperature on the top right; M and D with the month/day on the bottom right), *On*, *Off*, *Blink*. Weekday LEDs on/off, Colon blink/on/off, DST icon off/daylight saving/time synced, Alarm 1/2 on/off as before.

  **Icon colours:** lit icons take the **Icons colour** (Display colour + effect, Accent colour, Display colour without the effect, or Accent colour 2, like the areas). Any single icon can instead belong to the digits next to it and take *their* colour (**Icons in digit colour**): weekdays, PM, each colon dot on its own and AL1/AL2 go with the big digits; °C, °F and DST with the top right; M and D with the bottom right. So a colon can match the digits while the weekdays stay in the accent colour, or just the top dot can. In the editor: one chip per icon. As text: names separated by spaces, `MON`…`SUN PM COLON-TOP COLON-BOTTOM AL1 AL2 C F DST M D` (also `COLON` for both dots, `DAYS`, `ALL`).

  **Milliseconds:** no refresh rate can show them truthfully (at 50 frames a second the tens only ever show even digits and the ones barely move), so **Milliseconds** can be *Real* or *Simulated*: the hundreds stay real, the tens step through every digit and the ones are random, so it reads like a fast counter. Either way, use Refresh *Calm digits, fast rows* or *Smooth* for it; with *Calm* the row changes 4 times a second.

  **Segment level:** in any text (custom text, messages, Home Assistant), `{abg}` is one digit with segments a, b and g lit: a top, b top right, c bottom right, d bottom, e bottom left, f top left, g middle (`{}` = a blank digit). **Drawn segments** light any LED (segment or icon) on top of the screen, saved in the preset; draw them on the editor's preview (✎), or set the **Drawn segments** text (29 hex digits, see [docs/07](../../docs/07-display-architecture.md#segment-level)).

  Until the time is synced, the big digits show `--:--`, the date row shows `ntp` and the top right shows a **spinner** (a short snake running round its two digits), whatever they're set to (so it shows on every preset, Minimal included). The spinner is sent at full speed even with Refresh *Calm*, until the time arrives. **Spinner while syncing** off: the top right shows what it's set to (`--` for clock values).
- **Countdown:** set **Countdown minutes/seconds**, then **Countdown start** (also resumes), **Countdown pause**, **Countdown reset**.
  - While it runs, is paused, or for a minute after 0, it **takes over its area** (**Countdown shows on**: big digits, top right or bottom right) whatever the preset shows; the rest of the screen stays. **Reset** (or that minute passing) gives the area back. A preset whose big digits show the countdown (the built-in *Countdown*) keeps showing `00:00` after the minute.
  - Big digits: MM:SS under an hour, H:MM from an hour (colon blinking), with the seconds top right. Bottom right: M:SS up to 19:59, then minutes. Top right: seconds up to 199, then minutes. Paused: blinks slowly. At 0: zeros blink for a minute, and Home Assistant gets the event `esphome.ledclock_countdown_done`. On the C3 the buzzer beeps too, unless **Countdown beep** is off ([docs/10](../../docs/10-buzzer.md)).
  - **With the clock's remote** (C3 only): **Count** opens it on any screen, to set hours, minutes and seconds ([docs/12](../../docs/12-remote.md#setting-a-countdown)).
- **Test:** separate test patterns, for hardware checks:
  - **Alive check:** every row counts the same uptime seconds (date row adds tenths, a weekday LED steps along). A row that stops or disagrees is hung.
  - **Colour cycle:** every LED, white → red → green → blue each second: load test and colour order.
  - **Find LED:** one LED by chain + index; "Find LED lit" names it, e.g. `A #40 = R1 #4`.
- **Off.**

## Time sync

The clock syncs with NTP on its own every 15 minutes (ESPHome's `sntp`, three servers). Automatic syncs never show on the face.

- **Which server:** `0.pool.ntp.org`, then `1.pool.ntp.org` and `time.cloudflare.com` as fallbacks. The [NTP pool](https://www.ntppool.org/en/use.html)'s global names return servers in or near your country, so there is no country to set. The **NTP server** entity replaces the first one; empty = back to the default. Every sync starts with the preferred server, and a fallback is used only when it doesn't answer (about 15 s). At boot a fallback may answer first; the clock then asks your server straight away. **Time source** shows which one answered. If you run a server, consider [joining the pool](https://www.ntppool.org/en/join.html).
- **Sync time now** (Clock group, and the editor's Clock card) asks the server at once. **Manual sync shows** what it looks like: *Syncing screen* (as at boot: `--:--`, `ntp`, the spinner), *Spinner* (only the spinner on the top right; the time stays), or *Nothing*. It shows for at least **Sync display for** seconds (default 3) and until the sync arrives; with no answer in 30 s, `FAIL` on the big digits for 3 s. Handy for testing what boot looks like without rebooting.
- **What a sync did**, as diagnostic entities (and a line in the editor): **Last time sync**; **Time source**, the server that answered and its address (pool names resolve to a different server now and then); **Time correction**, how far the last sync moved the clock in ms (> 0: it was behind; unknown after the first sync since boot, which sets the clock from scratch); **Clock drift**, how fast or slow the clock runs between syncs, in ppm, averaged since the first sync (known after 10 minutes, steadier the longer it runs; 11.6 ppm = 1 s a day). ESP-IDF doesn't report the correction: the clock measures it (between syncs, system time = uptime timer + a fixed offset; a sync changes the offset by exactly the correction).
- ESP-IDF's default is **one** NTP server: the C3 board file raises `CONFIG_LWIP_SNTP_MAX_SERVERS` to 3, or the second and third servers would be silently ignored. The ESP8266 core already has 3.

## Editor page

**`http://<ip>/#editor`**, or the **✎ Editor** button at the bottom right of the normal web UI. Served by the clock itself: `editor.js` is added to ESPHome's own web UI page with `web_server: js_include`. The only addition to the clock's web server is `GET /face`, for the live preview. The normal UI still loads ESPHome's interface from the internet as before; the editor itself only needs the clock.

- A **live preview**: what every LED shows right now (colours, effects, animations, messages). The editor asks the clock for it twice a second (`GET /face`), and only while it is on screen: not on the stock page, not in a background tab, not with **● Live** off (remembered per browser; the last picture stays, dimmed). The clock builds it only while asked and sends it only to that browser, never to Home Assistant, so with no editor open there is no extra Wi-Fi traffic. Click an area to jump to its setting; with **✎ Draw segments**, click segments and icons to light them on top (drawn segments, saved in the preset).
- **Presets** as buttons (click = load), with Save, Save as…, Rename…, Delete, the two *save with it* switches and Restore built-in presets. It checks names before sending them (too long, reserved), asks before saving over a different preset, and only presses Save once the clock has taken the name.
- Every setting a preset holds (Layout, Behaviour, Colours and colour per area), **Messages** (send one to any area), the [schedule](#schedule), and the clock-wide settings. What only one board has (the C3's buzzer, light sensor, remote and temperature sensor) shows only there.

Settings go through the entities' REST API and event stream, the same as the stock UI and Home Assistant, so all three always agree and anything changed in one shows in the others. Changes apply to the clock at once; a preset only changes when you save it. Works on a phone too.

## Presets

Like WLED: the entities hold the live settings, and a preset is a saved copy of them. Up to 16, kept in flash (ESP32: one entry per preset, so saving one rewrites only that one; ESP8266: [its own two sectors](#esp8266)). Names up to 47 bytes (an accented letter takes 2): a longer name is refused by the Preset name entity, which then keeps the old name, so check it before pressing Save.

- **Load:** pick it in the **Preset** select. Its settings are applied to the entities, and its name goes into **Preset name**.
- **Change anything** a preset covers and the select shows **Custom** (the clock remembers which preset you started from).
- **Save preset:** saves the live settings under the name in **Preset name**: over the preset with that name, or as a new one if no preset has it. So: tweak + Save = update the loaded preset; type a new name + Save = save a copy.
- **Rename preset:** the loaded preset gets the name in Preset name. **Delete preset:** deletes the preset named there.
- **Restore built-in presets:** puts the built-ins back (over presets with the same name); your own presets are kept.
- **Preset status** says what the last action did (e.g. `Saved new preset Kitchen`, or why it didn't).

What a preset saves:

| Part | Saved |
|---|---|
| Layout: big digits, date row, small row, milliseconds (real / simulated), weekday LEDs, colon, DST icon, PM / °C°F / M D icon modes, drawn segments | always |
| Behaviour: animation and its time, alternate view (areas, every, for), on the hour | always |
| Effect, effect speed, Display colour, Accent colour, Accent colour 2, colour per area (big digits, top right, bottom right, drawn segments, icons), area colour in alternate view, icons in digit colour | if **Preset includes colours** is on when saving |
| Display brightness | if **Preset includes brightness** is on when saving |
| Custom text | when one of its areas shows the custom text |

Not in presets (clock-wide settings): Display on/off, timezone, 12-hour clock, leading zero, °C/°F, Refresh, the power supply, the sync spinner, the alarm icons (status, for automations), where the countdown shows, messages, the event pop-ups, the schedule, the sleep window, NTP. Loading a preset sets the two *includes* switches to what it has, so Save keeps them.

**Preset name for** (seconds, 0 = off): show a preset's name on the big digits for that long when it is loaded (by hand, by Home Assistant or by the schedule).

Built-in presets (the old fixed screens, plus Night; no animation, alternate view or hourly show; only Night sets colours):

| Preset | Big digits | Date row | Small row | Weekday | Colon | DST icon |
|---|---|---|---|---|---|---|
| Clock | time | month/day | seconds | ✅ | blink | time synced |
| Clock + temperature | time | month/day | temperature | ✅ | blink | time synced |
| Precise | time | milliseconds | seconds | ✅ | blink | time synced |
| Seconds | minutes:seconds | month/day | temperature | ✅ | blink | time synced |
| Minimal | time | — | — | — | blink | time synced |
| Countdown | countdown | month/day | seconds | ✅ | blink | time synced |
| Night | time | — | — | — | on | off |

Night also sets solid red at ~8 % brightness.

**Option lists:** Home Assistant reads the Preset (and schedule) select's options when it connects. After adding, renaming or deleting a preset it sees the new list after the next reconnect (press **Restart**, or reload the ESPHome integration); until then it may show the new name as an unknown option. The stock web UI also keeps its list until the page is reloaded. The editor page updates at once.

If you delete every preset, they stay deleted (Restore built-in presets brings them back).

## Behaviour

Saved in presets, like the layout.

- **Animation** when a digit changes: *Off*, *Fade* (the segments fade out and in), *Roll* (the old digit moves up out of sight and the new one comes up from below, in three steps: it's a 7-segment display, so half-digit steps). **Animation time**: 100–1000 ms (digits that change every second need time to settle; keep it under ~500 ms if a seconds field animates). Scrolling text, milliseconds and the blinking of a paused or finished countdown never animate; icons and the colon switch at once.
- **Alternate view:** for the last **For** seconds of every **Every** seconds, each area with an alternate (*Alternate big digits / date row / small row*, *Same* = none) shows that instead. E.g. Every 30, For 5, Alternate big digits = Temperature: the temperature on the big digits at :25–:29 and :55–:59. Timed by the clock, so it's the same every minute. With an animation, the switch animates too. An active countdown still takes the big digits.
- **On the hour:** when a new hour starts (not on a timezone change or when the time is corrected), *Flash* (the digits blink in the Accent colour for 2 s) or *Rainbow* (a fast rainbow sweep for 4 s). Night has it off.

With **Refresh: Calm**, a chain is sent every frame while it animates (or during the hourly show), then calm again. So Fade on the seconds row means about half a second of full-rate sending every second.

## Messages (overlays)

Text on top of the screen for a while, not saved: on the big digits, the top right, the bottom right, the whole face (everything else off), or the icons (names: `AL1 AL2 PM C F DST M D COLON MON … SUN`). Each covers only its area; the rest of the face keeps running. In the area's colour, the Accent colour or any colour, optionally blinking; for some seconds or until cleared. A text longer than its area scrolls (at least one full pass). Pop-ups (timezone and preset names) sit above messages; when they end the message is back.

- **Home Assistant:** `show_message`, `show_text`, `clear_messages` ([actions](#home-assistant-actions)).
- **Entities** (also the editor's Messages card): **Message** (text), **Message area**, **Message for** (seconds, 0 = until cleared), **Message style** (normal / accent / blinking / accent + blinking / accent 2 / accent 2 + blinking), **Show message**, **Clear messages**.

## Schedule

Eight entries, daily: at **Schedule N at**, load **Schedule N preset**. An entry set to *Off* is empty: it does nothing. The editor lists the entries in use in time order, with **✕** to remove one (Off, time 00:00) and **Add entry** for a new one; the entry numbers are only storage slots, so their order doesn't matter (ESPHome's own page and Home Assistant list all eight). For example *21:30 → Night* and *07:00 → Clock*. It loads the preset exactly as if picked by hand (so **Preset name for** applies). An entry follows its preset when renamed and turns off when the preset is deleted. It only runs while the time is synced, and doesn't catch up on missed times (after a reboot the clock keeps the preset it had anyway). To turn the display off at night, use the [sleep window](#sleep) instead: it holds for the whole window, after a reboot too. Both work together: a dim Night preset at 21:30 by the schedule, dark from 23:00 by the sleep window.

## Sleep

A daily window when the display goes dark: from **Sleep at** to **Wake at** (across midnight too; equal times = no window), while **Sleep schedule** is on (off by default). What it shows is **While asleep**:

- **Dark, messages show** (default): dark, except messages (from Home Assistant, the Message entities, the editor) and a running countdown.
- **Dark:** nothing at all.
- **Dimmed:** the normal screen, dimmed.

**Brightness while asleep** (1–100 %, default 10) caps whatever shows, so a message at 03:00 doesn't light the room; a dimmer Display light stays dimmer. While asleep the hourly show is off and pop-ups (preset and timezone names, sync results) don't show. **Sleep now** and **Wake now** override the window until it next starts or ends (with the schedule off, until the other button). **Asleep** tells Home Assistant (for automations, or to wake it from one).

It is worked out from the time every second, so a reboot in the window comes back asleep: at once after a restart or an update (the C3 keeps its clock through those; tested 2026-12-22), after a power cut once the time is synced (a few seconds of boot screen first). Only in Live mode; your settings aren't touched, so waking up is just drawing again. The ESP keeps running and stays reachable: why not deep sleep, and what the LEDs draw anyway, in [docs/07](../../docs/07-display-architecture.md#sleep).

## Entities (web UI `http://<ip>/` and Home Assistant)

Settings are saved and survive reboots, except Mode and the test controls.

| Group | Entities |
|---|---|
| Display | **Display** light (colour, brightness, on/off for every mode) · **Mode** · **Preset** · **Refresh** · **Custom text** (scrolls if longer than its field) · **Show IP address** button · C3 only: Auto brightness, learns, minimum, dark level, bright level, Set dark level, Set bright level, Light level, Auto brightness now, Auto brightness status ([docs/11](../../docs/11-light-sensor.md)) |
| Presets | Preset name · Save preset · Rename preset · Delete preset · Restore built-in presets · Preset includes colours · Preset includes brightness · Preset name for · Preset status |
| Countdown | Countdown minutes · Countdown seconds · Countdown start · Countdown pause · Countdown reset · Countdown shows on · Countdown beep (C3 only) · Countdown state (idle / running / paused / done) |
| Messages | Message · Message area · Message for · Message style · Show message · Clear messages |
| Layout | Big digits · Date row · Milliseconds (real / simulated) · Small row · Weekday LEDs · Colon (blink/on/off) · DST icon (off / daylight saving / time synced) · PM icon · °C and °F icons · M and D icons (auto / on / off / blink) · Drawn segments · Alarm 1 icon · Alarm 2 icon |
| Behaviour | Animation (off / fade / roll) · Animation time · Alternate big digits / date row / small row · Alternate every · Alternate for · On the hour (nothing / flash / rainbow) · C3 only: Remote control, Remote beep, Remote button ([docs/12](../../docs/12-remote.md)) |
| Colours and effects | **Effect** (below) · Effect speed · **Accent colour** light · **Accent colour 2** light · Big digits / Top right / Bottom right / Drawn segments / Icons colour (Display + effect, Accent, Display without effect, Accent 2) · **Area colour in alternate view** (on: an area keeps its colour while it shows its alternate view; off: the Display colour + effect meanwhile) · Icons in digit colour |
| Sleep | Sleep schedule · Sleep at · Wake at · While asleep · Brightness while asleep · Sleep now · Wake now · Asleep |
| Schedule | Schedule 1–8 at · Schedule 1–8 preset (*Off* = empty) |
| Clock | Timezone (11 presets; the date row can show its 3-letter name; set the DST icon to *Daylight saving* to see summer time) · **Timezone name for** (seconds the name shows on change, 0 = off; default 3) · 12-hour clock (PM icon) · Leading zero · Temperature unit °C/°F · **NTP server** (replaces the first server; the configured ones stay as fallbacks; empty = default) · Spinner while syncing · Sync time now · Manual sync shows · Sync display for · Last time sync · Time source · Time correction · Clock drift ([time sync](#time-sync)) · **Power supply** ([below](#power-supply)) · C3 only: Temperature from (this clock / Home Assistant / Home Assistant, else this clock), Temperature correction, Room temperature ([docs/13](../../docs/13-temperature.md)) |
| Test | Test pattern · Find LED chain / index / next / prev / lit · Buzzer test (C3 only) |
| Diagnostics | Uptime · Wi-Fi signal · Reset reason · IP address · Shown temperature · Restart · C3 only: Light sensor test and its two voltages · ESP8266 only: Free heap · Largest free block · Loop time |

**Effects** use each LED's position on the face (measured from the board): Solid · Rainbow (all one colour, cycling) · Rainbow wave (left to right) · Gradient (Display → Accent, left to right) · Breathe · Twinkle (Accent sparkles) · Rainbow (vertical) · Rainbow (diagonal) · Rainbow (radial, from the centre) · Rainbow per digit · Plasma · Fire (hotter at the bottom, flickering) · Scanner (a bright band sweeping across) · Gradient (vertical, Display → Accent top to bottom). Areas (and icons) set to *Accent colour* or *Display colour* don't take the effect.

**Refresh**, decided per chain (the big digits are one chain, the date + small rows the other, on separate wires):
- *Calm* (default): a chain is sent only when its picture changes (at most 4/s), plus a full refresh every 10 s. Least activity on the data lines, visibly less flicker, especially on sparse screens like Minimal. Animated effects step at 4/s.
- *Calm digits, fast rows*: big digits as Calm; the rows are sent on every change, so milliseconds run at full speed without touching the big digits.
- *Smooth*: every frame (50/s). Animations at full rate, and a glitch heals within 20 ms.

### Power supply

**Power supply** says what your USB power supply can give. The clock asks for 2 A; on a smaller one, a bright screen could make the voltage sag and restart the ESP. The setting limits what the LEDs draw, and applies at once:

| Setting | Chain A (big digits, weekdays) | Chain B (date and small rows) | LEDs in all | Left for the ESP and margin |
|---|---:|---:|---:|---:|
| 2 A (default) | 900 mA | 500 mA | 1.4 A | 0.6 A |
| 1.5 A | 700 mA | 400 mA | 1.1 A | 0.4 A |
| 1 A | 380 mA | 220 mA | 0.6 A | 0.4 A |

- Only screens that would go over are dimmed. Each chain has its own limit, so the big digits can be dimmed while the rows aren't.
- The current is ESPHome's estimate (20 mA per colour per LED at full level, plus 1 mA per LED), **not measured on the clock yet**.
- At boot, the display loop applies the saved setting before it draws anything (the LEDs start black).
- How: ESPHome works out a strip's budget from `max_current_ma` once, at setup. `StripLimiter` in `ledclock.h` has it do that again, through a protected function of ESPHome's (`setup_power_budget_()`): if an ESPHome update renames it, the build fails there. Changing limits at runtime is the idea of WLED's *Maximum PSU Current*, which shares one budget between all its outputs.

### Home Assistant actions

Home Assistant names them after the node name, with `_` for `-`: `esphome.ledclock_…` for the C3 (`ledclock`), `esphome.ledclock_2_…` for the ESP8266 (`ledclock-2`). The countdown event follows the board file's `ha_name` the same way (`esphome.ledclock_2_countdown_done`). Below: the C3's names.

| Action | What |
|---|---|
| `esphome.ledclock_show_message` (`message`, `seconds`) | Text on the big digits for `seconds` (at least one full scroll; 0 = just that); the rest of the face stays |
| `esphome.ledclock_show_text` (`message`, `area`, `seconds`, `color`, `blink`) | Text on any area for `seconds` (0 = until cleared): `area` = `big`, `top`, `bottom`, `face`, `icons`; `color` = `""` (the area's), `accent`, `accent2`, `#rrggbb` or red / green / blue / white / yellow / orange / purple / cyan / pink; `blink` true/false. `{abg}` = raw segments |
| `esphome.ledclock_clear_messages` (`area`) | Remove messages from an area (`""` or `all`: every area) |
| `esphome.ledclock_set_value` (`value`) | The number areas set to *Value* show. Kept until replaced |
| `esphome.ledclock_set_temperature` (`celsius`) | Temperature for the temperature fields. Counts for 30 min, then `--`. On the C3 it needs **Temperature from** set to one of the Home Assistant options: the default is the clock's own sensor |
| `esphome.ledclock_start_countdown` (`seconds`) | Start a countdown and show it; event `esphome.ledclock_countdown_done` at 0 |
| `esphome.ledclock_play_tune` (`tune`) | C3 only: play an RTTTL tune on the buzzer; expect distortion ([docs/10](../../docs/10-buzzer.md)) |

On the C3, each button of the clock's remote also sends `esphome.ledclock_remote` ([docs/12](../../docs/12-remote.md#settings-and-home-assistant)).

Example automation feeding an outdoor sensor:

```yaml
automation:
  - alias: "LED clock: temperature"
    triggers:
      - trigger: state
        entity_id: sensor.outdoor_temperature
    actions:
      - action: esphome.ledclock_set_temperature
        data:
          celsius: "{{ states('sensor.outdoor_temperature') | float(0) }}"
```

Example: the washing machine finished, blinking on the top right until someone clears it:

```yaml
      - action: esphome.ledclock_show_text
        data:
          message: "{adg}{adg}"      # two digits with segments a, d and g: ≡≡
          area: top
          seconds: 0
          color: "#00a0ff"
          blink: true
```

The alarm icons, Preset, Effect and Display light are ordinary entities, so automations can drive them too (e.g. Alarm 1 icon on while an alarm is armed, a dimmer Display at night).

## ESPHome Device Builder (dashboard)

The firmware is **four files** per clock: the board file, `common/ledclock-common.yaml`, `ledclock.h` and `editor.js` (a second clock on another board adds its own board file), so the Device Builder (the ESPHome dashboard) needs all of them, in the same layout: `common/` as a subfolder of the config folder. Adding them doesn't build or flash anything: the device just appears in the list. The dashboard lists only the top-level files as devices, so the common file in `common/` doesn't show up as a broken one.

### What changes on the server

All in the dashboard's config folder (`/config` in the Docker image):

| File | Change |
|---|---|
| `ledclock.yaml` | the C3 clock's device: **its content is now `ledclock-esp32c3.yaml`**, plus your local edits. Keep the dashboard's file name: it is the device entry the dashboard already has (a second file with the same node name would be a duplicate) |
| `ledclock-2.yaml` | only for an ESP8266 clock: `ledclock-esp8266.yaml`, plus your local edits |
| `common/ledclock-common.yaml` | **new**: the repo file, unchanged (the board files include it by relative path, `common/…`) |
| `ledclock.h` | the repo file, unchanged (the common file includes it; the path is relative to the board file, so it stays next to it) |
| `editor.js` | the repo file, unchanged (`web_server: js_include` reads it at build time; same path rule) |
| `secrets.yaml` | only if a key the YAML uses is **missing**: you add it in the dashboard's *Secrets* editor. Nothing reads or rewrites this file for you: it holds every password on that server |

**Local edits after the split.** `wifi:`, `api:`, `ota:` and the rest now live in `common/ledclock-common.yaml`, which stays identical to the repo's. An edit to one of them, such as `use_address` for a clock on another subnet, goes into the board file as its own top-level block, which ESPHome merges into the common file's:

```yaml
# at the end of the dashboard's ledclock.yaml
wifi:
  use_address: 192.168.30.40
```

A three-way merge of the old single file onto the board file can't carry such an edit (the block it sat in has moved), so on the first update after the split, re-apply the edits by hand like this.

Nothing else is touched. The device shows as *pending changes* (the dashboard has never built it) while the clock keeps running the firmware it has. Pressing **Install** builds with the dashboard's ESPHome version and flashes over OTA.

### How

**By hand:** copy the files into the dashboard's config folder (the container's mounted config volume, or Home Assistant's Samba / File editor add-on for the add-on version), creating `common/` for the common file, make the edits, add any missing secrets, then open the device in the dashboard and **Validate**.

**Scripted** (how we did it, before the files were split; the [`clock-dashboard-upload`](../../.claude/skills/clock-dashboard-upload/SKILL.md) skill wraps it now): the Device Builder's web UI talks to the server over a **websocket at `ws://<dashboard>:6052/ws`**. It's an internal, undocumented API (found by reading the dashboard's frontend; tested with ESPHome 2026.11.1, Device Builder 1.28.1), so it may change.

- The server sends a hello message first. Each request is JSON: `{"command": "...", "message_id": "1", "args": {...}}`.
- A reply has the same `message_id` and either a `result` or an `error_code` (e.g. `not_found`). Long-running commands stream `event` messages (`output` lines) and end with an `event` of `result`.
- Our dashboard needed no login; one with a password needs the session cookie on the websocket.

| Command | Args | What |
|---|---|---|
| `devices/get_config` | `configuration` | read a file from the config folder (`not_found` if missing) |
| `config/get_secrets` | — | the secret **key names** (no values) |
| `devices/update_config` | `configuration`, `content` | create or overwrite a file |
| `devices/validate` | `configuration` | run `esphome config` on it; streams the output |

The steps:

1. `devices/get_config` for each file: `ledclock.yaml` exists (keep a copy); the others say `not_found` on the first upload, so nothing gets overwritten by accident.
2. `config/get_secrets`: which key names exist (the reply has no values). If one the YAML uses is missing, ask the user to add it in the dashboard.
3. `devices/update_config` for `ledclock.h`, `editor.js` and `common/ledclock-common.yaml`, then `ledclock.yaml` (the board file with the local edits); read each back and compare. A path with `common/` in `configuration` is untested: if the server refuses it, create the folder and file by hand.
4. `devices/validate ledclock.yaml`: expect `Configuration is valid!`.

**Updating** (a newer repo version): the same, except step 1 reads the files already there and keeps a copy. The dashboard's `ledclock.yaml` must be the previous repo board file plus the local edits, so nothing changed on the dashboard is lost; then upload, read back, validate. Files the new version no longer uses stay until deleted by hand.

## How it works

- **LED chains:** joined in pairs by one jumper each, so two hardware LED outputs drive all 4, with no LED driver code of ours: chain A = R6 → Mon DOUT jumper → R1 (68 LEDs; C3 GPIO10, ESP8266 GPIO3); chain B = R2 → 8B DOUT jumper → R11 (45 LEDs, 43 on our unit; C3 GPIO5, ESP8266 GPIO2). C3: chain A on `i2s_clockless_led_strip` (I2S + DMA), chain B on `esp32_rmt_led_strip` (`rmt_symbols: 144`); both on RMT with small buffers flickered under Wi-Fi load ([docs/08](../../docs/08-led-flicker.md)). ESP8266: `neopixelbus` (DMA, UART1). The engine only sees two ESPHome addressable lights, `strip_a` and `strip_b`, from the board file. Wiring: [docs/06](../../docs/06-led-conversion.md).
- **Display loop** (20 ms `interval`): the layers draw into a *canvas* that records, per LED, what lit it (a *paint*: an area, an icon, the drawing, an overlay) → `Animator::roll()` redraws changing digits half-moved → `colourise()` turns each paint into a colour (area colour mode, effect at the LED's x, y) → `Animator::fade()` ramps digit LEDs in and out → `show()` copies the two frames to the strips; `face_string()` answers the editor's `GET /face`, only while an editor asks. Test patterns draw straight into the frames. Architecture and compatibility rules: [docs/07](../../docs/07-display-architecture.md).
- **Presets:** `PresetStore` in `ledclock.h`. A preset is a 148-byte struct (`PresetData`); new settings go into its spare bytes, where 0 keeps the old meaning, so saved presets survive firmware updates. ESP32: saved with ESPHome's preferences API, one entry per slot. ESP8266: all slots, the schedule, the live settings and the NTP server in one image, in two flash sectors of our own (`FlashPair`). What is stored where: [docs/09](../../docs/09-saved-settings.md).
- **Sleep:** `SleepWindow` in `ledclock.h`, ticked every second; the 20 ms loop clears the canvas (or keeps only messages) and caps the brightness while asleep ([docs/07](../../docs/07-display-architecture.md#sleep)). The Preset and schedule selects get their options at runtime from the saved names.
- **Text:** a best-effort 7-segment font (`glyph()`): digits, letters (some only in one case: `b d n r t`), `- _ = ' " ? ° ( ) /`; `.` shows as a low bar. Fields: big digits 4 characters, date row 3, small row 2; longer text scrolls.
- **Brightness:** limited by `power_estimation` (900 + 500 mA, less with the [Power supply](#power-supply) setting), not by a colour cap (a `color_correct` cap is applied before gamma and ends up far too dim).
- **Our unit:** two LEDs are missing (the temperature "1"), set with `temp_hundreds_removed: "2"` and `chain_b_leds: "43"` in its board file; `show_skipping()` leaves them out. Its board file also holds GPIO6 low as a spare pin (it carried data in an earlier wiring).
- **Buzzer** (C3 only): `ledc` on GPIO7 + `rtttl`, all in the board file, which adds the beep to the common file's `countdown_done` script with `!extend` ([docs/10](../../docs/10-buzzer.md)).
- **Auto brightness** (C3 only): the board file reads the sensor and sets the global `g_auto_level` (0–1), which the 20 ms loop applies in Live before the sleep cap. The learning is `LightLearner` in `ledclock.h` ([docs/11](../../docs/11-light-sensor.md)).
- **Remote** (C3 only): `remote_receiver` on GPIO4; `RemoteKeys` in `ledclock.h` makes presses and holds of the codes, a 20 ms interval in the board file acts on them ([docs/12](../../docs/12-remote.md)).
- **Temperature** (C3 only): the board file reads the thermistor on GPIO1 and sets `g_own_temp` and `g_temp_source`; without them the display uses Home Assistant's value ([docs/13](../../docs/13-temperature.md)).

## Ideas

- **Presets, later:** schedule entries per weekday; per-row colours; a preset playlist (cycle through presets, like WLED's).
- **Buttons** → `binary_sensor` (switch screens).
- PM icon as a "Wi-Fi lost" warning.
- Time: with no network, expect ~1–3 s/day drift (**Clock drift** measures yours); DST keeps working offline once synced. Milliseconds are a show-off: NTP is only good to ±10–50 ms.
