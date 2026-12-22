# 08 — LED flicker: late RMT refills?

Residual flicker after the missing ground was fixed ([our build](our-build.md)). The question: is it the driver not keeping the LEDs fed (software), or the signal (electrical)? Written from the ESPHome 2026.11.1 and ESP-IDF 5.5.6 sources and test builds, **not from measurements on the clock**. Verified = read in the source or shown by a build; inferred = reasoned from the code, not observed.

The ESPHome docs warn about this exact failure ([esp32_rmt_led_strip](https://esphome.io/components/light/esp32_rmt_led_strip/)): *"Flickering may occur when the microcontroller is busy performing higher priority tasks and the RMT interrupt cannot be serviced soon enough to refill the buffer for subsequent pixels."*

## How the driver feeds the LEDs (verified)

Paths: ESPHome is `.venv/lib/python3.14/site-packages/esphome/components/`, ESP-IDF is `~/.cache/esphome/idf/frameworks/5.5.6/components/`.

| Fact | Value on our C3 | Source |
|---|---|---|
| RMT memory | 4 blocks × 48 symbols. Blocks 0–1 belong to the 2 TX channels, 2–3 to the 2 RX channels | `soc/esp32c3/include/soc/soc_caps.h:247-251`; ESPHome `esp32_rmt/__init__.py:53` |
| Bigger buffer | A channel takes `rmt_symbols / 48` blocks (rounded up), contiguous from its own block. A TX channel can run on into the RX blocks behind it | `esp_driver_rmt/src/rmt_tx.c:104-147`; `esp32_rmt/__init__.py:130-136` |
| Channel order | First free channel wins: whatever is set up first gets TX channel 0 (block 0). If that one takes 2 blocks, channel 1 has no block left | `rmt_tx.c:131-139`; ESPHome warns at build time (`esp32_rmt/__init__.py:322-355`) |
| ESPHome default `rmt_symbols` on the C3 | 96, for the LED strip and for `remote_receiver`. Two strips at 96 don't fit, hence our 48 | `esp32_rmt_led_strip/light.py:74-87`; `remote_receiver/__init__.py:143-157` |
| DMA | Not on the C3: `use_dma` is accepted only on the S3 and P4, and IDF refuses it ("DMA not supported") on a chip without `SOC_RMT_SUPPORT_DMA` | `esp32_rmt_led_strip/light.py:90-95`; `rmt_tx.c:253` |
| Encoder | ESPHome's simple encoder turns 1 byte into 8 symbols on demand, from an `IRAM_ATTR` callback | `esp32_rmt_led_strip/led_strip.cpp:32-65, 113-117` |
| Refill | Ping-pong: the first fill writes the whole buffer; after each half (`ping_pong_symbols` = buffer / 2) is sent, an interrupt refills it. Wrap mode is always on | `rmt_tx.c:119, 327-334, 746-750, 917-933` |
| WS2812 timing | 400/1000 ns per bit at an 80 MHz RMT clock: **1.4 µs per bit, 33.6 µs per LED** (24 bits, GRB) | `esp32_rmt_led_strip/light.py:45`; `led_strip.cpp:21-29` |
| Interrupt priority | ESPHome passes `intr_priority = 0`: IDF picks any free low/medium level, shared with the other RMT channels. Not settable from YAML | `led_strip.cpp:106`; `esp_driver_rmt/src/rmt_common.c:343-351`; `rmt_private.h:62-78` |
| Flash writes | The TX interrupt handler is already in IRAM (`CONFIG_RMT_TX_ISR_HANDLER_IN_IRAM=y` by default), but it is **not** allowed to run while flash is written (`CONFIG_RMT_TX_ISR_CACHE_SAFE` off). Flash writes happen on NVS saves (ESPHome preferences, every 60 s if something changed), presets and OTA | `esp_driver_rmt/Kconfig:10-38`; generated `sdkconfig.ledclock` |

`CONFIG_RMT_ISR_IRAM_SAFE` still exists in IDF 5.5 but is marked deprecated; it just selects the TX and RX `..._CACHE_SAFE` options (`Kconfig:67-72`).

## The numbers

Chain A is 68 LEDs = 1632 bits = 2.28 ms on the wire; chain B is 43 LEDs = 1032 bits = 1.44 ms. The refill interrupt must finish before the hardware has sent the other half, so the **time budget per refill is half the buffer's wire time** (minus the handler's own run time):

| `rmt_symbols` | Blocks | Refilled per interrupt | Budget per refill | Interrupts per chain A frame |
|---:|---:|---|---:|---:|
| **48 (now)** | 1 | 24 symbols = 1 LED | **33.6 µs** | ~68 (one per LED, ~30 kHz while sending) |
| 96 | 2 | 48 = 2 LEDs | 67.2 µs | ~34 |
| 144 | 3 | 72 = 3 LEDs | 100.8 µs | ~23 |
| 192 | 4 (all) | 96 = 4 LEDs | 134.4 µs | ~17 |
| I2S + DMA (below) | – | 2 DMA buffers of 2.52 ms | ~2.5 ms | 1 |

**Smooth** sends both chains 50 times a second: about 5,500 refill deadlines a second (68 + 43 per frame). **Calm** sends a chain only when it changes (at most 4/s) plus every 10 s: with the seconds and the blinking colon that is roughly 1–2 frames a second per chain, about 100 deadlines a second. That is ~50× fewer chances to miss one.

A missed flash write is worse than a slow interrupt: with the cache disabled the refill waits for the whole write (milliseconds), so a frame on the wire at that moment is lost for certain. A chain is on the wire ~11 % of the time in Smooth (2.3 ms of every 20 ms), well under 1 % in Calm.

## What a late refill looks like (inferred)

Wrap mode means the line never goes idle mid-frame, so the strip does **not** latch early. Instead:

- **Late by less than half a buffer:** the hardware has already re-sent the start of the stale half before the new data lands. One LED (with 48 symbols) gets its first bits from the LED sent two refills earlier; in GRB order that is **green first**. One LED wrong for one frame, the rest fine.
- **Late by more than half a buffer** (a flash write, a long critical section): the interrupt and the hardware lose step; the **rest of that frame, from that LED to the end of the chain**, is garbage.
- Either way it lasts until the chain is sent again: 20 ms in Smooth, up to 10 s in Calm if the picture doesn't change.

ESPHome's "RMT TX still busy" warning (`led_strip.cpp:166-170`) only fires if a frame is still on the wire when the next is due; with 20 ms between frames it can't catch this.

## Is the hypothesis likely?

**Plausible, probably a contributor, not proven.** For it:

- The margin is thin by any measure: 33.6 µs, about 5,400 CPU cycles at 160 MHz, on a single-core chip that also runs Wi-Fi, the API and a web server. ESPHome's own C3 default is twice that (96); we run at half because two strips at 96 don't fit.
- ESPHome documents this failure, and points to its DMA-backed I2S driver as the more immune alternative.
- More Wi-Fi/web traffic (the 4/s *Face* entity) gave more interference: more Wi-Fi interrupts and more lwIP critical sections, both of which hold off the RMT interrupt.
- The old custom driver already found Wi-Fi interrupt latency to be real ([our build](our-build.md), detour 2).

But the symptoms seen so far don't separate it from an electrical cause:

- "Calm flickers less" fits both: fewer frames, fewer chances for *any* per-frame error.
- Wi-Fi traffic is also electrical: transmit bursts draw a few hundred mA from the C3's 3.3 V regulator, and the radio can couple into unshielded data wires.
- 3.3 V data is below the WS2812 input spec (V<sub>IH</sub> = 3.5 V); a marginal first LED also gives occasional single-LED errors.

So: test, one change at a time (below).

## Mitigations, ranked

| # | Change | Effect | Cost |
|---|---|---|---|
| 1 | **Chain A: `rmt_symbols: 96`, set up after chain B** (`setup_priority: 801` on chain B, so B takes channel 0 / block 0 and A takes channel 1 / blocks 1–2) | 2× budget on the long chain (big digits) | Chain B stays at 48. One RX block left: a future IR `remote_receiver` must set `rmt_symbols: 48` (verified by build: 96 doesn't fit). +0.6 kB flash, RAM unchanged |
| 1b | Same with **`rmt_symbols: 144`** on chain A | 3× budget | Uses all of RMT: no `remote_receiver` (build warns). Good for the A/B test; drop to 96 when the IR receiver comes |
| 2 | **`CONFIG_RMT_TX_ISR_CACHE_SAFE: y`** | Refills continue during flash writes | Tiny: built together with #1, IRAM unchanged. Independent of #1 |
| 3 | **Chain A on [`i2s_clockless_led_strip`](https://esphome.io/components/light/i2s_clockless_led_strip/)** (I2S + DMA), chain B alone on RMT with `rmt_symbols: 96` (or 144) | ~2.5 ms budget on chain A (75× now); the component sets `CONFIG_I2S_ISR_IRAM_SAFE` itself. Chain B gets channel 0 to itself. Both RX blocks stay free for IR | Maintained ESPHome component, but only **one** per C3 (one I2S port), and its waveform is "slightly" off the datasheet (1.25 µs bits, 300 µs reset; `i2s_clockless_led_strip.cpp:19-45`). Streams zeros continuously: one interrupt every 2.5 ms, always. +19.6 kB flash, +1.2 kB static RAM plus ~2 kB of buffers. Drop-in for our code (`Strip` is a plain `AddressableLight`) |
| 4 | `wifi: power_save_mode: none` | Unknown: removes the radio's sleep/wake cycles (ESPHome's ESP32 default is `light`, `wifi/__init__.py:720-728`). Changes both the interrupt load and the 3.3 V current pattern, so it doesn't separate the theories | A few tens of mA more on a mains clock. Test only |
| – | Interrupt priority | Hard-coded by ESPHome; would need a forked driver. A higher level still doesn't beat critical sections | Not worth it |
| – | `use_dma`, `spi_led_strip`, `fastled_clockless`, `neopixelbus` | No RMT DMA on the C3; `spi_led_strip` is for clocked APA102-type LEDs; `fastled_clockless` is Arduino-only; `neopixelbus` doesn't build | Not options |
| – | ESP32-S3 | RMT DMA, 4 TX channels, 2 cores | New board |

A firmware detector isn't cheap: the RMT channel handle is a protected member of ESPHome's driver, so timing each transmission (`on_trans_done`) needs a temporary copy of the component as an `external_component`. Use it only if the A/B tests below are inconclusive; the lesson from [our build](our-build.md) stands: don't keep a custom driver.

The config for #1 + #2 builds with ESPHome 2026.11.1 (baseline RAM 123,324 B / flash 1,075,286 B; with #1 + #2: 123,332 / 1,075,868). Alternative #3 builds too (124,514 / 1,094,906).

## A/B test plan

Each step is one OTA update. Leave it ~1 minute after each update (OTA rollback), and note the chain, the LED(s) and what went wrong: one LED or everything from some LED on? Which colour? Brightness?

**Stress setup** (same for every step): Mode *Live*, a static screen, **Refresh = Smooth** (every frame sent, 50/s), a fixed brightness. Load from a PC on the same network:

```sh
# 4 parallel loops fetching the editor's preview, the heaviest request the clock serves
for i in 1 2 3 4; do (while true; do curl -s -o /dev/null http://<clock-ip>/face; done) & done
# stop: kill %1 %2 %3 %4
```

Count glitches for 2 minutes idle, then 2 minutes under load.

| Step | Flash | Late refill predicts | Electrical predicts |
|---|---|---|---|
| 0 | Current firmware | More glitches under load than idle; more on chain A (68 LEDs) than B (43) | Load matters little (or only via the radio); scales with brightness/white instead |
| 1 | #1b: chain A at 144 (or #1, 96) | Chain A glitches drop sharply, chain B unchanged | No change |
| 2 | + #2 cache-safe. Also: change a saved setting, watch the next minute (NVS save) | Before #2, a glitch at the save if a frame was on the wire; after, none | No change |
| 3 | Brightness sweep on the step 1 build: 10 % vs 60 % white, under load | No difference | Worse when brighter |
| 4 | Optional: #3 (I2S on chain A) | Chain A clean even under load | No change |
| 5 | Optional: `power_save_mode: none` | Some change possible | Some change possible: not decisive alone |

Reading it: if step 1 cuts chain A's glitches and leaves chain B's alone, it's late refills; keep #1 + #2 (and consider #3). If nothing in steps 1–2 moves and brightness does, it's electrical: the 74AHCT125 level shifter from [06](06-led-conversion.md) is the fix. Both together is possible.

## Recommended change

In the ESP32-C3 firmware config (its `esp32:` and `light:` blocks):

```yaml
esp32:
  framework:
    sdkconfig_options:
      CONFIG_LWIP_SNTP_MAX_SERVERS: "3"
      # Keep the RMT refill interrupt running while flash is written (NVS saves, OTA).
      CONFIG_RMT_TX_ISR_CACHE_SAFE: y

light:
  - platform: esp32_rmt_led_strip
    id: strip_a
    ...
    rmt_symbols: 96       # RMT channel 1, blocks 1-2: 67 µs per refill (docs/08-led-flicker.md)
  - platform: esp32_rmt_led_strip
    id: strip_b
    ...
    rmt_symbols: 48       # RMT channel 0, block 0
    setup_priority: 801   # set up before chain A, so it takes channel 0
```

Block 3 stays free for an IR receiver (`remote_receiver` with `rmt_symbols: 48`). Keep **Calm** as the default whatever the outcome: it is the cheapest mitigation for any per-frame error.
