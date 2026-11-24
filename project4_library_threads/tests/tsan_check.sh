#!/usr/bin/env bash
# tests/tsan_check.sh - run the ThreadSanitizer build (make tsan) with 20 seeds.
# ThreadSanitizer instruments every memory access and reports any data race
# (two threads touching the same memory without synchronisation).
set -u
cd "$(dirname "$0")/.."
races=0
runs=20
# Some kernels use more address-space randomisation than TSan supports;
# setarch -R turns randomisation off for this process only.
run() { setarch "$(uname -m)" -R "$@"; }
for seed in $(seq 1 $runs); do
    output=$(TSAN_OPTIONS="halt_on_error=0 exitcode=66" run ./library_reservation_tsan --speed 200 --seed "$seed" 2>&1)
    status=$?
    if [ $status -ne 0 ] || grep -q "ThreadSanitizer" <<< "$output"; then
        races=$((races + 1))
        echo "seed $seed: exit status $status"
        grep -A15 "WARNING: ThreadSanitizer" <<< "$output" | head -40
    fi
done
echo "ThreadSanitizer: $runs runs, $races with warnings or errors"
[ "$races" -eq 0 ]
