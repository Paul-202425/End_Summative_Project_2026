#!/usr/bin/env bash
# run_demo.sh - Part D: every test scenario, run against real server processes.
#
#   make demo            (or ./run_demo.sh after make && make server_unsafe)
#
# Writes evidence/demo_transcript.txt: for each scenario the client output and
# the server log lines it produced. The full log of every server run is kept
# as evidence/server_*.log. Ports 9101-9140 must be free.
set -u
cd "$(dirname "$0")"
[ -x server ] && [ -x client ] && [ -x race_test ] && [ -x server_unsafe ] || { echo "run: make && make server_unsafe"; exit 1; }
mkdir -p evidence tests/build
OUT=evidence/demo_transcript.txt
rm -f evidence/server_*.log evidence/registrations.csv
: > "$OUT"

SERVER_PID=""
SERVER_LOG=""
MARK=0

say()      { printf '%s\n' "$*" | tee -a "$OUT"; }
heading()  { say ""; say "=================================================================="; say "$*"; say "=================================================================="; }

start_server() {          # start_server LOGNAME BINARY ARGS...
    SERVER_LOG="${LOG_DIR:-evidence}/server_$1.log"; shift
    "$@" > "$SERVER_LOG" 2>&1 &
    SERVER_PID=$!
    for _ in $(seq 100); do grep -q 'listening on port' "$SERVER_LOG" 2>/dev/null && break; sleep 0.05; done
    MARK=$(wc -l < "$SERVER_LOG")
    say "\$ $*        (server started, log: $SERVER_LOG)"
}

stop_server() {           # graceful shutdown with Ctrl+C (SIGINT)
    kill -INT "$SERVER_PID" 2>/dev/null
    for _ in $(seq 100); do kill -0 "$SERVER_PID" 2>/dev/null || break; sleep 0.05; done
}

server_lines() {          # server log lines written since the last call
    say "--- server log ---"
    tail -n +"$((MARK + 1))" "$SERVER_LOG" | tee -a "$OUT"
    MARK=$(wc -l < "$SERVER_LOG")
}

client_run() {            # client_run PORT "INPUT LINES" : one scripted client session
    say "\$ printf '$2' | ./client 127.0.0.1 $1"
    printf "$2" | ./client 127.0.0.1 "$1" 2>&1 | tee -a "$OUT"
    say "[client exit status ${PIPESTATUS[1]}]"
}

trap 'kill -INT $SERVER_PID 2>/dev/null' EXIT

heading "Server A: port 9101, registrations saved in evidence/registrations.csv"
start_server A ./server -p 9101 -f evidence/registrations.csv

heading "Scenarios 1-4 and 6: failed login, successful login, event list, registration, duplicate"
client_run 9101 'S9999\nS1001\n2\n101\n2\n101\n2\n999\n3\n4\n'
server_lines

heading "Scenario 5: registering for an event that is already full (102 has 4 places)"
say "Four students fill event 102 one after another:"
for id in S1002 S1003 S1004 S1005; do
    printf "$id\n2\n102\n4\n" | ./client 127.0.0.1 9101 | grep -E 'Registration (successful|rejected)' | sed "s/^/  $id: /" | tee -a "$OUT"
done
say "A fifth student tries to register for event 102:"
client_run 9101 'S1006\n2\n102\n4\n'
server_lines

heading "Scenario 7: five clients connected at the same time"
say "Five client processes log in, keep their connections open for 2 s, then register for event 103:"
pids=""
for id in S1007 S1008 S1009 S1010 S1011; do
    (printf "$id\n"; sleep 2; printf '2\n103\n4\n') | ./client 127.0.0.1 9101 > "tests/build/multi_$id.txt" 2>&1 &
    pids="$pids $!"
done
wait $pids
for id in S1007 S1008 S1009 S1010 S1011; do
    grep -E 'Registration (successful|rejected)|Goodbye' "tests/build/multi_$id.txt" | tr '\n' ' ' | sed "s/^/  $id: /" | tee -a "$OUT"; say ""
done
server_lines
say "Largest number of clients connected at once in this run: $(grep -o 'Connected clients ([0-9]*)' "$SERVER_LOG" | grep -o '[0-9]*' | sort -n | tail -1)"

heading "Scenario 9: a client disconnects unexpectedly (killed with SIGKILL, no QUIT)"
say "S1012 logs in, registers for 101 and is then killed while connected:"
(printf 'S1012\n2\n101\n'; sleep 30) | ./client 127.0.0.1 9101 > tests/build/killed.txt 2>&1 &
victim=$!
sleep 1
kill -KILL "$victim"; wait "$victim" 2>/dev/null
sleep 0.3
say "\$ (printf 'S1012\\n2\\n101\\n'; sleep 30) | ./client 127.0.0.1 9101 &"
tee -a "$OUT" < tests/build/killed.txt
say ""
say "\$ kill -KILL <client pid>        (the client dies without sending QUIT)"
say "The server keeps serving other students, and S1012's registration is kept:"
client_run 9101 'S1001\n1\n4\n'
server_lines
pkill -f '^sleep 30$' 2>/dev/null

heading "Extra: commands sent before logging in are refused (raw TCP with nc)"
say "\$ printf 'LIST\\nREGISTER 101\\nMYEVENTS\\nHELLO\\nQUIT\\n' | nc 127.0.0.1 9101"
printf 'LIST\nREGISTER 101\nMYEVENTS\nHELLO\nQUIT\n' | nc 127.0.0.1 9101 | tee -a "$OUT"
server_lines

heading "Extra: three wrong student IDs end the session"
client_run 9101 'X1\nX2\nX3\n'
server_lines

heading "Extra: graceful server shutdown (Ctrl+C) with the final registration records"
stop_server
server_lines

heading "Extra: persistent storage - server A restarted with the same data file"
say "\$ cat evidence/registrations.csv"
tee -a "$OUT" < evidence/registrations.csv
start_server A_restart ./server -p 9101 -f evidence/registrations.csv
grep 'Loaded' "$SERVER_LOG" | tee -a "$OUT"
client_run 9101 'S1001\n3\n4\n'
server_lines
stop_server

heading "Scenario 8: simultaneous registrations never exceed the capacity"
start_server B ./server -p 9102 -d 30
say "-d 30 makes every registration pause 30 ms INSIDE the critical section, so the"
say "requests really overlap. 10 students send REGISTER 103 (capacity 6) at the same moment:"
say "\$ ./race_test -p 9102 -e 103 -n 10"
./race_test -p 9102 -e 103 -n 10 | tee -a "$OUT"
say ""
say "The SAME student from 5 sessions at once (S1004, event 101):"
say "\$ ./race_test -p 9102 -e 101 -n 5 -S -s 3"
./race_test -p 9102 -e 101 -n 5 -S -s 3 | tee -a "$OUT"
server_lines
stop_server

heading "Important case: two students try to take the LAST place at exactly the same time"
say "Each trial uses a fresh server: 3 students fill event 102 (capacity 4), then two"
say "students are released together by a barrier and both send REGISTER 102."
single=0
trials=20
for t in $(seq 1 $trials); do
    port=$((9110 + t))
    if [ "$t" -eq 1 ]; then LOG_DIR=evidence; else LOG_DIR=tests/build; fi
    start_server "last_place_$t" ./server -p "$port" -d 30 > /dev/null
    ./race_test -p "$port" -e 102 -n 3 -s 0 > /dev/null
    result=$(./race_test -p "$port" -e 102 -n 2 -s $(( (t % 6) + 4 )))
    winners=$(grep -c '201 REGISTERED' <<< "$result")
    final=$(grep -o 'now has [0-9]*/[0-9]*' <<< "$result")
    [ "$winners" -eq 1 ] && single=$((single + 1))
    if [ "$t" -eq 1 ]; then
        say "\$ ./race_test -p $port -e 102 -n 3 -s 0      (fill 3 of the 4 places)"
        say "\$ ./race_test -p $port -e 102 -n 2 -s 5      (two students race for the last place)"
        say "$result"
    fi
    printf '  trial %2d: %d of 2 students got the last place, event 102 %s\n' "$t" "$winners" "$final" | tee -a "$OUT"
    stop_server
done
LOG_DIR=evidence
say "Result: in $single of $trials trials exactly one student got the last place."

heading "Control experiment: the same server built WITHOUT the event locks (-DUNSAFE_NO_LOCK)"
start_server C ./server_unsafe -p 9103 -d 30
say "\$ ./race_test -p 9103 -e 103 -n 10"
./race_test -p 9103 -e 103 -n 10 | tee -a "$OUT"
server_lines
stop_server
say "Without mutual exclusion several threads pass the capacity check before any of them"
say "records its registration, so the event is over-booked. With the lock this never happens."

heading "Extra: idle timeout and shutdown notice (server D, idle timeout 3 s)"
start_server D ./server -p 9104 -t 3
say "A student logs in and then does nothing for 5 s:"
say "\$ (printf 'S1005\\n'; sleep 5) | ./client 127.0.0.1 9104"
(printf 'S1005\n'; sleep 5) | ./client 127.0.0.1 9104 2>&1 | tail -3 | tee -a "$OUT"
server_lines
say "Two students are connected when the server is stopped with Ctrl+C:"
(printf 'S1006\n'; sleep 10) | ./client 127.0.0.1 9104 > tests/build/shut1.txt 2>&1 & c1=$!
(printf 'S1007\n'; sleep 10) | ./client 127.0.0.1 9104 > tests/build/shut2.txt 2>&1 & c2=$!
sleep 1
say "\$ kill -INT <server pid>"
stop_server
wait $c1 $c2 2>/dev/null
for f in tests/build/shut1.txt tests/build/shut2.txt; do tail -2 "$f" | tee -a "$OUT"; done
server_lines
pkill -f '^sleep 10$' 2>/dev/null

trap - EXIT
say ""
say "Demo finished."
