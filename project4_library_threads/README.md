# Project 4 – Multithreaded Library Book Reservation System in C

A producer–consumer simulation with POSIX threads. A **student** thread submits 15 book reservations into a shared queue that holds at most 5. A **library staff** thread takes them out, processes them, and approves or rejects each one. A **monitor** thread prints the statistics every 4 seconds. All shared data is protected by a `pthread_mutex_t`, and the threads coordinate with `pthread_cond_t` condition variables.

| File | Purpose |
|---|---|
| `library_reservation.c` | The program (deliverable 1), documented in its header comment and throughout |
| `Makefile` | `make`, `make run`, `make fast`, `make stress`, `make tsan` |
| `evidence/sample_output.txt` | Complete terminal output of a real-time run (deliverable 2) |
| `tests/stress_test.sh`, `tests/check_log.awk` | 300 fast runs, each checked line by line |
| `tests/tsan_check.sh` | ThreadSanitizer data-race check |
| `evidence/stress_test.txt`, `evidence/tsan_check.txt` | Results of the two checks |

## Build

```bash
cd project4_library_threads
make
```
This runs `gcc -Wall -Wextra -O2 -pthread -o library_reservation library_reservation.c` (no warnings, also with `-Wpedantic`). It requires Linux (or another POSIX system) with GCC and POSIX threads. Tested on Ubuntu 26.04.1 with GCC 15.2.

## Run

```bash
./library_reservation                 # real timing: about 46 seconds
./library_reservation --speed 20      # 20 times faster, for quick testing (times shown are still simulated seconds)
./library_reservation --seed 7        # a different sequence of book IDs
```

**Input.** No input is needed. The settings follow the brief and are constants at the top of the source:

| Setting | Value |
|---|---|
| Queue capacity | 5 requests (circular buffer) |
| Reservations | 15, with IDs 1, 2, …, 15 |
| Student: time to submit one request | 1 s |
| Staff: time to process one request | 3 s |
| Monitor interval | 4 s |
| Book IDs | 100–199, from a seeded generator (`rand_r`, default seed 2026), so every run with the same seed is identical |
| Availability rule | even book ID → available → **APPROVED**; odd → unavailable → **REJECTED** |

`--speed` and `--seed` exist only for testing. With no options the program uses the brief's exact timings.

## Expected output

Excerpts of `evidence/sample_output.txt` (default seed, real timing). Every line shows the simulated time and the thread that printed it.

**Start: the staff waits on an empty queue, the student submits, the staff takes the request at once:**
```
[  0.00s] MAIN     Starting the student (producer), staff (consumer) and monitor threads
[  0.00s] STUDENT  Preparing reservation #1 for book 167 (takes 1 s)
[  0.00s] STAFF    Queue EMPTY: waiting for reservation requests
[  1.00s] STUDENT  Submitted reservation #1 (book 167)   queue [#1] 1/5
[  1.00s] STAFF    Took reservation #1 (book 167) for processing   queue [] 0/5
```

**A monitor report** (`head`/`tail` are the circular buffer's indexes, which wrap around):
```
[  8.00s] MONITOR  ------------- Report 2 -------------
                   Total reservations submitted : 7
                   Total reservations processed : 2
                   Approved reservations        : 0
                   Rejected reservations        : 2
                   Current queue size           : 4/5 [#4 #5 #6 #7] (head=3 tail=2)
                   Being processed              : #3
```

**The queue fills up and the student waits; the staff frees a slot and the student continues:**
```
[  8.00s] STUDENT  Submitted reservation #8 (book 133)   queue [#4 #5 #6 #7 #8] 5/5
[  9.00s] STUDENT  Queue FULL [#4 #5 #6 #7 #8] 5/5: reservation #9 waits for a free slot
[ 10.00s] STAFF    Reservation #3 REJECTED: book 125 is unavailable (odd ID)
[ 10.00s] STAFF    Took reservation #4 (book 120) for processing   queue [#5 #6 #7 #8] 4/5
[ 10.00s] STUDENT  Submitted reservation #9 (book 117)   queue [#5 #6 #7 #8 #9] 5/5
```

**Approval and rejection:**
```
[  4.00s] STAFF    Reservation #1 REJECTED: book 167 is unavailable (odd ID)
[ 13.00s] STAFF    Reservation #4 APPROVED: book 120 is available (even ID)
```

**Termination and final summary:**
```
[ 46.00s] STAFF    Reservation #15 APPROVED: book 164 is available (even ID)
[ 46.01s] STAFF    Queue empty and no more requests coming; staff thread ends
[ 46.01s] MONITOR  ------------- Final report -------------
                   Total reservations submitted : 15
                   Total reservations processed : 15
                   Approved reservations        : 6
                   Rejected reservations        : 9
                   Current queue size           : 0/5 [] (head=0 tail=0)
                   Being processed              : none
[ 46.01s] MONITOR  All reservations processed; monitor thread ends
[ 46.01s] MAIN     All three threads have ended

==================== Reservation summary ====================
  ID   Book   Outcome    Submitted   Taken by staff   Finished   Waited in queue
  #1   167    REJECTED      1.00s          1.00s        4.00s         0.00s
  #2   127    REJECTED      2.00s          4.00s        7.00s         2.00s
  ...
  #15  164    APPROVED     28.00s         43.00s       46.00s        15.00s

  Reservations submitted / processed : 15 / 15
  Approved / rejected                : 6 / 9
  Times the student found queue full : 7
  Largest queue size reached         : 5 (capacity 5)
  Average time waiting in the queue  : 10.73 s
  Total running time                 : 46.01 s
  Consistency checks                 : all passed
  Mutexes and condition variables destroyed. Program finished.
```
The exit status is 0. There are 11 periodic monitor reports (at 4, 8, …, 44 s) and a final report.

**Why the timeline looks like this.** The student adds one request per second, but the staff removes one only every 3 seconds, so the queue grows by about two requests every three seconds. It is full at 8 s. From 9 s on the student finds it full before every new request (7 times) and is woken each time the staff takes a request (at 10, 13, 16, … s). So after the start the producer runs at the consumer's pace. The last request is submitted at 28 s and processed at 43–46 s: 15 requests × 3 s + the first second ≈ 46 s.

## How it works

### Shared data and the mutex
All shared data (the queue, the counters submitted/processed/approved/rejected, the "being processed" ID and the per-reservation records) is protected by **one mutex, `library_lock`**. Each thread locks it before touching that data and unlocks it straight afterwards. A single lock means the monitor always reads one consistent state: submitted = processed + queued + being processed. Separate locks for the queue and the counters could let it see a request in neither place.

### The circular buffer
`ReservationQueue` is an array of 5 slots with `head` (oldest request), `tail` (next free slot) and `count`. `queue_push` writes at `tail` and `queue_pop` reads at `head`. Both indexes advance with `(index + 1) % 5`, so slots are reused without shifting any data (O(1) per operation, no allocation). `count` tells a full queue (5) from an empty one (0), which `head == tail` alone cannot.

### Condition variables and the full/empty cases
| Condition variable | Who waits, and when | Who signals |
|---|---|---|
| `not_full` | the student, while `count == 5` | the staff, after each `queue_pop` |
| `not_empty` | the staff, while `count == 0` and the student is not finished | the student, after each `queue_push`, plus a broadcast when it has finished |
| `monitor_wakeup` | the monitor, with a 4 s timeout (`pthread_cond_timedwait` on `CLOCK_MONOTONIC`) | the staff, when all work is done |

```c
pthread_mutex_lock(&library_lock);
while (queue.count == QUEUE_CAPACITY)              /* full: wait for a free slot */
    pthread_cond_wait(&not_full, &library_lock);   /* unlocks while asleep, relocks on wake-up */
queue_push(&queue, request);
pthread_cond_signal(&not_empty);                   /* wake the staff if it waits */
pthread_mutex_unlock(&library_lock);
```
`pthread_cond_wait` releases the mutex while the thread sleeps and takes it back before returning. Each wait is in a `while` loop that re-checks the condition, so a spurious wake-up can never make the student add to a full queue or the staff remove from an empty one. The 1-second submit and 3-second processing delays happen **outside** the lock, so the other threads never wait behind them.

### Approval and rejection
After its 3 seconds of processing, the staff checks `book_id % 2 == 0`. An even ID means the book is available: `total_approved++` and the record is marked APPROVED. An odd ID is REJECTED. Both cases update `total_processed` under the mutex.

### The monitor
The monitor sleeps on `monitor_wakeup` with a deadline. Its reports are scheduled at 4, 8, 12, … s from the start, so there is no drift. While it waits, the mutex is released. When it wakes, it holds `library_lock` just long enough to read the counters and print the six values (well under a millisecond). The values in a report therefore all belong to the same moment and match the log lines around them. The monitor only reads shared data and never changes it.

### Thread-safe logging
`log_msg()` prints each line under a second mutex, `log_lock`, with a timestamp and the thread name, and flushes it at once, so lines from different threads never mix. Locks are always taken in the order `library_lock` → `log_lock`, never the reverse, so they cannot deadlock.

### Termination
1. After its 15th request the student sets `producer_done` and **broadcasts** `not_empty`, so a sleeping staff thread wakes up and sees it.
2. The staff leaves its loop only when the queue is empty **and** `producer_done` is set. Nothing can be lost or left in the queue. It then sets `consumer_done` and signals `monitor_wakeup`.
3. The monitor wakes immediately, without sleeping out its interval, prints the final report and returns.
4. Each thread ends with `pthread_exit`. `main` waits for all three with `pthread_join`, prints the summary, checks the totals (15 submitted, 15 processed, approved = number of even book IDs, queue empty, peak ≤ 5), then destroys both mutexes and all three condition variables. Every pthread call's return value is checked.

## Testing

```bash
make stress   # 100 runs x 3 builds at --speed 500, every run checked line by line
make tsan     # ThreadSanitizer build, 20 runs
```

- **`tests/check_log.awk`** reads a run's complete output and checks it independently of the program's own checks:
  - every queue size printed is between 0 and the capacity;
  - requests are taken in FIFO order;
  - every reservation is submitted exactly once and processed exactly once;
  - every approval has an even book ID and every rejection an odd one.

  I checked the checker itself with three doctored logs (a queue of 6/5, an odd book approved, a request taken twice), and it flagged each one.
- **`tests/stress_test.sh`** runs three builds, each 100 times with seeds 1–100:
  - the brief's settings;
  - a staff faster than the student, so it waits on an empty queue again and again;
  - a one-slot queue, so the student waits on a full queue almost every time.

  Result: `300/300 runs passed` (`evidence/stress_test.txt`).
- **ThreadSanitizer** (`-fsanitize=thread`) instruments every memory access and reports two threads touching the same data without synchronisation. Result: `20 runs, 0 with warnings or errors` (`evidence/tsan_check.txt`). As a control, I moved `total_processed++` outside the lock in a scratch copy. TSan then reported `WARNING: ThreadSanitizer: data race` between `staff_thread` and the monitor's `print_report` at once, so the clean result is meaningful.
