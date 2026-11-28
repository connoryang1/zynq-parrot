#!/bin/bash
# Host-side exclusive lock for the PYNQ board, covering a job's whole board
# phase (power cycle, overlay load, runs, restore), which the board-side
# control-program lock does not. Every board user (route_to_board.sh's board
# phase, board_matrix.sh chains, board_session.py Linux sessions) should run
# under it; waiters block in FIFO-ish order (flock) instead of guessing times.
#
#   tools/board_lock.sh run <label> -- <command...>   run command holding the lock
#   tools/board_lock.sh status                          holder and waiting jobs
set -uo pipefail
LOCK=/home/coyang/.pynq-board.lock
QDIR=/home/coyang/.pynq-board.queue
mkdir -p "$QDIR"
case "${1:-}" in
  run)
    label=$2; shift 2; [[ "${1:-}" == "--" ]] && shift
    # Nested users (already under the lock) run directly.
    [[ "${BOARD_LOCK_HELD:-}" == 1 ]] && exec "$@"
    ticket="$QDIR/$(date +%s%N)-$$"
    printf '%s pid=%s since=%s cmd=%s\n' "$label" "$$" "$(date +%H:%M:%S)" "$*" > "$ticket"
    exec 9>>"$LOCK"
    flock -x 9
    rm -f "$ticket"
    printf '%s pid=%s since=%s cmd=%s\n' "$label" "$$" "$(date +%H:%M:%S)" "$*" > "$LOCK.holder"
    BOARD_LOCK_HELD=1 "$@"; rc=$?
    : > "$LOCK.holder"
    exit $rc ;;
  status)
    h=$(cat "$LOCK.holder" 2>/dev/null)
    if [[ -n "$h" ]] && flock -n "$LOCK" true 2>/dev/null; then h="(stale: $h)"; fi
    echo "holder: ${h:-none}"
    for t in "$QDIR"/*; do
      [[ -e "$t" ]] || continue
      pid=$(sed -n 's/.* pid=\([0-9]*\) .*/\1/p' "$t")
      if kill -0 "$pid" 2>/dev/null; then echo "waiting: $(cat "$t")"; else rm -f "$t"; fi
    done ;;
  *) sed -n '2,10p' "$0"; exit 2 ;;
esac
