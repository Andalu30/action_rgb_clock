#!/usr/bin/env python3
"""Snapshot and compare the clock's settings through its web server's REST API (read-only).

  snapshot.py save <host> <out.json>      record the entities below
  snapshot.py compare <a.json> <b.json>   show what differs (exit 1 if anything does)
  snapshot.py uptime <host>               print the uptime
  snapshot.py info <host>                 node name, ESPHome version, build time (native API,
                                          read-only; needs the repo venv for aioesphomeapi)

Only GETs: it never changes a setting. Entities that a firmware doesn't have are recorded as
missing rather than failing, so two firmware versions can still be compared.
"""
import json
import sys
import urllib.error
import urllib.parse
import urllib.request

# The settings a firmware update must not lose: presets (their list lives only on the clock),
# the layout and colours they hold, and clock-wide settings that are restored from flash.
ENTITIES = [
    "select/Preset", "select/Refresh", "select/Big digits", "select/Date row", "select/Small row",
    "select/Effect", "select/Animation", "select/Timezone", "switch/Weekday LEDs", "select/Colon",
    "light/Display", "light/Accent colour", "text/Custom text", "text/Drawn segments",
    "select/Schedule 1 preset", "select/Schedule 2 preset", "select/Schedule 3 preset",
    "select/Schedule 4 preset", "switch/12-hour clock", "switch/Preset includes colours",
    # since #5 (an older firmware shows these as missing, then "not compared"):
    "select/Schedule 5 preset", "select/Schedule 6 preset", "select/Schedule 7 preset",
    "select/Schedule 8 preset",
    *[f"time/Schedule {i} at" for i in range(1, 9)],
    "switch/Sleep schedule", "time/Sleep at", "time/Wake at", "select/While asleep",
    "number/Brightness while asleep",
]
KEEP = ("state", "value", "option", "brightness", "color", "color_mode")


def get(host, path):
    url = f"http://{host}/{urllib.parse.quote(path)}?detail=all"
    try:
        with urllib.request.urlopen(url, timeout=6) as r:
            body = r.read().decode()
        return json.loads(body) if body.strip() else {"missing": "empty reply"}
    except urllib.error.HTTPError as e:
        return {"missing": f"HTTP {e.code}"}
    except (urllib.error.URLError, TimeoutError, OSError) as e:
        sys.exit(f"ERROR: the clock at {host} doesn't answer ({e}); nothing to compare against")


def save(host, out):
    snap = {}
    for path in ENTITIES:
        d = get(host, path)
        snap[path] = {k: d[k] for k in KEEP if k in d} if "missing" not in d else d
    with open(out, "w") as f:
        json.dump(snap, f, indent=1, sort_keys=True)
    present = sum("missing" not in v for v in snap.values())
    print(f"saved {present}/{len(ENTITIES)} entities to {out}")
    presets = snap.get("select/Preset", {}).get("option")
    if presets:
        print("presets:", ", ".join(presets))


def compare(a, b):
    with open(a) as f:
        x = json.load(f)
    with open(b) as f:
        y = json.load(f)
    diffs = 0
    for path in sorted(set(x) | set(y)):
        if x.get(path) != y.get(path):
            diffs += 1
            print(f"DIFF {path}\n  before: {x.get(path)}\n  after:  {y.get(path)}")
    # An entity that couldn't be read on either side was never compared: don't count it as same.
    unread = sorted(p for p in set(x) | set(y)
                    if "missing" in x.get(p, {"missing": 1}) or "missing" in y.get(p, {"missing": 1}))
    same = len(set(x) | set(y)) - diffs - len([p for p in unread if x.get(p) == y.get(p)])
    print(f"{same}/{len(set(x) | set(y))} entities identical")
    if unread:
        print("NOT COMPARED (unreadable before or after):", ", ".join(unread))
    return 1 if diffs or unread else 0


def info(host):
    import asyncio
    try:
        from aioesphomeapi import APIClient
    except ImportError:
        sys.exit("ERROR: needs aioesphomeapi: activate the repo venv (.venv)")

    async def run():
        cli = APIClient(host, 6053, None)
        await cli.connect(login=True)
        d = await cli.device_info()
        await cli.disconnect()
        return d
    d = asyncio.run(run())
    print(f"node: {d.name}\nesphome: {d.esphome_version}\ncompiled: {d.compilation_time}\nmodel: {d.model}")


def uptime(host):
    d = get(host, "sensor/Uptime")
    print(f"uptime: {d.get('state', d)}")


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "save":
        save(sys.argv[2], sys.argv[3])
    elif len(sys.argv) == 4 and sys.argv[1] == "compare":
        sys.exit(compare(sys.argv[2], sys.argv[3]))
    elif len(sys.argv) == 3 and sys.argv[1] == "info":
        info(sys.argv[2])
    elif len(sys.argv) == 3 and sys.argv[1] == "uptime":
        uptime(sys.argv[2])
    else:
        sys.exit(__doc__)
