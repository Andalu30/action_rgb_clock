# 14 — The ESPHome dashboard

How to put a clock on the ESPHome dashboard (now called Device Builder), so it can be built and updated from there or from Home Assistant. Optional: flashing from this repo works without it.

**Status (2027-01-01):** both our clocks are on our dashboard (Device Builder 1.30.2, ESPHome 2026.12.3) in this layout. Both were built and installed from it, over Wi-Fi, and run on 2026.12.3 since. This repo is still built and checked with ESPHome 2026.11.1.

## In short

- **Create the folder `action_rgb_clock` first**, in the dashboard's config folder. Ours refused to write into it while it didn't exist.
- **Copy the whole `action_rgb_clock` folder, and one file per clock** next to it.
- **Adding files flashes nothing.** Only **Install** does.
- **Install uses the dashboard's ESPHome version**, not this repo's.

## The files

All in the dashboard's config folder (`/config` in the Docker image), next to your other devices:

| On the dashboard | From `firmware/esphome/` | |
|---|---|---|
| `action_rgb_clock/ledclock-common.yaml` | same | unchanged |
| `action_rgb_clock/board-esp32c3.yaml` | same | unchanged; for an ESP32-C3 |
| `action_rgb_clock/ledclock.h`, `action_rgb_clock/editor.js` | same | unchanged |
| `<your clock>.yaml` | your copy of `action-rgb-clock-example.yaml` | one per clock |
| `secrets.yaml` | – | add what is missing: `fallback_password`, `ota_password`, and `wifi_ssid` and `wifi_password` if a clock has its Wi-Fi built in |

The dashboard lists only the files at the top level, so the ones in `action_rgb_clock/` don't show up as broken devices.

**All clocks share these files.** Updating them for one clock changes what the others build at their next Install.

**One file per clock, not two.** If you rename a clock's file, delete the old one in the dashboard, or the same clock is listed twice.

## Add a clock

1. **Create `action_rgb_clock`:**

   | Dashboard runs as | How |
   |---|---|
   | Docker | `mkdir action_rgb_clock` in the folder mounted as `/config` |
   | Home Assistant add-on | the Samba or File editor add-on, in the `esphome` folder of Home Assistant's configuration |

2. **Copy the shared files**, then the clock's own file last.
3. **Add missing secrets** in the dashboard's *Secrets* editor.
4. **Validate** the clock: it must end in `Configuration is valid!`. This doesn't compile anything.
5. **Install.** A new ESP needs USB the first time: plugged into the dashboard's machine, or with the file from *Manual download*. After that, over Wi-Fi.

After an update over Wi-Fi, leave the clock powered for about a minute, or it goes back to the previous firmware.

## Edits that exist only there

Put them in the clock's own file and leave the shared files alone, so those can be overwritten at the next update. The usual one is an address, for a clock on another network than the dashboard, which can't find it by name:

```yaml
wifi:
  use_address: 192.168.30.40
```

Add the line to the `wifi:` block if the file has one already.

## Update to a newer version

1. Keep a copy of the files there.
2. Overwrite the shared files. The clock files only need it if the repo's changed; keep your edits.
3. Validate **every** clock. Don't press Install until all the files are in.

If validation fails, put all the old files back, not just one: they belong together.

**Coming from the old single `ledclock.yaml`:** replace it with the clock file, and add your edits to that. Its old blocks (`wifi:`, `api:` …) have moved to `action_rgb_clock/`, so don't merge the two. Once the new one validates, the `ledclock.h` and `editor.js` at the top level are no longer used and can be deleted.

**When the dashboard's ESPHome is newer than this repo's:** 2026.12.3 stores each setting under a new key. It copies the old value over at the first start. On both our clocks the settings and presets were still there after the update from 2026.11.1. Going back is another matter: the older version reads the old keys, so settings changed since would return to what they were (read in the code, not tested). Snapshot your settings before the first Install.

## With a script

The [`clock-dashboard-upload`](../.claude/skills/clock-dashboard-upload/SKILL.md) skill does the steps above, except creating the folder. Its [`dashboard.py`](../.claude/skills/clock-dashboard-upload/scripts/dashboard.py) makes a backup before it overwrites a file, and reads the file back after.

It uses the websocket the dashboard's own web page uses, `ws://<dashboard>:6052/ws`. That is internal and undocumented, so it can change: it did between 1.28.1 and 1.30.2.

- The server says hello first. A request is `{"command": "...", "message_id": "1", "args": {...}}`; the reply has the same `message_id` and a `result` or an `error_code`.
- Long commands send `{"event": "output", "data": "<line>"}` messages, then `{"event": "result", "data": {"success": true, "code": 0}}`. In 1.28.1 `event` was an object.
- Ours has no login. One with a login needs its session cookie.

| Command | Args | What |
|---|---|---|
| `devices/get_config` | `configuration` | read a file (`not_found` if missing) |
| `config/get_secrets` | – | the secrets' names, without values |
| `devices/update_config` | `configuration`, `content` | create or overwrite a file; `internal_error` for `action_rgb_clock/…` when we tried it without the folder |
| `devices/validate` | `configuration` | check the configuration, without compiling |
