# Hardware notes

Reference sheet for the clock's hardware, collected during the research ([01](../docs/01-usb-investigation.md)–[05](../docs/05-disassembly.md)). Photos are cropped and stripped of EXIF/GPS.

## Product

| | |
|---|---|
| ![Box front](photos/box-front.jpg) | ![Box label](photos/box-label.jpg) |

| Field | Value | Source |
|---|---|---|
| Name on box | "RGB DIGITAL WALL CLOCK" | box |
| Retailer | Action (EU discount chain), ~€9.95, article **3224328** | box, Action site |
| Item no. (Schou) | **108779** | box label |
| Order no. | ours **PODK1085520**; ThinkPadNL's PODK1085513 | box label, [ThinkPadNL][prior] |
| EAN | 5714988103244 | box label |
| Manufacturer / importer | **Schou Company A/S**, Andreas Schous Vej 63, DK-6000 Kolding (schou.com). Made in China. | box label |
| PCB | **EM3244 PCB VER:1.2, dated 2026.01.29**. Power board: EM3244-POWER PCB VER:1.2 | silkscreen |
| Size | 39 × 3.2 × 13 cm | box |
| Power | USB-C, 5 V (2 A PSU), 2 m cable | box, our PSU |
| Remote | IR | box |
| USB data | ❌ none. Physically a **6-pin power-only USB-C receptacle** (see below) | [01](../docs/01-usb-investigation.md) |

## Case and disassembly

- **8 screws under the front sticker** hold the tinted front cover: 4 corners + 2 top + 2 bottom, slightly asymmetric (circled in the photo below). Details: [05](../docs/05-disassembly.md).
- The front cover is tinted, with a clear window for the IR receiver / light sensor. The segment shapes come from a **white reflector mask** on top of the PCB.
- **8 screws** hold the PCB to the back case (circled below).

## Front, cover off (mask in place, clock running)

![Front open, annotated](photos/front-open-annotated.jpg)

- **Big digits HH:MM: 2 LEDs per segment.** Small digits (temperature, date): 1 LED per segment.
- **Every icon has its own LED:** 7 weekdays, PM (inside the hour-tens digit), colon ×2, AL1/AL2, °C, °F, DST, M, D.
- Temperature row: "1" + 2 digits. Date row: month ("1" + digit), M, day (2 digits), D.

## PCB, LED side

![PCB front, annotated](photos/pcb-front-annotated.jpg)

Clean: [photos/pcb-front.jpg](photos/pcb-front.jpg)

| # | What | Notes |
|---|---|---|
| 1 | Board ID | `EM3244 PCB VER:1.2 2026.01.29` |
| 2 | Power input section | **EC1** (electrolytic, ~220 µF), **Q2** (SOT-89: LDO or MOSFET?), D3, E2, C1–C4. The power board's `POWER/+` pins land here (from the back). |
| 3 | **MCU M9F6820** | 20-pin, fine pitch (TSSOP20 likely; check pin 1). **`SCK` / `SDA` test pads at the chip corners = its 2-wire programming port** (PSCK/PSDA), plus `GND` / `VDD` pads next to it. E1 + **D2 ("S4", probably an SS14 Schottky)** below: likely the battery/USB OR-ing diode. C7, C8, R10 (513 = 51 kΩ). |
| 4 | **R6 R1 R2 R11** | The 4 LED-chain series resistors (MCU → first LED of each chain). Removed for the conversion: [06](../docs/06-led-conversion.md). |
| 5 | IR receiver + light sensor cluster | Close-up below |
| 6 | Weekday LEDs | 7 LEDs. 2 small unidentified SMD parts beside the last one. |
| 7 | Temperature + date + icons | 1 LED/segment. Silkscreen 5x–12x, AL-1/AL-2, etc. |
| 8 | Battery contacts `+` / `−` | Through-hole, from the battery holder on the back |

- **LED silkscreen naming:** `<digit><segment>-<n>`: `1A-1`, `2C-2`, …; `COL-1/2`, `AL-1/2`, `PM`, weekday names. A ready-made map key.
- **Single-sided board:** many 0 Ω links (J1–J22) bridge traces; only through-hole parts on the back. **J7** and **J6** sit in the R1 (minutes) and R11 (temperature) data lines right before the first LED.
- Mounting holes JP1/JP2.

### IR receiver + light sensor (#5)

![IR + CDS close-up](photos/ir-cds-closeup.jpg)

- **IR receiver:** 3-pin through-hole module, legs bent so it lies flat; `J1 / IR` link next to it. From the front, legs down: left = output (to the ESP), right = 3.3 V: [12](../docs/12-remote.md).
- **`+/CDS`: populated.** A tiny clear SMD **ambient light sensor** between R4 (empty) and R3 (1 MΩ to GND). It sits behind the same clear window as the IR receiver. Its `+` pad is on a 3.3 V line, shared with R13 and the IR receiver's right leg: [11](../docs/11-light-sensor.md).
- Around it: R7 (513 = 51 kΩ), R8, C5, **Q1** (SOT-23), C6, R13 (104 = 100 kΩ). **R9** (512 = 5.1 kΩ), **Q3** (SOT-23, NPN) and **R5** (200 = 20 Ω) drive the buzzer: [10](../docs/10-buzzer.md).

### MCU (#3)

![MCU close-up](photos/mcu-closeup.jpg)

## PCB, back (case side)

![PCB back, annotated](photos/pcb-back-annotated.jpg)

Clean: [photos/pcb-back.jpg](photos/pcb-back.jpg)

- **Buttons: 4 mechanical tact switches**, `SET` / `UP` / `DOWN` / `ALARM`. Not touch.
- **Buzzer:** small round magnetic buzzer, polarity marked. Passive, loudest around 4.15 kHz ([10](../docs/10-buzzer.md)).
- **Battery:** silkscreen says "AAA SIZE 1.5V", but the `+` contact and the `−` spring are ~9 cm apart. That's **2× AAA in series (3 V)**, matching Action's listing. A single 1.5 V cell couldn't run the MCU anyway (2.2 V min).
- **Y1:** cylindrical watch crystal, almost certainly **32.768 kHz** → the MCU keeps time itself (no RTC chip).
- **RT (NTC thermistor):** on long legs, routed into a pocket in the case corner, away from LED heat. `E3`, on the front, is directly across its legs: [13](../docs/13-temperature.md).
- **USB-C power board:** top right.

### USB-C power board ("precarious")

![Power board](photos/power-board.jpg)

- **6-pin USB-C receptacle: power-only by construction** (VBUS, GND, CC1, CC2). That settles the USB question: no D+/D− exist at all.
- **R1, R2** next to the connector: almost certainly the **5.1 kΩ CC pull-downs**, so it powers from C-to-C chargers too. E1/E2 pads look empty.
- It's screwed to two case posts, but the connection to the main board is just a **2-pin `POWER/+` header bent at 90°** and soldered into the main PCB. Plugging the cable flexes it. → **Reinforce** (glue/epoxy, or replace with two short wires) when we rebuild.

### Thermistor and crystal

| | |
|---|---|
| ![RT thermistor](photos/thermistor-rt.jpg) | ![Y1 crystal](photos/crystal-y1.jpg) |
| `RT`: NTC bead on long legs, tucked into the case corner | `Y1`: 32.768 kHz tuning-fork crystal |

## LED chains

| PCB resistor | Content | LEDs | LEDs per segment |
|---|---|---:|---|
| R6 | hour digits, PM, 7 weekday LEDs | 36 | 2 |
| R1 | minute digits, colon (2), alarm 1/2 | 32 | 2 |
| R2 | date DD + MM, "D"/"M" indicators | 25 | 1 |
| R11 | temperature (1xx), °C, °F, DST, 1 unused | 20 | 1 |
| **Total** | | **113** | |

**Verified on our unit:** R6 #0 = `2A-1`, R6 #35 = **Mon** (last), R2 #0 = **D** indicator, R2 #24 = `8B`, the top of the month-tens "1" (last). The running clock confirms the rest of the map it uses: hours, minutes, colon, weekday, month/day, temperature digits. **Hour tens differs from ThinkPadNL's map:** 25–26 = top left (f), 27–28 = bottom left (e), checked LED by LED (their map has e/f swapped; it only shows when the digit is a "2"). Not yet exercised: PM, AL1/AL2, °C/°F, DST.

**Not verified yet (2026-12-22):** which of the 2 LEDs in each big-digit segment is the top one (left in a, d and g). The map only says which segment an LED belongs to; the vertical rainbow effect suggests some pairs are reversed. See the [Plan](../README.md#plan).

The order was first published by [ThinkPadNL][prior] ([02](../docs/02-prior-art.md)). Our map is written from scratch in [`firmware/esphome/action_rgb_clock/ledclock.h`](../firmware/esphome/action_rgb_clock/ledclock.h) (his repo has no licence).

**ESP wiring (all 4 resistors removed):** GPIO10 → R6 pad, GPIO5 → R2 pad (LED side), jumpers Mon DOUT → R1 data and 8B DOUT → R11 data, plus 5 V and GND: [06](../docs/06-led-conversion.md). On an ESP8266 (D1 mini): GPIO3 (RX) instead of GPIO10 and GPIO2 (D4) instead of GPIO5 ([06](../docs/06-led-conversion.md#esp8266-wemos-d1-mini)).

**Power budget:** 113 LEDs × ~60 mA ≈ 6.8 A worst case vs a 2 A PSU → the firmware limits current with ESPHome `power_estimation`: 900 mA (chain A) and 500 mA (chain B). For a smaller supply, the clock's [**Power supply** setting](../firmware/esphome/README.md#power-supply) lowers both.

## Peripherals: status

| Peripheral | Found | Part | MCU pin | ESP plan |
|---|---|---|---|---|
| LEDs (4 chains) | ✅ | WS2812-compatible 5050 | via R6/R1/R2/R11 | done: 2 data lines. C3: R6 + R1 (jumper) on `i2s_clockless_led_strip`, R2 + R11 (jumper) on `esp32_rmt_led_strip` ([08](../docs/08-led-flicker.md)). ESP8266: `neopixelbus` (DMA, UART1) |
| Temperature | ✅ | NTC `RT`, probably 100 kΩ | not traced | on the C3: 3.3 V → `RT` → GPIO1 with the chip's own pull-down, `adc` ([13](../docs/13-temperature.md)) |
| Light sensor | ✅ | `CDS` SMD sensor, with R3 (1 MΩ) to GND | not traced | on the C3: GPIO3 → R3, `adc`, auto brightness ([11](../docs/11-light-sensor.md)) |
| IR receiver | ✅ | 3-pin module | not traced | done on the C3: GPIO4 → its left leg, `remote_receiver`; the original remote works ([12](../docs/12-remote.md)) |
| Buttons ×4 | ✅ | tact switches | ? | `binary_sensor` |
| Buzzer | ✅ | passive magnetic buzzer, via R9 → Q3 (NPN) → R5 | not found (no continuity from R9) | done on the C3: GPIO7 → R9, `ledc` + `rtttl` ([10](../docs/10-buzzer.md)) |
| RTC | ✅ | Y1 32.768 kHz on MCU | IOB0/IOB1? | not needed (NTP) |
| Battery | ✅ | 2× AAA | via D2? | out of scope |

**Next:** the buttons, if wanted. The other parts were wired at their own parts, without tracing the MCU pins; try the same. Check the voltage before connecting anything to the ESP (3.3 V at most).

[prior]: https://github.com/ThinkPadNL/ActionLEDClock
