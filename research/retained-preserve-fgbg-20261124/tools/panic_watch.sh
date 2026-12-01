#!/bin/bash
# Stop a board session as soon as its guest panics, instead of waiting for the
# control-program runtime limit (~70 min). Kills, by explicit PID, the board
# session stack (A/B script, retry wrapper, lock holder, board_session.py);
# the next session power-cycles the board and board_session.py restores the
# controller. Usage: panic_watch.sh <watched-pid> <session-dir>...
# Exits when <watched-pid> exits.
W=$1; shift
cd "$(dirname "$0")/.."
while kill -0 "$W" 2>/dev/null; do
  for d in "$@"; do
    if [ -f "$d/console.log" ] && tr -d '\r' < "$d/console.log" | grep -aqE 'Kernel panic|Oops - '; then
      P=$(pgrep -f 'kernel_ab_session.sh|board_session_retry.sh|board_lock.sh run|python3 -B board_session.py' | grep -v "^$$\$")
      echo "PANIC_WATCH: guest panic in $d; killing $P"
      tr -d '\r' < "$d/console.log" | grep -aE -m3 'Oops - |epc :|badaddr'
      kill $P 2>/dev/null; exit 2
    fi
  done
  sleep 30
done
