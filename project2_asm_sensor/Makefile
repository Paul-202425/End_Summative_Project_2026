# Project 2 - NASM x86-64 sensor data validation
#   make            assemble and link ./sensor_stats
#   make run        run it on sensor_readings.txt
#   make verbose    same, listing how every record was classified
#   make test       run the test suite (expected outputs + error cases + small buffers)
#   make fuzz       compare with a Python reference model on random files

NASM      = nasm
NASMFLAGS = -f elf64 -g -F dwarf
LD        = ld

.PHONY: all run verbose test fuzz clean

all: sensor_stats

sensor_stats: sensor_stats.o
	$(LD) -o $@ $<

sensor_stats.o: sensor_stats.asm
	$(NASM) $(NASMFLAGS) -o $@ $<

run: sensor_stats
	./sensor_stats

verbose: sensor_stats
	./sensor_stats -v

test: sensor_stats
	./tests/run_tests.sh

fuzz: sensor_stats
	python3 -I tests/fuzz_test.py

clean:
	rm -f sensor_stats sensor_stats.o tests/build/*
