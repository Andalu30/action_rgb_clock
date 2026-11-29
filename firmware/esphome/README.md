# ESPHome firmware

ESPHome firmware for the clock on an **ESP32-C3** (tested on a C3 "Super Mini": ESP32-C3FH4, 4 MB flash, native USB). Tested with **ESPHome 2026.11.1**, ESP-IDF framework.

| File | What |
|---|---|
| [`ledclock.yaml`](ledclock.yaml) | Entities, Home Assistant actions, the 20 ms display loop |
| [`ledclock.h`](ledclock.h) | Display engine: LED map, 7-segment font, screen renderer, effects, timezones, test patterns |
| `secrets.yaml.example` | Copy to `secrets.yaml` (git-ignored) |

## Build and flash

```sh
cp secrets.yaml.example secrets.yaml      # fill in Wi-Fi + passwords
esphome run ledclock.yaml --device /dev/ttyACM0   # first time: USB
esphome run ledclock.yaml --device <ip>          # then: Wi-Fi (OTA)
esphome logs ledclock.yaml --device <ip>         # live log
```

On an intact board set `temp_hundreds_removed: "0"` and `chain_b_leds: "45"` (ours is missing two LEDs, see [our build](../../docs/our-build.md)).

**Gotchas**

- **OTA rollback:** after an update over Wi-Fi, leave the clock powered **~1 minute** until the log says `Boot seems successful`. A reset before that makes the bootloader roll back to the previous firmware.
- **Two 5 V sources:** the C3 is powered from the clock's 5 V. Don't plug its USB in at the same time unless the board has a diode on VBUS.
- **Pins:** keep LED data off the strapping pins (GPIO2/8/9) and GPIO21 (boot log). GPIO0–4 are the only ADC pins usable with Wi-Fi on: reserved for the NTC and light sensor.
- **Time:** ESPHome 2026 doesn't set libc's `TZ` on the ESP32, so `localtime()` returns UTC. Use ESPHome's `epoch_to_local_tm()` with `get_global_tz()` (as `ledclock.h` does).
- The editor may flag `!secret` / `!lambda` as unknown YAML tags; ESPHome handles them fine.

## Modes

**Mode** (always **Live** after a reboot):

- **Live:** the clock. What it shows is set by **Screen**:

  | Screen | Big digits | Date row | Small row | Weekday |
  |---|---|---|---|---|
  | Clock | time | month/day | seconds | ✅ |
  | Clock + temperature | time | month/day | temperature | ✅ |
  | Precise | time | milliseconds | seconds | ✅ |
  | Seconds | minutes:seconds | month/day | temperature | ✅ |
  | Minimal | time | — | — | — |
  | Countdown | countdown | month/day | seconds | ✅ |
  | **Custom** | any of: time, minutes:seconds, countdown, day+month, temperature, custom text, off | any of: month/day, seconds, milliseconds, temperature, custom text, timezone, off | any of: temperature, seconds, custom text, off | on/off |

  Choosing a preset fills in the Layout settings; changing any of them switches Screen to Custom. Until the time is synced, the big digits show `--:--`, the date row shows `ntp` whatever it's set to (so it shows on every screen, Minimal included), and seconds on the small row show `--`.
- **Countdown** (any screen can show it on the big digits; the Countdown screen does): set **Countdown minutes/seconds**, then **Start** (also resumes), **Pause**, **Reset**.
  - Under an hour it shows MM:SS, from an hour H:MM with the colon blinking. Paused: blinks slowly. At 0: `00:00` blinks for a minute, and Home Assistant gets the event `esphome.ledclock_countdown_done`.
  - Starting switches to the Countdown screen; **Reset**, or a minute after reaching 0, switches back to the screen you had (Custom layouts included).
- **Test:** separate test patterns, for hardware checks:
  - **Alive check:** every row counts the same uptime seconds (date row adds tenths, a weekday LED steps along). A row that stops or disagrees is hung.
  - **Colour cycle:** every LED, white → red → green → blue each second: load test and colour order.
  - **Find LED:** one LED by chain + index; "Find LED lit" names it, e.g. `A #40 = R1 #4`.
- **Off.**

## Entities (web UI `http://<ip>/` and Home Assistant)

Settings are saved and survive reboots, except Mode and the test controls.

| Group | Entities |
|---|---|
| Display | **Display** light (colour, brightness, on/off for every mode) · **Mode** · **Screen** · **Refresh** · **Custom text** (scrolls if longer than its field) · **Show IP address** button |
| Countdown | Countdown minutes · Countdown seconds · Start · Pause · Reset · Countdown state (idle / running / paused / done) |
| Layout (Screen: Custom) | Big digits · Date row · Small row · Weekday LEDs · Colon (blink/on/off) · DST icon (off / daylight saving / time synced) · Alarm 1 icon · Alarm 2 icon |
| Colours and effects | **Effect**: Solid, Rainbow, Rainbow wave, Gradient (Display → Accent, left to right), Breathe, Twinkle (Accent sparkles) · Effect speed · **Accent colour** light · Accent colour on icons |
| Clock | Timezone (11 presets; its 3-letter name shows for 3 s on change, and the date row can show it; set the DST icon to *Daylight saving* to see summer time) · 12-hour clock (PM icon) · Leading zero · Temperature unit °C/°F · **NTP server** (replaces the first server; the configured ones stay as fallbacks; empty = default) · Sync time now · Last time sync |
| Test | Test pattern · Find LED chain / index / next / prev / lit |
| Diagnostics | Uptime · Wi-Fi signal · Reset reason · IP address · Shown temperature · Restart |

**Refresh**, decided per chain (the big digits are one chain, the date + small rows the other, on separate wires):
- *Calm* (default): a chain is sent only when its picture changes (at most 4/s), plus a full refresh every 10 s. Least activity on the data lines, visibly less flicker, especially on sparse screens like Minimal. Animated effects step at 4/s.
- *Calm digits, fast rows*: big digits as Calm; the rows are sent on every change, so milliseconds run at full speed without touching the big digits.
- *Smooth*: every frame (50/s). Animations at full rate, and a glitch heals within 20 ms.

### Home Assistant actions

| Action | What |
|---|---|
| `esphome.ledclock_show_message` (`message`, `seconds`) | Text on the big digits for `seconds` (at least one full scroll), then back to the screen |
| `esphome.ledclock_set_temperature` (`celsius`) | Temperature for the temperature fields. Shown as `--` if none arrived in 30 min |
| `esphome.ledclock_start_countdown` (`seconds`) | Start a countdown and show it; event `esphome.ledclock_countdown_done` at 0 |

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

The alarm icons, Screen, Effect and Display light are ordinary entities, so automations can drive them too (e.g. Alarm 1 icon on while an alarm is armed, a dimmer Display at night).

## ESPHome dashboard

To manage it from an ESPHome dashboard (Device Builder), put **both** `ledclock.yaml` and `ledclock.h` in the dashboard's config folder and make sure its `secrets.yaml` has the keys the YAML uses. If the dashboard runs on another subnet than the clock, mDNS won't find it: add `use_address: <clock IP>` under `wifi:` in the dashboard copy and give the clock a fixed DHCP lease.

## How it works

- **LED chains:** joined in pairs by one jumper each, so ESPHome's own `esp32_rmt_led_strip` drives all 4 on the C3's 2 RMT channels, with no LED driver code of ours: chain A = R6 → Mon DOUT jumper → R1 (68 LEDs, GPIO10); chain B = R2 → 8B DOUT jumper → R11 (45 LEDs, GPIO5). Wiring: [docs/06](../../docs/06-led-conversion.md).
- **Display loop** (20 ms `interval`): `render_live()` marks every lit LED on a *canvas* as a digit or an icon → `colourise()` gives each its colour from the effect and the LED's horizontal position → `show()` copies the two frames to the strips. Test patterns draw straight into the frames.
- **Text:** a best-effort 7-segment font (`glyph()`): digits, letters (some only in one case: `b d n r t`), `- _ = ' " ? ° ( ) /`; `.` shows as a low bar. Fields: big digits 4 characters, date row 3, small row 2; longer text scrolls.
- **Brightness:** limited by `power_estimation` (900 + 500 mA), not by a colour cap (a `color_correct` cap is applied before gamma and ends up far too dim).
- **Our unit:** two LEDs are missing (the temperature "1"), set with `temp_hundreds_removed: "2"` and `chain_b_leds: "43"`; `show_skipping()` leaves them out. GPIO6/GPIO7 are held low as spare pins (they carried minutes/temperature data in an earlier wiring); harmless on any build.

## Ideas

- **Sensors** (next): NTC → `adc` + `resistance` + `ntc` instead of Home Assistant's temperature. Light sensor → `adc` → auto-brightness. IR receiver → `remote_receiver` (the C3's RMT RX channels are separate from TX). Buttons → `binary_sensor` (switch screens). Buzzer → `rtttl` alarms.
- Screen rotation (e.g. clock, then temperature on the big digits every 30 s); per-row colours; PM icon as a "Wi-Fi lost" warning.
- Time: with no network, expect ~1–3 s/day drift; DST keeps working offline once synced. Milliseconds are a show-off: NTP is only good to ±10–50 ms.
