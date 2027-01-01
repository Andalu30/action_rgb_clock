# 08 — LED flicker: late RMT refills (found and fixed)

Why the ESP32-C3 build still flickered after the missing ground was fixed ([our build](our-build.md)), how we tested it on the clock, and the fix. The short version for builders is in [06](06-led-conversion.md#firmware-lessons-that-apply-to-any-build). The question was: the driver not keeping the LEDs fed (software), or the signal (electrical)?

**Answer: the driver.** ESPHome's RMT LED driver refills its small buffer from an interrupt, one LED at a time with our settings, and when the chip is busy (Wi-Fi, the web server, flash writes) a refill comes late and the LEDs further down the chain get wrong bits, mostly green. Tested on our clock on 2026-12-22 ([below](#tested-on-our-clock-2026-12-22)): the chain with the small buffer flickered green under load, the chain with the bigger buffer much less, and swapping firmware swapped the result. **Fix:** the big digits (chain A) on ESPHome's I2S driver, which feeds the LEDs by DMA with no per-LED interrupt; the rows (chain B) alone on RMT with twice the buffer ([the fix](#the-fix)).

The ESPHome docs warn about this exact failure ([esp32_rmt_led_strip](https://esphome.io/components/light/esp32_rmt_led_strip/)): *"Flickering may occur when the microcontroller is busy performing higher priority tasks and the RMT interrupt cannot be serviced soon enough to refill the buffer for subsequent pixels."*

The analysis below was written from the ESPHome 2026.11.1 and ESP-IDF 5.5.6 sources and test builds before the test. Verified = read in the source or shown by a build; inferred = reasoned from the code; tested = seen on the clock.

## Tested on our clock (2026-12-22)

Same clock, same screen (Live, a static preset, **Refresh = Smooth**: both chains sent 50 times a second), full-brightness white unless noted. Firmware flashed over Wi-Fi from a PC, which also produced the load and recorded the clock's log over the API. Flicker judged by eye, by the owner, standing at the clock.

**Load:** 4 parallel loops fetching `http://<clock>/face` (the editor's live preview) from the PC, as fast as the clock answers: about **47 requests a second**, each a new TCP connection. That is ~20× an open editor (2 a second): a stress test, not normal use.

| Run | Firmware | Chain A (big digits) | Chain B (rows) | What we saw | Clock under load |
|---|---|---|---|---|---|
| 1 | Bigger buffer on A: A 96 symbols, B 48, `RMT_TX_ISR_CACHE_SAFE` | 96 symbols: 67 µs per refill | 48: 33.6 µs | **Lots of flicker on the small digits, much less on the big digits.** Mostly green, some violet, now and then red. At ~10 % brightness: less, still there (brightness and load were changed close together, so this says little) | 4 min, 47 req/s. Longest main-loop stall 0.95 s (Wi-Fi), display loop ≤ 0.1 s late. **1 reset** (task watchdog) after ~3½ min |
| 2 | `main` (as before): A 48, B 48 | 48: 33.6 µs | 48: 33.6 µs | **The big digits flicker a lot too, mostly green.** | 90 s, 46 req/s. Display loop stalled **3.2 s** and 2.0 s (visible as the clock freezing). **2 resets** (task watchdog), the first ~35 s in |
| 3 | The fix: A on I2S + DMA, B 96, `RMT_TX_ISR_CACHE_SAFE` | I2S DMA: ~2.5 ms per buffer | 96: 67 µs | **No flicker seen on either chain.** | Stopped after ~65 s (of 120 planned) because it kept resetting: **2 resets** (task watchdog: one in the web server's HTTP parser, one as the load stopped). Display loop stalled 3.5 s once |
| 3b | The fix, **normal use**: no load from the PC, one API connection (as Home Assistant keeps) | | | **One brief glitch on one icon in ~5 min, not repeated.** Otherwise clean | 5 min: no slow operations logged, no reset (uptime 334 s at the end) |

**Reading it:**

- Same load, same LEDs, same wiring: the chain with **the smaller buffer** flickered more, and swapping the firmware moved the flicker with the buffer (run 1 → run 2: chain A went from little to a lot). An electrical fault doesn't care about buffer size.
- **Green first** is what a late refill predicts: WS2812 takes green first (GRB), so a refill that lands late corrupts the start of an LED's data ([below](#what-a-late-refill-looks-like-inferred)). Violet and red are later bits, or the rest of a frame lost.
- **Run 3 settles it:** with chain A on I2S + DMA (no refill interrupt per LED) and chain B on twice the RMT buffer, the same load gave no visible flicker at all.
- The flood itself resets the clock whatever the LED driver (runs 1–3): that is the web server, not the LEDs ([below](#side-finding-a-flood-of-web-requests-resets-the-clock)). Reset counts per run are too few to rank the firmwares by.
- In normal use (run 3b) the fix is clean but for one single glitch on one icon in five minutes. If that comes back often, chain B is next: more RMT symbols (144 still leaves block 3 for an IR receiver at 48), or chain B on I2S and chain A on RMT.
- **2026-12-30:** green flashes were seen again on the rows (chain B, Refresh on *Smooth*), so chain B now has 144 symbols: 100 µs per refill. None seen since, over a short time only. The IR receiver has the last block, and needed its interrupt made cache-safe too ([12](12-remote.md#sharing-the-rmt-with-the-leds)).

### Side finding: a flood of web requests resets the clock

Every firmware was reset by the **task watchdog** under the 47-request-a-second load (run 1 after ~3½ min, run 2 twice in 90 s, run 3 twice in ~65 s). Backtraces, decoded:

| Run | Where | Meaning |
|---|---|---|
| 1 | `inet_chksum_pseudo` ← `tcp_input` ← `ip4_input` ← `ethernet_input` ← `tcpip_thread` (lwIP) | The network task, which runs above the main loop, was busy with incoming connections for ~5 s straight; the main loop (and the display) starved and the watchdog reset the chip |
| 2 | `vPortClearInterruptMaskFromISR` ← `xQueueReceive` (FreeRTOS) | Same symptom, caught elsewhere: something held the CPU for the watchdog's 5 s |
| 3 | `http_parser_execute` ← `parse_block` ← `httpd_recv` (ESP-IDF HTTP server); then one in ROM code | The web server parsing requests, back to back |

Not caused by the LED drivers, and not reachable in normal use (the editor asks twice a second; Home Assistant uses one long-lived connection). But anything on the network that hammers the web server can freeze and reset the clock. Possible later: `web_server` behind authentication, or fewer connections allowed.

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

## Before testing: was it likely?

**Plausible, probably a contributor, not proven.** For it:

- The margin is thin by any measure: 33.6 µs, about 5,400 CPU cycles at 160 MHz, on a single-core chip that also runs Wi-Fi, the API and a web server. ESPHome's own C3 default is twice that (96); we run at half because two strips at 96 don't fit.
- ESPHome documents this failure, and points to its DMA-backed I2S driver as the more immune alternative.
- More Wi-Fi/web traffic (the 4/s *Face* entity, since replaced by `GET /face`: [07](07-display-architecture.md#live-preview)) gave more interference: more Wi-Fi interrupts and more lwIP critical sections, both of which hold off the RMT interrupt.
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
| 2 ✅ chosen | **`CONFIG_RMT_TX_ISR_CACHE_SAFE: y`** | Refills continue during flash writes | Tiny: built together with #1, IRAM unchanged. Independent of #1 |
| 3 ✅ chosen | **Chain A on [`i2s_clockless_led_strip`](https://esphome.io/components/light/i2s_clockless_led_strip/)** (I2S + DMA), chain B alone on RMT with `rmt_symbols: 96` (or 144) | ~2.5 ms budget on chain A (75× now); the component sets `CONFIG_I2S_ISR_IRAM_SAFE` itself. Chain B gets channel 0 to itself. Both RX blocks stay free for IR | Maintained ESPHome component, but only **one** per C3 (one I2S port), and its waveform is "slightly" off the datasheet (1.25 µs bits, 300 µs reset; `i2s_clockless_led_strip.cpp:19-45`). Streams zeros continuously: one interrupt every 2.5 ms, always. +19.6 kB flash, +1.2 kB static RAM plus ~2 kB of buffers. Drop-in for our code (`Strip` is a plain `AddressableLight`) |
| 4 | `wifi: power_save_mode: none` | Unknown: removes the radio's sleep/wake cycles (ESPHome's ESP32 default is `light`, `wifi/__init__.py:720-728`). Changes both the interrupt load and the 3.3 V current pattern, so it doesn't separate the theories | A few tens of mA more on a mains clock. Test only |
| – | Interrupt priority | Hard-coded by ESPHome; would need a forked driver. A higher level still doesn't beat critical sections | Not worth it |
| – | `use_dma`, `spi_led_strip`, `fastled_clockless`, `neopixelbus` | No RMT DMA on the C3; `spi_led_strip` is for clocked APA102-type LEDs; `fastled_clockless` is Arduino-only; `neopixelbus` doesn't build on the C3 with ESP-IDF (the ESP8266 build does use it) | Not options |
| – | ESP32-S3 | RMT DMA, 4 TX channels, 2 cores | New board |

A firmware detector isn't cheap: the RMT channel handle is a protected member of ESPHome's driver, so timing each transmission (`on_trans_done`) needs a temporary copy of the component as an `external_component`. Use it only if the A/B tests below are inconclusive; the lesson from [our build](our-build.md) stands: don't keep a custom driver.

The config for #1 + #2 builds with ESPHome 2026.11.1 (baseline RAM 123,324 B / flash 1,075,286 B; with #1 + #2: 123,332 / 1,075,868). Alternative #3 builds too (124,514 / 1,094,906). *(Note, 2026-12-22: the fix as shipped, in `ledclock-esp32c3.yaml` after the board split, builds at 124,514 B RAM / 1,095,180 B flash.)*

## A/B test plan (as planned before the test)

What we actually ran is [above](#tested-on-our-clock-2026-12-22). Each step is one OTA update. Leave it ~1 minute after each update (OTA rollback), and note the chain, the LED(s) and what went wrong: one LED or everything from some LED on? Which colour? Brightness?

**Stress setup** (same for every step): Mode *Live*, a static screen, **Refresh = Smooth** (every frame sent, 50/s), a fixed brightness. Load from a PC on the same network:

```sh
# 4 parallel loops fetching the editor's preview, the heaviest request the clock serves
for i in 1 2 3 4; do (while true; do curl -s -o /dev/null http://<clock-ip>/face; done) & done
# stop: kill %1 %2 %3 %4
```

Count glitches for 2 minutes idle, then 2 minutes under load. **Careful:** 4 loops reset the clock within minutes (the [side finding](#side-finding-a-flood-of-web-requests-resets-the-clock)); keep runs short, or use 1–2 loops.

| Step | Flash | Late refill predicts | Electrical predicts |
|---|---|---|---|
| 0 | Current firmware | More glitches under load than idle; more on chain A (68 LEDs) than B (43) | Load matters little (or only via the radio); scales with brightness/white instead |
| 1 | #1b: chain A at 144 (or #1, 96) | Chain A glitches drop sharply, chain B unchanged | No change |
| 2 | + #2 cache-safe. Also: change a saved setting, watch the next minute (NVS save) | Before #2, a glitch at the save if a frame was on the wire; after, none | No change |
| 3 | Brightness sweep on the step 1 build: 10 % vs 60 % white, under load | No difference | Worse when brighter |
| 4 | Optional: #3 (I2S on chain A) | Chain A clean even under load | No change |
| 5 | Optional: `power_save_mode: none` | Some change possible | Some change possible: not decisive alone |

Reading it: if step 1 cuts chain A's glitches and leaves chain B's alone, it's late refills; keep #1 + #2 (and consider #3). If nothing in steps 1–2 moves and brightness does, it's electrical: the 74AHCT125 level shifter from [06](06-led-conversion.md) is the fix. Both together is possible.

## The fix

What [`action_rgb_clock/board-esp32c3.yaml`](../firmware/esphome/action_rgb_clock/board-esp32c3.yaml) (the ESP32-C3 board file) does now (mitigations #3 and #2 above):

```yaml
esp32:
  framework:
    sdkconfig_options:
      # Keep the RMT refill interrupt running while flash is written (NVS saves, OTA).
      CONFIG_RMT_TX_ISR_CACHE_SAFE: y

light:
  - platform: i2s_clockless_led_strip   # chain A, 68 LEDs: I2S + DMA, no refill per LED
    id: strip_a
    pin: ${pin_a}
    num_leds: 68
    channel_colors: GRB
    ...
  - platform: esp32_rmt_led_strip       # chain B, 43/45 LEDs: the only RMT TX channel
    id: strip_b
    rmt_symbols: 96                     # blocks 0-1: 67 µs per refill (144 since 2026-12-30)
    ...
```

| | Before | Now |
|---|---|---|
| Chain A (68 LEDs) | RMT, 48 symbols: an interrupt every LED, 33.6 µs to answer | I2S + DMA: a 2.5 ms buffer, refilled by DMA; the component also sets `CONFIG_I2S_ISR_IRAM_SAFE` |
| Chain B (43 LEDs) | RMT, 48 symbols | RMT, 96 symbols: 67.2 µs per refill |
| Flash writes | refills stop until the write ends | refills go on (`CONFIG_RMT_TX_ISR_CACHE_SAFE`) |
| RMT left for IR | blocks 2–3 (2 RX channels) | blocks 2–3: a `remote_receiver` keeps its default |
| Cost | | flash +~20 kB, RAM +~1.2 kB static + ~2 kB buffers; the I2S driver streams zeros between frames (one interrupt every 2.5 ms) |

Limits: the C3 has **one** I2S port, so only one chain can use it. The I2S driver's bit timing is slightly off the WS2812 datasheet (1.25 µs bits, 300 µs reset) and it drives our LEDs without trouble (run 3). Keep **Calm** as the default refresh anyway: fewer frames, fewer chances for any error.

The intermediate step (run 1: chain A at 96 RMT symbols, chain B at 48 and set up first so it gets RMT channel 0) is still a valid fallback if the I2S driver ever misbehaves.
