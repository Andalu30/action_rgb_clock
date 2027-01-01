# 04 — ThinkPadNL's findings, checked, and our options

What we checked of ThinkPadNL's findings before building on them, the ways to convert the clock, and the board we chose (2026-11-27). The conversion itself is in [06](06-led-conversion.md).

## ThinkPadNL's findings, checked on our unit

Everything below comes from [ThinkPadNL's README](https://github.com/ThinkPadNL/ActionLEDClock) ([02](02-prior-art.md)). We checked it on our own clock before building on it, as you should with any finding from a single unit. Where we could check it, it held up.

| Finding (ThinkPadNL) | On our unit | Notes |
|---|---|---|
| Opens by lifting the front sticker → screws | ✅ confirmed | 8 screws under the sticker. See [05](05-disassembly.md). |
| MCU M9F6820 is obscure; a usable dev environment is hard to find | ✅ fair | A Chinese datasheet and demos are public, but the tooling is closed, Windows-only and in Chinese. See [03](03-mcu-m9f6820.md). |
| Display is WS2812, not multiplexed | ✅ confirmed | His logic-analyser captures, our colour test, and the MCU has a hardware WS2812 mode. |
| 4 chains (36/32/25/20) behind R6/R1/R2/R11 | ✅ confirmed | Verified on our board, LED map included. |
| ESP8266 3.3 V drives the chains | ✅ works | Below the WS2812 spec on paper (VIH 0.7·VDD = 3.5 V), fine in practice. Our 3.3 V data works too, without resistors. See [06](06-led-conversion.md). |
| "2x AAA also seems possible (didn't try)" | — not tried by either of us | Our guess: the batteries only keep the MCU's 32 kHz RTC alive. An ESP and the LEDs on 2× AAA would last hours, not days. |
| Temperature shown | ✅ by design | His comes from Home Assistant, as his README says; the onboard sensor is left unused. |
| Single colour for whole display | — | His firmware's choice; the hardware can colour each LED. |

## Options

### A. ESP takes over the LEDs (proven path) ← baseline
Remove R6/R1/R2/R11 (or lift one pad each). The ESP drives the 4 chains. MCU becomes dead weight.
- ✅ Proven, simple, full control (per-segment colour, effects, NTP, HA)
- ❌ On its own we lose the sensors, buttons, IR remote and buzzer

### B. A + ESP reads the clock's own peripherals (our extension)
Wire the ESP to the analog/digital nodes the MCU used:
- NTC (and LDR, if present) → ESP ADC (`ntc` + `resistance` sensors in ESPHome)
- IR receiver output → `remote_receiver`, so the original remote keeps working
- Buttons (4 mechanical tact switches) → GPIO `binary_sensor`
- Buzzer → GPIO / `rtttl`

Either hold the MCU in reset/unpowered or lift its pins so it doesn't fight the ESP.
- ✅ Everything works, one brain
- ❌ More wires; needs an ESP32 (ESP8266 has 1 ADC, few GPIO)
- **But:** the ESP32-C3 has ~13 usable GPIOs: 4 LEDs + NTC + light + IR + buzzer + 4 buttons = 12. Tight; buttons can share one ADC pin via a resistor ladder. *(Later the jumpers cut the LEDs to 2 pins: [06](06-led-conversion.md).)*

### C. Leave the MCU running, ESP as a "co-processor" (no desoldering)
- **Read:** sniff the 4 WS2812 streams (ESP32 RMT RX) and decode what the clock *displays*, which gives the clock's own temperature reading for free.
- **Write:** set the time by injecting remote IR codes into the IR receiver's output line.
- ✅ Fully reversible, original behaviour kept
- ❌ Fragile (menu navigation via IR), clunky; the original effects stay in charge

### D. Reprogram the M9F6820
- ❌ No Wi-Fi, closed toolchain, read-out protection. Curiosity only (see [03](03-mcu-m9f6820.md)).

## Recommendation
**B**, starting as **A**: get the LEDs working first (quick win, validates the LED map), then add sensors/IR/buttons one at a time.

An ESP32-S3 (4 RMT TX channels) would be the cleanest board. **Decision (2026-11-27): use the ESP32-C3 mini we already have**, working around its 2 RMT TX channels.

## Decision: ESP32-C3, chains joined in pairs

The C3 has 2 RMT TX channels for 4 chains, and ESPHome's maintained `esp32_rmt_led_strip` needs one per data line. So: one jumper per pair (Mon DOUT → R1 data, 8B DOUT → R11 data), 2 wires from the ESP, the stock driver for both chains. How: [06](06-led-conversion.md). (We first tried custom drivers to drive 4 wires; see [our build](our-build.md) for why that was a dead end.) **Update 2026-12-22:** both chains on RMT with small buffers flickered under Wi-Fi load, so chain A now uses the C3's I2S port (DMA) instead: [08](08-led-flicker.md).

- **C3 gotchas:** no LED data on strapping pins 2/8/9 or GPIO21 (boot log); ADC only on GPIO0–4 with Wi-Fi (NTC + light sensor); flash once over USB, then OTA; after OTA wait ~1 min before power-cycling (rollback).

## A second clock: ESP8266

*(2027-01-01: the second clock got an ESP32-C3 after all; the ESP8266 version still builds and is still untried. See [our build](our-build.md#the-second-clock).)*

A second unit will most likely get a Wemos D1 mini (ESP8266), so the firmware now builds for both: one shared configuration plus a small file per board ([firmware](../firmware/esphome/README.md)). The jumper layout carries over: the ESP8266 has exactly two hardware LED outputs (I2S DMA on GPIO3, UART1 on GPIO2), so 2 wires + 2 jumpers drive all four chains without bit-banging ([06](06-led-conversion.md#esp8266-wemos-d1-mini)). It costs option B's headroom: one ADC input and few free pins, so the sensors would have to share. Builds; not yet tried on a clock.
