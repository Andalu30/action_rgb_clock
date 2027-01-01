#!/usr/bin/env python3
"""Talk to an ESPHome Device Builder (dashboard) over its internal websocket API.

  dashboard.py ping
  dashboard.py get <configuration> [-o FILE]       read a file from the config folder
  dashboard.py secrets                             secret key NAMES (never values)
  dashboard.py put <configuration> <local-file> --yes [--backup-dir DIR]
                                                   back up, write, read back, compare
  dashboard.py validate <configuration>            `esphome config` on the server
  dashboard.py base <dashboard-copy>               closest repo commit + the local edits

The URL comes from --url, $DASHBOARD_URL or DASHBOARD_URL= in .claude/clock.local.env
(git-ignored), e.g. ws://192.168.1.10:6052/ws. A dashboard behind a login needs its session
cookie in $DASHBOARD_COOKIE. The API is undocumented (Device Builder 1.28.1): --debug prints
every raw message, which helps when a new version changes it.
"""
import argparse
import datetime
import difflib
import itertools
import json
import os
import pathlib
import subprocess
import sys

DEBUG = False
_ids = itertools.count(1)


def local_env(key):
    if os.environ.get(key):
        return os.environ[key]
    # This checkout first, then the main checkout (a worktree has no clock.local.env of its own).
    roots = []
    for args in (["--show-toplevel"], ["--path-format=absolute", "--git-common-dir"]):
        try:
            out = subprocess.run(["git", "rev-parse", *args], capture_output=True, text=True,
                                 check=True).stdout.strip()
            roots.append(pathlib.Path(out) if args[0] == "--show-toplevel" else pathlib.Path(out).parent)
        except (OSError, subprocess.CalledProcessError):
            pass
    for root in roots:
        try:
            for line in pathlib.Path(root, ".claude", "clock.local.env").read_text().splitlines():
                if line.strip().startswith(key + "="):
                    return line.split("=", 1)[1].split("#")[0].strip().strip('"') or None
        except OSError:
            continue
    return None


class Dashboard:
    def __init__(self, url):
        try:
            from websockets.sync.client import connect
        except ImportError:
            sys.exit("ERROR: needs the 'websockets' package: activate the repo venv (.venv)")
        headers = {}
        if os.environ.get("DASHBOARD_COOKIE"):
            headers["Cookie"] = os.environ["DASHBOARD_COOKIE"]
        try:
            self.ws = connect(url, additional_headers=headers, open_timeout=10, max_size=None)
        except Exception as e:  # noqa: BLE001 - report any connection failure plainly
            sys.exit(f"ERROR: can't connect to {url}: {e}")
        self.hello = self._recv(timeout=10)

    def _recv(self, timeout=60):
        msg = json.loads(self.ws.recv(timeout=timeout))
        if DEBUG:
            print("<<", json.dumps(msg)[:500], file=sys.stderr)
        return msg

    def call(self, command, stream=False, **args):
        """Send a command; return (result, error_code, streamed output lines)."""
        mid = str(next(_ids))
        req = {"command": command, "message_id": mid, "args": args}
        if DEBUG:
            print(">>", json.dumps(req)[:500], file=sys.stderr)
        self.ws.send(json.dumps(req))
        lines = []
        while True:
            msg = self._recv(timeout=600 if stream else 60)
            if msg.get("message_id") not in (None, mid):
                continue
            if "error_code" in msg:
                return None, msg["error_code"], lines
            event = msg.get("event")
            if event == "output":      # Device Builder 1.30: the line is in "data"
                lines.append(msg.get("data", ""))
                if stream:
                    print(lines[-1])
                continue
            if event == "result":
                return msg.get("data"), None, lines
            if isinstance(event, dict):   # 1.28
                if "output" in event or event.get("type") == "output":
                    line = event.get("output", event.get("data", ""))
                    lines.append(line)
                    if stream:
                        print(line, end="" if str(line).endswith("\n") else "\n")
                    continue
                if event.get("type") == "result" or "result" in event:
                    return event.get("result", event), None, lines
            if "result" in msg:
                return msg["result"], None, lines

    def get(self, name):
        result, err, _ = self.call("devices/get_config", configuration=name)
        if err:
            return None, err
        content = result.get("content") if isinstance(result, dict) else result
        return content, None


def cmd_ping(d, _a):
    print("connected; server hello:", json.dumps(d.hello)[:300])


def cmd_get(d, a):
    content, err = d.get(a.configuration)
    if err:
        print(f"{a.configuration}: {err}")
        return 1
    if a.output:
        pathlib.Path(a.output).parent.mkdir(parents=True, exist_ok=True)
        pathlib.Path(a.output).write_text(content)
        print(f"{a.configuration}: {len(content)} bytes -> {a.output}")
    else:
        sys.stdout.write(content)
    return 0


def cmd_secrets(d, _a):
    result, err, _ = d.call("config/get_secrets")
    if err:
        print("error:", err)
        return 1
    keys = result if isinstance(result, list) else result.get("secrets", result)
    for k in (keys if isinstance(keys, list) else list(keys)):  # names only, by design
        print(k)
    return 0


def cmd_put(d, a):
    new = pathlib.Path(a.local_file).read_text()
    old, err = d.get(a.configuration)
    if err and err != "not_found":
        print(f"{a.configuration}: can't read the current file ({err}); not writing")
        return 1
    if not a.yes:
        state = "new file" if err == "not_found" else f"overwrites {len(old or '')} bytes"
        print(f"would write {a.configuration} ({len(new)} bytes, {state}); add --yes to do it")
        return 2
    if old is not None:
        if old == new:
            print(f"{a.configuration}: already identical, nothing written")
            return 0
        folder = a.backup_dir or pathlib.Path("dashboard-backup", datetime.date.today().isoformat())
        backup = pathlib.Path(folder, a.configuration)
        if backup.exists() and backup.read_text() != old:
            backup = backup.with_name(backup.name + datetime.datetime.now().strftime(".%H%M%S"))
        backup.parent.mkdir(parents=True, exist_ok=True)
        backup.write_text(old)
        print(f"backed up the old {a.configuration} to {backup}")
    _, err, _ = d.call("devices/update_config", configuration=a.configuration, content=new)
    if err:
        print(f"{a.configuration}: write failed: {err}")
        return 1
    back, err = d.get(a.configuration)
    ok = back == new
    print(f"{a.configuration}: written, read back {'identical' if ok else 'DIFFERENT (' + str(err) + ')'}")
    return 0 if ok else 1


def cmd_validate(d, a):
    _, err, lines = d.call("devices/validate", stream=True, configuration=a.configuration)
    text = "".join(str(x) for x in lines)
    valid = "Configuration is valid!" in text
    print(f"\n{a.configuration}: {'VALID' if valid else 'NOT VALID' + (' (' + err + ')' if err else '')}")
    return 0 if valid else 1


def cmd_base(_d, a):
    """Find the repo commit whose clock config is closest to a dashboard copy."""
    copy = pathlib.Path(a.dashboard_copy).read_text().splitlines()
    paths = ["firmware/esphome/action-rgb-clock.yaml", "firmware/esphome/action-rgb-clock-esp8266.yaml",
             "firmware/esphome/action-rgb-clock-example.yaml", "firmware/esphome/ledclock.yaml",
             "firmware/esphome/ledclock-esp32c3.yaml", "firmware/esphome/ledclock-esp8266.yaml"]   # before 2027-01
    log = subprocess.run(["git", "log", "--all", "--format=%h", "--", *paths], capture_output=True,
                         text=True, check=True).stdout.split()
    best = None
    for commit in log:
        for p in paths:
            r = subprocess.run(["git", "show", f"{commit}:{p}"], capture_output=True, text=True)
            if r.returncode:
                continue
            diff = [x for x in difflib.unified_diff(r.stdout.splitlines(), copy, lineterm="", n=0)
                    if x[:1] in "+-" and not x.startswith(("+++", "---"))]
            if best is None or len(diff) < len(best[2]):
                best = (commit, p, diff)
    if not best:
        print("no repo version of the clock config found")
        return 1
    commit, p, diff = best
    print(f"closest: {commit}:{p} ({len(diff)} changed lines = the dashboard's local edits)")
    print(f"base file: git show {commit}:{p} > base.yaml")
    print("\n".join(diff[:80]))
    return 0


def main():
    global DEBUG
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--url", default=None)
    ap.add_argument("--debug", action="store_true")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("ping")
    g = sub.add_parser("get")
    g.add_argument("configuration")
    g.add_argument("-o", "--output")
    sub.add_parser("secrets")
    p = sub.add_parser("put")
    p.add_argument("configuration")
    p.add_argument("local_file")
    p.add_argument("--yes", action="store_true")
    p.add_argument("--backup-dir", help="one folder for the whole update (default dashboard-backup/<date>)")
    v = sub.add_parser("validate")
    v.add_argument("configuration")
    b = sub.add_parser("base")
    b.add_argument("dashboard_copy")
    a = ap.parse_args()
    DEBUG = a.debug
    if a.cmd == "base":
        return cmd_base(None, a)
    url = a.url or local_env("DASHBOARD_URL")
    if not url:
        sys.exit("ERROR: no dashboard URL: --url, $DASHBOARD_URL or .claude/clock.local.env")
    d = Dashboard(url)
    return {"ping": cmd_ping, "get": cmd_get, "secrets": cmd_secrets, "put": cmd_put,
            "validate": cmd_validate}[a.cmd](d, a)


if __name__ == "__main__":
    sys.exit(main())
