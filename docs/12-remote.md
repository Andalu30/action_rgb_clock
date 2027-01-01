# 12 — The remote control

The clock's own IR receiver and remote, read by the ESP32-C3. Wired and tested on our clock on 2026-12-30.

## In short

- **Wire:** ESP **GPIO4 → the IR receiver's left leg** (its output), seen from the front with the legs down. Its supply and ground are already on the board.
- **All nine buttons work.** They are standard NEC codes.
- **On the ESP32-C3,** the receiver shares hardware with one LED chain, and needs [three settings](#sharing-the-rmt-with-the-leds) to get along with it.

## The receiver

A 3-pin module at the front, next to the light sensor ([photo](../hardware/README.md#ir-receiver--light-sensor-5)). Seen from the front with its legs down:

| Leg | What | How we know |
|---|---|---|
| **Left** | Output: the wire to GPIO4 | wired, and it works |
| Middle | Ground | inferred: the only one left |
| Right | 3.3 V supply | measured, steady |

The output rests high and goes low when it sees a signal, so the firmware reads it inverted.

It reads other remotes too: a TV remote (Philips RC6) decoded cleanly.

## The codes

NEC, address `0x5198`, as ESPHome's `remote_receiver` shows them:

| | Left | Middle | Right |
|---|---|---|---|
| **Top** | Power `0x0FF0` | Brightness `0x8778` | Alarm `0x4BB4` |
| **Middle** | + `0xC33C` | Set `0x2DD2` | − `0xA55A` |
| **Bottom** | Count `0x6996` | OK `0xE11E` | Display colour `0x1EE1` |

A held button sends its code once, then a short repeat frame about every 108 ms (9 ms on, 2.25 ms off, 0.56 ms on). ESPHome's NEC decoder skips those, so the firmware picks them out of the raw signal. There is no "released" code, only silence.

## What the buttons do

| Button | Press | Hold |
|---|---|---|
| **Power** | Display on/off; wakes the clock if it is [asleep](../firmware/esphome/README.md#sleep) | |
| **Brightness** | The next of 10, 25, 50, 75, 100% | [Auto brightness](11-light-sensor.md) on/off |
| **+ / −** | Brightness, 5% a step (1% below 10%); while setting a countdown, the time | Keeps going |
| **Set** | The next preset; while setting a countdown, the next part of the time | |
| **Display colour** | The next of 9 colours | The next effect |
| **Count** | Opens the countdown, then start / pause | Reset |
| **OK** | Back to the normal screen; stops the beeping, clears messages | |
| **Alarm** | Nothing on the clock yet, only Home Assistant | |

- **Feedback:** the big digits show what happened for 2 s (longer if a name has to scroll), above everything else, also while asleep.
- **Beep:** a 30 ms tick on each press, and another when a hold takes effect. Silent while asleep, and never over the countdown's beeps or a tune.
- **Brightness, Display colour and Count act when you let go,** because holding them does something else.
- **Set goes on from the last preset,** also when a changed colour or brightness turned the preset into "Custom".
- In an effect like Rainbow, a new colour shows in the feedback only: the digits keep the effect's colours.

### Setting a countdown

**Count** opens it from any screen, without changing the preset. The whole face is used:

| Big digits | Top right | Bottom right |
|---|---|---|
| hours : minutes | seconds | `Hr`, `Min` or `SEC`: the part being set, which blinks |

1. **+ / −** change the blinking part. Each part goes around on its own (59 → 0), without changing the others.
2. **Set** goes from minutes to seconds to hours.
3. **Count** starts it. Under an hour, minutes and seconds then move to the big digits, to be read from afar; from an hour up, the seconds stay top right.

While it is paused, + / − or Set change the time left; 10 s after the last button it blinks again. OK, or 30 s without a button, goes back to the normal screen. A running countdown stays on show.

On a preset that shows the countdown anyway, Set changes presets until + or − is pressed.

## Settings and Home Assistant

| Entity | What |
|---|---|
| **Remote control** | On/off, saved. Off: every button is ignored |
| **Remote beep** | On/off, saved |
| **Remote button** | Event entity with the last button: `power`, `brightness`, `alarm`, `plus`, `set`, `minus`, `count`, `ok`, `colour`, and the same with `_hold` |

Both switches are on by default, and are also on the [editor page](../firmware/esphome/README.md#editor-page), under Clock.

The same presses are also sent as the event `esphome.action_rgb_clock_remote`, with `button` (the names above) and `action` (`press` or `hold`). A held Power, Alarm, +, −, Set or OK sends its press first, then the hold.

```yaml
automation:
  - alias: "LED clock: Alarm button turns the lamp on or off"
    triggers:
      - trigger: event
        event_type: esphome.action_rgb_clock_remote
        event_data: {button: alarm, action: press}
    actions:
      - action: light.toggle
        target: {entity_id: light.bedroom}
```

## Sharing the RMT with the LEDs

The ESP32-C3's RMT has 4 memory blocks of 48 symbols and one interrupt. LED chain B sends with it ([08](08-led-flicker.md)); the receiver listens with it.

| Setting | Why |
|---|---|
| `CONFIG_RMT_RX_ISR_CACHE_SAFE: y` | Our LED fix makes the RMT's interrupt cache-safe, and drivers can only share it if both are. Without this the receiver failed at start-up with "out of RMT symbol memory", although memory was free |
| `CONFIG_RMT_RECV_FUNC_IN_IRAM: y` | ESPHome starts the next reception from inside that interrupt, so this has to be in RAM too |
| `rmt_symbols: 48` (receiver), `144` (chain B) | One block is enough for these remotes. The LEDs get the other three: 100 µs to answer each refill instead of 67 |

The last one came from green flashes on the temperature and date rows, seen that day with Refresh on *Smooth*. After the change none were seen, not even while using the remote, but only over a short time.

## In the firmware

- `RemoteKeys` in `ledclock.h`: codes to press, hold and repeat.
- The board file, `action_rgb_clock/board-esp32c3.yaml`: the receiver, and a 20 ms interval with what each button does.
- The pin is the substitution `pin_ir`; the beep's loudness is `key_beep_level`.
- Codes of other NEC remotes are only logged ("Not our remote"), which is handy for adding one.
- The ESP8266 board has no receiver yet.

## Tested

**On the clock (2026-12-30):** all nine codes; every button's press, and holding Brightness, + / − and Display colour; opening, setting, starting and pausing a countdown; feedback and beep; saved settings kept through every update.

**On a computer only:** lost repeat frames, very fast presses, and every step of the countdown's hours, minutes and seconds.

**Not tested yet:** holding Count to reset, waking the clock from its sleep window with Power, OK while the countdown beeps, range and angle, and Home Assistant automations with the buttons.
