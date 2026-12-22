#!/usr/bin/env bash
# OTA-flash a build from build.sh, then watch the boot log and summarise it.
#   flash.sh <build-dir> <board-file> <host> [boot-seconds, default 80]
set -euo pipefail
dir=${1:?usage: flash.sh <build-dir> <board-file> <host> [seconds]}
board=${2:?board file}
host=${3:?host}
secs=${4:-80}
here=$(cd "$(dirname "$0")" && pwd)

cd "$dir"
if [ -z "${VIRTUAL_ENV:-}" ]; then
  main=$(dirname "$(git -C "$here" rev-parse --path-format=absolute --git-common-dir)")
  [ -f "$main/.venv/bin/activate" ] && . "$main/.venv/bin/activate"
fi

echo "uploading to $host at $(date +%T) ..."
set +e
timeout 300 esphome upload "$board" --device "$host" > upload.log 2>&1
rc=$?
set -e
grep -E 'Uploading|OTA successful|Successfully uploaded|ERROR|Error' upload.log | grep -v -i password | cut -c1-160
[ $rc -eq 0 ] || { echo "UPLOAD FAILED (exit $rc): the clock keeps its old firmware"; exit $rc; }

echo "watching the boot for ${secs}s (C3: don't power-cycle before 'Boot seems successful') ..."
timeout "$secs" esphome logs "$board" --device "$host" > boot.log 2>&1 || true
"$here/summarise_log.sh" boot.log
grep -q 'Boot seems successful' boot.log && echo "BOOT VALIDATED" || echo "BOOT NOT YET VALIDATED: watch longer before anyone unplugs it"
