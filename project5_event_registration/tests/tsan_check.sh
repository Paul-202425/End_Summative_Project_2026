#!/usr/bin/env bash
# tests/tsan_check.sh - run the server built with ThreadSanitizer (make tsan) through
# simultaneous registrations, duplicate races, an abrupt disconnect and a shutdown.
# ThreadSanitizer reports any data race in the server; the result must be 0 warnings.
set -u
cd "$(dirname "$0")/.."
make -s tsan race_test client || exit 1
LOG=tests/build/tsan_server.log
PORT=9130
# setarch -R: some kernels randomise addresses more than TSan supports.
setarch "$(uname -m)" -R tests/build/server_tsan -p $PORT -d 10 > "$LOG" 2>&1 &
SERVER=$!
for _ in $(seq 100); do grep -q 'listening on port' "$LOG" 2>/dev/null && break; sleep 0.05; done
./race_test -p $PORT -e 103 -n 12 | tail -1
./race_test -p $PORT -e 102 -n 8 -s 2 | tail -1
./race_test -p $PORT -e 101 -n 6 -S -s 9 | tail -1
(printf 'S1011\n1\n'; sleep 20) | ./client 127.0.0.1 $PORT > /dev/null 2>&1 &
VICTIM=$!
sleep 0.5
kill -KILL $VICTIM; wait $VICTIM 2>/dev/null        # abrupt disconnect
(printf 'S1012\n'; sleep 20) | ./client 127.0.0.1 $PORT > /dev/null 2>&1 &
sleep 0.5
kill -INT $SERVER                                   # shutdown with a client connected
wait $SERVER
pkill -f '^sleep 20$' 2>/dev/null
warnings=$(grep -c 'WARNING: ThreadSanitizer' "$LOG")
echo "Server log: $(grep -c 'connected from' "$LOG") connections, $(grep -c 'REGISTER' "$LOG") registration attempts"
grep 'Server stopped' "$LOG"
echo "ThreadSanitizer warnings: $warnings"
[ "$warnings" -eq 0 ]
