#!/usr/bin/env bash
# run_demo.sh - execution evidence for Project 2. Prints each command and its
# output like a terminal session; collect it with:
#     ./run_demo.sh | tee evidence/demo_transcript.txt
# `cat -A` shows a line feed as '$' and a carriage return as '^M'.
cd "$(dirname "$0")"

show() {            # show "command": print it, run it, print its exit status
    printf '\n$ %s\n' "$1"
    bash -c "$1"
    printf '[exit status %d]\n' $?
}
section() { printf '\n==================== %s ====================\n' "$1"; }

section "Build (NASM, x86-64 Linux)"
show "nasm -v"
show "nasm -f elf64 -g -F dwarf -o sensor_stats.o sensor_stats.asm && ld -o sensor_stats sensor_stats.o"
show "file sensor_stats"

section "1. Example from the brief"
show "cat -A tests/brief_example.txt"
show "./sensor_stats tests/brief_example.txt"
echo "(The valid values are 25, 30, 18 and 42, so the correct sum is 115 and the maximum is 42.)"

section "2. sensor_readings.txt: valid, invalid and empty records"
show "cat -A sensor_readings.txt"
show "./sensor_stats"
show "./sensor_stats -v"

section "3. Windows (CRLF) line endings, including an empty CRLF line"
show "cat -A tests/crlf_endings.txt"
show "./sensor_stats -v tests/crlf_endings.txt"
show "cat -A tests/mixed_endings.txt; echo"
show "./sensor_stats -v tests/mixed_endings.txt"

section "4. Empty records and files with no valid measurement"
show "cat -A tests/only_blank_lines.txt"
show "./sensor_stats -v tests/only_blank_lines.txt"
show "wc -c tests/empty_file.txt"
show "./sensor_stats tests/empty_file.txt"
show "cat -A tests/no_valid.txt"
show "./sensor_stats -v tests/no_valid.txt"

section "5. Last line without a newline, and boundary values"
show "od -c tests/no_trailing_newline.txt"
show "./sensor_stats -v tests/no_trailing_newline.txt"
show "./sensor_stats -v tests/boundaries.txt"

section "6. File errors"
show "./sensor_stats missing_file.txt"
show "./sensor_stats tests"
mkdir -p tests/build
show "cp tests/brief_example.txt tests/build/no_permission.txt && chmod 000 tests/build/no_permission.txt && ./sensor_stats tests/build/no_permission.txt; rc=\$?; rm -f tests/build/no_permission.txt; exit \$rc"
show "./sensor_stats -x"

section "7. Large input: 1,000,000 records processed through a 4096-byte buffer"
mkdir -p tests/build
python3 -I -c "
import random
r = random.Random(7)
with open('tests/build/big_input.txt', 'w') as f:
    for i in range(1000000):
        x = r.random()
        f.write(str(r.randint(0, 100)) if x < 0.8 else (str(r.randint(101, 999)) if x < 0.9 else ('' if x < 0.95 else 'ERR')))
        f.write('\n')
"
show "ls -l tests/build/big_input.txt"
show "time ./sensor_stats tests/build/big_input.txt"
show "python3 -I tests/reference.py tests/build/big_input.txt | md5sum; ./sensor_stats tests/build/big_input.txt | md5sum"
show "strace -c ./sensor_stats tests/build/big_input.txt > /dev/null"

section "8. The only system calls the program makes"
show "strace ./sensor_stats tests/brief_example.txt > /dev/null"
