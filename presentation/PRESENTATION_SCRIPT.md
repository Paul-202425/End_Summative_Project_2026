# Presentation recording – script and run sheet (8 minutes)

The recording must cover all five projects clearly and stay within 8 minutes. At about 140 spoken words a minute, the text below fits with time to spare. Commands are in `code`. Run them live, or have the output ready to scroll if a step is slow.

## Before you press record

- [ ] `make` at the repository root, so everything is built. Then `clear`.
- [ ] Terminal font size 16 or larger, dark-on-light or light-on-dark with good contrast, window maximised.
- [ ] Two terminal tabs open in `project5_event_registration/` for the server and a client.
- [ ] Notifications off. Paste the commands from this sheet into a text file so you can copy them.
- [ ] Practise once with a timer: aim for 7:30.

## Timeline

| Time | Section |
|---|---|
| 0:00 – 0:25 | Introduction |
| 0:25 – 2:05 | Project 1: ELF reverse engineering |
| 2:05 – 3:20 | Project 2: assembly sensor validation |
| 3:20 – 4:35 | Project 3: Python C extension |
| 4:35 – 6:05 | Project 4: multithreaded reservations |
| 6:05 – 7:40 | Project 5: TCP event registration |
| 7:40 – 8:00 | Close |

---

## 0:00 – 0:25 Introduction
*Show the repository README (quick map table).*

> "Hello, I am Paul Masamvu. This is my summative project: five programs that show how code meets the machine and the operating system. They cover an ELF executable taken apart with readelf, objdump, strace and gdb, an assembly program, a Python C extension, a multithreaded producer–consumer system, and a concurrent TCP server. Every output I show was produced by the code in this repository."

## 0:25 – 2:05 Project 1 – ELF reverse engineering
`cd project1_elf_bank && ./program`

> "The program processes six bank transactions stored on the heap. It has three user functions besides main, a global balance, and a struct for each transaction. The 5000-dollar withdrawal is rejected because the balance is too low."

`readelf -h program | grep -E 'Type|Machine|Entry'`

> "After stripping, readelf shows a 64-bit x86-64 position-independent executable with entry point 0x10e0. It is dynamically linked: it asks for the loader ld-linux and needs libc.so.6."

*Open `REPORT.md` at B4 and B5.*

> "There are no symbols, so I found main through _start: the lea into rdi just before the call to `__libc_start_main` holds the address of main. The three calls in main lead to the three user functions. In process_transactions, `cmp al, 0x44` tests for the letter D and `jne` skips the deposit code. The loop ends with `cmp` and a backward `jl`. printf is called through the PLT stub, which jumps through a GOT slot that the loader filled at start-up, because the binary uses BIND_NOW."

*Show Part C, the `strace -k` excerpt.*

> "strace -k shows where each system call comes from. brk comes from calloc, which grew the heap by 132 KiB. write comes from printf: one write per line on a terminal, but a single write when the output goes to a pipe, because stdio buffers. exit_group ends the process."

*Show Part D, a few GDB lines.*

> "In GDB, the breakpoint on _start is hit twice: first in the dynamic loader, then in the program. The backtrace shows main calling process_transactions. account_balance sits in .data, the records in the heap, and the loop counter on the stack."

## 2:05 – 3:20 Project 2 – Assembly sensor validation
`cd ../project2_asm_sensor && ./sensor_stats -v`

> "This is pure x86-64 NASM with no C library: just the open, read, write, close and exit system calls. It reads the file in 4 KB blocks and walks it one character at a time with a small state machine. Blanks, a sign, digits and trailing blanks decide whether a record is empty, not an integer, out of range, or valid. Digits are converted with value times ten plus digit. Values above 100 are capped, so even a 30-digit number cannot overflow."

`./sensor_stats -v tests/crlf_endings.txt | head -5`

> "Windows line endings work because the carriage return is treated as part of the line ending. Missing files and read errors give clear messages and exit codes."

> "One finding: the brief's sample output says the sum is 70 and the maximum 30. For that input the valid values are 25, 30, 18 and 42, so the correct sum is 115 and the maximum 42, which is what my program prints. It passes 60 tests and 3,600 random comparisons with a Python model, including 1-byte read buffers."

## 3:20 – 4:35 Project 3 – Python C extension
`cd ../project3_c_extension && python3 test_sensor_processor.py | head -12`

> "sensor_processor is a C module built with setup.py. It exposes five functions through a method table and PyInit. It accepts only lists and tuples of ints and floats, and rejects strings, booleans, bad windows and a minimum above the maximum with proper Python exceptions."

> "Memory management: PySequence_Fast gives direct access to the items, and every reference is released on every path. filter_readings even reuses the original float objects. The test shows reference counts unchanged after thousands of calls and zero memory growth. It also passes under AddressSanitizer."

`python3 benchmark.py | tail -4`

> "All functions are O(n). The moving average uses a sliding sum, so its cost does not depend on the window. It uses compensated summation, which gives zero error where a plain running sum drifts. The C version is roughly 3 to 15 times faster than equivalent Python. It gains most where it can avoid creating Python objects."

## 4:35 – 6:05 Project 4 – Multithreaded reservations
`cd ../project4_library_threads && ./library_reservation --speed 4`  *(about 12 s; talk over it)*

> "Three threads share a circular queue of five requests. The student produces one request per second, the staff processes one every three seconds, and the monitor reports every four seconds. Even book IDs are approved and odd ones rejected."

> "One mutex protects the queue and all the counters, so the monitor always sees a consistent picture. The student waits on not_full while the queue holds five, and the staff waits on not_empty while it is empty. Each wait sits in a while loop, and no thread sleeps while holding the lock. Here you can see the queue fill at five out of five and the student wait."

*Point at the final summary.*

> "At the end the student sets a done flag and broadcasts. The staff empties the queue, and the monitor is woken at once instead of finishing its sleep. Main joins all three threads and destroys the mutexes and condition variables. 300 stress runs pass a line-by-line checker, and ThreadSanitizer finds no data races. When I removed one lock on purpose, it caught the race immediately."

## 6:05 – 7:40 Project 5 – TCP event registration
*Tab 1:* `./server -p 9000`  
*Tab 2:* `./client 127.0.0.1 9000`, then type `S9999`, then `S1001`, `2`, `101`, `2`, `101`

> "The server accepts TCP connections and gives every client its own thread. A wrong ID is rejected and a registered student is let in. The client then shows the events, and a second attempt at the same event is refused as a duplicate."

*Tab 2 (or a third tab):* `./race_test -p 9000 -e 103 -n 10`

> "Ten students now send REGISTER for the Research Conference, which has six places, at exactly the same moment. Six succeed and four are told it is full. Each event has its own mutex, and the duplicate check, the capacity check and the update happen inside one critical section. If two students race for the last place, the first to take the lock gets it, and the second then sees the event is full. I repeated that last-place race 20 times, and every time exactly one student won."

*Show `evidence/demo_transcript.txt` at "Control experiment".*

> "Without the lock, the same test over-books the event: ten students told they are registered for six places, with duplicate place numbers."

*Tab 2:* close the client window, or press Ctrl+C in it. *Tab 1:* point at "disconnected UNEXPECTEDLY", then press Ctrl+C in the server.

> "A client that disappears is detected, its slot is freed, and the server keeps working. The server also has a status-code protocol, logging, idle timeouts, persistent storage, and this graceful shutdown that notifies connected clients."

## 7:40 – 8:00 Close

> "To sum up: I looked at a program from its ELF file down to its system calls, wrote assembly that talks to the kernel directly, connected C to Python, and kept data consistent under concurrency with threads, mutexes and condition variables. The biggest lesson was to test the synchronisation, not just trust it: the stress tests, ThreadSanitizer and the unlocked control builds proved the locks do their job. Thank you."

---

### If you run short of time
- Project 1: skip the GDB part and just say "Part D of the report shows the GDB session".
- Project 4: show `evidence/sample_output.txt` instead of running the program.
- Project 5: show the race and the control result from `evidence/demo_transcript.txt` instead of running them live.
