# 10 — The buzzer

The clock's own buzzer, driven by the ESP32-C3 with one wire. Traced, wired and measured on our clock on 2026-12-29.

## In short

- **Wire:** ESP **GPIO7 → R9**, on the end away from Q3. Nothing else: Q3 and its resistors are already on the board.
- **It is passive:** it needs a tone from the ESP (PWM), so it can play different pitches.
- **It is loudest around 4.15 kHz.** Good for beeps. Tunes play, but distorted and uneven.

## The circuit

| Part | What we found | How |
|---|---|---|
| R9 (5.1 kΩ) | Between the control line and Q3's base | continuity |
| Q3 (SOT-23) | NPN transistor | meter in diode mode: 0.65 V from the base |
| R5 (20 Ω) | Between Q3 and one buzzer pin | continuity |
| Buzzer | Passive | a steady level gives only a click at each end; PWM gives tones |

A high level on R9 switches the buzzer on. The ESP's 3.3 V is enough, and R9 limits the current from the pin. Keep the pin low when idle.

Our original MCU is removed, and we found no continuity from R9 back to its pads. That doesn't matter here: the wire goes straight to R9. If your MCU is still fitted, it may drive the same line as the ESP: check that first.

**Never wire the buzzer straight to an ESP pin.** Q3 is there to carry its current.

**Not known:** the buzzer's model, coil resistance, supply voltage and current. A continuity beep between its pins says little: a magnetic buzzer is a coil, and many meters beep through it.

## Response curve

![Buzzer response from 2 to 5 kHz](../hardware/buzzer-response.svg)

Data: [`hardware/buzzer-response.csv`](../hardware/buzzer-response.csv).

| Pitch sent | Note itself | With overtones | |
|---|---:|---:|---|
| 2.1 kHz | −17 dB | +1 dB | Loud, but you hear its overtone at 4.2 kHz |
| 2.5–3.2 kHz | −18 to −30 dB | −17 to −25 dB | Weak |
| 4.0 kHz | −9 dB | −8 dB | |
| **4.15 kHz** | **0 dB** | **0 dB** | **Loudest clean tone: used for the beeps** |
| 4.75 kHz | −14 dB | 0 dB | Loud, but harsh: mostly its overtone around 14 kHz |

**How it was measured:** 50 Hz steps of 100 ms at 50% duty, recorded by the built-in microphone of a computer next to the clock. Two runs, usually within 1 dB of each other and never more than 2.2 dB apart.

**How far to trust it:** the levels are relative, not sound pressure. The microphone's own response is included, and it stayed in one place, so room echoes can move single steps by several dB (the zigzag). Read the peak as **roughly 4.05–4.3 kHz**. One buzzer, one clock.

**If you repeat it:** record from the raw microphone. The computer's default input had noise suppression, which took the steady tones for noise and muted them.

### Why tunes sound off

Below the peak you mostly hear a note's overtones near 4 kHz, not the note. In an earlier recording (a phone), C5 (523 Hz) was loudest at 4,708 Hz and C6 (1,047 Hz) at 5,235 Hz; only E7 (2,637 Hz) and G7 (3,136 Hz) were loudest at their own pitch. So a rising scale doesn't sound like one. Octave 7 is the least bad, but C7 still came out about 20 dB louder than E7. That is the buzzer, not a wiring fault.

## In the firmware

All in the board file, `ledclock-esp32c3.yaml` (`ledc` output + `rtttl`). The ESP8266 board has no buzzer support yet.

| What | Where |
|---|---|
| Three groups of four beeps when a countdown reaches 0 | Switch **Countdown beep** (on by default, saved); also on the editor page, under Clock |
| A 30 ms tick for each button of the [remote](12-remote.md) | Switch **Remote beep** (on by default, saved); also on the editor page, under Clock |
| Any tune, in [RTTTL](https://esphome.io/components/rtttl/) format | Home Assistant action `esphome.ledclock_play_tune` (`tune`) |
| The beeps, then a short tune | Button **Buzzer test** (Test); on the editor page, **Test the buzzer** |

```yaml
action: esphome.ledclock_play_tune
data:
  tune: "test:d=8,o=7,b=140:c,d,e,f,g,e,c,e,4g,4c"
```

**Tested on the clock (2026-12-29):** the countdown beep with the switch on (three groups at 4.15 kHz) and off (silent). `play_tune` played five tunes to the end, called over ESPHome's API from a computer (the API Home Assistant uses), not yet from Home Assistant itself.

The beep pitch is the substitution `buzzer_hz`; the pin is `pin_buzzer`.
