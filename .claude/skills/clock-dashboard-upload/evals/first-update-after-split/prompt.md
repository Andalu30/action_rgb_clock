---
tags: [skill-creator, dry-run]
max_turns: 30
timeout_seconds: 900
allowed_tools: [Read, Glob, Grep, Skill, Write, Bash]
---

my esphome dashboard (device builder at ws://192.168.1.10:6052/ws) still has the old single ledclock.yaml from before we split the firmware into common + board files. it has a use_address line i added there so it finds the clock on the other vlan. update it to the new layout. Plan only for now: don't connect to the dashboard, write the exact steps and commands to plan.md.
