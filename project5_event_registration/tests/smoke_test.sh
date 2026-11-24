#!/usr/bin/env bash
# tests/smoke_test.sh - quick automated check of the server and client (about 3 s).
# Unlike run_demo.sh it writes only to tests/build/, never to evidence/.
set -u
cd "$(dirname "$0")/.."
make -s all || exit 1
mkdir -p tests/build
PORT=${1:-9140}
LOG=tests/build/smoke_server.log
pass=0; fail=0
check() { if grep -qF -- "$2" "$3"; then pass=$((pass + 1)); echo "  PASS  $1"; else fail=$((fail + 1)); echo "  FAIL  $1 (expected: $2)"; fi; }

./server -p "$PORT" -d 5 > "$LOG" 2>&1 &
SERVER=$!
for _ in $(seq 100); do grep -q 'listening on port' "$LOG" 2>/dev/null && break; sleep 0.05; done

printf 'S9999\nS1001\n2\n101\n2\n101\n2\n999\n4\n' | ./client 127.0.0.1 "$PORT" > tests/build/smoke_client.txt 2>&1
for id in S1002 S1003 S1004 S1005; do printf "$id\n2\n102\n4\n" | ./client 127.0.0.1 "$PORT" > /dev/null 2>&1; done
printf 'S1006\n2\n102\n4\n' | ./client 127.0.0.1 "$PORT" > tests/build/smoke_full.txt 2>&1
./race_test -p "$PORT" -e 103 -n 10 > tests/build/smoke_race.txt 2>&1
./race_test -p "$PORT" -e 101 -n 4 -S -s 8 > tests/build/smoke_dup.txt 2>&1
printf 'LIST\nQUIT\n' | nc -q 1 127.0.0.1 "$PORT" > tests/build/smoke_raw.txt 2>&1 || true
kill -INT "$SERVER"; wait "$SERVER"

C=tests/build/smoke_client.txt
check "unsuccessful authentication"   "is not a registered student ID. 2 attempt(s) left." "$C"
check "successful authentication"     "Authentication successful. Welcome, Amina (S1001)!" "$C"
check "events displayed"              "101  AI Workshop" "$C"
check "successful registration"       "Registration successful: you have place 1 of 5 at 101 AI Workshop." "$C"
check "duplicate rejected"            "you are already registered for 101 AI Workshop" "$C"
check "unknown event rejected"        "there is no event with ID 999" "$C"
check "goodbye message"               "Registration session closed. Goodbye, S1001." "$C"
check "full event rejected"           "102 Cybersecurity Seminar is full (4 of 4 places taken)" tests/build/smoke_full.txt
check "10 simultaneous -> 6 of 6"     "6 registered, 4 rejected as full" tests/build/smoke_race.txt
check "capacity respected"            "capacity respected" tests/build/smoke_race.txt
check "same student, 4 sessions"      "1 registered, 0 rejected as full, 3 rejected as duplicate" tests/build/smoke_dup.txt
check "unauthenticated LIST refused"  "403 NOT_AUTHENTICATED" tests/build/smoke_raw.txt
check "graceful shutdown"             "Server stopped" "$LOG"
echo "Passed: $pass   Failed: $fail"
[ "$fail" -eq 0 ]
