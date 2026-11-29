# 02 — Prior art: ThinkPadNL/ActionLEDClock

Found 2026-11-27 while searching the Action article number.

- Repo: https://github.com/ThinkPadNL/ActionLEDClock (one commit, 2026-10-04, **no license**)
- Same product: Action 3224328 / 108779, Schou Company A/S. Their order no. is PODK1085513; ours is **PODK1085520** (a different production order, so the PCB may differ).

## What they did

1. Opened it by lifting the front-plate sticker (screws underneath).
2. MCU **M9F6820**: obscure, so they left it alone.
3. Logic analyser on the MCU→LED lines: **WS2812, 4 independent chains** (R6 36, R1 32, R2 25, R11 20 LEDs).
4. Desoldered the series resistors R6/R1/R2/R11 and wired a Wemos D1 Mini (ESP8266) to the chain inputs: GPIO5→R6, GPIO4→R1, GPIO14→R2, GPIO12→R11. Common GND.
5. Mapped every LED with a serial "light LED n" / "scan" Arduino sketch.
6. ESPHome: 4× `neopixelbus` lights (internal), a virtual RGB light for colour/brightness, `sntp`, and a C++ header that renders HH:MM, weekday, date, temperature and DST.

## Gaps we can fill

- Temperature comes from **Home Assistant**, not the clock's own sensor.
- Nothing about the light sensor, IR receiver/remote, buttons or buzzer. After the conversion they're probably dead.
- Single colour for the whole display (the original does per-segment gradients). The effects are easy to add back.
- No brightness cap / current limiting mentioned.
- ESP8266. We use an ESP32-C3 (it was on hand), which has only 2 hardware LED channels: see [04](04-options.md) and [06](06-led-conversion.md).

## How we use it

- Their LED map was our **starting hypothesis**. It matched our board except the hour-tens segments e/f, which are swapped in theirs.
- Don't copy their code: no license means all rights reserved. Write our own renderer, or ask the author to add a license.
