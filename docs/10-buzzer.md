# 10 — The buzzer

The clock's own buzzer, driven by the ESP32-C3 with one wire. Traced, wired and measured on our clock on 2026-12-29.

## In short

- **Wire:** ESP **GPIO7 → R9**, on the end away from Q3. Nothing else: Q3 and its resistors are already on the board.
- **It is passive:** it needs a tone from the ESP (PWM), so it can play different pitches.
- **It is loudest around 4.15 kHz.** Good for beeps. Simple tunes work too, within [the buzzer's limits](#notes-for-tunes).
- **Clicks or buzzing when it should be quiet?** Check the wire's joints first: [below](#clicks-and-buzzing-a-bad-connection).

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

## Clicks and buzzing: a bad connection

On 2026-12-30 our buzzer made faint, random clicks ("like a Geiger counter") and short stretches of buzzing, often with a click at the start and at the end. It was the **buzzer wire's connection** between GPIO7 and R9. Reconnected, the noise was gone and tunes sounded better.

| Test on the clock | Result |
|---|---|
| Network traffic, about 5 requests a second, in random order with quiet phases | No change: not Wi-Fi |
| Refresh on *Calm* instead of *Smooth* | No change: not the LED redraws |
| The clock's log during a 7 s buzz, at fixed brightness | Nothing started or stopped with it |
| ESP end of the wire moved from GPIO7 to ground | Silent: the noise came in through the wire's ESP side |
| Wire back on GPIO7, reconnected | Silent |

**Likely why (inferred, not measured):** with a poor contact, Q3's base isn't held low, so it can switch partly on. The buzzer clicks as Q3 switches, and hums with whatever ripple is on its supply in between.

**If yours does it:** with the power unplugged, redo the joints at both ends of the wire and check the ground between the ESP and the board. A 10 kΩ resistor from Q3's base to ground should keep Q3 off if the wire ever comes loose; we haven't fitted or tested one.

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

### Notes for tunes

Measured on 2026-12-30, after the wire was reconnected: each semitone from C6 to B7 with `play_tune`, twice, recorded by the computer's raw microphone. Relative to the 4.15 kHz beep, the note itself. All 24 notes: [`hardware/buzzer-notes.csv`](../hardware/buzzer-notes.csv).

| Note | Now | From the curve above |
|---|---:|---:|
| C6–A6 | −21 to −36 dB | – |
| A♯6 | −15 dB | – |
| **B6** (1,976 Hz) | **−7 dB** | – |
| C7, C♯7 | −18, −15 dB | −18, −17 dB |
| D7, D♯7 | −21, −22 dB | −21, −20 dB |
| E7, F7 | −19, −17 dB | −23, −23 dB |
| F♯7, G7 | −19, −26 dB | −18, −26 dB |
| G♯7, A7, A♯7 | −21, −16, −15 dB | −16, −14, −10 dB |
| **B7** (3,951 Hz) | **−7 dB** | −4 dB |

- **B6 and B7 are the strongest notes,** then A7, A♯7, A♯6 and C♯7. Below A♯6 you mostly hear overtones.
- **The curve above still holds, roughly.** The two runs agree within 1.5 dB. Against the curve most notes are within about 5 dB, which a different microphone position alone can cause.
- **Not measured again:** the peak around 4.15 kHz. RTTTL stops at B7, so that needs a sweep in a test build.

### Why tunes sound off

Below the peak you mostly hear a note's overtones near 4 kHz, not the note. In an earlier recording (a phone), C5 (523 Hz) was loudest at 4,708 Hz and C6 (1,047 Hz) at 5,235 Hz; only E7 (2,637 Hz) and G7 (3,136 Hz) were loudest at their own pitch. So a rising scale doesn't sound like one. Octave 7 is the least bad, but C7 still came out about 20 dB louder than E7. That is the buzzer, not a wiring fault.

## In the firmware

All in the board file, `action_rgb_clock/board-esp32c3.yaml` (`ledc` output + `rtttl`). The ESP8266 board has no buzzer support yet.

| What | Where |
|---|---|
| Three groups of four beeps when a countdown reaches 0 | Switch **Countdown beep** (on by default, saved); also on the editor page, under Clock |
| A 30 ms tick for each button of the [remote](12-remote.md) | Switch **Remote beep** (on by default, saved); also on the editor page, under Clock |
| Any tune, in [RTTTL](https://esphome.io/components/rtttl/) format | Home Assistant action `esphome.action_rgb_clock_play_tune` (`tune`) |
| The beeps, then a short tune | Button **Buzzer test** (Test); on the editor page, **Test the buzzer** |

```yaml
action: esphome.action_rgb_clock_play_tune
data:
  tune: "test:d=8,o=7,b=140:c,d,e,f,g,e,c,e,4g,4c"
```

**Tested on the clock (2026-12-29):** the countdown beep with the switch on (three groups at 4.15 kHz) and off (silent). `play_tune` played five tunes to the end, called over ESPHome's API from a computer (the API Home Assistant uses).

**Tested on the clock (2026-12-30):** `play_tune` from Home Assistant. Simple tunes sound as good as this buzzer allows, and are a usable way to signal things.

The beep pitch is the substitution `buzzer_hz`; the pin is `pin_buzzer`.
