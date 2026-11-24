# Project 1 – Investigating and Reverse Engineering an ELF Executable

A small C program that simulates bank transaction processing. It is compiled into a stripped ELF executable and then investigated with `readelf`, `objdump`, `strace` and `gdb`.

| File | What it is |
|---|---|
| `program.c` | C source: exactly three user functions (`create_transactions`, `process_transactions`, `print_summary`) plus `main` |
| `program` | Stripped release executable (deliverable 2) |
| `program_debug` | Debug executable built with `-g` (deliverable 3) |
| `REPORT.md` / `REPORT.pdf` | Analysis report for Parts B, C and D (deliverable 4) |
| `Makefile` | Builds both executables with the exact commands from the brief |
| `gdb_commands.gdb` | The GDB commands used in Part D (runs non-interactively) |
| `collect_evidence.sh` | Rebuilds everything and regenerates every output in `evidence/` |
| `evidence/` | Raw command output quoted in the report (`00_environment.txt` … `14_gdb_session.txt`) |

## Requirements

Linux x86-64 with `gcc`, GNU binutils (`readelf`, `objdump`, `strip`), `strace` and `gdb`. Tested on Ubuntu 26.04.1 LTS, GCC 15.2.0, binutils 2.46, GDB 17.1, strace 6.19. `script` (from util-linux) is used only by `collect_evidence.sh`.

## Compilation

```bash
cd project1_elf_bank
make                 # or the two commands below by hand
```

```bash
gcc -Wall -O0 -fno-inline -o program program.c
strip program
gcc -Wall -O0 -g -fno-inline -o program_debug program.c
```

The build produces no warnings. `file program` reports `ELF 64-bit LSB pie executable, x86-64, ... dynamically linked ... stripped`.

## Execution

```bash
./program            # stripped executable
./program_debug      # same behaviour, with debug information
```

**Input.** The program needs no input from the user or from a file. Its six transactions are fixed in `create_transactions()`, so every run gives the same, checkable result:

| ID | Type | Amount |
|---|---|---|
| 1001 | Deposit | 2500.00 |
| 1002 | Withdrawal | 800.00 |
| 1003 | Deposit | 1200.50 |
| 1004 | Withdrawal | 300.25 |
| 1005 | Withdrawal | 5000.00 (more than the balance at that point, so it is rejected) |
| 1006 | Deposit | 750.00 |

The opening balance is 1500.00 (the global `account_balance`).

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

Check: 1500.00 + 4450.50 − 1100.25 = 4850.25.

If `calloc` ever failed, the program would print `Error: could not allocate memory for the transactions` to stderr and exit with status 1.

## How the program meets Part A

| Requirement | Where |
|---|---|
| Exactly 3 user-defined functions + `main` | `create_transactions`, `process_transactions`, `print_summary` |
| Global variable(s) | `account_balance` (`.data`), `total_deposits`, `total_withdrawals`, `rejected_count` (`.bss`) |
| `struct` with ID, amount, type | `struct Transaction { int id; double amount; char type; }` (24 bytes with padding) |
| Dynamic allocation of ≥ 5 records | `calloc(6, sizeof(struct Transaction))` |
| Loop | `for` loops in `create_transactions` and `process_transactions` |
| Conditionals (deposit vs withdrawal) | `if (t->type == 'D') … else if (t->type == 'W')`, plus the insufficient-funds check |
| Totals and final balance | `print_summary` |
| C standard library | `calloc`, `free`, `printf`, `fprintf` |
| `free()` | `free(transactions)` in `main` |

## Reproducing the analysis (Parts B, C and D)

```bash
make evidence        # same as ./collect_evidence.sh
```

This rebuilds both executables and saves the output of every command used in the report into `evidence/`. The commands include `readelf -h/-S/-l/-d/-r`, `objdump -d -M intel`, `objdump -s`, `nm`, `strace`, `strace -c`, `strace -k` and the GDB session. Individual commands:

```bash
readelf -h program                       # B1: architecture, type, entry point
readelf -S -W program                    # B2: sections
readelf -l -W program ; readelf -d program ; ldd program   # B3: dynamic linking
objdump -d -M intel program              # B4/B5: disassembly
readelf -r -W program ; objdump -s -j .got program         # B6: PLT/GOT relocations
strace ./program                         # C
strace -c ./program                      # C: summary table
strace -k -e trace=brk,write ./program   # C3: which library call made each syscall
gdb -q -batch -x gdb_commands.gdb ./program_debug          # D
```

**Expected analysis results** (details in `REPORT.md`):

| Question | Result |
|---|---|
| Architecture / type / entry | ELF64, x86-64, little-endian; `DYN` (position-independent executable); entry point `0x10e0` (`_start`) |
| Linking | Dynamic: `INTERP /lib64/ld-linux-x86-64.so.2`, `NEEDED libc.so.6`, `BIND_NOW`, full RELRO |
| Functions in the stripped binary | `main` 0x15e8 (found via `_start`'s `lea rdi`), `create_transactions` 0x11c9, `process_transactions` 0x12cb, `print_summary` 0x1532 |
| Key system calls | `execve`, `mmap`, `mprotect`, `openat`, `read`, `brk` (heap for `calloc`), `fstat(1)`, `write(1, …)` (one per line on a terminal), `exit_group(0)` |
| GDB | Breakpoints on `_start` (2 locations: loader and program), `main` and `process_transactions`; `bt`; `account_balance` in `.data`, records in `[heap]` at 0x555555559010, locals in `[stack]` |

`program` and `program_debug` are committed as deliverables. Rebuilding them with a different compiler version may shift the addresses quoted in the report. Run-time addresses under `strace` change on every run because of ASLR.
