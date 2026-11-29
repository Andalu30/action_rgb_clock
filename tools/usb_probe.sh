#!/usr/bin/env bash
# Does the clock's USB carry data?
#
# Takes a snapshot of the USB devices, asks you to plug the clock in, records
# kernel messages during the plug-in, then diffs the devices and dumps
# descriptors for anything new. All output goes to captures/usb/<timestamp>/.
#
# Usage: tools/usb_probe.sh [seconds_to_watch]   (default 20)

set -u
WATCH=${1:-20}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT="$ROOT/captures/usb/$(date +%Y%m%d-%H%M%S)"
mkdir -p "$OUT"

echo "Capture dir: $OUT"
lsusb > "$OUT/lsusb-before.txt"
ls /dev/ttyACM* /dev/ttyUSB* /dev/hidraw* 2>/dev/null > "$OUT/devnodes-before.txt"

# Kernel log follower: journalctl if readable, otherwise dmesg -w.
if journalctl -k -n 1 --no-pager >/dev/null 2>&1; then
  journalctl -k -f -n 0 --no-pager -o short-precise > "$OUT/kernel.log" 2>&1 &
else
  dmesg -w --time-format iso > "$OUT/kernel.log" 2>&1 &
fi
KPID=$!
UPID=""
if command -v udevadm >/dev/null; then
  udevadm monitor --kernel --udev --property --subsystem-match=usb \
    --subsystem-match=tty --subsystem-match=hidraw > "$OUT/udev.log" 2>&1 &
  UPID=$!
fi
trap 'kill $KPID $UPID 2>/dev/null' EXIT
sleep 1

echo
echo ">>> Plug the clock in NOW (batteries out, known-good data cable)."
echo ">>> Watching for ${WATCH}s..."
for ((i=WATCH; i>0; i--)); do printf '\r  %2ds left ' "$i"; sleep 1; done
echo

kill $KPID $UPID 2>/dev/null; wait 2>/dev/null
lsusb > "$OUT/lsusb-after.txt"
ls /dev/ttyACM* /dev/ttyUSB* /dev/hidraw* 2>/dev/null > "$OUT/devnodes-after.txt"

NEW=$(diff "$OUT/lsusb-before.txt" "$OUT/lsusb-after.txt" | grep '^>' | sed 's/^> //')
NEWNODES=$(diff "$OUT/devnodes-before.txt" "$OUT/devnodes-after.txt" | grep '^>' | sed 's/^> //')
ERRORS=$(grep -iE 'error -7[01]|not accepting address|unable to enumerate|descriptor read|over-current|Cannot enable' "$OUT/kernel.log")

{
  echo "== usb_probe summary $(date -Is) =="
  echo
  if [[ -n "$NEW" ]]; then
    echo "NEW USB DEVICE(S):"; echo "$NEW"
  else
    echo "No new USB device enumerated."
  fi
  [[ -n "$NEWNODES" ]] && { echo; echo "New device nodes:"; echo "$NEWNODES"; }
  if [[ -n "$ERRORS" ]]; then
    echo; echo "Enumeration errors (D+/D- are connected to something!):"; echo "$ERRORS"
  fi
  if [[ -z "$NEW" && -z "$ERRORS" ]]; then
    echo "Kernel saw nothing: power-only port OR charge-only cable."
  fi
} | tee "$OUT/summary.txt"

# Full descriptors for each new device
while read -r line; do
  [[ -z "$line" ]] && continue
  id=$(awk '{print $6}' <<<"$line")
  echo; echo "Dumping descriptors for $id ..."
  lsusb -v -d "$id" > "$OUT/lsusb-v-${id/:/_}.txt" 2>&1
  echo "  (re-run as root for complete strings: sudo lsusb -v -d $id)"
done <<<"$NEW"

echo
echo "Kernel log lines captured: $(wc -l < "$OUT/kernel.log")"
echo "Done. Add a row to docs/02-usb-investigation.md → Results."
