# CLAUDE.md

The project rules and primer are in AGENTS.md, shared with other agents; it is imported here so there is one source to keep up to date.

@AGENTS.md

## Claude Code specifics

- **Skills:** `.claude/skills/clock-flash-verify` (build, OTA-flash, verify the real clock) and `.claude/skills/clock-dashboard-upload` (sync the ESPHome Device Builder's copy). Use them instead of improvising those routines; proposals for more are in `.claude/skills/README.md`.
- **Local settings:** hosts and the dashboard URL in `.claude/clock.local.env` (git-ignored, template `.claude/clock.local.env.example`). Personal permissions in `.claude/settings.local.json` (git-ignored).
- **Worktrees** go under `.claude/worktrees/` (git-ignored). The real `secrets.yaml` and the `.venv` are in the main checkout, not in a worktree: the skill scripts find them through `git rev-parse --git-common-dir`.
- **Background work:** builds take minutes (a full ESP-IDF build), log watches as long as you ask. Run them in the background, and stop every watcher or load loop you started before you finish.
- **You can't see the LEDs.** For anything visual (flicker, colours, the LED order), ask the user to look and say what to look for.
