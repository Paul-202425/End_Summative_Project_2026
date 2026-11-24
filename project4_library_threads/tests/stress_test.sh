#!/usr/bin/env bash
# tests/stress_test.sh - many fast runs of the reservation system, each checked by
# tests/check_log.awk (FIFO order, every request submitted and processed exactly
# once, queue size always within 0..capacity, even = approved / odd = rejected,
# and the program's own consistency checks). Three builds are tested:
#   default            the brief's settings (1 s submit, 3 s process, capacity 5)
#   fast_staff         staff faster than the student, so it often waits on an empty queue
#   capacity_1         a one-slot queue, so the student waits before almost every request
set -u
cd "$(dirname "$0")/.."
mkdir -p tests/build
runs=${1:-100}
failures=0

run_variant() {   # name, capacity, extra gcc flags
    local name=$1 capacity=$2 flags=$3 exe=tests/build/library_$1
    gcc -Wall -Wextra -O2 -pthread $flags -o "$exe" library_reservation.c || { echo "build $name failed"; failures=$((failures + 1)); return; }
    local ok=0 peak_line=""
    for seed in $(seq 1 "$runs"); do
        if "$exe" --speed 500 --seed "$seed" > tests/build/run.txt 2>&1 &&
           result=$(awk -v capacity="$capacity" -v total=15 -f tests/check_log.awk tests/build/run.txt); then
            ok=$((ok + 1)); peak_line=$result
        else
            failures=$((failures + 1))
            echo "  $name seed $seed FAILED"; awk -v capacity="$capacity" -v total=15 -f tests/check_log.awk tests/build/run.txt | head -5
        fi
    done
    printf '  %-11s %d/%d runs passed   (last run: %s)\n' "$name" "$ok" "$runs" "$peak_line"
}

echo "Stress test: $runs runs per build at --speed 500, seeds 1..$runs"
run_variant default    5 ""
run_variant fast_staff 5 "-DPROCESS_TIME_MS=300"
run_variant capacity_1 1 "-DQUEUE_CAPACITY=1"
echo "Failures: $failures"
[ "$failures" -eq 0 ]
