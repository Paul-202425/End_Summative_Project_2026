# Project 2 – Assembly-Based Sensor Data Validation and Analysis

An x86-64 assembly program that reads `sensor_readings.txt` character by character, checks every record, and prints the number of records, valid and invalid measurements, and the sum, minimum and maximum of the valid values. It uses Linux system calls directly (`open`, `read`, `write`, `close`, `exit`), with no C library.

| | |
|---|---|
| **Assembler** | NASM 3.01 (`nasm -f elf64`); any NASM ≥ 2.14 works |
| **Linker** | GNU ld 2.46 |
| **Environment** | Linux x86-64 (Ubuntu 26.04.1 LTS, kernel 7.0), 64-bit System V syscall interface |

## Files

| File | Purpose |
|---|---|
| `sensor_stats.asm` | The assembly source (deliverable 1), commented throughout |
| `Makefile` | Build, run and test commands (deliverable 2) |
| `sensor_readings.txt` | Test input with valid, invalid and empty records (deliverable 3) |
| `run_demo.sh` | Prints a terminal session of every scenario. Its output is `evidence/demo_transcript.txt` (deliverable 4) |
| `tests/*.txt` | More inputs: the brief's example, CRLF, mixed endings, empty file, blank lines, no valid values, no final newline, boundary values |
| `tests/expected/` | The exact expected output for every input (normal and `-v`) |
| `tests/run_tests.sh` | 60 automated checks, including error cases and 1-, 2-, 3- and 7-byte read buffers |
| `tests/reference.py`, `tests/fuzz_test.py` | An independent Python model of the rules, and a random-input comparison against it |
| `evidence/` | `demo_transcript.txt`, `test_results.txt`, `fuzz_results.txt` |

## Build

```bash
cd project2_asm_sensor
make
```
This runs:
```bash
nasm -f elf64 -g -F dwarf -o sensor_stats.o sensor_stats.asm
ld -o sensor_stats sensor_stats.o
```
The result is a static 64-bit ELF executable (`file sensor_stats` → `ELF 64-bit LSB executable, x86-64 ... statically linked`). NASM and ld print no warnings.

## Run

```bash
./sensor_stats                      # reads sensor_readings.txt in the current directory
./sensor_stats tests/crlf_endings.txt   # reads another file
./sensor_stats -v                   # also lists how every record was classified
make run / make verbose             # the same through make
```

| Exit status | Meaning |
|---|---|
| 0 | File processed (also when it has no valid measurement) |
| 1 | File cannot be opened, or bad command-line arguments |
| 2 | File was opened but `read()` failed |

## Input format and validation rules

One measurement per line. A record is **valid** if, after optional spaces/tabs, it is an optional `+`/`-` sign followed by digits only, and its value is between **0 and 100 inclusive**.

| Record | Result | Why |
|---|---|---|
| `25`, `0`, `100`, `+64`, `007` | valid | integers in range |
| ` 73`, `88 `, a tab before or after | valid | blanks around the number are ignored |
| `25\r` (CRLF line) | valid | the CR belongs to the line ending |
| `-0` | valid (0) | equals 0 |
| `-5`, `101`, `99999999999999999999999` | invalid | out of range (huge numbers are capped while being read, so they cannot overflow) |
| `invalid`, `12.5`, `abc123`, `12a`, `5 5`, `+`, `--3`, `- 9` | invalid | not an integer |
| empty line, line of spaces, `\r` alone | invalid | empty record |

Line boundaries: LF and CRLF are both handled, even mixed in one file. A last line without a newline is still a record. A newline at the very end of the file does not create an extra empty record.

## Expected output

### Example from the brief (`tests/brief_example.txt`)

Input: `25`, `30`, `invalid`, `18`, `42`, `-5`

```
Total records: 6
Valid measurements: 4
Invalid measurements: 2
Sum of valid measurements: 115
Minimum measurement: 18
Maximum measurement: 42
```

> **Note on the brief.** The brief lists `Sum of valid measurements: 70` and `Maximum measurement: 30` for this input. Those two numbers do not match the input: the valid values are 25, 30, 18 and 42 (all in 0–100), so the sum is 25 + 30 + 18 + 42 = **115** and the maximum is **42**. The counts in the brief (6, 4, 2) and the minimum (18) agree with the program.

### `sensor_readings.txt` (the submitted test file)

The file has 17 records. The 10 valid ones are 25, 30, 18, 42, 100, 0, 73, 88, 64 and 55. The 7 invalid ones are `invalid`, `-5`, two empty lines, `101`, `12.5` and `abc123`.

```
$ ./sensor_stats
Total records: 17
Valid measurements: 10
Invalid measurements: 7
Sum of valid measurements: 495
Minimum measurement: 0
Maximum measurement: 100
```

With `-v`, each record is listed first (CR and tab are shown as `\r` and `\t`):

```
$ ./sensor_stats -v
Record 1: "25" -> valid (25)
Record 2: "30" -> valid (30)
Record 3: "invalid" -> INVALID: not an integer
Record 4: "18" -> valid (18)
Record 5: "42" -> valid (42)
Record 6: "-5" -> INVALID: out of range (0-100)
Record 7: "" -> INVALID: empty record
Record 8: "100" -> valid (100)
Record 9: "0" -> valid (0)
Record 10: "101" -> INVALID: out of range (0-100)
Record 11: " 73" -> valid (73)
Record 12: "88 " -> valid (88)
Record 13: "12.5" -> INVALID: not an integer
Record 14: "+64" -> valid (64)
Record 15: "abc123" -> INVALID: not an integer
Record 16: "" -> INVALID: empty record
Record 17: "55" -> valid (55)

Total records: 17
...
```

### Other inputs (all outputs are stored in `tests/expected/`)

| Input | Total | Valid | Invalid | Sum | Min | Max |
|---|---|---|---|---|---|---|
| `crlf_endings.txt` (CRLF, includes an empty `\r\n` line) | 7 | 4 | 3 | 115 | 18 | 42 |
| `mixed_endings.txt` (LF + CRLF, no final newline) | 5 | 4 | 1 | 50 | 5 | 20 |
| `no_trailing_newline.txt` (`10`, `20`, `30` with no final LF) | 3 | 3 | 0 | 60 | 10 | 30 |
| `boundaries.txt` (0, 100, 101, −1, −0, +7, 007, huge, blanks, junk) | 18 | 7 | 11 | 224 | 0 | 100 |
| `only_blank_lines.txt` | 4 | 0 | 4 | 0 | N/A | N/A |
| `no_valid.txt` | 5 | 0 | 5 | 0 | N/A | N/A |
| `empty_file.txt` (0 bytes) | 0 | 0 | 0 | 0 | N/A | N/A |

When no measurement is valid, the minimum and maximum lines read `N/A`:
```
Minimum measurement: N/A
Maximum measurement: N/A
```

### Errors

```
$ ./sensor_stats missing_file.txt
Error: cannot open 'missing_file.txt': No such file or directory        (exit status 1)
$ ./sensor_stats tests
Error: cannot read 'tests': Is a directory                              (exit status 2)
$ ./sensor_stats tests/build/no_permission.txt        (mode 000)
Error: cannot open 'tests/build/no_permission.txt': Permission denied   (exit status 1)
```

## How the program works

**File handling.** `open(filename, O_RDONLY)` (syscall 2) returns a file descriptor, or `-errno` on failure. The program prints the matching message and exits with status 1. The file is then read with `read(fd, buffer, 4096)` (syscall 0) in a loop until it returns 0 (end of file); a negative result is a read error (exit status 2, after closing the file). `close(fd)` (syscall 3) runs before the report is printed. A 1,000,000-record (2.9 MB) file takes 728 reads and 17 ms (`evidence/demo_transcript.txt`, section 7).

**Record extraction (character by character).** `r13` points at the next byte and `r14` at the end of the data in the buffer. Each byte is loaded with `movzx eax, byte [r13]` and sorted into a class: LF, blank (space, tab, CR), digit, sign or other. A small state machine in `rbx` tracks the record:

```
ST_START --digit--> ST_DIGITS --blank--> ST_TRAIL
   |  \--sign--> ST_SIGN --digit--^          |
   |                                          any non-blank
   any illegal character ---------------> ST_BAD (skip to end of line)
```

The state lives in registers, so a record split between two `read()` calls is handled correctly. The tests rebuild the program with 1-, 2-, 3- and 7-byte buffers to check this.

**Numeric conversion.** For each digit, `sub eax,'0'` turns the ASCII code into 0–9, then `imul r15, r15, 10` / `add r15, rax` computes value = value × 10 + digit. Any value above 100 is clamped to 101: it is invalid anyway, and clamping means even a 30-digit number cannot overflow the register.

**Validation and statistics** (`finish_record`, called at every LF and at EOF). The final state decides the outcome: `ST_START` is an empty record, `ST_SIGN`/`ST_BAD` is not an integer, and `ST_DIGITS`/`ST_TRAIL` is an integer whose range is then checked (`ja` for > 100; a `-` sign with a non-zero value is < 0). For a valid value, `add [sum_valid], r15` updates the sum. The first valid value sets both `min_valid` and `max_valid`; after that, `cmp`/`jae` and `cmp`/`jbe` keep the smaller and larger value. `total_count`, `valid_count` and `invalid_count` are 64-bit counters in memory (`.bss`).

**Registers.** Long-lived values sit in registers that survive `syscall` (which changes only `rax`, `rcx`, `r11`): `r12` file descriptor, `r13`/`r14` buffer cursor and end, `r15` current value, `rbx` parser state, `rbp` sign flag. Counters and results are stored in memory.

**Loops and branches.** There are three loops: the outer `read_chunk` loop (one iteration per `read()`), the inner `next_char` loop (one per byte; `cmp r13, r14` / `jae read_chunk` ends it), and the digit loop in `utoa`. Conditional jumps (`je`, `jb`, `ja`, `jae`, `jbe`, `js`, `jz`) implement character classification, state changes, validation and min/max updates.

**Output.** Numbers are turned into text by dividing by 10 repeatedly (`utoa`). All stdout text is collected in a 4096-byte buffer and written with as few `write()` calls as possible: one call for the whole report. Errors go straight to stderr. The program ends with `exit` (syscall 60). The only resource it holds, the file descriptor, is closed on every path once the file has been opened.

## Testing

```bash
make test     # 60 checks: every input (normal and -v), default file, error cases, tiny buffers
make fuzz     # 300 random files x 6 buffer sizes x 2 modes vs the Python reference model
./run_demo.sh # the full terminal session saved in evidence/demo_transcript.txt
```

Results: `Passed: 60   Failed: 0` (`evidence/test_results.txt`) and `3600 runs, 0 mismatches` (`evidence/fuzz_results.txt`).
