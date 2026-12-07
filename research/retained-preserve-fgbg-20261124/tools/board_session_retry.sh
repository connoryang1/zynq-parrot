#!/bin/bash
# Run board_session.py, retrying (up to 3 attempts) when a session fails before
# its first case starts: the intermittent Linux console stall during the ELF
# transfer. board_session.py power-cycles and restores the board on every exit,
# so a retry starts clean. Usage: tools/board_session_retry.sh --out NAME <board_session args...>
set -u
cd "$(dirname "$0")/.."
args=("$@"); out=""
for ((i = 0; i < ${#args[@]}; i++)); do [[ "${args[i]}" == --out ]] && out=${args[i+1]}; done
[[ -n "$out" ]] || { echo "need --out"; exit 2; }
# Every board session holds the host-side board lock (shared with other
# sessions' board users); nested callers already under it run directly.
[[ "${BOARD_LOCK_HELD:-}" == 1 ]] || exec tools/board_lock.sh run "replay:$out" -- "$0" "$@"
for attempt in 1 2 3; do
  python3 board_session.py "${args[@]}"
  if grep -aq "FGBG_CASE_BEGIN" "$out/console.log" 2>/dev/null || python3 -c "import json,sys; sys.exit(json.load(open('$out/session.json'))['state']!='PASS')"; then
    exit 0
  fi
  echo "RETRY: $out attempt $attempt failed before the first case"
  mv "$out" "$out.fail$attempt"
done
exit 1
