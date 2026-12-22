# 05 — Disassembly

How to open the clock (ThinkPadNL's trick, [02](02-prior-art.md)) and what we found inside on 2026-11-27.

**Status:** fully open. Front cover off, PCB out; photos of both sides and close-ups in [`hardware/README.md`](../hardware/README.md).

## How to open (ThinkPadNL's trick)

Lift the **front-plate sticker**: small screws are underneath. Peel slowly from a corner; a hair dryer for ~30 s softens the adhesive so the sticker survives reassembly. Take the batteries out first.

## Observations

- 2026-11-27: under the front sticker, **8 screws** hold the front cover (circled in [`front-open-annotated.jpg`](../hardware/photos/front-open-annotated.jpg)):
  - 4 corners
  - 2 along the top edge and 2 along the bottom edge, **not quite symmetrical** (the bottom pair is offset from the top pair)
  - The holes next to the colon and inside the minute digits are *not* front-cover screws.
  - (An earlier note said 10 screws, 3 per long edge. Corrected from the photo.)
- Fully peeling the sticker (with heat) works better than cutting holes over the screws.
- **Front cover off, clock still running.** Under it: a white reflector **mask** with all segment/icon shapes, LEDs visible in each cavity. Annotated photo + findings in [`hardware/README.md`](../hardware/README.md#front-cover-off-mask-in-place-clock-running).
- The IR receiver has its own clear window in the tinted cover; a `+/CDS` (light sensor) footprint sits right next to it.
- The PCB is held to the back case by **8 screws** (circled in [`pcb-back-annotated.jpg`](../hardware/photos/pcb-back-annotated.jpg)). The USB-C power daughterboard is screwed to 2 case posts and joined to the main PCB by a fragile 90° 2-pin header. Mind it when lifting the PCB.
- The NTC thermistor (`RT`) sits on long legs in a pocket in the case corner. Unhook it carefully when lifting the PCB.
- **What the front sticker is:** a "dead-front" overlay. Printed opaque black, with a **smoked/tinted** (semi-transparent) window over the display, so unlit segments stay hidden and lit ones show through. The segment *shapes* come from the white reflector mask underneath (confirmed when opened), not from the sticker.
  - **If it tears:** use smoked window-tint film (~20–35 % VLT) on clear PET/acrylic, or a 2–3 mm smoked acrylic sheet cut to size, fixed with thin double-sided tape. Test the darkness first: too dark dims the display, too light shows the segment grid.

## What we found (checklist from before opening)

| Question | Answer |
|---|---|
| Photos of both PCB sides, close-ups | ✅ [`hardware/README.md`](../hardware/README.md) |
| IC markings | MCU **M9F6820** (only IC). Q1/Q3 SOT-23, Q2 SOT-89, D2 "S4" Schottky, see [hardware/README](../hardware/README.md#pcb-led-side) |
| MCU package | 20-pin fine pitch (TSSOP20 likely) |
| R6/R1/R2/R11 present? | Yes (now removed for the ESP) |
| 32.768 kHz crystal? | Yes, `Y1` on the back |
| Temperature sensor | NTC `RT` on long legs, in a pocket in the case corner |
| Light sensor | Yes, `CDS` SMD sensor next to the IR receiver, behind the same window |
| IR receiver, buzzer | Yes and yes |
| Buttons | 4 mechanical tact switches: SET / UP / DOWN / ALARM |
| Programming pads | `SCK` / `SDA` (+ `GND` / `VDD`) next to the MCU |
| USB-C | 6-pin power-only receptacle, R1/R2 (CC pull-downs) on a small daughterboard |
| Room for the ESP32-C3 | TBD at reassembly (the battery bay is an option) |

## Reassembly notes

- Reinforce the USB-C daughterboard's 2-pin link before closing (glue, or two short wires).
- Route the ESP wires away from the IR receiver window.
- The front sticker can go back on if it was peeled with heat; otherwise see the replacement note above.
