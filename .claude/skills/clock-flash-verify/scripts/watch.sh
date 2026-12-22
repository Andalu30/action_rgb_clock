#!/usr/bin/env bash
# Watch the clock in normal use (one API log connection, like Home Assistant) and summarise.
#   watch.sh <build-dir> <board-file> <host> [seconds, default 300]
# Run it from the build that is on the clock, so crash backtraces decode against the right ELF.
set -euo pipefail
dir=${1:?usage: watch.sh <build-dir> <board-file> <host> [seconds]}
board=${2:?board file}
host=${3:?host}
secs=${4:-300}
here=$(cd "$(dirname "$0")" && pwd)

cd "$dir"
if [ -z "${VIRTUAL_ENV:-}" ]; then
  main=$(dirname "$(git -C "$here" rev-parse --path-format=absolute --git-common-dir)")
  [ -f "$main/.venv/bin/activate" ] && . "$main/.venv/bin/activate"
fi
log="watch-$(date +%H%M%S).log"
echo "watching $host for ${secs}s from $(date +%T) ..."
timeout "$secs" esphome logs "$board" --device "$host" > "$log" 2>&1 || true
echo "watched until $(date +%T); log: $dir/$log"
"$here/summarise_log.sh" "$log"
python3 "$here/snapshot.py" uptime "$host" || true
