# 09 — Saved settings: what is stored where

Every setting that survives a reboot, where it lives on each board, how full each store is, and what to do when adding one. If you are looking for a saved value, start here, not in the flash.

## At a glance

| What | ESP32-C3 | ESP8266 |
|---|---|---|
| Presets (16 slots × 148 bytes, `PresetData`) | NVS, one entry per slot | **Our flash sectors** (`FlashPair`) |
| Active preset, the preset each schedule entry loads (`Meta`) | NVS, one entry | **Our flash sectors** |
| Live settings a preset covers: layout, behaviour, colour choices, effect, custom text, drawn segments, icon colours | ESPHome, one entry per entity | **Our flash sectors** (written 5 s after the last change, at most a minute later) |
| NTP server | ESPHome | **Our flash sectors** (since the sleep window; see [below](#the-esp8266s-esphome-store-128-words)) |
| Message text | ESPHome | Not kept |
| Display and Accent colour lights | ESPHome | ESPHome |
| Everything else: sleep window, schedule times, timezone, 12-hour clock, messages and pop-up timings, countdown, Refresh… | ESPHome | ESPHome |
| Not saved on purpose | Mode (always Live at boot), the test controls, Home Assistant's temperature and value, overlays, a running countdown | same |
| Wi-Fi credentials (from `secrets.yaml`, or set later) | ESPHome | ESPHome |

Two switches in the board files decide the ESP8266 column: `restore_layout`, `restore_message` and `restore_ntp` are `"true"` on the ESP32 (ESPHome saves those entities) and `"false"` on the ESP8266 (`ledclock.h` keeps them instead, or nothing does).

## ESPHome's store

**ESP32:** NVS, one entry per saved entity, keyed by a hash of the entity's name. Plenty of room. **Renaming an entity loses its saved value** (and Home Assistant sees a new entity), so names stay as they are. Presets use their own keys, `fnv1_hash("ledclock_presets_v2") + slot`, and `Meta` the one below them (`PresetStore::setup` in `ledclock.h`).

**ESP8266:** 512 bytes (128 words) in all, with `restore_from_flash: true`. ESPHome writes changes to flash at most once a minute.

- **Full = silently not saved.** A setting created after the store is full just isn't kept. ESPHome's build check doesn't catch it: it counts only the few components that report their size, not lights, switches, selects, numbers, text or Wi-Fi.
- **Positional.** Each saved setting gets the next free words in the order the components set up, and its key is checked on load. Adding or removing one moves the ones after it, so after such a firmware update those come back at their defaults, once.
- **How full:** `tools/saved_settings.py` adds it up from the code ESPHome generates. CI runs it for both boards and fails if the ESP8266 would overflow. The ESP8266's boot log also says it: `ESPHome's saved settings: N of 128 flash words` (not yet seen on a real unit: check that it matches on the first boot).

```sh
tools/saved_settings.py firmware/esphome/ledclock-esp8266.yaml              # generates, then lists
tools/saved_settings.py firmware/esphome/ledclock-esp8266.yaml --markdown   # this table
```

### The ESP8266's ESPHome store (128 words)

Each value takes its size rounded up to whole words, plus one checksum word. As of 2026-12-22 (the sleep window added, the NTP server moved out):

| Setting | Kind | Bytes | Words |
|---|---|---:|---:|
| Wi-Fi credentials | wifi | 98 | 26 |
| Accent colour | light | 44 | 12 |
| Display | light | 44 | 12 |
| Schedule 1 at | time | 3 | 2 |
| Schedule 2 at | time | 3 | 2 |
| Schedule 3 at | time | 3 | 2 |
| Schedule 4 at | time | 3 | 2 |
| Sleep at | time | 3 | 2 |
| Wake at | time | 3 | 2 |
| Countdown shows on | select | 4 | 2 |
| Manual sync shows | select | 4 | 2 |
| Message area | select | 4 | 2 |
| Message style | select | 4 | 2 |
| Refresh | select | 4 | 2 |
| Temperature unit | select | 4 | 2 |
| Timezone | select | 4 | 2 |
| While asleep | select | 4 | 2 |
| 12-hour clock | switch | 1 | 2 |
| Alarm 1 icon | switch | 1 | 2 |
| Alarm 2 icon | switch | 1 | 2 |
| Leading zero | switch | 1 | 2 |
| Preset includes brightness | switch | 1 | 2 |
| Preset includes colours | switch | 1 | 2 |
| Sleep schedule | switch | 1 | 2 |
| Spinner while syncing | switch | 1 | 2 |
| Weekday LEDs | switch | 1 | 2 |
| Brightness while asleep | number | 4 | 2 |
| Countdown minutes | number | 4 | 2 |
| Countdown seconds | number | 4 | 2 |
| Message for | number | 4 | 2 |
| Preset name for | number | 4 | 2 |
| Sync display for | number | 4 | 2 |
| Timezone name for | number | 4 | 2 |
| **Total** | | | **110** |

**110 of 128 words, 18 free.** Before the sleep window it was 117: the window's five settings (10 words) would have left 1 word, so the NTP server (a 63-character text, 17 words, changed about never) moved into our flash sectors to make room.

**If it fills up again,** move the next ones out, least important first: Weekday LEDs (saved twice on the ESP8266: here and with the live settings, so 2 words for nothing), then the countdown minutes and seconds, then the message and pop-up timings. The two lights (24 words) stay with ESPHome on purpose: keeping them in our sectors would rewrite a flash sector on every dimming.

## Our flash sectors (ESP8266)

`FlashPair` in `ledclock.h`: two 4 KB sectors at 1 MB into the flash (0x100000), between the largest firmware the ESP8266 can run and where an OTA update is staged. Written alternately; the newest intact copy wins, so a power cut while writing loses at most that change. Needs the D1 mini's 4 MB layout (otherwise nothing is stored, and the log says so).

| Part | Bytes | Holds |
|---|---:|---|
| Header | 16 | "LCP1", sequence number, FNV-1a checksum, size of the parts |
| `Meta` | 8 | first boot done, active preset, the preset each schedule entry loads |
| Slots | 2368 | 16 × `PresetData` |
| Live settings | 148 | one `PresetData` (`live_record()`: colours and text, no lights) |
| NTP server | 64 | the text, NUL-terminated (added 2026-12-22) |

2604 of 4096 bytes. The size in the header tells layouts apart: an image from before the NTP server (2524 bytes of parts) still loads, with no NTP server. Any later change of a part's size needs the same: load the old layout too (`PresetStore::flash_load_`).

## Adding a saved setting

1. Can a preset hold it? Then it goes in `PresetData`'s spare bytes (0 = the old meaning; [07](07-display-architecture.md#compatibility-rules)), and on the ESP8266 it rides in the live settings for free.
2. Otherwise it's an ESPHome entity with `restore_value: true` (or a `restore_mode`). Run `tools/saved_settings.py` on the ESP8266 board file: CI does too, and fails on an overflow.
3. Options only go at the end of a select; never rename an entity.
4. Update the table above (`--markdown`).
