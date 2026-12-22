#!/usr/bin/env bash
# Summarise an `esphome logs` capture: firmware, LED drivers, boot validation, crashes, stalls.
#   summarise_log.sh <log-file>
set -uo pipefail
f=${1:?usage: summarise_log.sh <log-file>}
strip() { sed -E 's/^\[[0-9:.]+\]//' ; }

echo "-- firmware";       grep -m1 -E 'compiled on' "$f" | strip
echo "-- connections";    grep -c 'Successful handshake' "$f"
echo "-- LED drivers"
grep -E 'i2s_clockless_led_strip|esp32_rmt_led_strip|neopixelbus' "$f" | grep -E 'Pin:|RMT Symbols|Number of LEDs|DMA buffer|Method' | strip | sort -u
echo "-- reset reason";   grep -m1 -E 'Reset Reason:' "$f" | strip
echo "-- boot";           grep -E 'Boot seems successful' "$f" | strip || echo "(not in this log)"
echo "-- errors and crashes"
grep -E '\[E\]|CRASH DETECTED|Reason: |no free tx|will not fit' "$f" | grep -v -i password | strip | head -15
grep -E '^WARNING Decoded' "$f" | sed 's/^WARNING Decoded //' | sort -u | head -12
echo "-- slow operations (worst first)"
grep -E 'took a long time' "$f" | sed -E 's/.*\]: //' | sort -t'(' -k2 -rn | head -6
