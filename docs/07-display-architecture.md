# 07 — Display architecture

How the firmware decides what every LED shows, why it is built this way, and the rules that keep saved presets valid across updates. Written after an architecture review of the first preset version; the "Review" section records what that version lacked.

Code: [`ledclock.h`](../firmware/esphome/action_rgb_clock/ledclock.h) (engine), [`action_rgb_clock/ledclock-common.yaml`](../firmware/esphome/action_rgb_clock/ledclock-common.yaml) (entities, the 20 ms loop; the board files add the platform and the LED strips), [`editor.js`](../firmware/esphome/action_rgb_clock/editor.js) (editor page). User-facing description: [firmware README](../firmware/esphome/README.md).

## Review of the first preset version

| Area | What it had | What was missing | Now |
|---|---|---|---|
| Content per area | A short, arbitrary list per area | Minutes/hours/day/month/year/weekday on the top right; 12-hour time, weekday, day of year, week on the bottom right; month-day, year, weekday on the big digits; any number from Home Assistant | 12 / 12 / 11 options, **Value** in each |
| Segment level | Only through the 7-segment font | Any segment pattern, any single LED, icon control | `{abg}` in any text; **drawn segments** (any of the 113 LEDs, saved in the preset); icon modes |
| Icons | Hard-wired: PM ⇐ 12-hour, °C ⇐ temperature, M/D ⇐ date | Forcing them on, off or blinking | PM, °C/°F, M/D: Auto / On / Off / Blink (in presets) |
| Colour | One colour + one effect for everything, Accent only for icons | Per-row colours | Colour per area (big, top right, bottom right, drawn): Display + effect / Accent / Display |
| Effects | Position = a rough *x* only | Vertical, radial, per-digit effects | Each LED's measured *(x, y)* on the face; 8 new effects |
| Messages | One special case: big digits only, blanking the whole face; Home Assistant only | Other areas, colour, blink, icons, durations, priority, clearing; sending from the web UI | **Overlays** (below) |
| Countdown | Special case: always the big digits | Another area | "Countdown shows on": big / top right / bottom right |
| Editor preview | A JavaScript imitation of the renderer | Truth: it drifted (wrong layout, no effects/animations/overlays) | The clock tells the editor what each LED shows (`GET /face`, only when asked); the editor only draws it |

The preset model itself held up and is kept: entities are the live settings (so Home Assistant, the stock web UI and the editor always agree), a preset is a saved copy of them (like WLED), and runtime things don't belong in presets.

## Layers

```text
 entities ─► Settings / Status
                │
   1  screen          render_live(): the three areas, icons, alternate view       ┐
   2  drawn segments  put_drawing(): LEDs the preset lights on top                │ saved in
                                                                                  ┘ presets
   3  countdown       clear_area() + put_countdown() on its area, while running   ┐ runtime,
   4  overlays        Overlays::render(): messages, pop-ups, by priority          ┘ not saved
                │  Canvas: a Paint per LED (what lit it), glyph per digit slot
                ▼
   Animator::roll  (canvas)  →  colourise (paint → colour, effect at x, y)  →  Animator::fade (colours)
                │  Frames (RGB per LED)
                ▼
   Calm / Smooth sending → the two LED chains        face_string() → GET /face → editor preview
```

Each layer only adds or replaces; nothing below needs to know what is above it. A layer that takes an area (countdown, an overlay) first clears that area (`clear_area`: its digits, its "1" and its icons), so what's under it never shows through. The whole-face overlay clears everything; the icons overlay only adds.

### Paints

The canvas no longer stores "on/off/icon" but **which layer and area lit each LED**: `P_BIG`, `P_DATE`, `P_SMALL` (the areas), `P_ICON`, `P_DRAW`, `P_OVERLAY + k` (overlay slot *k* with its own colour). `colourise()` turns a paint into a colour:

| Paint | Colour |
|---|---|
| area | that area's colour mode: Display + effect, Accent, Display without effect, or Accent 2. While the area shows its alternate view (`Canvas.alt`) and **Area colour in alternate view** is off: Display + effect |
| icon | the "Icons colour" mode (Display + effect / Accent / Display / Accent 2); an icon listed in "Icons in digit colour" takes its home area's mode instead |
| drawn | the "Drawn segments colour" mode |
| overlay *k* | its own: an RGB colour, Accent, Accent 2, or (default) the area's paint is used instead |
| (hourly show) | every LED takes the effect |

### Positions

`init_geometry()` places every LED in a 600 × 200 frame measured from [the front of the board](../hardware/photos/front-open-annotated.jpg): weekdays down the left edge (Mon at the top), HH:MM, the AL icons right of the minutes, the temperature row top right with °C/°F/DST at the edge, the date row bottom right with M and D underneath. Effects get *x* and *y* (0..1); the editor draws its preview with the same numbers, from its own copy of the LED map. A big-digit segment's 2 LEDs are placed side by side (a, d, g) or one above the other, assuming the first LED is the top or left one. That isn't verified, and some pairs look reversed: `place()` in `ledclock.h` and `BIG` in `editor.js` share the assumption (README [Plan](../README.md#plan)).

### Overlays

Seven slots (a message on each of the five areas, a pop-up and a remote button can all be up at once). Each has an area (big / top right / bottom right / whole face / icons), a source (message, pop-up or remote button), a priority, a text, a duration (0 = until cleared), a colour (area / accent / RGB) and blink. A new message replaces the previous message on the same area; pop-ups (timezone, preset name) have their own slot per area and a higher priority, so a message comes back when the pop-up ends. Feedback for the [remote's buttons](12-remote.md) goes above both, and is the only one that also shows while asleep and *Dark*. When all slots are taken, the lowest priority, oldest goes. A text longer than its area scrolls and stays at least one full pass.

Sources: Home Assistant actions (`show_message`, `show_text`, `clear_messages`), the Message entities (text, area, duration, style, Show / Clear), the editor (which uses those entities), and the clock itself (pop-ups, "Show IP address").

### Sleep

A daily window, **Sleep at** to **Wake at**, when the display goes dark (`SleepWindow` in `ledclock.h`; settings in the firmware README's [Sleep](../firmware/esphome/README.md#sleep)). It sits after the layers, in Live mode only:

| While asleep | What the canvas keeps | Brightness |
|---|---|---|
| Dark, messages show (default) | messages (overlays from the *message* source) and a running countdown; the rest is cleared | capped at **Brightness while asleep** |
| Dark | nothing | – |
| Dimmed | everything but the pop-ups | capped at **Brightness while asleep** |

While asleep the hourly show is off, pop-ups (preset and timezone names, sync results) never show, and Smooth refresh acts as Calm, so a dark face is sent only on a change and on the 10 s full refresh. The animation, if any, still runs, so the face fades or rolls out at the start of the window.

Why a window and not a schedule entry: it is worked out from the time every second, so a reboot at 03:00 comes back asleep (at once after a restart, which keeps the C3's clock; after a power cut once the time is synced), while a schedule entry fires once and is missed. The settings are never touched, so waking up is just drawing again. **Sleep now** / **Wake now** override it until the window next starts or ends.

**Power:** the ESP keeps running. Deep sleep was looked at (2026-12-22) and left out: the ESPHome `deep_sleep` component can wake an ESP32 at a time of day (an ESP8266 only after a set time, at most a few hours, with GPIO16 wired to RST), but the clock would drop off Wi-Fi and Home Assistant every night, wake by rebooting, and leave the LED data lines floating, which lights LEDs at random ([06](06-led-conversion.md)). It would also save little: the LEDs are fed from the 5 V input with no switch, so they draw their idle current (WS2812-type: roughly 0.3–1 mA each, an estimate, not measured: 35–110 mA for 113 LEDs) whatever the ESP does, more than the ESP itself on Wi-Fi. The lever for real savings is switching the LEDs' 5 V at night (a MOSFET, with the data lines held low while the LEDs are off), not sleeping the ESP. Measure first (README Plan).

### Segment level

- **In text:** `{abg}` is one digit with segments a, b and g lit, anywhere text goes (custom text, messages, Home Assistant). Segments: a top, b top right, c bottom right, d bottom, e bottom left, f top left, g middle.
- **Drawn segments:** a 113-bit mask of LEDs (any segment or icon) lit on top of the screen, saved in the preset. As text: 29 hex digits, LED *k* = bit *k* (chain A 0..67, chain B 0..44 as 68..112; hex digit *j* = LEDs 4*j*..4*j*+3, lowest bit first). The editor draws it by clicking the preview.
- **Icons:** modes per icon group, a message on the icons area (`AL1 PM DST`), or drawn. Colour: per icon LED, the Icons colour or its home area's (below).

### Icon colours

Every icon LED is in one table (`ICONS` in `ledclock.h`: name, LED, home area). The home area is the digits it sits next to: weekdays, PM, both colon dots and AL1/AL2 → big digits; °C, °F, DST → top right; M, D → bottom right. **Icons in digit colour** is a list of names (`COLON-TOP M D`, also `COLON`, `DAYS`, `ALL`); a listed icon is coloured like its home area, the rest take the **Icons colour**. The same names (and parser) serve messages on the icons area. Saved in presets with the colours: 3 bytes, one bit per icon (17 icons).

The Icons colour select replaced the "Accent colour on icons" switch and reuses its preset byte (0 = effect, 1 = accent, as the switch stored them; 2 = Display colour is new). The old switch also ignored Accent with the Gradient effect; the select doesn't.

**Accent colour 2** (2026-12-22) is option 3 of every colour-per-area select, which fits the 2 bits per area presets already had. Its colour takes 3 of `PresetData`'s spare bytes, with a new flag, `PF_ACCENT2`, saying they hold one: presets saved before it existed have zeros there and leave Accent colour 2 as it is (without the flag, loading them would turn it black). The gradient effects still mix the Display and the first Accent colour.

**Area colour in alternate view** is a bit in `PresetData.look_bits` (another spare byte, saved with PF_LOOK): `LB_ALT_DISPLAY` set = off. 0, what older presets hold, keeps the area's colour, as it always did.

Per-LED colours are not stored (a preset has a colour per area and one for the drawing); a full RGB per LED would be 339 bytes per preset.

### Live preview

The editor asks the clock: **`GET /face`** answers with what every LED shows, 6 characters per LED (chain A then B): `rrggbb`, `000000` lit but dark (Display off), `------` off. It shows exactly what the LEDs do, effects, animations and overlays included, so the editor no longer imitates the renderer.

- **Only when asked.** The editor asks twice a second, one request at a time, and only while it is on screen (not on the stock page, not in a background tab) and **● Live** is on. The 20 ms loop builds the text only while someone asked in the last 3 s (at most 5 times a second), so with no editor open it costs nothing and nothing is sent. The first answer after a pause is empty (the loop hasn't built one yet); the editor asks again after 100 ms.
- **Only to the asker.** It is a plain HTTP answer to that browser (`ledclock::FaceHandler`, added with `add_handler`, so the web server's origin and login rules apply). Not an entity: Home Assistant and the event stream never see it.
- **Why not an entity.** The first version published a hidden **Face** text sensor four times a second while the editor was open, kept alive by a button the editor pressed every 30 s. ESPHome sends every entity's state to every client, so Home Assistant received about 2.7 KB/s it threw away, and an editor left open in a background tab kept the radio busy indefinitely. During testing the clock showed more LED interference than before; the board is already known to glitch at high brightness (electrical, see [our build](our-build.md)), and nothing should transmit that nobody is looking at.

## Compatibility rules

Saved settings and presets store **positions** in option lists and raw bytes:

1. **Options only ever go at the end** of a select (areas, effects, icon modes…); the enums in `ledclock.h` follow the same order. Never reorder or remove.
2. **`PresetData` keeps its size** (148 bytes, enforced by a `static_assert`). New fields take bytes from `spare`, and **0 must mean "as before"** (so presets saved earlier load unchanged); `normalise()` fills in values that can't be 0.
3. The internal effect `E_FLASH` sits at 100, clear of the selectable effects.
4. Entity names never contain `/` (they are URL paths in the web API; ESPHome now warns, and from 2027.7 refuses).
5. **Entity names never change**: on the ESP32 a saved value is keyed by a hash of the name, so a renamed entity starts from its default. On the ESP8266, adding or removing a saved setting resets the ones saved after it, once. What is saved where, and how full the ESP8266's store is: [09](09-saved-settings.md).
6. **Where presets live.** ESP32: one ESPHome preferences entry per preset slot, plus one for the active preset and the schedule. ESP8266: ESPHome's own store there is 512 bytes in all, so `PresetStore` writes one image (meta, all 16 slots, the live settings presets cover, the NTP server) to two flash sectors of its own at 0x100000, alternately (`FlashPair`). The image's size is checked on load (the live settings are a `PresetData` too): changing the size of `PresetData` (rule 2) or of `Meta` (at most 8 bytes) makes what is stored invalid, so that would need a migration.

## Costs and limits

- **Entities:** about 90. Clock-wide and per-preset settings are all entities because that is what Home Assistant and the web API can see; the editor groups them.
- **Option lists** that change at runtime (presets) reach Home Assistant only when it reconnects.
- **Wi-Fi:** the clock transmits entity changes (to the event stream and Home Assistant) and, only while an editor on screen asks, the face (about 1.4 KB/s). Nothing per frame.
- **CPU:** the C3 has no FPU; effects do a few float operations per LED per frame (plasma uses a sine table). A 20 ms frame stays well within budget. The ESP8266 (80 MHz, no FPU either) runs at about half the C3's speed: its board file adds **Free heap**, **Largest free block** and **Loop time** sensors to check.
- **Fast content:** the canvas marks a chain *fast* when its content moves faster than Calm's 4 per second (the sync spinner, 11 steps a second): that chain is sent on every change while it lasts, like during an animation.
- **Not done (yet):** per-weekday schedule entries, preset playlists (cycle through presets like WLED), per-LED colours, the board's sensors (temperature, light, IR, buttons).
