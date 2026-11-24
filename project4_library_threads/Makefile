# Project 4 - multithreaded library book reservation system
#   make            build ./library_reservation
#   make run        run with the real timings (about 46 s)
#   make fast       run 20 times faster (testing only)
#   make tsan       build with ThreadSanitizer and run 20 fast runs (race detection)
#   make stress     100 fast runs with different seeds; every run must pass its checks

CC     = gcc
CFLAGS = -Wall -Wextra -O2 -pthread

.PHONY: all run fast tsan stress clean

all: library_reservation

library_reservation: library_reservation.c
	$(CC) $(CFLAGS) -o $@ $<

run: library_reservation
	./library_reservation

fast: library_reservation
	./library_reservation --speed 20

library_reservation_tsan: library_reservation.c
	$(CC) -Wall -Wextra -O1 -g -pthread -fsanitize=thread -o $@ $<

tsan: library_reservation_tsan
	./tests/tsan_check.sh

stress: library_reservation
	./tests/stress_test.sh

clean:
	rm -f library_reservation library_reservation_tsan
