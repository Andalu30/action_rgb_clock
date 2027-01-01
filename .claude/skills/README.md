# Project skills

Skills for AI agents (Claude Code loads them from here automatically; other agents can read them as plain Markdown). Each is a folder with a `SKILL.md` (when to use it and the routine) and the scripts it runs. Hosts and URLs come from `.claude/clock.local.env` (git-ignored; template: `.claude/clock.local.env.example`). See [AGENTS.md](../../AGENTS.md) for the rules every agent follows here.

| Skill | What | Status |
|---|---|---|
| [`clock-flash-verify`](clock-flash-verify/SKILL.md) | Build a ref with the real secrets in a scratch copy, OTA-flash it, watch the boot, compare settings before/after, watch normal running, decode crashes | Draft, iteration 1 of dry-run tests done (2026-12-22): scripts tested against the clock read-only and on that day's logs; never used for a real flash yet |
| [`clock-dashboard-upload`](clock-dashboard-upload/SKILL.md) | Bring the ESPHome Device Builder's copy of the config up to the repo's, keeping its local edits (3-way merge), upload, validate | Draft, iteration 1 of dry-run tests done (2026-12-22): client tested offline only; the websocket API is undocumented, and the `action_rgb_clock/` path untested on a real server |

## Proposed, not written yet

| Skill | What it would do | Why |
|---|---|---|
| `clock-flicker-ab` | The docs/08 A/B test: same screen, Refresh *Smooth*, a short, bounded web load (1–2 loops), firmware A vs B, the user judging by eye, results into a docs/08-style table | We'll repeat it for the Bluetooth proxy and any LED driver change; the load must stay below what resets the clock |
| `clock-led-map-check` | Test patterns that make the LED map checkable in one look (pair order red/blue, one segment at a time), then patch `ledclock.h` and `editor.js` together | The open LED-order task, and any future board revision |
| `clock-second-unit` | Bring up a new clock: continuity checks (docs/06), first USB flash, presets across power cuts and OTA, heap and loop time on the ESP8266 | The ESP8266 unit, and anyone converting their own clock |
| `clock-release-notes` | Turn the commits since the last merge into a short changelog entry in the repo's style | Keeps README "Status" and `our-build.md` current |

Each skill has test cases in `evals/` (the layout `claude plugin eval` reads). They are dry runs: plans only, no device or network. The first round found real bugs in both skills (see the commit that added them); the results stay local, in `.claude/skill-evals/` (git-ignored).
