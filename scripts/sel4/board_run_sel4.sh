#!/bin/bash
# Run one or more seL4 NBFs on the PYNQ-Z2 under the shared host board lock.
#
#   scripts/sel4/board_run_sel4.sh <out-dir> <package.tar.xz.b64> <bit-sha256> <nbf>...
#
# Holds /home/coyang/.pynq-board.lock (the lock every board user takes through
# board_lock.sh) and the older fpga-artifacts/pynq-session.lock for the whole
# board phase: power cycle, readiness wait, staging, overlay load and runs.
# Each NBF transcript lands in <out-dir>/<nbf-basename>.log. A failed run
# triggers power-cycle + overlay reload before the next NBF.
# Set SKIP_FAILED_REPLICAS=1 to omit later byte-identical NBFs after a guest
# verdict of failure. Timeouts without a guest verdict still run all replicas.
# RUN_TIMEOUT_MS bounds each foreground control-program on the board.
set -u
out=$1 pkg=$2 bitsha=$3; shift 3
mkdir -p "$out"; out=$(realpath "$out")
LOCK_TOOL=/home/coyang/zynq-parrot-retained-preserve-20261124/research/retained-preserve-fgbg-20261124/tools/board_lock.sh
if [[ "${BOARD_LOCK_HELD:-}" != 1 ]]; then
    exec "$LOCK_TOOL" run "rpc:$(basename "$out")" -- "$0" "$out" "$pkg" "$bitsha" "$@"
fi
exec 8>>/home/coyang/fpga-artifacts/pynq-session.lock
flock -x 8
S=/home/coyang/zynq-parrot/codex-skills/bp-fpga-synthesis/scripts
HOST=${PYNQ_HOST:-xilinx@192.168.4.35}
export PYNQ_BITSTREAM_SHA256=$bitsha
export PYNQ_CONTROL_PROGRAM_SHA256=${PYNQ_CONTROL_PROGRAM_SHA256:-2dd9c411614af25025b0b3770fba133c35f3652ad0fa6bf51786a3754a217c30}
POWER_URL=$(grep -o "http[^ \"']*" /home/coyang/power_cycle.sh | head -1)

recover() {
    PYNQ_POWER_STATE_URL=$POWER_URL "$S/power_cycle_pynq.sh" "$HOST" >> "$out/board.log" 2>&1 || return 1
    "$S/wait_pynq_ready.sh" "$HOST" >> "$out/board.log" 2>&1
}
stage_and_load() {
    "$S/stage_pynq_artifacts.sh" "$pkg" "$HOST" "$@" >> "$out/board.log" 2>&1 || return 1
    "$S/load_pynq_overlay.sh" "$HOST" >> "$out/board.log" 2>&1
}

echo "BOARD_SESSION start=$(date -u +%FT%TZ) pkg=$(sha256sum "$pkg" | cut -c1-16)" | tee -a "$out/board.log"
recover || { echo "BOARD_FAIL recover"; exit 1; }
stage_and_load "$@" || { echo "BOARD_FAIL stage/load"; exit 1; }
rc_all=0
declare -A failed_images=()
for nbf in "$@"; do
    name=$(basename "$nbf" .nbf)
    if [[ ${SKIP_FAILED_REPLICAS:-0} == 1 ]]; then
        digest=$(sha256sum -- "$nbf") || exit 1
        digest=${digest%% *}
        if [[ -n ${failed_images[$digest]:-} ]]; then
            echo "SKIP $name identical to failed guest ${failed_images[$digest]}" | tee -a "$out/board.log"
            continue
        fi
    fi
    PYNQ_CONTROL_PROGRAM_FOREGROUND=1 \
    PYNQ_CONTROL_PROGRAM_TIMEOUT_MS=${RUN_TIMEOUT_MS:-600000} \
        "$S/run_pynq_serial.sh" "$HOST" "$nbf" > "$out/$name.log" 2>&1
    rc=$?
    # control-program can exit zero after a guest failure. Require the target
    # and host verdicts in order. The foreground runner echoes its log tail.
    if [[ $rc -eq 0 ]] && ! awk '
        /CORE(\[0\])? FAIL|BSG FAIL|Test suite failed/ { failed=1 }
        /CORE(\[0\])? PASS/ { core=1 }
        /BSG PASS/ && core { done=1 }
        END { exit !(done && !failed) }
    ' "$out/$name.log"; then
        echo "BOARD_FAIL missing or failed guest verdict for $name" | tee -a "$out/board.log"
        rc=1
    fi
    pass=$(grep -c "All is well\|Test suite passed\|_DONE" "$out/$name.log")
    echo "RUN $name rc=$rc markers=$pass" | tee -a "$out/board.log"
    if [[ $rc -ne 0 ]]; then
        rc_all=1
        if [[ ${SKIP_FAILED_REPLICAS:-0} == 1 ]] &&
           grep -Eq 'Test suite failed|CORE(\[0\])? FAIL' "$out/$name.log"; then
            failed_images[$digest]=$name
        fi
        recover && stage_and_load "$@" || { echo "BOARD_FAIL reload"; exit 1; }
    fi
done
echo "BOARD_SESSION end=$(date -u +%FT%TZ)" | tee -a "$out/board.log"
exit $rc_all
