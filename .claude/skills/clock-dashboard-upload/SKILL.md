---
name: clock-dashboard-upload
description: Upload or update this repo's LED-clock firmware files on the user's ESPHome Device Builder (the ESPHome dashboard, port 6052) so the clock can be built and installed from there or from Home Assistant, keeping the dashboard's own local edits. Use it whenever someone wants to sync, push, upload, copy or update the clock config on the ESPHome dashboard / Device Builder / Home Assistant ESPHome add-on, add the second clock (ESP8266) to the dashboard, or check whether the dashboard copy is out of date, even if they only say "update the dashboard".
---

# Upload the clock firmware to the ESPHome dashboard

The user's ESPHome Device Builder has its own copy of the clock's config, in its config folder, with a few **local edits** that exist only there (typically `use_address` for a clock on another subnet). The job is to bring that copy up to the repo's version without losing those edits and without touching anything else on the server. Uploading builds and flashes nothing: the device just shows "pending changes" until someone presses **Install**.

## What goes where

The firmware is several files that include each other by relative path, so the layout on the server must match the repo's:

| On the dashboard | From the repo | Notes |
|---|---|---|
| `ledclock.yaml` | `firmware/esphome/ledclock-esp32c3.yaml` **+ the dashboard's local edits** | Keep this file name: it is the device entry the dashboard already has. A second file with node `ledclock` would be a duplicate device |
| `ledclock-2.yaml` | `ledclock-esp8266.yaml` + local edits | Only for the ESP8266 clock |
| `common/ledclock-common.yaml` | `firmware/esphome/common/ledclock-common.yaml` | Unchanged. In a subfolder so the dashboard doesn't list it as a broken device |
| `ledclock.h`, `editor.js` | same names | Unchanged, next to the board files |
| `secrets.yaml` | — | Never read or written by this skill (below) |

**The two clocks share** `common/`, `ledclock.h` and `editor.js`. Updating them for one clock changes what the other builds on its next Install. Older dashboards hold the pre-split single `ledclock.yaml`, which includes `ledclock.h` and `editor.js` directly; new versions of those don't fit it. So adding the second clock to a dashboard with the old layout means updating the first clock in the same go: say so and ask.

**Which version:** upload a committed ref, staged with `git show <ref>:<path> > staged/<file>`, not the working tree. Tell the user if that ref isn't merged to `main` yet: the dashboard would then build unmerged firmware.

## The API

The Device Builder's web UI talks to its server over an **internal, undocumented websocket** at `ws://<dashboard>:6052/ws` (worked with Device Builder 1.28.1 / ESPHome 2026.11.1; it may change). `scripts/dashboard.py` (next to this file) wraps it. Run it from inside the repo, with the venv of the **main** checkout active (it needs `websockets`; a worktree has no venv). The URL comes from the user, `DASHBOARD_URL`, or `.claude/clock.local.env` (git-ignored, in this checkout or the main one). A dashboard behind a login needs its session cookie: `DASHBOARD_COOKIE`. Options such as `--url` go before the command.

```bash
dashboard.py ping                        # can we talk to it? (prints the server's hello)
dashboard.py get ledclock.yaml -o dash/ledclock.yaml
dashboard.py secrets                     # secret KEY NAMES only, never values
dashboard.py put ledclock.h staged/ledclock.h --yes --backup-dir dash-backup/
dashboard.py validate ledclock.yaml      # runs `esphome config` on the server (no compile)
dashboard.py base dash/ledclock.yaml     # local only: the repo commit the copy came from
```

`put` refuses without `--yes`, refuses if it can't read the current file (anything but `not_found`), backs up what it overwrites into `--backup-dir` (use one folder for the whole update), then reads the file back and compares. Everything else only reads.

## The routine

1. **Look, don't touch.** `ping`, then `get` every file in the table into a scratch folder outside the repo (e.g. `$CLAUDE_JOB_DIR/tmp/dash/`). `not_found` is normal for files the dashboard doesn't have yet (`common/…` on a first update, `ledclock-2.yaml` for a new clock). Ask the user which ESPHome version the dashboard runs (its UI shows it) if it isn't in the hello: validation and Install use it, not `requirements.txt`.

2. **Find the local edits** of each existing board file. `dashboard.py base dash/ledclock.yaml` finds the repo commit whose clock config is closest to the dashboard's and prints the lines that differ: those are the local edits. Show them to the user and confirm that's all of them. If nothing is close (a heavily edited copy), stop and ask rather than guess. Also compare the dashboard's `ledclock.h`, `editor.js` and `common/…` with the repo's at that commit: an edit there would be overwritten.

3. **Build the new board file**:
   - **Update within the new layout** (the dashboard already has `common/`): a three-way merge carries the edits over:
     ```bash
     git show <base-commit>:<base-path> > base.yaml
     git merge-file -p dash/ledclock.yaml base.yaml staged/ledclock-esp32c3.yaml > staged/ledclock.yaml
     ```
   - **First update after the split** (the dashboard has the old single `ledclock.yaml`): don't merge. The blocks the edits sat in (`wifi:`, `api:`, `ota:` …) now live in `common/ledclock-common.yaml`, so a merge conflicts on all of them. Take the repo board file and add each edit as its own top-level block at the end; ESPHome merges it into the common file's:
     ```yaml
     wifi:
       use_address: 192.168.30.40
     ```
     Leave the common file identical to the repo's.
   - **A new clock** (`ledclock-2.yaml`): the repo board file, plus `use_address` if it's on another subnet. Check its per-unit substitutions with the user: `temp_hundreds_removed`/`chain_b_leds` are `"0"`/`"45"` for an intact board.

   Show the diff of each staged board file against the repo's: it must be only the local edits.

4. **Check secrets.** `dashboard.py secrets` lists the key names on the server; compare with the keys the YAML uses: `grep -ho '!secret [a-z_]*' firmware/esphome/ledclock-*.yaml firmware/esphome/common/*.yaml | sort -u` (not `*.yaml`: that includes the repo's own `secrets.yaml`). If one is missing, **tell the user which** and let them add it in the dashboard. Don't read or write the dashboard's `secrets.yaml`: reading it would put every password on that server into this conversation.

5. **Confirm, then upload.** Show the user what will change (new files, overwritten files with a one-line diff summary each, and the other clock if shared files change) and ask. Then upload the included files first and the board files last, all with the same `--backup-dir`:
   `ledclock.h`, `editor.js`, `common/ledclock-common.yaml`, then `ledclock.yaml` / `ledclock-2.yaml`. Until the last one is up, the dashboard pairs an old board file with new includes: nobody should press Install in between. A `configuration` path with `common/` has not been tried against a real server: if it's refused, ask the user to create the folder and file by hand (File editor / Samba add-on, or the mounted config volume).

6. **Validate** every board file you touched or that shares the updated files: `dashboard.py validate <file>` must end in `Configuration is valid!`. Validation is `esphome config`: it doesn't compile, so a mismatch between `ledclock.h` and the YAML shows only at Install. If it fails, put back everything from the backup folder (all files, not just the board file: the old board file needs the old includes) and report; files that were new stay on the server until someone deletes them.

7. **Report** what was uploaded, the local edits kept, validation, missing secrets if any, and the backup folder. Mention that **Install** builds with *the dashboard's* ESPHome version, which may differ from `firmware/esphome/requirements.txt`; flashing from the repo (the `clock-flash-verify` skill) uses the tested one. A brand-new clock (a blank D1 mini) can't be installed over Wi-Fi: its first flash is over USB (on the dashboard's machine, the manual download, or from the repo). Files the new version no longer uses stay on the server until someone deletes them.

## Don'ts, and why

- Don't press Install or trigger a compile/upload through the API: flashing is a separate decision (and the verify routine belongs to `clock-flash-verify`).
- Don't delete files on the server; list leftovers instead.
- Don't upload a board file without the local edits: a clock on another subnet would vanish from the dashboard (`use_address` gone) until someone notices.
