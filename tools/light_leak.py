#!/usr/bin/env python3
"""How much of the clock's own light reaches its light sensor (docs/11-light-sensor.md).

  python tools/light_leak.py <host> [--levels 100,30,8]

Steps the Display through white at each level (%), prints both raw ranges for each step, and puts
the Display back as it was. Takes about 10 s per step. Keep the light in the room steady, and turn
"Auto brightness" off first. Needs the repo's .venv (aioesphomeapi comes with ESPHome).
"""
import argparse
import asyncio

from aioesphomeapi import APIClient, LightState, SensorState, SwitchState

DIM, BRIGHT = "Light sensor voltage", "Light sensor voltage (bright range)"
WHITE = (1.0, 1.0, 1.0)


async def main(host, levels):
    clock = APIClient(host, 6053, "")
    await clock.connect(login=True)
    try:
        entities, _ = await clock.list_entities_services()
        key = {e.name: e.key for e in entities}
        now, seen = {}, {key[DIM]: [], key[BRIGHT]: []}

        def on_state(s):
            if isinstance(s, (LightState, SwitchState)):
                now[s.key] = s
            elif isinstance(s, SensorState) and s.key in seen:
                seen[s.key].append(s.state)

        clock.subscribe_states(on_state)
        await asyncio.sleep(2)
        light = key["Display"]
        if now[key["Auto brightness"]].state:
            raise SystemExit("Turn Auto brightness off first: it would change the levels.")
        was = now[light]
        colour = (was.red, was.green, was.blue)
        steps = [("off", None, None), ("as it was set", was.brightness, colour)] if levels else [("off", None, None)]
        steps += [(f"white {p:g}%", p / 100, WHITE) for p in levels] + [("off again", None, None)]
        test = key.get("Light sensor test")  # sends the raw voltages; older firmware always does
        if test is not None:
            clock.switch_command(test, True)
        try:
            for name, brightness, rgb in steps:
                if rgb is None:
                    clock.light_command(light, state=False, transition_length=0)
                else:
                    clock.light_command(light, state=True, brightness=brightness, rgb=rgb, transition_length=0)
                await asyncio.sleep(3)
                for values in seen.values():
                    values.clear()
                await asyncio.sleep(6.2)
                dim, bright = (" ".join(f"{v:.3f}" for v in seen[key[n]]) for n in (DIM, BRIGHT))
                print(f"{name:14} dim {dim:20} bright {bright}", flush=True)
        finally:
            if test is not None:
                clock.switch_command(test, False)
            clock.light_command(light, state=True, brightness=was.brightness, rgb=colour, transition_length=0)
            await asyncio.sleep(0.1)
            clock.light_command(light, state=was.state, transition_length=0)
            await asyncio.sleep(1.5)
            s = now[light]
            same = s.state == was.state and abs(s.brightness - was.brightness) < 0.01
            print("Display put back" if same else f"CHECK the Display: was {was}, now {s}")
    finally:
        await clock.disconnect()


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("host")
    p.add_argument("--levels", default="100,30,8", help="white levels in %%; empty: only with the display off")
    a = p.parse_args()
    asyncio.run(main(a.host, [float(x) for x in a.levels.split(",") if x]))
