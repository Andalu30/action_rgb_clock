# 13 — The temperature sensor

The clock's own thermistor, `RT`, read by the ESP32-C3. Wired on our clock on 2026-12-30. **Not calibrated yet:** it follows changes, but the degrees can be several off.

## In short

- **Two wires:** one leg of `RT` to the ESP's **3.3 V**, the other to **GPIO1**. Either way round. No extra parts.
- **The board doesn't power it by itself.** With the original chip removed, both legs lead nowhere useful.
- **Calibrate with one number:** [Temperature correction](#calibrate).

## The sensor

`RT` is an NTC (its resistance drops as it warms), a bead on two long legs in a pocket in the case corner ([photo](../hardware/README.md#thermistor-and-crystal)).

| What we found | How |
|---|---|
| About 64 kΩ across its legs, less when held between fingers | meter, on the board, before wiring |
| Powered but unwired: 0 V on one leg, 0.13 V on the other | voltage |
| Neither leg is connected to ground or 3.3 V (1.6 MΩ and rising) | meter, before wiring |
| `E3` is directly across the two legs | continuity |
| `E4` is on one of the legs, its other end unclear | continuity |

So the original chip most likely powered the sensor itself, only while measuring: inferred, not traced.

**Probably a 100 kΩ type.** With the ESP it reads about 150 kΩ at room temperature, which a 100 kΩ sensor would have at about 16 °C; a 50 kΩ one would mean near freezing. The ESP's figure assumes its pull-down is exactly 45 kΩ, and doesn't agree with the meter's 64 kΩ. We don't know why.

## The circuit

```
3.3 V ── RT ──┬── GPIO1
              │
        the C3's own pull-down (about 45 kΩ)
              │
             GND
```

- At room temperature GPIO1 is at about 0.75 V, and at 1.09 V with the bead between two fingers.
- **Not the other way round.** With RT to ground and the C3's pull-up it read 2.54 V, the end of what the C3 measures well, and it would rise further in the cold.
- The built-in pull-down isn't precise, and may drift as the chip warms up. If that shows, put a real resistor (around 100 kΩ) from GPIO1 to GND and set `ntc_pulldown` to its value; the firmware must then no longer switch on the built-in one.
- Clean the flux off the joints: at these resistances it can leak enough to matter ([as it did on the light sensor](11-light-sensor.md)).

## Settings

On the web page and the [editor page](../firmware/esphome/README.md#editor-page), under Clock. Only on the C3.

| Entity | What |
|---|---|
| **Temperature from** | **This clock** (default), **Home Assistant**, or **Home Assistant, else this clock** |
| **Temperature correction** | Added to what the clock's sensor reads, −20 to +20 °C. Saved |
| **Room temperature** | The clock's own reading, correction included, whatever the display shows. Sent when it changes by 0.1 °C, at most once a minute |

Home Assistant sends its temperature with `esphome.action_rgb_clock_set_temperature`; it counts for 30 minutes. Any other number from Home Assistant can go on an area set to *Value*, with `esphome.action_rgb_clock_set_value`, next to the clock's own temperature.

The display shows it on any area set to *Temperature*, for example with the *Clock + temperature* preset, in °C or °F (**Temperature unit**). `--` means there is no reading.

## Calibrate

1. Close the case and let the clock run for an hour: the LEDs and the ESP warm it a little.
2. Put a thermometer next to it, away from sun and heaters, for 15 minutes.
3. Change **Temperature correction** by the difference: thermometer 21.0, clock 16.5 → add 4.5.
4. Check again in a clearly warmer or colder room. If it is right in one and not in the other, `ntc_beta` or `ntc_ohm25` in the board file is off.

## In the firmware

- `ntc_celsius()` and `shown_temperature()` in `ledclock.h`.
- The board file, `action_rgb_clock/board-esp32c3.yaml`: the sensor, averaged over 6.4 s and smoothed over about 30 s. The substitutions are `pin_ntc`, `ntc_pulldown`, `ntc_ohm25` and `ntc_beta`.
- A loose or shorted wire (below 0.1 V or above 2.6 V) counts as no reading.
- The ESP8266 board has no sensor and shows Home Assistant's temperature, as before.

## Tested

**On the clock (2026-12-30):** steady at rest, reacts to fingers within seconds and comes back. It shows about 16 °C, uncorrected. Saved settings kept through the update.

**Not tested yet:** the calibration, how much the running clock warms the sensor, drift over a day, and switching to Home Assistant's temperature.
