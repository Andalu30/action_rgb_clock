# 02 — The original: ThinkPadNL/ActionLEDClock

This project is built on **[ThinkPadNL/ActionLEDClock](https://github.com/ThinkPadNL/ActionLEDClock)**. ThinkPadNL converted this exact clock to ESPHome before we started, and worked it out by hand: the case, the MCU, the signals, every LED. Most of what we know about the display, he found first. If you only read one write-up of this clock, make it his.

- Repo: https://github.com/ThinkPadNL/ActionLEDClock, published on the night of 3 to 4 October 2026: a README, the ESPHome config (`ledklok.yaml`), the display logic (`clock_logic.h`) and a photo. **No licence.**
- We found it on 2026-11-27 while searching the Action article number.
- Same product: Action 3224328 / 108779, Schou Company A/S. His order no. is PODK1085513; ours is **PODK1085520** (a different production order, so the PCB may differ).

## What ThinkPadNL did

In his words: "I bought the clock from Action and opened it up to investigate how the display works."

1. **Opened it** by lifting the front-plate sticker, which hides the screws.
2. **Left the MCU alone.** It's marked **M9F6820**, "a relatively obscure MCU", and finding its firmware or a usable development environment "was not straightforward". So rather than reproduce the original firmware, he reverse-engineered the display interface.
3. **Put a logic analyser on it** (a Saleae-compatible clone) between the MCU and the LEDs. The captures showed **WS2812-compatible LEDs, not a multiplexed 7-segment display, in 4 independent chains**: R6 36, R1 32, R2 25, R11 20 LEDs.
4. **Cut the MCU off** by desoldering the resistors R6/R1/R2/R11, and wired a Wemos D1 Mini (ESP8266) to the chain inputs: GPIO5→R6, GPIO4→R1, GPIO14→R2, GPIO12→R11, common ground.
5. **Mapped every LED** with an Arduino IDE debug sketch: `p14` lights LED 14 on R6, `scan r6` walks the chain, and you look at the display to see what lit. Repeated for all four chains, because the physical LED order has little to do with segment order.
6. **Wrote the ESPHome config:** 4 `neopixelbus` outputs, one virtual RGB light for colour and brightness, NTP, temperature from Home Assistant, a DST switch, and a C++ header that hides the odd LED order behind plain hour, minute, day, month and temperature.

The tools he lists: a Wemos D1 Mini, a Saleae-compatible logic analyser, the Arduino IDE, ESPHome and Home Assistant.

## What it gave us

- **A route that was known to work** before we picked up a screwdriver.
- **The facts we built on:** the sticker, leaving the MCU alone, WS2812 in 4 chains with their lengths, which resistors to lift. We checked each one on our unit ([04](04-options.md)) and they held.
- **The LED map, as our starting point.** It matched our board except the hour-tens segments e/f, which are swapped in his (it only shows when that digit is a 2).
- **Proof that 3.3 V data drives these LEDs**, even though it's below the WS2812 spec on paper.

## What we added on top

His goal was to keep the original display and replace the controller with a networked one, and his clock does that. We went further, mostly in software:

- An ESP32-C3 instead of the D1 Mini, because it was on hand. It has only 2 hardware LED channels, so the chains are joined in pairs: see [04](04-options.md) and [06](06-led-conversion.md). The same firmware now also builds for a D1 mini, for a second clock, with the same 2 jumpers and hardware-timed outputs ([firmware](../firmware/esphome/README.md#esp8266)).
- Colour per area and per icon instead of one colour for the whole display (the original clock does per-segment gradients), plus presets, effects, a current limit and an editor page: see the [firmware](../firmware/esphome/README.md) and [07](07-display-architecture.md).
- Still to do: the clock's own temperature sensor (his reads the temperature from Home Assistant), the light sensor, the IR remote, the buttons and the buzzer. His README doesn't cover those, and with the MCU cut off from the display they no longer do anything you can see.

## His code and ours

His repository has no licence, which legally means all rights reserved. So we didn't copy his code; the firmware here is written separately. What we took are his findings about the hardware, credited to him here and in the [README](../README.md#standing-on-thinkpadnls-shoulders). If you want to reuse his code, ask him to add a licence.
