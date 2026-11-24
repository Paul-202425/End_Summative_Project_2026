# Project 1 - builds use exactly the commands given in the brief.
CC = gcc

.PHONY: all evidence clean

all: program program_debug

# Release build: no debug info, then stripped of the symbol table.
program: program.c
	$(CC) -Wall -O0 -fno-inline -o program program.c
	strip program

# Debug build used for the GDB investigation (Part D).
program_debug: program.c
	$(CC) -Wall -O0 -g -fno-inline -o program_debug program.c

# Re-runs every readelf/objdump/strace/gdb command and saves the output in evidence/.
evidence: program program_debug
	./collect_evidence.sh

clean:
	rm -f program program_debug
