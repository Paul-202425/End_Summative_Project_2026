# Project 5 – Concurrent TCP-Based University Event Registration System

A client–server application in C. Students connect to a central registration server over TCP, log in with their student ID, see the university events and register for them. The server serves many students at once (one POSIX thread per client) and protects every event's registration record with a mutex. An event can never be over-booked, a student can never register twice for the same event, and when two students race for the last place exactly one of them gets it.

| File | Purpose |
|---|---|
| `server.c` | The server: TCP sockets, connection management, authentication, events, registration, concurrency (deliverable 1) |
| `client.c` | The interactive client (deliverable 2) |
| `protocol.h`, `protocol.c` | The shared protocol: line framing, status codes, `send_all` / `read_line` |
| `tests/race_test.c` | Test tool: N clients that register at the same instant (pthread barrier) |
| `run_demo.sh` | Runs every Part D scenario against real server processes |
| `tests/smoke_test.sh` | Quick automated check, 13 checks (`make test`); writes only to `tests/build/` |
| `tests/tsan_check.sh` | ThreadSanitizer data-race check of the server |
| `evidence/demo_transcript.txt` | Client output plus server log for every scenario (deliverable 3) |
| `evidence/server_*.log` | The complete log of each server run in the demo |
| `evidence/registrations.csv` | Persistent registration file written by the demo |
| `Makefile` | `make`, `make test`, `make demo`, `make server_unsafe`, `make tsan` |

## Build

```bash
cd project5_event_registration
make                  # builds ./server, ./client and ./race_test
```
This compiles with `gcc -Wall -Wextra -O2 -pthread`, with no warnings. It needs Linux with GCC and POSIX threads (tested on Ubuntu 26.04.1, GCC 15.2). `make server_unsafe` builds a copy of the server **without** the event locks. It is used only to demonstrate the race the locks prevent.

## Run

Start the server in one terminal:
```bash
./server                       # port 8080
./server -p 9000 -t 120 -l server.log -f registrations.csv
```

| Option | Meaning (default) |
|---|---|
| `-p PORT` | TCP port (8080) |
| `-t SECONDS` | disconnect a client that sends nothing for this long (300) |
| `-l FILE` | also append the log to FILE |
| `-f FILE` | persistent storage: load registrations from FILE at start-up and append every new one |
| `-d MS` | testing only: pause MS milliseconds inside the registration critical section |

Stop the server with **Ctrl+C**. It tells every connected client `421 SERVER_SHUTDOWN`, waits for their threads to finish, prints the final registrations and exits.

Start one client per student, in other terminals:
```bash
./client                       # connects to 127.0.0.1:8080
./client 127.0.0.1 9000
```

## Input

**Registered student IDs** (the server's authentication list): `S1001` Amina, `S1002` Brian, `S1003` Chipo, `S1004` David, `S1005` Esi, `S1006` Farai, `S1007` Grace, `S1008` Hassan, `S1009` Imani, `S1010` Jabari, `S1011` Kemi, `S1012` Lindiwe. Any other ID is rejected. After 3 wrong IDs the server ends the connection.

**Events:**

| Event ID | Event name | Maximum capacity |
|---|---|---|
| 101 | AI Workshop | 5 |
| 102 | Cybersecurity Seminar | 4 |
| 103 | Research Conference | 6 |

**Client menu** (shown after login): `1` view events, `2` register for an event (then type the event ID), `3` my registrations, `4` exit.

## Expected output

A session with one wrong ID, a login, a registration, a duplicate attempt and an unknown event (from `evidence/demo_transcript.txt`):

```
Connected to the University Event Registration Server at 127.0.0.1:9101
Enter your student ID: S9999
Authentication failed: 'S9999' is not a registered student ID. 2 attempt(s) left.
Enter your student ID: S1001
Authentication successful. Welcome, Amina (S1001)!

Available university events:
  ID   Event                    Capacity  Registered  Places left  Status
  101  AI Workshop                     5           0            5  OPEN
  102  Cybersecurity Seminar           4           0            4  OPEN
  103  Research Conference             6           0            6  OPEN

Menu: 1) View events  2) Register for an event  3) My registrations  4) Exit
Choose an option [1-4]: 2
Enter the ID of the event to register for: 101
Registration successful: you have place 1 of 5 at 101 AI Workshop.
...
Enter the ID of the event to register for: 101
Registration rejected: you are already registered for 101 AI Workshop.
...
Enter the ID of the event to register for: 999
Registration rejected: there is no event with ID 999.
...
Choose an option [1-4]: 4
Registration session closed. Goodbye, S1001.
```

When an event is full:
```
Registration rejected: 102 Cybersecurity Seminar is full (4 of 4 places taken).
```

The server logs every step with a timestamp:
```
[09:12:05.691] Client #1 connected from 127.0.0.1:41090
[09:12:05.691] Connected clients (1): #1 (not logged in)
[09:12:05.692] Client #1: AUTH 'S9999' REJECTED, not a registered student (2 attempt(s) left)
[09:12:05.692] Client #1: AUTH S1001 accepted (Amina)
[09:12:05.692] Client #1: REGISTER S1001 -> 101 AI Workshop OK (place 1 of 5)
[09:12:05.692] Client #1: REGISTER S1001 -> 101 REJECTED (already registered)
[09:12:05.733] Client #1 (S1001) logged out (QUIT)
```
*(timestamps differ on every run)*

## Part D – testing and demonstration

```bash
make demo        # = make && make server_unsafe && ./run_demo.sh   (about 25 s)
```
`run_demo.sh` starts real server processes on ports 9101–9130, runs every scenario with scripted clients and `race_test`, and writes `evidence/demo_transcript.txt`. That file holds each scenario's client output followed by the server log lines it produced.

| # | Required scenario | What the demo shows (`evidence/demo_transcript.txt`) |
|---|---|---|
| 1 | Successful authentication | `Authentication successful. Welcome, Amina (S1001)!` |
| 2 | Unsuccessful authentication | `'S9999' is not a registered student ID. 2 attempt(s) left.`; three wrong IDs end the session (`403 TOO_MANY_ATTEMPTS`) |
| 3 | Available events displayed | the event table after every login and on menu option 1 |
| 4 | Successful registration | `Registration successful: you have place 1 of 5 at 101 AI Workshop.` |
| 5 | Registering for a full event | 4 students fill event 102, the 5th gets `102 Cybersecurity Seminar is full (4 of 4 places taken)` |
| 6 | Same student, same event twice | `you are already registered for 101 AI Workshop` |
| 7 | ≥ 5 simultaneous connections | 5 client processes stay connected together: server log `Connected clients (5): #7 S1007 #8 S1008 #9 S1009 #10 S1010 #11 S1011`. `race_test` holds 10 at once |
| 8 | Simultaneous registrations never exceed capacity | 10 students send `REGISTER 103` (capacity 6) at the same instant: `6 registered, 4 rejected as full` → `Event 103 now has 6/6 registered: capacity respected` |
| 9 | Unexpected client disconnection | a client is killed with `SIGKILL`; server: `Client #12 (S1012) disconnected UNEXPECTEDLY (connection closed without QUIT)`. The server carries on, and S1012's registration is kept |

**The "last place" case.** Event 102 is filled to 3/4, then two students released by a barrier send `REGISTER 102` at exactly the same moment. Exactly one gets `201 REGISTERED 102 4 4` and the other gets `410 FULL 102 4 4`. The demo repeats this on a fresh server 20 times: `Result: in 20 of 20 trials exactly one student got the last place.`

**Same student, several sessions at once.** One student (S1004) sends `REGISTER 101` from 5 connections simultaneously: `1 registered, 0 rejected as full, 4 rejected as duplicate`.

**The lock really is what makes this work (control experiment).** With `-d 30` every registration pauses 30 ms inside the critical section. The real server's log shows the six successful registrations **one after another, 30 ms apart**:
```
[09:12:38.748] Client #3: REGISTER S1007 -> 103 Research Conference OK (place 1 of 6)
[09:12:38.779] Client #10: REGISTER S1005 -> 103 Research Conference OK (place 2 of 6)
[09:12:38.809] Client #1: REGISTER S1001 -> 103 Research Conference OK (place 3 of 6)
...
[09:12:38.900] Client #2: REGISTER S1002 -> 103 Research Conference OK (place 6 of 6)
```
The same race against `server_unsafe` (locks removed) lets all ten threads into the critical section at once (all ten within about one millisecond, `09:12:42.584`–`.585`):
```
Result: 10 registered, 0 rejected as full, 0 rejected as duplicate, 0 other
Event 103 now has 7/6 registered: capacity EXCEEDED (over-registration!)
```
Both classic race failures appear here. **Over-registration**: 10 students were told they were registered for 6 places. **Lost updates**: several students received the same place number (three were told "place 2"), and the counter reached only 7 because concurrent `registered++` operations overwrote each other. The exact numbers change from run to run, because the outcome of an unsynchronised race is unpredictable.

**Other behaviour shown in the demo:**
- Commands sent before logging in are refused: `403 NOT_AUTHENTICATED log in first with AUTH <student_id>`, checked with a raw `nc` session.
- An idle client is disconnected after the `-t` timeout (`408`). The client prints `The server closed the session because it was idle for too long.`
- On Ctrl+C both connected clients print `The server is shutting down. Your registrations are saved.`, and the server prints the final records.
- Persistent storage: after a restart with the same `-f` file the server logs `Loaded 11 saved registration(s)`, and the student's registrations are still there.

**ThreadSanitizer.** `./tests/tsan_check.sh` builds the server with `-fsanitize=thread` and runs simultaneous registrations, duplicate races, an abrupt disconnect and a shutdown (31 connections). Result: `ThreadSanitizer warnings: 0` (`evidence/tsan_check.txt`).

## How it works

### TCP communication and the protocol
The server creates a socket (`socket(AF_INET, SOCK_STREAM)`), sets `SO_REUSEADDR`, then calls `bind` on the port, `listen` and, in a loop, `accept`. The client resolves the host with `getaddrinfo` and calls `connect`. TCP is a byte stream, so one `recv()` can return half a message or two messages at once. Both sides therefore exchange **text lines ending in `\n`**. `read_line()` (in `protocol.c`) buffers incoming bytes and always returns exactly one complete line. Every server reply starts with a status code, so the client can act on it:

| Client sends | Server replies |
|---|---|
| (on connect) | `220 WELCOME …`, or `503 SERVER_BUSY` when 32 clients are already connected |
| `AUTH S1001` | `200 AUTH_OK S1001 Amina` · `401 AUTH_FAILED <attempts left> …` · `403 TOO_MANY_ATTEMPTS` |
| `LIST` | `210 EVENTS 3`, then one line per event: `101\|AI Workshop\|5\|2` |
| `REGISTER 101` | `201 REGISTERED 101 3 5 AI Workshop` · `409 DUPLICATE 101 …` · `410 FULL 102 4 4 …` · `404 NO_SUCH_EVENT 999` · `400 BAD_REQUEST …` |
| `MYEVENTS` | `211 MYEVENTS <n>`, then `<id>\|<name>` lines |
| `QUIT` | `221 BYE S1001`, then the server closes the connection |
| anything before `AUTH` | `403 NOT_AUTHENTICATED …` |
| (sent by the server itself) | `408 TIMEOUT` (idle) · `421 SERVER_SHUTDOWN` |

`send_all()` loops until every byte has been sent, because `send()` may write fewer bytes than asked.

### Student authentication
The server keeps the list of registered student IDs. `AUTH <id>` is compared with it (case-insensitively). On success, the ID is stored in the client's session and in the shared table of connected clients. Until then, `LIST`, `REGISTER` and `MYEVENTS` are refused with `403`. After 3 wrong IDs the server replies `403 TOO_MANY_ATTEMPTS` and closes the connection.

### Concurrency approach: one thread per client
The main thread only accepts connections. It waits in `poll()` with a 500 ms timeout so it can notice a shutdown request. For each new client it reserves a slot in the client table and starts a **detached POSIX thread** (`client_thread`), which runs that client's whole session. A slow, idle or crashed client therefore never holds up anyone else. Up to 32 clients are served at once; the 33rd is told `503 SERVER_BUSY`. A thread per client is simple and fits this workload: a few dozen clients, each mostly waiting for the student to type.

### Shared resources and how they are protected

| Shared data | Protected by | Why |
|---|---|---|
| each event's `registered` count and attendee list | **that event's own mutex** (`events[i].lock`) | registrations for different events do not block each other |
| the connected-clients table | `clients_lock` | connect, login and disconnect change it from different threads |
| the registrations file | `data_lock` | appends from different threads must not mix |
| the log | `log_lock` | each log line is written whole |

Locks are always taken in the same order: event → data → log, and clients → log. No thread waits for one lock while holding a lock that comes later in that order, so deadlock is impossible.

### Event capacity and duplicate registrations
`register_student()` performs the whole **check-then-act** sequence inside one critical section:
```c
pthread_mutex_lock(&ev->lock);
if (student already in ev->attendees)      -> 409 DUPLICATE
else if (ev->registered >= ev->capacity)   -> 410 FULL
else { add student; ev->registered++; }    -> 201 REGISTERED (place = new count)
pthread_mutex_unlock(&ev->lock);
```
Because the test and the update happen while the event's mutex is held, no other thread can register for that event in between. When two students want the last place, whichever thread locks the mutex first takes the place. The second thread then finds `registered == capacity` and is refused. Duplicates are prevented the same way, even when one student is logged in from several sessions at once: the duplicate check and the insert are atomic. `LIST` and `MYEVENTS` also read the counts under the lock, so they never see a half-finished update.

### Unexpected disconnections and timeouts
- `read_line()` returns `LINE_EOF` when `recv()` returns 0 (the client closed without `QUIT`, or its process died) and `LINE_ERROR` on `ECONNRESET`. The thread logs "disconnected UNEXPECTEDLY", closes the socket, frees its slot under `clients_lock` and exits. Registrations already made stay valid.
- `SIGPIPE` is ignored and every `send()` uses `MSG_NOSIGNAL`. Writing to a client that has vanished returns an error instead of killing the whole server.
- Each client socket has `SO_RCVTIMEO` set to the idle timeout. When it expires, the server sends `408 TIMEOUT` and closes the session.
- The client waits on the keyboard **and** the socket with `poll()`. It notices a shutdown, a timeout or a broken connection straight away, prints a clear message and exits, instead of hanging.

### Graceful server shutdown
The `SIGINT`/`SIGTERM` handler only sets an atomic flag, which is safe in a signal handler. The main loop sees the flag, stops accepting connections and sends `421 SERVER_SHUTDOWN` to every connected client. It calls `shutdown()` on their sockets to wake their threads, waits on a condition variable until all client threads have ended, prints the final registrations and destroys the mutexes.

### Additional improvements
- A structured protocol with status codes.
- Timestamped server-side logging (`-l`).
- An idle-timeout disconnect (`-t`).
- Graceful shutdown.
- Persistent registration storage (`-f`).
- A list of connected clients, logged on every change.
- A client that reacts to server events while waiting for input.
- `race_test`, ThreadSanitizer checks and an unlocked control build, which together prove the synchronisation works.
