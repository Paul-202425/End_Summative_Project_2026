#!/usr/bin/env bash
# collect_evidence.sh - rebuild the programs and regenerate every command
# output quoted in REPORT.md. Each file in evidence/ starts with the command
# that produced it.
#
# Usage:  ./collect_evidence.sh        (or: make evidence)
#
# Commands that must see a real terminal (strace ./program and the gdb
# session) are run inside a pseudo-terminal with `script`, so the program's
# stdout is line-buffered exactly as it is when typed by hand.

set -euo pipefail
cd "$(dirname "$0")"
OUT=evidence
rm -rf "$OUT"
mkdir -p "$OUT"

# run FILE CMD... : append "$ CMD" and its output (stdout+stderr) to evidence/FILE
run() {
    local file="$OUT/$1"; shift
    { printf '$ %s\n' "$*"; bash -c "$*" 2>&1 || true; echo; } >> "$file"
}

# tty_run FILE CMD : same as run, but CMD runs inside a pseudo-terminal
tty_run() {
    local file="$OUT/$1"; shift
    { printf '$ %s\n' "$*"; script -q -c "$*" /dev/null 2>&1 | tr -d '\r' || true; echo; } >> "$file"
}

echo "[1/14] environment"
run 00_environment.txt "grep PRETTY_NAME /etc/os-release"
run 00_environment.txt "uname -srmo"
run 00_environment.txt "gcc --version | head -1"
run 00_environment.txt "ld --version | head -1"
run 00_environment.txt "gdb --version | head -1"
run 00_environment.txt "strace -V | head -1"

echo "[2/14] build"
run 01_build.txt "make clean"
run 01_build.txt "make all"
run 01_build.txt "file program program_debug"
run 01_build.txt "ls -l program program_debug"

echo "[3/14] program output"
run 02_program_output.txt "./program; echo \"exit status: \$?\""

echo "[4/14] ELF header"
run 03_elf_header.txt "readelf -h program"

echo "[5/14] section headers"
run 04_section_headers.txt "readelf -S -W program"

echo "[6/14] program headers"
run 05_program_headers.txt "readelf -l -W program"

echo "[7/14] dynamic linking"
run 06_dynamic_linking.txt "readelf -d program"
run 06_dynamic_linking.txt "readelf -r -W program"
run 06_dynamic_linking.txt "readelf --dyn-syms -W program"
run 06_dynamic_linking.txt "ldd program"
run 06_dynamic_linking.txt "objdump -s -j .got program"
# Control experiment: the same source linked statically, to contrast with the dynamic build.
run 06_dynamic_linking.txt "gcc -Wall -O0 -fno-inline -static -o $OUT/.program_static program.c && strip $OUT/.program_static && file $OUT/.program_static && ls -l $OUT/.program_static && (readelf -l -W $OUT/.program_static | grep -c INTERP || true) && readelf -d $OUT/.program_static; rm -f $OUT/.program_static"

echo "[8/14] disassembly"
run 07_disassembly_intel.txt "objdump -d -M intel --no-show-raw-insn program"

echo "[9/14] .data / .rodata contents"
run 08_data_rodata_contents.txt "objdump -h program"
run 08_data_rodata_contents.txt "objdump -s -j .data -j .rodata program"

echo "[10/14] symbols: stripped vs debug build"
run 09_symbols_stripped_vs_debug.txt "nm program"
run 09_symbols_stripped_vs_debug.txt "nm -n program_debug | grep -E ' (T|t|D|B|b|r) '"
run 09_symbols_stripped_vs_debug.txt "objcopy -O binary --only-section=.text program $OUT/.text_a && objcopy -O binary --only-section=.text program_debug $OUT/.text_b && cmp $OUT/.text_a $OUT/.text_b && echo 'the .text sections of program and program_debug are byte-for-byte identical'; rm -f $OUT/.text_a $OUT/.text_b"

echo "[11/14] strace (stdout is a terminal)"
tty_run 10_strace_terminal.txt "strace ./program"

echo "[12/14] strace (stdout is a pipe)"
run 11_strace_pipe.txt "strace -o $OUT/.pipe_trace ./program | cat > /dev/null; cat $OUT/.pipe_trace; rm -f $OUT/.pipe_trace"

echo "[13/14] strace summary and per-syscall stack traces"
tty_run 12_strace_summary.txt "strace -c ./program"
tty_run 13_strace_stack_traces.txt "strace -k -e trace=brk,getrandom,fstat,write,exit_group ./program"
run 13_strace_stack_traces.txt "strace -k -e trace=write,exit_group -o $OUT/.k_pipe ./program | cat > /dev/null; cat $OUT/.k_pipe; rm -f $OUT/.k_pipe"

echo "[14/14] gdb session"
tty_run 14_gdb_session.txt "gdb -q -batch -x gdb_commands.gdb ./program_debug"

echo "Done. Evidence written to $OUT/:"
ls -1 "$OUT"
