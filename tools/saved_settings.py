#!/usr/bin/env python3
"""What a board's firmware saves in ESPHome's settings store, and how full that store is.

Why: on the ESP8266, ESPHome keeps every saved setting in one 512-byte store (128 words).
A setting that doesn't fit is silently not saved, and ESPHome's own build check only counts
the few components that report their size (lights, switches, selects, numbers, text and
Wi-Fi don't). This reads the C++ that ESPHome generates and adds them all up itself, so
nobody has to work it out by hand. Run it after adding or removing a saved setting; CI runs
it for the ESP8266. The presets and the settings presets cover are not in this store on the
ESP8266 (ledclock.h keeps them in flash sectors of its own): see docs/09-saved-settings.md.

Usage (from the repo root, ESPHome installed):
  tools/saved_settings.py firmware/esphome/action-rgb-clock-esp8266.yaml           # generate, then report
  tools/saved_settings.py firmware/esphome/action-rgb-clock-esp8266.yaml --no-generate
  tools/saved_settings.py ... --markdown     # the table for docs/09-saved-settings.md
Exit status 1: the ESP8266 store would overflow (or the generated code wasn't found).

Sizes (ESPHome 2026.12, from its sources): each saved value takes its size rounded up to
4-byte words, plus one checksum word.
"""
import argparse
import pathlib
import re
import subprocess
import sys



def words(value_bytes):
    return (value_bytes + 3) // 4 + 1


# name of the saved value -> (bytes, where ESPHome defines it)
SIZES = {
    "light": (44, "light/light_state.h LightStateRTCState"),
    "switch": (1, "switch/switch.cpp bool"),
    "select": (4, "template/select/template_select.h size_t index"),
    "number": (4, "template/number/template_number.cpp float"),
    "time": (3, "datetime/time_entity.h TimeEntityRestoreState"),
    "wifi": (98, "wifi/wifi_component.h SavedWifiSettings (always, in flash)"),
    "noise": (32, "api/api_server.h SavedNoisePsk (API encryption)"),
    "project": (30, "core/base_automation.h project version (esphome: project:)"),
}


def generate(yaml):
    esphome = pathlib.Path(sys.executable).with_name("esphome")
    cmd = [str(esphome) if esphome.exists() else "esphome", "compile", "--only-generate", yaml.name]
    out = subprocess.run(cmd, cwd=yaml.parent, capture_output=True, text=True)
    if out.returncode != 0:
        sys.exit(f"esphome failed:\n{out.stdout}\n{out.stderr}")


def node_name(yaml):
    text = yaml.read_text()
    m = re.search(r"^\s*name:\s*([\w-]+)", text, re.M)
    if not m:
        sys.exit("No 'name:' substitution in the board file")
    return m.group(1)


def scan(main_cpp, defines):
    """Saved values in setup order of appearance: (kind, id, entity name, bytes)."""
    src = main_cpp.read_text()
    names = dict(re.findall(r'Application::configure_\w+\((\w+), ESPHOME_PSTR\("([^"]*)"\)', src))
    rows = []

    def add(kind, ident, nbytes=None):
        rows.append((kind, ident, names.get(ident, ident), SIZES[kind][0] if nbytes is None else nbytes))

    for ident in re.findall(r"^\s*(\w+)->set_save_enabled\(true\);", src, re.M):
        add("light", ident)
    for ident in re.findall(r"^\s*(\w+)->set_restore_mode\(switch_::SWITCH_RESTORE_\w+\);", src, re.M):
        add("switch", ident)
    for ident in re.findall(r"TemplateSelect<\w+, \w+, true, \d+> \*const (\w+) =", src):
        add("select", ident)
    for ident in re.findall(r"^\s*(\w+)->set_restore_value\(true\);", src, re.M):
        kind = "time" if f"new({ident}) template_::TemplateTime" in src else "number"
        if f"new({ident}) template_::TemplateNumber" in src or kind == "time":
            add(kind, ident)
    for ident, max_length in re.findall(r"new\((\w+)_value_saver\) template_::TextSaver<(\d+)>", src):
        rows.append(("text", ident, names.get(ident, ident), int(max_length) + 1))  # uint8_t[SZ + 1]
    if "#define USE_WIFI\n" in defines:
        rows.append(("wifi", "wifi", "Wi-Fi credentials", SIZES["wifi"][0]))
    if "#define USE_API_NOISE\n" in defines:
        rows.append(("noise", "api", "API encryption key", SIZES["noise"][0]))
    if "#define ESPHOME_PROJECT_NAME" in defines:
        rows.append(("project", "project", "Project version", SIZES["project"][0]))
    # Saved values this script doesn't size (none in this firmware today): say so, don't guess
    for flag in ("USE_WIFI_FAST_CONNECT_IN_FLASH", "USE_WIFI_LEASE_CACHE_IN_FLASH"):
        if f"#define {flag}" in defines:
            print(f"warning: {flag} is set and not counted here", file=sys.stderr)
    for cls in ("RestoringGlobals", "ValueRangeTrigger", "TemplateDate", "TemplateDateTime"):
        if cls in src:
            print(f"warning: {cls} saves a value and is not counted here: add it", file=sys.stderr)
    return rows


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("board", type=pathlib.Path, help="board file, e.g. firmware/esphome/action-rgb-clock-esp8266.yaml")
    ap.add_argument("--no-generate", action="store_true", help="use the code from the last build")
    ap.add_argument("--markdown", action="store_true", help="print a Markdown table")
    args = ap.parse_args()
    yaml = args.board.resolve()
    if not args.no_generate:
        generate(yaml)
    build = yaml.parent / ".esphome" / "build" / node_name(yaml) / "src"
    main_cpp, defines_h = build / "main.cpp", build / "esphome" / "core" / "defines.h"
    if not main_cpp.exists():
        sys.exit(f"{main_cpp} not found: build first, or leave out --no-generate")
    defines = defines_h.read_text()
    # ESP8266 only: the store's size, as ESPHome sizes it (PREFERENCES_FLASH_WORDS, restore_from_flash)
    m = re.search(r"#define ESP8266_PREFERENCES_FLASH_WORDS (\d+)", defines)
    esp8266, limit = m is not None, int(m.group(1)) if m else 0
    rows = scan(main_cpp, defines)
    total = sum(words(b) for *_, b in rows)

    order = {"wifi": 0, "noise": 0, "project": 0, "light": 1, "time": 2, "select": 3, "switch": 4, "number": 5, "text": 6}
    rows.sort(key=lambda r: (order[r[0]], r[2].lower()))
    if args.markdown:
        print("| Setting | Kind | Bytes | Words |")
        print("|---|---|---:|---:|")
        for kind, _, name, nbytes in rows:
            print(f"| {name} | {kind} | {nbytes} | {words(nbytes)} |")
        print(f"| **Total** | | | **{total}** |")
    else:
        for kind, ident, name, nbytes in rows:
            print(f"{words(nbytes):3d} words  {kind:7s} {name}  ({ident}, {nbytes} B)")
        print("-" * 60)
    if esp8266:
        free = limit - total
        print(f"ESP8266 settings store: {total} of {limit} words used, {free} free")
        if free < 0:
            print("OVERFLOW: settings past the end are silently not saved", file=sys.stderr)
            return 1
    else:
        print(f"{len(rows)} saved settings (ESP32: one NVS entry each, plenty of room; no limit to check)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
