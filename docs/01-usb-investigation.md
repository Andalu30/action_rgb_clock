# 01 — Does the USB carry data?

**Goal:** find out, without opening the case, whether the clock's USB port is power-only or exposes a data interface (serial/CDC, HID, mass storage, a vendor bootloader…).

**Status:** done. **Power-only, confirmed physically:** the clock uses a 6-pin power-only USB-C receptacle (VBUS/GND/CC only) on a small daughterboard. No data lines exist. See [hardware](../hardware/README.md#usb-c-power-board-precarious).

## Why bother

If the clock enumerates, there's a good chance we can read its sensors, set the time, or even reflash it without soldering. Cheap clocks are usually power-only, but some use MCUs with USB built in (CH55x, some STM32/GD32, the WCH CH32V series) or put a USB-serial bridge on board for factory programming.

## Possible outcomes and what each means

| What we see | Meaning |
|---|---|
| Nothing in the kernel log | D+/D- are not connected (power-only), **or** the cable is charge-only. Try a known data cable before concluding anything. |
| `device descriptor read error -71` / `not accepting address` | D+/D- are wired to *something*, but it doesn't speak USB properly. Could be a charger-detect resistor/short, or a chip that only enumerates in a special mode (e.g. a button held at power-on). |
| New device appears | Record the VID:PID and full descriptors. Next: identify the class (CDC → `/dev/ttyACM*`, HID → `/dev/hidraw*`, vendor-specific → needs a custom tool). |

## Procedure

1. Use a cable **known to carry data** (check it with a phone or another device first).
2. Remove the batteries so the clock is fully off before plugging in. This also gives us a clean power-on.
3. Run [`tools/usb_probe.sh`](../tools/usb_probe.sh) and plug the clock in when it asks.
4. Repeat while holding each button during power-on (bootloader entry often works this way).
5. If you have a USB power meter, note the current draw: idle, full white, and so on.

Raw output goes to `captures/usb/<timestamp>/` (git-ignored: kernel logs list other USB devices and their serials).

## Cable / connector notes

- Clock-side connector: USB-C (per prior art; 2 m cable included).
- The power daughterboard has R1/R2 next to the USB-C receptacle, almost certainly the 5.1 kΩ CC pull-downs, so C-to-C chargers should power it too.

## Results

| Date | Cable | Buttons held | Result | Capture dir |
|---|---|---|---|---|
| 2026-11-27 ~13:03 | first cable (unverified) | none | **Nothing.** No new device in `lsusb`, no kernel log lines at all (not even -71 errors), no new tty/hidraw. Power-only port or charge-only cable. | (manual check, before the probe script) |
| 2026-11-27 ~13:08 | same as above | none | **Nothing again.** Kernel journal is live (no permission problem) and has nothing after 12:54:48; checked at 13:08. No new device in `lsusb`/sysfs, no new tty/hidraw. | (manual check) |
| 2026-11-27 ~13:11 | second cable (unverified) | none | **Nothing.** Every enumeration since 12:55 is a known dock device (hub, keyboard, mouse, card reader, NIC). The `-71` on `2-1` is the dock's own USB3 hub; it does this on every reconnect. After the dock was removed at 13:11:19, nothing else enumerated. Linux on the Deck exposes no `/sys/class/typec`, so we can't see USB-C partner/CC events. | (manual check) |
| 2026-11-27 ~13:15 | **known-good data cable** (a phone enumerated on the same dock port 1-1.3 at 13:14:40) | none | **Nothing.** Clock powered and stable. No kernel USB event after the phone disconnected at 13:14:44 (checked 13:15:44). **Conclusion: the USB is power-only (D+/D- not connected).** | (manual check) |

## Side observations

- With the earlier (second) cable the clock kept rebooting. Probably voltage drop on a thin or long cable. So the clock either draws a fair amount of current or browns out easily. That matters if an ESP32 later shares the supply: use a decent cable and a bulk capacitor.
