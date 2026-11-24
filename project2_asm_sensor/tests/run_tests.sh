#!/usr/bin/env bash
# tests/run_tests.sh - automated tests for sensor_stats (run from anywhere: make test)
#
#  1. every input file against tests/expected/<name>.out and <name>.verbose.out
#  2. the default input file (no arguments)
#  3. error handling: missing file, unreadable file, directory (read error), bad arguments
#  4. the same inputs with tiny read buffers (BUF_SIZE 1, 2, 3, 7), so records are
#     split across read() calls
set -u
cd "$(dirname "$0")/.."
BIN=./sensor_stats
[ -x "$BIN" ] || { echo "sensor_stats not built: run make first"; exit 1; }
mkdir -p tests/build
pass=0
fail=0

ok()  { pass=$((pass + 1)); printf '  PASS  %s\n' "$1"; }
bad() { fail=$((fail + 1)); printf '  FAIL  %s\n' "$1"; }

# expect LABEL EXPECTED_FILE EXPECTED_STATUS COMMAND...   (compares stdout byte for byte)
expect() {
    local label=$1 expected=$2 status=$3
    shift 3
    "$@" > tests/build/actual.out 2> tests/build/actual.err
    local rc=$?
    if [ "$rc" -eq "$status" ] && cmp -s tests/build/actual.out "$expected"; then
        ok "$label"
    else
        bad "$label (exit status $rc, expected $status)"
        diff tests/build/actual.out "$expected" | head -8
    fi
}

# expect_error LABEL EXPECTED_STATUS EXPECTED_STDERR COMMAND...
expect_error() {
    local label=$1 status=$2 message=$3
    shift 3
    "$@" > tests/build/actual.out 2> tests/build/actual.err
    local rc=$?
    if [ "$rc" -eq "$status" ] && [ "$(cat tests/build/actual.err)" == "$message" ] && [ ! -s tests/build/actual.out ]; then
        ok "$label -> \"$message\""
    else
        bad "$label (exit status $rc): $(cat tests/build/actual.err)"
    fi
}

INPUTS="sensor_readings.txt tests/*.txt"

echo "1. Input files (normal and -v output)"
for f in $INPUTS; do
    name=$(basename "$f" .txt)
    expect "$name" "tests/expected/$name.out" 0 "$BIN" "$f"
    expect "$name -v" "tests/expected/$name.verbose.out" 0 "$BIN" -v "$f"
done

echo "2. Default input file"
expect "no arguments reads sensor_readings.txt" tests/expected/sensor_readings.out 0 "$BIN"

echo "3. Error handling"
expect_error "missing file" 1 "Error: cannot open 'tests/no_such_file.txt': No such file or directory" \
    "$BIN" tests/no_such_file.txt
expect_error "directory instead of a file (read fails)" 2 "Error: cannot read 'tests': Is a directory" \
    "$BIN" tests
if [ "$(id -u)" -ne 0 ]; then
    cp tests/brief_example.txt tests/build/no_permission.txt
    chmod 000 tests/build/no_permission.txt
    expect_error "file without read permission" 1 \
        "Error: cannot open 'tests/build/no_permission.txt': Permission denied" "$BIN" tests/build/no_permission.txt
    rm -f tests/build/no_permission.txt
fi
usage=$'Usage: sensor_stats [-v] [FILE]\n  FILE defaults to sensor_readings.txt; -v lists every record'
expect_error "unknown option" 1 "$usage" "$BIN" -x
expect_error "two file names" 1 "$usage" "$BIN" tests/empty_file.txt tests/no_valid.txt

echo "4. Records split across read() calls (small buffers)"
for size in 1 2 3 7; do
    exe=tests/build/sensor_stats_buf$size
    nasm -f elf64 -DBUF_SIZE=$size -o "$exe.o" sensor_stats.asm && ld -o "$exe" "$exe.o" || { bad "build BUF_SIZE=$size"; continue; }
    for f in $INPUTS; do
        name=$(basename "$f" .txt)
        expect "BUF_SIZE=$size $name -v" "tests/expected/$name.verbose.out" 0 "$exe" -v "$f"
    done
done

echo
echo "Passed: $pass   Failed: $fail"
[ "$fail" -eq 0 ]
