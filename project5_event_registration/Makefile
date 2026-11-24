# Project 5 - concurrent TCP event registration system
#   make               build server, client and the race_test tool
#   make test          quick automated check (13 checks, writes only to tests/build/)
#   make demo          run every test scenario and save the logs in evidence/
#   make server_unsafe the server WITHOUT event locks (race demonstration only)
#   make tsan          ThreadSanitizer build of the server: tests/build/server_tsan

CC     = gcc
CFLAGS = -Wall -Wextra -O2 -pthread

.PHONY: all test demo tsan clean

all: server client race_test

server: server.c protocol.c protocol.h
	$(CC) $(CFLAGS) -o $@ server.c protocol.c

client: client.c protocol.c protocol.h
	$(CC) $(CFLAGS) -o $@ client.c protocol.c

race_test: tests/race_test.c protocol.c protocol.h
	$(CC) $(CFLAGS) -I. -o $@ tests/race_test.c protocol.c

server_unsafe: server.c protocol.c protocol.h
	$(CC) $(CFLAGS) -DUNSAFE_NO_LOCK -o $@ server.c protocol.c

test: all
	./tests/smoke_test.sh

demo: all server_unsafe
	./run_demo.sh

tsan: server.c protocol.c protocol.h
	mkdir -p tests/build
	$(CC) -Wall -Wextra -O1 -g -pthread -fsanitize=thread -o tests/build/server_tsan server.c protocol.c

clean:
	rm -f server client race_test server_unsafe tests/build/*
