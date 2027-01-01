# 06 — Converting the LEDs

The short path from the stock clock to an ESP32 (or an ESP8266) driving all 113 LEDs with ESPHome, after the research in [01](01-usb-investigation.md)–[05](05-disassembly.md). This is how it *should* go. What actually happened on our unit, detours included, is in [our build](our-build.md).

## The LED chains

| Chain (resistor) | Content | LEDs | First LED | Last LED |
|---|---|---:|---|---|
| R6 | hours, PM, 7 weekdays | 36 | `2A-1` (hour units, top) | Mon |
| R1 | minutes, colon, AL1/AL2 | 32 | `COL-1` (upper colon dot) | `COL-2` (lower colon dot) |
| R2 | date row, D/M | 25 | D | `8B` (month-tens "1", top) |
| R11 | temperature row, °C/°F, DST | 20 | temperature hundreds "1", top | unused |

- WS2812-compatible 5050 LEDs, GRB order, 5 V. Big digits have 2 LEDs per segment, small digits 1.
- The MCU drives each chain through its series resistor (R6/R1/R2/R11, in a row next to the MCU).
- **J7** and **J6** are 0 Ω links in the R1 and R11 data lines, right before the first LED.
- The full LED map is in [`ledclock.h`](../firmware/esphome/action_rgb_clock/ledclock.h). It matches [ThinkPadNL's](02-prior-art.md) except the **hour-tens segments e/f, which are swapped** in his (25–26 = top left, 27–28 = bottom left).
- That check confirmed which segment each LED is in. **Not checked yet:** which of a big-digit segment's 2 LEDs is the top one (left in a, d and g). The firmware assumes the first; the vertical rainbow suggests some pairs are reversed. Only effect positions and the editor preview depend on it; the fix is in the README's [Plan](../README.md#plan).

## Choose the wiring

Use a hardware LED output per data line, with ESPHome's maintained drivers: on an ESP32, an RMT TX channel (`esp32_rmt_led_strip`) or the I2S port (`i2s_clockless_led_strip`, one per C3); on an ESP8266, `neopixelbus` with its DMA and UART methods.

| Board | Hardware LED outputs | Wiring | Firmware |
|---|---:|---|---|
| ESP32-C3 (what we used) | 2 RMT TX + 1 I2S | 2 data wires + **2 jumpers** joining the chains in pairs | `action_rgb_clock/board-esp32c3.yaml`: chain A on I2S, chain B on RMT ([08](08-led-flicker.md)) |
| ESP32-S3 / classic ESP32 | 4 / 8 RMT TX | 4 data wires, one per chain, no jumpers | a board file of your own with four strips, and four `show` lines in the common file ([as below](#without-jumpers-4-wires)); the S3 can use RMT DMA (`use_dma`) |
| ESP8266 (Wemos D1 mini) | 2 (I2S DMA on GPIO3, UART1 on GPIO2) | 2 data wires + **2 jumpers**, as on the C3 ([below](#esp8266-wemos-d1-mini)) | `action-rgb-clock-esp8266.yaml` (builds; not yet tried on a clock) |

On the C3, **don't put both chains on RMT with small buffers**: the RMT driver refills its buffer from an interrupt, and with 48 symbols that is one interrupt per LED, 33.6 µs to answer. Under Wi-Fi load the answer comes late and the LEDs flicker, mostly green. Tested on our clock: [08](08-led-flicker.md). The ESP8266's DMA and UART methods are fed by hardware, not a per-LED interrupt.

Don't try to squeeze 4 chains out of a C3 in software (bit-banging, switching RMT pins). `neopixelbus` bit-bang doesn't compile on ESPHome 2026.11 and is deprecated on ESP32. Custom drivers cost us a lot of time for nothing ([our build](our-build.md)).

## Steps (ESP32-C3)

1. **Open the clock** ([05](05-disassembly.md)).
2. **Remove R6, R1, R2 and R11.** This cuts the MCU off the LEDs; it can stay on the board.
3. **Check power and ground on every chain** before wiring anything. With a meter, the first and the last LED of each chain must beep to board GND (`−` of `POWER/+`) and to 5 V. Our minutes and temperature chains had lost ground, and that one fault produced every "software" symptom we chased.
4. **Wire it:**

   | From | To | Chain |
   |---|---|---|
   | ESP GPIO10 | R6 pad, LED side | A in: hours |
   | **Mon** LED DOUT | R1 data: R1 pad (LED side), J7's LED-side pad, or `COL-1` DIN | A continues: minutes |
   | ESP GPIO5 | R2 pad, LED side | B in: date row |
   | **8B** LED DOUT | R11 data: R11 pad (LED side), J6's LED-side pad, or the first temperature LED's DIN | B continues: temperature |
   | ESP 5V | `POWER/+` | don't plug the ESP's USB in at the same time |
   | ESP GND | GND | short and solid |

   - Mon is the top LED of the weekday column (far left); 8B is the left LED of the month-tens "1" (right-hand block). Locations: [annotated PCB photo](../hardware/photos/pcb-front-annotated.jpg), boxes 4, 6 and 7.
   - **Finding DOUT:** a WS2812B has 4 pads: 5 V, GND, DIN, DOUT, with DOUT diagonally opposite DIN. One pad beeps to GND, one to 5 V, and DIN beeps to the previous LED (Tue for Mon). The fourth is DOUT.
   - **Soldering the small pads:** thin wire (30 AWG wire-wrap or enamelled), flux, tin pad and wire first, one quick touch. Tape or glue the wire down so it never pulls on the pad. Too much heat can short an LED's input to ground or kill the LED.
   - **Optional, the buzzer:** ESP GPIO7 → R9, the end away from Q3 ([10](10-buzzer.md)).
   - **Optional, the light sensor:** ESP32-C3 GPIO3 → R3, the end at the sensor; clean the flux off afterwards ([11](11-light-sensor.md)).
5. **Check before power:** each jumper beeps end to end; no beep between neighbouring LED pads; 5 V and GND not shorted.
6. **Flash** the [firmware](../firmware/esphome/README.md) ([a new clock](../firmware/esphome/README.md#a-new-clock)). For a first check, set **Mode** to *Test* (pattern *Alive check*): all four rows should count the same seconds. Then raise the brightness step by step.

## ESP8266 (Wemos D1 mini)

The same conversion as the C3 (steps 1–3 and 5–6 above, jumpers included); only the two ESP pins differ. The ESP8266 has two outputs that send WS2812 data in hardware, each on one fixed pin, so with the 2 jumpers it needs nothing timed by the CPU:

| From | To | Chain | ESPHome (`neopixelbus`) |
|---|---|---|---|
| D1 mini **RX** (GPIO3) | R6 pad, LED side | A in: hours | `method: esp8266_dma` |
| **Mon** LED DOUT | R1 data (as on the C3) | A continues: minutes | |
| D1 mini **D4** (GPIO2) | R2 pad, LED side | B in: date row | `method: {type: esp8266_uart, bus: 1}` |
| **8B** LED DOUT | R11 data (as on the C3) | B continues: temperature | |
| D1 mini 5V | `POWER/+` | | don't plug its USB in at the same time |
| D1 mini G | GND | | |

- **GPIO3** is also the USB serial chip's TX (through a resistor on the D1 mini). Logging still works (out on GPIO1), and chain A shows noise while you flash over USB.
- **GPIO2** must be high at boot (the D1 mini has a pull-up; an LED's data input doesn't pull it down). Its blue on-board LED flickers with the data.
- The other D1 mini pins stay free for the sensors later; the ESP8266 has only one ADC input (A0), so the NTC and light sensor can't both get one ([04](04-options.md#b-a--esp-reads-the-clocks-own-peripherals-our-extension)).

### Without jumpers (4 wires)

ThinkPadNL's original ([02](02-prior-art.md)) wired a D1 mini to all four resistors (GPIO5 → R6, GPIO4 → R1, GPIO14 → R2, GPIO12 → R11) with bit-banged output, which turns interrupts off while it sends and is the first thing Wi-Fi breaks. Four hardware outputs don't exist on an ESP8266; the best four would be:

| Chain | Pin | Method | Cost |
|---|---|---|---|
| R6 (36) | GPIO3 | `esp8266_dma` | none |
| R1 (32) | GPIO2 | `esp8266_uart` bus 1 | none |
| R2 (25) | GPIO1 (TX) | `esp8266_uart` bus 0 | no serial log at all (`logger: baud_rate: 0`); the boot ROM's own messages reach these LEDs at power-on |
| R11 (20) | e.g. GPIO4 (D2) | `bit_bang` | interrupts off ~0.6 ms per frame sent: the shortest chain on the only CPU-timed pin |

Firmware: four `neopixelbus` lights in the board file instead of `strip_a`/`strip_b`, and in the 20 ms loop (common file) the two `show` lines become four. The engine still draws two logical chains; `show()` and `show_skipping()` take a start index for this: `show(fa, 0, r6)`, `show(fa, R1, r1)`, `show(fb, 0, r2)`, `show_skipping(fb, TEMP_HUNDREDS_TOP, n, r11, R11)`. Two jumpers are less work and keep the log.

## Firmware lessons that apply to any build

- **Cap current with `power_estimation`, not `color_correct`.** `color_correct` is applied before gamma 2.8: a 30 % cap ends up at level 9 of 255 (~3.4 %).
- **Never leave a chain input floating.** A floating input lights LEDs in random colours, up to full white. That can pull more than the 2 A supply gives, and the 5 V sag then scrambles every chain and browns the ESP out.
- Start the strips **on but black** (`initial_state`), or they flash full white at boot.
- **Feed the LEDs from DMA, or give the RMT driver a big buffer.** A late RMT refill interrupt corrupts the rest of the frame (mostly green). On a C3: one chain on `i2s_clockless_led_strip` (DMA), the other on RMT with `rmt_symbols: 96`, and `CONFIG_RMT_TX_ISR_CACHE_SAFE` so refills go on during flash writes. Details and tests: [08](08-led-flicker.md).
- **Send only what changed.** Re-sending unchanged frames gives the LEDs more chances to glitch: on this clock, sending each chain only when its picture changes (plus a full refresh every 10 s) visibly reduces flicker. The chains are separate wires, so each can follow its own rule (fast for a milliseconds row, calm for the big digits). Re-sending every frame instead heals a glitch within one frame.
- **ESP32-C3 pins:** keep data off strapping pins 2/8/9 and GPIO21; GPIO0–4 are the only ADC pins with Wi-Fi on (GPIO3 reads the light sensor, GPIO1 the thermistor).
- **ESP8266 pins:** only GPIO3 (DMA) and GPIO2 (UART1) send LED data in hardware; anything else is bit-banged.
- **OTA rollback (ESP32-C3):** after an update over Wi-Fi, leave it powered ~1 minute, or it rolls back.
- **3.3 V data** is below the WS2812 spec (VIH = 0.7 × 5 V = 3.5 V). With short wires and a sound ground it works, as it did for ThinkPadNL. If a build glitches at high brightness anyway, a 74AHCT125 powered from 5 V on the data lines is the proper fix.

## Testing

Web UI → **Mode** = *Test*, then **Test pattern** (colour and brightness come from the **Display** light):

- **Alive check:** every row counts the same uptime seconds; the date row adds tenths and one weekday LED steps along. A row that stops or shows another number is hung; odd segments are glitches.
- **Colour cycle:** every LED, white → red → green → blue each second. Load test, checks colour order and dead LEDs; a row stuck on the old colour is hung.
- **Find LED** (chain + index): one LED; "Find LED lit" names it, e.g. `A #40 = R1 #4`.

Back to the clock: **Mode** = *Live* (also the default after every reboot).
