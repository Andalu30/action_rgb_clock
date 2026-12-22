#!/usr/bin/env bash
# Build a git ref of the clock firmware with the REAL secrets, in a scratch copy outside the repo.
#   build.sh <git-ref> <board-file> [--example-secrets]
# Prints BUILD_DIR=<dir> (pass it to flash.sh / watch.sh), RAM/flash and the warning count.
# --example-secrets: build with secrets.yaml.example instead (what CI does; can't join Wi-Fi).
set -euo pipefail

ref=${1:?usage: build.sh <git-ref> <board-file> [--example-secrets]}
board=${2:?usage: build.sh <git-ref> <board-file> [--example-secrets]}
example=${3:-}

repo=$(git rev-parse --show-toplevel)
# The main checkout (where the git-ignored secrets.yaml and .venv live), also from a worktree.
main=$(dirname "$(git rev-parse --path-format=absolute --git-common-dir)")
sha=$(git -C "$repo" rev-parse --short "$ref")

base=${CLAUDE_JOB_DIR:+$CLAUDE_JOB_DIR/tmp}
base=${base:-${TMPDIR:-/tmp}/clock-build-$USER}
dir="$base/clock-build/${board%.yaml}-$sha"
fw="$dir/firmware/esphome"

rm -rf "$dir" && mkdir -p "$dir"
git -C "$repo" archive "$ref" firmware/esphome | tar -x -C "$dir"
[ -f "$fw/$board" ] || { echo "ERROR: $board does not exist at $ref"; exit 2; }

if [ "$example" = "--example-secrets" ]; then
  cp "$fw/secrets.yaml.example" "$fw/secrets.yaml"
  echo "secrets: example (CI-style build; it can't join Wi-Fi, don't flash it)"
else
  real="$main/firmware/esphome/secrets.yaml"
  [ -f "$real" ] || { echo "ERROR: no $real: the real secrets live only in the main checkout"; exit 2; }
  if cmp -s "$real" "$fw/secrets.yaml.example"; then
    echo "ERROR: $real is still the example: fill in the real Wi-Fi and passwords first"; exit 2
  fi
  cp "$real" "$fw/secrets.yaml"      # never printed; the scratch dir is outside the repo
  chmod 600 "$fw/secrets.yaml"
  echo "secrets: real (copied, not shown)"
fi

# Reuse an existing build cache: a full ESP-IDF build takes minutes, an incremental one seconds.
for cache in "$main/firmware/esphome/.esphome" "$repo/firmware/esphome/.esphome"; do
  if [ -d "$cache/build" ] && [ ! -d "$fw/.esphome" ]; then cp -a "$cache" "$fw/.esphome"; break; fi
done

if [ -z "${VIRTUAL_ENV:-}" ] && [ -f "$main/.venv/bin/activate" ]; then . "$main/.venv/bin/activate"; fi
command -v esphome >/dev/null || { echo "ERROR: esphome not found: pip install -r firmware/esphome/requirements.txt"; exit 2; }

echo "building $ref ($sha) $board in $dir ..."
cd "$fw"
set +e
esphome compile "$board" > compile.log 2>&1
rc=$?
set -e
grep -E "^(RAM|Flash):" compile.log || true
warnings=$(grep -cE "(src/main\.cpp|ledclock\.h):[0-9]+:[0-9]+: warning:" compile.log || true)
echo "warnings in our code: $warnings"
if [ $rc -ne 0 ]; then
  echo "BUILD FAILED (exit $rc). Last lines:"
  grep -v -i -E 'password|ssid|api_key|encryption' compile.log | tail -25
  exit $rc
fi
echo "BUILD_DIR=$fw"
