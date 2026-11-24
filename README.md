# End-of-Module Summative Project 2026

**Author:** Paul Masamvu, African Leadership University  
**Environment:** Ubuntu 26.04.1 LTS, Linux 7.0.0 x86-64 · GCC 15.2.0 · NASM 3.01 · GNU binutils 2.46 (ld, readelf, objdump) · GDB 17.1 · strace 6.19 · Python 3.14.4 + setuptools 78.1.1

Five projects about how programs meet the machine and the operating system:
- **ELF reverse engineering:** a C program compiled, stripped and taken apart with `readelf`, `objdump`, `strace` and `gdb`.
- **x86-64 assembly:** file processing using only Linux system calls.
- **A Python C extension:** native data processing called from Python.
- **POSIX threads:** a producer–consumer system with mutexes and condition variables.
- **A concurrent TCP client–server system.**

Every output, trace and timing in this repository was produced by running the code here. Each project folder has its own README with full details, and an `evidence/` folder with the raw outputs.

## Quick map

| # | Project | Folder | Main deliverables | Evidence |
|---|---|---|---|---|
| 1 | Investigating and Reverse Engineering an ELF Executable | [`project1_elf_bank/`](project1_elf_bank/) | `program.c`, `program` (stripped), `program_debug`, [`REPORT.md`](project1_elf_bank/REPORT.md) / `REPORT.pdf` | `evidence/00`–`14_*.txt` (readelf, objdump, strace, gdb) |
| 2 | Assembly-Based Sensor Data Validation and Analysis | [`project2_asm_sensor/`](project2_asm_sensor/) | `sensor_stats.asm`, `Makefile`, `sensor_readings.txt` | `evidence/demo_transcript.txt`, `test_results.txt`, `fuzz_results.txt` |
| 3 | Python C Extension for IoT Sensor Data Filtering and Analysis | [`project3_c_extension/`](project3_c_extension/) | `sensor_processor.c`, `setup.py`, `test_sensor_processor.py` | `evidence/test_output.txt`, `benchmark_results.txt` |
| 4 | Multithreaded Library Book Reservation System | [`project4_library_threads/`](project4_library_threads/) | `library_reservation.c` | `evidence/sample_output.txt`, `stress_test.txt`, `tsan_check.txt` |
| 5 | Concurrent TCP University Event Registration System | [`project5_event_registration/`](project5_event_registration/) | `server.c`, `client.c`, `protocol.h/.c` | `evidence/demo_transcript.txt`, `server_*.log`, `tsan_check.txt` |
| – | Presentation recording plan | [`presentation/`](presentation/) | `PRESENTATION_SCRIPT.md` (8-minute script) | – |

## Requirements and quick start

On Ubuntu/Debian, install the tools with:
```bash
sudo apt install build-essential nasm gdb strace python3-dev python3-setuptools netcat-openbsd
```
Then, from the repository root:
```bash
make            # build all five projects
make test       # run every project's automated tests (about one minute)
```

| Project | Automated checks run by `make test` | Result |
|---|---|---|
| 1 | runs the stripped `program` | prints the summary, exit status 0 |
| 2 | `tests/run_tests.sh`: 9 inputs × 2 modes, error cases, 1/2/3/7-byte read buffers | `Passed: 60   Failed: 0` |
| 3 | `test_sensor_processor.py` | `Result: 67 passed, 0 failed` |
| 4 | `tests/stress_test.sh 20`: 3 builds × 20 fast runs, each checked line by line | `20/20 runs passed` per build |
| 5 | `tests/smoke_test.sh`: server + clients + simultaneous registrations | `Passed: 13   Failed: 0` |

---

## Project 1 – Investigating and Reverse Engineering an ELF Executable

A C program simulating bank transactions. It has exactly three user functions (`create_transactions`, `process_transactions`, `print_summary`) plus `main`, a global balance, a `struct Transaction`, `calloc`/`free`, a loop, and deposit/withdrawal branches. It is compiled, stripped and analysed.

**Compile** (exactly the brief's commands, also `make`):
```bash
cd project1_elf_bank
gcc -Wall -O0 -fno-inline -o program program.c
strip program
gcc -Wall -O0 -g -fno-inline -o program_debug program.c
```

**Run:** `./program` (or `./program_debug`). **Input:** none. Six transactions are built in (deposits 2500.00, 1200.50, 750.00; withdrawals 800.00, 300.25, 5000.00) with an opening balance of 1500.00.

**Expected output** (exit status 0):
```
===== Simple Bank Transaction Processor =====
Opening balance: 1500.00

ID     Type            Amount     Balance  Status
1001   Deposit        2500.00     4000.00  OK
1002   Withdrawal      800.00     3200.00  OK
1003   Deposit        1200.50     4400.50  OK
1004   Withdrawal      300.25     4100.25  OK
1005   Withdrawal     5000.00     4100.25  REJECTED (insufficient funds)
1006   Deposit         750.00     4850.25  OK

---------------- Summary ----------------
Transactions processed : 6
Total deposits         :    4450.50
Total withdrawals      :    1100.25
Rejected withdrawals   : 1
Final account balance  :    4850.25
```

**Analysis.** `make evidence` (`./collect_evidence.sh`) re-runs every `readelf`, `objdump`, `strace` and `gdb` command into `evidence/`. The report [`REPORT.md`](project1_elf_bank/REPORT.md) (also `REPORT.pdf`) answers Parts B, C and D. Key findings:
- The binary is an ELF64 x86-64 **PIE** (`DYN`) with entry point `0x10e0`, **dynamically linked** to `libc.so.6` with `BIND_NOW` and full RELRO.
- `main` (0x15e8) is found through the `lea rdi` in `_start`; the three user functions are at 0x11c9, 0x12cb and 0x1532. One branch (`cmp al,0x44 ; jne`) and one loop (`cmp ; jl` backwards) are explained instruction by instruction, as is the PLT → GOT path of `printf`/`calloc`.
- `strace -k` proves that `brk()` comes from `calloc` and `write()` from `printf`. A terminal produces 16 line-buffered writes and a pipe a single 630-byte write. The program ends with `exit_group(0)`.
- In GDB, `_start` stops twice (dynamic loader, then program). The session shows the call stacks, the global in `.data`, the heap records with their padding, a stack local, and a watchpoint on the balance.

## Project 2 – Assembly-Based Sensor Data Validation and Analysis

An x86-64 NASM program, with no C library, that reads `sensor_readings.txt` through a 4096-byte buffer, character by character. It validates every record (an integer 0–100; empty, non-numeric and out-of-range records are invalid; LF and CRLF both work) and prints the statistics.

**Assembler and environment:** NASM 3.01, `-f elf64`, linked with GNU ld 2.46, Linux x86-64.

**Compile** (also `make`):
```bash
cd project2_asm_sensor
nasm -f elf64 -g -F dwarf -o sensor_stats.o sensor_stats.asm
ld -o sensor_stats sensor_stats.o
```

**Run:**
```bash
./sensor_stats                      # reads sensor_readings.txt
./sensor_stats tests/crlf_endings.txt
./sensor_stats -v                   # also lists the verdict for every record
```

**Input:** one measurement per line. The submitted `sensor_readings.txt` has 17 records: valid ones, invalid ones (`invalid`, `-5`, `101`, `12.5`, `abc123`) and two empty lines. More test files are in `tests/`.

**Expected output** for `sensor_readings.txt`:
```
Total records: 17
Valid measurements: 10
Invalid measurements: 7
Sum of valid measurements: 495
Minimum measurement: 0
Maximum measurement: 100
```
For the brief's example (`tests/brief_example.txt`: 25, 30, invalid, 18, 42, -5) the output is `6 / 4 / 2 / 115 / 18 / 42`. **Note:** the brief prints `Sum 70` and `Maximum 30` for this input. Those two values do not match it: the valid values are 25 + 30 + 18 + 42 = 115, and the largest is 42. When no record is valid, minimum and maximum print `N/A`. File errors print messages and set the exit status: `Error: cannot open '…': No such file or directory` (1), and `Error: cannot read 'tests': Is a directory` (2).

**Tests:** `make test` gives `Passed: 60   Failed: 0`. `make fuzz` gives `3600 runs, 0 mismatches` against an independent Python model, on random files with 1- to 4096-byte buffers. A 1,000,000-record file is processed in 17 ms with 728 `read()` calls.

## Project 3 – Python C Extension for IoT Sensor Data Filtering and Analysis

`sensor_processor`, written with the Python C API. It provides five functions that take a list or tuple of numbers and do all the arithmetic in C `double`s.

**Compile:**
```bash
cd project3_c_extension
python3 setup.py build_ext --inplace        # builds sensor_processor.cpython-*.so
```

**Run the test program:** `python3 test_sensor_processor.py`, expected to end with `Result: 67 passed, 0 failed`. **Benchmark:** `python3 benchmark.py`.

**Input and expected output** (the brief's examples):
```python
import sensor_processor as sp
sp.filter_readings([10.5, 25.0, 110.0, 35.5], 20.0, 40.0)   # [25.0, 35.5]
sp.count_outliers([10.5, 25.0, 110.0, 35.5], 20.0, 40.0)    # 2
sp.moving_average([10.0, 20.0, 30.0, 40.0], 2)              # [15.0, 25.0, 35.0]
sp.maximum_difference([10.0, 25.0, 40.0, 15.0])             # 30.0
sp.sensor_summary([10.0, 20.0, 30.0, 40.0])
# {'samples': 4, 'minimum': 10.0, 'maximum': 40.0, 'average': 25.0, 'above_average': 2}
```

**Invalid input:**
- `TypeError` for data that is not a list or tuple, a non-numeric or `bool` reading, or a non-int window.
- `ValueError` for an empty dataset (the three functions that need data), `window < 1` or `window > len(data)`, `minimum > maximum`, and NaN/inf in arithmetic.
- `OverflowError` for an int too large for a double.

Empty input gives `[]` and `0` for the two range functions.

**Design highlights:**
- Each item is checked and converted in the same pass that uses it, with no temporary arrays.
- `filter_readings` reuses the original float objects.
- `moving_average` is O(n) for any window (sliding sum), with Neumaier compensated summation: error 0 against `math.fsum`, where a plain running sum drifts by 1.9×10⁻⁵.
- Reference counts and memory stay flat over thousands of calls, and the tests also pass under AddressSanitizer and UndefinedBehaviorSanitizer.
- Speed-up over equivalent pure Python is about 2.6–15.6×, depending on function and size (table in the project README).

## Project 4 – Multithreaded Library Book Reservation System

A student thread (producer) submits 15 reservations, taking 1 s each, into a circular queue of 5. A staff thread (consumer) processes each one in 3 s and approves even book IDs while rejecting odd ones. A monitor thread reports every 4 s. Synchronisation uses one `pthread_mutex_t` and three `pthread_cond_t` (`not_full`, `not_empty`, and `monitor_wakeup` with a timed wait), and the program terminates gracefully.

**Compile** (also `make`):
```bash
cd project4_library_threads
gcc -Wall -Wextra -O2 -pthread -o library_reservation library_reservation.c
```

**Run:** `./library_reservation`, which takes about 46 s with the brief's timing. **Input:** none. Book IDs come from a seeded generator (`--seed S`, default 2026), and `--speed N` runs N times faster for testing.

**Expected output** (excerpts from `evidence/sample_output.txt`):
```
[  0.00s] STAFF    Queue EMPTY: waiting for reservation requests
[  1.00s] STUDENT  Submitted reservation #1 (book 167)   queue [#1] 1/5
[  4.00s] STAFF    Reservation #1 REJECTED: book 167 is unavailable (odd ID)
[  8.00s] MONITOR  ------------- Report 2 -------------
                   Total reservations submitted : 7
                   Total reservations processed : 2
                   Approved reservations        : 0
                   Rejected reservations        : 2
                   Current queue size           : 4/5 [#4 #5 #6 #7] (head=3 tail=2)
                   Being processed              : #3
[  9.00s] STUDENT  Queue FULL [#4 #5 #6 #7 #8] 5/5: reservation #9 waits for a free slot
[ 13.00s] STAFF    Reservation #4 APPROVED: book 120 is available (even ID)
...
  Reservations submitted / processed : 15 / 15
  Approved / rejected                : 6 / 9
  Times the student found queue full : 7
  Consistency checks                 : all passed
  Mutexes and condition variables destroyed. Program finished.
```

**Tests:**
- `make stress`: 300 runs across 3 builds (brief settings, faster staff, 1-slot queue), each checked for FIFO order, exactly-once processing, queue bounds and the approval rule. All 300 pass.
- `make tsan`: ThreadSanitizer reports 0 warnings. As a control, an injected unlocked update is reported at once.

## Project 5 – Concurrent TCP University Event Registration System

A TCP server serves each client in its own POSIX thread. It authenticates students against a list of registered IDs and keeps three events (101 AI Workshop, capacity 5; 102 Cybersecurity Seminar, capacity 4; 103 Research Conference, capacity 6). A **mutex per event** makes the duplicate check, the capacity check and the update one atomic step. The client logs in, shows the events and lets the student register.

**Compile:** `cd project5_event_registration && make`. This builds `server`, `client` and the test tool `race_test` with `gcc -Wall -Wextra -O2 -pthread`.

**Run:**
```bash
./server -p 8080                       # options: -t idle timeout, -l log file, -f data file
./client 127.0.0.1 8080                # in another terminal, one per student
```

**Input:**
- Student IDs `S1001`–`S1012` are registered; anything else is rejected, and 3 failures disconnect the client.
- Menu: `1` view events, `2` register (then type the event ID), `3` my registrations, `4` exit.

**Expected output** (client):
```
Authentication failed: 'S9999' is not a registered student ID. 2 attempt(s) left.
Authentication successful. Welcome, Amina (S1001)!
Registration successful: you have place 1 of 5 at 101 AI Workshop.
Registration rejected: you are already registered for 101 AI Workshop.
Registration rejected: 102 Cybersecurity Seminar is full (4 of 4 places taken).
Registration session closed. Goodbye, S1001.
```

**Demonstration:** `make demo` runs all nine Part D scenarios against real server processes and writes `evidence/demo_transcript.txt`. Results:
- 5 and 10 simultaneous connections;
- 10 simultaneous registrations for 6 places → `6 registered, 4 rejected as full`;
- two students for the **last place** at the same instant → exactly one wins, in **20 of 20** trials;
- a client killed with `SIGKILL` → `disconnected UNEXPECTEDLY`, and the server carries on.

A control build without the locks over-books the event (`7/6 … capacity EXCEEDED`). Extras: a status-code protocol, timestamped logging, an idle timeout, graceful Ctrl+C shutdown, persistent storage (`-f`), and ThreadSanitizer with 0 warnings.

---

## Rubric checklist

| Rubric item | Where it is met |
|---|---|
| **P1** 3 user functions, struct, globals, malloc/free, loop, conditionals; compiled and stripped | `program.c`, `Makefile`, `evidence/01_build.txt` |
| **P1** Architecture, entry point, sections, linking, reconstruction of all 4 functions, branch and loop | `REPORT.md` Part B (B1–B6) |
| **P1** System calls identified, categorised and related to `malloc`/`printf` | `REPORT.md` Part C, `strace -k` stack traces |
| **P1** Breakpoints, call stack, stack/heap/global inspection | `REPORT.md` Part D, `gdb_commands.gdb`, `evidence/14_gdb_session.txt` |
| **P2** File open/read/close and errors, character traversal, LF/CRLF, empty records | `sensor_stats.asm`, `tests/`, `evidence/demo_transcript.txt` |
| **P2** Conversion, validation 0–100, counts, sum, min, max, no-valid case, comments | `sensor_stats.asm` (`finish_record`), README "How the program works" |
| **P3** Five functions, method table, module definition, init; lists/tuples; validation; references | `sensor_processor.c`, `test_sensor_processor.py` (67 checks) |
| **P3** setup.py build, test program with empty and invalid inputs, complexity and performance | `setup.py`, `benchmark.py`, `README.md` |
| **P4** Producer, consumer, monitor; circular queue of 5; mutex and condition variables; 15 requests; termination | `library_reservation.c`, `evidence/sample_output.txt` |
| **P4** Extras: thread-safe logging, enhanced statistics, stress test, ThreadSanitizer | `log_msg()`, final summary table, `tests/`, `evidence/` |
| **P5** TCP server, ≥ 5 concurrent clients, authentication, events, registration, synchronisation | `server.c`, `client.c`, `evidence/demo_transcript.txt` |
| **P5** Extras: structured protocol, logging, timeouts, graceful shutdown, persistent storage | `protocol.h`, `-l`, `-t`, Ctrl+C, `-f` (README "Additional improvements") |
| **Presentation** 8-minute recording covering all five projects | `presentation/PRESENTATION_SCRIPT.md` |

## Notes

- Addresses in the Project 1 report belong to the committed `program` and `program_debug`. The build is reproducible: rebuilding with the same GCC gives the same BuildID, but another compiler version may move code. Run-time addresses under `strace` change on every run because of ASLR.
- Timing figures (benchmarks, demo timestamps) come from the machine above and vary slightly between runs.
- `make clean` removes build output but keeps Project 1's `program` and `program_debug`, which are deliverables.
