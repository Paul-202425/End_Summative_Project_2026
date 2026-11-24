# Project 1 – Investigating and Reverse Engineering an ELF Executable

**Analysis report (Parts B, C and D)**  
Author: Paul Masamvu · Environment: Ubuntu 26.04.1 LTS, Linux 7.0.0 x86-64, GCC 15.2.0, GNU binutils 2.46, GDB 17.1, strace 6.19

Every listing in this report was produced by `collect_evidence.sh`. The complete outputs are in [`evidence/`](evidence/), and each excerpt names its source file. Run-time addresses under `strace` change from run to run because of ASLR. GDB turns ASLR off, so its code, data and heap addresses are the same on every run. Its stack addresses also depend on the size of the environment, so they can move by a few bytes when GDB is started from a different shell.

---

## Part A – The program in brief

`program.c` simulates one bank account with an opening balance of 1500.00. It processes six transactions stored on the heap.

| Requirement | How `program.c` meets it |
|---|---|
| Exactly three user-defined functions + `main()` | `create_transactions()`, `process_transactions()`, `print_summary()` |
| At least one global variable | `account_balance` (initialised → `.data`); `total_deposits`, `total_withdrawals`, `rejected_count` (zero → `.bss`) |
| Transaction `struct` | `struct Transaction { int id; double amount; char type; }` (`'D'` or `'W'`) |
| `malloc()`/`calloc()` for ≥ 5 records | `calloc(6, sizeof(struct Transaction))` in `create_transactions()` |
| Loop, and conditionals for deposit vs withdrawal | `for` loop in `process_transactions()`; `if (t->type == 'D') … else if (t->type == 'W')`. A withdrawal larger than the balance is rejected |
| Totals and final balance | `print_summary()` prints total deposits 4450.50, total withdrawals 1100.25, final balance 4850.25 |
| C standard library functions | `calloc`, `free`, `printf`, `fprintf` |
| Memory released | `free(transactions)` in `main()` |

```
$ gcc -Wall -O0 -fno-inline -o program program.c      (no warnings)
$ strip program
$ ./program
ID     Type            Amount     Balance  Status
1001   Deposit        2500.00     4000.00  OK
1002   Withdrawal      800.00     3200.00  OK
1003   Deposit        1200.50     4400.50  OK
1004   Withdrawal      300.25     4100.25  OK
1005   Withdrawal     5000.00     4100.25  REJECTED (insufficient funds)
1006   Deposit         750.00     4850.25  OK
...
Total deposits         :    4450.50
Total withdrawals      :    1100.25
Rejected withdrawals   : 1
Final account balance  :    4850.25
```
*(evidence/01_build.txt, evidence/02_program_output.txt)*

---

## Part B – Static analysis with `readelf` and `objdump`

### B1. Architecture, ELF type and entry point

```
$ readelf -h program
  Class:                             ELF64
  Data:                              2's complement, little endian
  Type:                              DYN (Position-Independent Executable file)
  Machine:                           Advanced Micro Devices X86-64
  Entry point address:               0x10e0
  Number of program headers:         14
  Number of section headers:         29
```
*(evidence/03_elf_header.txt)*

- **Architecture:** 64-bit x86-64 (`ELF64`, machine `X86-64`), little-endian. The magic bytes are `7f 45 4c 46` ("\x7fELF").
- **ELF type:** `DYN`, a **position-independent executable (PIE)**. Ubuntu's GCC builds PIE by default (`-pie`). The file therefore has no fixed load address: the kernel loads it at a random base (ASLR) and every address in the file is an offset from that base. That is why the addresses are small (`0x10e0`) rather than the classic `0x401000` of an `EXEC` file.
- **Entry point:** `0x10e0`. This is the first byte of `.text` and the start of `_start`, the C runtime start-up code, not `main`. Under GDB the base is `0x555555554000`, so the entry point becomes `0x5555555550e0` (Part D).

### B2. Purpose of `.text`, `.data`, `.bss`, `.plt` and `.got`

```
$ readelf -S -W program        (excerpt)
  [Nr] Name       Type      Address          Off    Size   ES Flg
  [11] .plt       PROGBITS  0000000000001020 001020 000060 10  AX
  [12] .plt.got   PROGBITS  0000000000001080 001080 000010 10  AX
  [13] .plt.sec   PROGBITS  0000000000001090 001090 000050 10  AX
  [14] .text      PROGBITS  00000000000010e0 0010e0 0005bf 00  AX
  [16] .rodata    PROGBITS  0000000000002000 002000 000256 00   A
  [24] .got       PROGBITS  0000000000003f98 002f98 000068 08  WA
  [25] .data      PROGBITS  0000000000004000 003000 000018 00  WA
  [26] .bss       NOBITS    0000000000004020 003018 000028 00  WA
```
*(evidence/04_section_headers.txt; flags: A = allocated in memory, X = executable, W = writable)*

| Section | Purpose | What it contains in this program |
|---|---|---|
| `.text` (AX, 0x5bf bytes) | Executable machine code | `_start` (0x10e0), four compiler/CRT helpers (0x1110–0x11c8), then the user code: `create_transactions` 0x11c9, `process_transactions` 0x12cb, `print_summary` 0x1532, `main` 0x15e8 |
| `.data` (WA, 24 bytes) | Initialised, writable global/static data, copied from the file into memory | `account_balance` at 0x4010. `objdump -s -j .data` shows the bytes `00 00 00 00 00 70 97 40`, which is the little-endian IEEE-754 double 0x4097700000000000 = **1500.0** (also `__dso_handle` at 0x4008) |
| `.bss` (WA, NOBITS, 40 bytes) | Zero-initialised globals. Type `NOBITS` means it takes **no space in the file**: the loader allocates and zero-fills it (in the RW `LOAD` segment, MemSiz 0x2b0 > FileSiz 0x280) | `total_deposits` 0x4030, `total_withdrawals` 0x4038, `rejected_count` 0x4040, plus the copied `stderr` pointer (0x4020) and the CRT flag `completed.0` (0x4028) |
| `.plt` (AX) | Procedure Linkage Table: small code stubs used to call functions in shared libraries | `PLT0` (0x1020) plus five lazy-binding stubs `push n; jmp PLT0` (0x1030–0x1070). Ubuntu builds with Intel CET (`-fcf-protection`), so the stubs the program actually calls are in **`.plt.sec`** (`free@plt` 0x1090, `puts@plt` 0x10a0, `printf@plt` 0x10b0, `calloc@plt` 0x10c0, `fwrite@plt` 0x10d0). Each one is `endbr64; jmp QWORD PTR [GOT slot]`. `.plt.got` holds the stub for `__cxa_finalize` |
| `.got` (WA, 13 × 8 bytes) | Global Offset Table: a table of addresses that the dynamic loader fills in at load time, so position-independent code can reach symbols whose addresses are unknown until run time | `GOT[0]` = 0x3da8 (address of `.dynamic`); jump slots for `free/puts/printf/calloc/fwrite` at 0x3fb0–0x3fd0; data slots (`GLOB_DAT`) for `__libc_start_main` (0x3fd8), `__cxa_finalize`, `__gmon_start__` and the TM-clone hooks |

Two more sections matter for the reconstruction. `.rodata` holds the read-only data: all format strings, the `amounts[]` table of doubles at 0x2220 and the `types[]` table `"DWDWWD"` at 0x2250. `.dynamic` holds the dynamic-linking information.

### B3. Static or dynamic linking?

The executable is **dynamically linked**. Four pieces of evidence show this:

```
$ file program
program: ELF 64-bit LSB pie executable, x86-64, ..., dynamically linked,
         interpreter /lib64/ld-linux-x86-64.so.2, ..., stripped
$ readelf -l -W program | grep -A1 INTERP
  INTERP  0x000374 ... [Requesting program interpreter: /lib64/ld-linux-x86-64.so.2]
$ readelf -d program
 0x0000000000000001 (NEEDED)    Shared library: [libc.so.6]
 0x000000000000001e (FLAGS)     BIND_NOW
 0x000000006ffffffb (FLAGS_1)   Flags: NOW PIE
$ readelf --dyn-syms -W program      (excerpt)
     5: 0000000000000000     0 FUNC    GLOBAL DEFAULT  UND printf@GLIBC_2.2.5 (2)
     6: 0000000000000000     0 FUNC    GLOBAL DEFAULT  UND calloc@GLIBC_2.2.5 (2)
```
*(evidence/01_build.txt, 05_program_headers.txt, 06_dynamic_linking.txt)*

1. A `PT_INTERP` segment names the dynamic loader, `/lib64/ld-linux-x86-64.so.2`.
2. `DT_NEEDED` lists `libc.so.6`.
3. `printf`, `calloc`, `free` and the others are undefined (`UND`) symbols that must be found in libc at run time.
4. There are `.dynamic`, `.plt` and `.got` sections and relocation tables.

As a control experiment, I linked the same source with `-static`. The result is 739,600 bytes (the dynamic build is 14,472 bytes). `file` reports "statically linked", the binary has no `INTERP` segment, and `readelf -d` prints *"There is no dynamic section in this file."*

### B4. Reconstructing `main()` and the three user functions

**Finding the code in a stripped binary.** `nm program` prints *"no symbols"*, so the functions have to be found from the code itself.

1. **`_start` gives up `main`.** At the entry point, `_start` loads the address of `main` into `rdi` (the first argument) and calls `__libc_start_main` through its GOT slot:
   ```
   10f8: lea    rdi,[rip+0x4e9]        # 15e8          <- &main
   10ff: call   QWORD PTR [rip+0x2ed3] # 3fd8          <- GOT: __libc_start_main (GLOB_DAT)
   1105: hlt
   ```
2. **`main` gives up the three user functions.** `main` (0x15e8) makes three calls to addresses inside `.text`: `0x11c9`, `0x12cb` and `0x1532`. Every function starts with the same prologue, `endbr64; push rbp; mov rbp,rsp`, and ends with `leave; ret`, so the boundaries are clear.
3. **The remaining code belongs to the compiler.** The code at 0x1110–0x11c8 refers only to `__TMC_END__`, `__cxa_finalize` and a one-byte flag. These are GCC's `deregister_tm_clones`, `register_tm_clones`, `__do_global_dtors_aux` and `frame_dummy`, not user functions.

In a stripped file `objdump` labels these calls as, for example, `call 11c9 <fwrite@plt+0xf9>`, because it names an address after the nearest symbol it knows. The label is meaningless here.

The non-stripped `program_debug` was used **only to check** the result afterwards: its symbol table places `create_transactions` at 0x11c9, `process_transactions` at 0x12cb, `print_summary` at 0x1532 and `main` at 0x15e8. The `.text` sections of the two files are byte-for-byte identical (evidence/09_symbols_stripped_vs_debug.txt).

#### `main` (0x15e8–0x169e)

```
15f4: movsd  xmm0,QWORD PTR [rip+0x2a14]   # 4010   xmm0 = global @0x4010 (.data)
15fc: movsd  QWORD PTR [rbp-0x10],xmm0             local double = global      (opening_balance)
1601: mov    edi,0x6                               arg1 = 6
1606: call   11c9                                  rax  = f_11c9(6)           (create_transactions)
160b: mov    QWORD PTR [rbp-0x8],rax               local pointer = rax        (transactions)
160f: cmp    QWORD PTR [rbp-0x8],0x0
1614: jne    163d                                  if pointer == NULL:
1616: mov    rax,QWORD PTR [rip+0x2a03]  # 4020      rax = stderr
161d: lea    rdi,[rip+0xb74]             # 2198      "Error: could not allocate memory ..."
1624: mov rcx,rax ; mov edx,0x36 ; mov esi,0x1
1631: call   10d0 <fwrite@plt>                       fwrite(msg, 1, 54, stderr)
1636: mov    eax,0x1 ; jmp 169d                      return 1
163d: lea    rax,[rip+0xb8c]  # 21d0 ; call puts@plt            puts("===== Simple Bank ...")
164c: mov rax,[rbp-0x10]; lea rdx,[rip+0xba7] # 21fe ; movq xmm0,rax ; mov eax,0x1 ; call printf@plt
1669: mov rax,[rbp-0x8] ; mov esi,0x6 ; mov rdi,rax ; call 12cb  f_12cb(pointer, 6)  (process_transactions)
167a: mov edi,0x6 ; call 1532                                    f_1532(6)           (print_summary)
1684: mov rax,[rbp-0x8] ; mov rdi,rax ; call 1090 <free@plt>     free(pointer)
1690: mov QWORD PTR [rbp-0x8],0x0                                pointer = NULL
1698: mov eax,0x0 ; leave ; ret                                  return 0
```

```c
/* reconstructed */
int main(void) {
    double opening = g_4010;                 /* account_balance   */
    struct rec *p = f_11c9(6);               /* create_transactions */
    if (p == NULL) { fwrite("Error: could not allocate memory for the transactions\n", 1, 54, stderr); return 1; }
    puts("===== Simple Bank Transaction Processor =====");
    printf("Opening balance: %.2f\n\n", opening);
    f_12cb(p, 6);                            /* process_transactions */
    f_1532(6);                               /* print_summary        */
    free(p);  p = NULL;
    return 0;
}
```

At `-O0`, GCC still rewrote two of my calls. `printf("...\n")` with no format arguments became `puts`, and `fprintf(stderr, "...")` became `fwrite`. That is why `puts` and `fwrite` appear among the imports although the source never calls them.

#### `create_transactions` (0x11c9–0x12ca)

```
11d5: mov    DWORD PTR [rbp-0x14],edi      spill arg1 (count)
11d8: cmp    DWORD PTR [rbp-0x14],0x0
11dc: jle    11e4                          count <= 0  -> return NULL
11de: cmp    DWORD PTR [rbp-0x14],0x6
11e2: jle    11ee                          count <= 6  -> carry on
11e4: mov    eax,0x0 ; jmp 12c9            return NULL
11ee: mov    eax,DWORD PTR [rbp-0x14] ; cdqe            nmemb = (long)count
11f3: mov    esi,0x18                      size = 24  -> one record is 24 bytes
11fb: call   10c0 <calloc@plt>
1200: mov    QWORD PTR [rbp-0x8],rax       list = calloc(count, 24)
1209: jne    1215  ... (return NULL if calloc failed)
1215: mov    DWORD PTR [rbp-0xc],0x0       i = 0
      ...    rax = list + i*24             (i + 2i = 3i, then shl 3 -> 24i)
1241: add    edx,0x3e9                     1001 + i
1247: mov    DWORD PTR [rax],edx           list[i] + 0  = 1001 + i        (int id)
1274: lea    rdx,[rip+0xfa5]   # 2220      table of doubles in .rodata
127b: movsd  xmm0,QWORD PTR [rcx+rdx*1]    rcx = i*8
1280: movsd  QWORD PTR [rax+0x8],xmm0      list[i] + 8  = amounts[i]      (double amount)
12a7: lea    rcx,[rip+0xfa2]   # 2250      "DWDWWD" in .rodata
12ae: movzx  eax,BYTE PTR [rax+rcx*1]
12b2: mov    BYTE PTR [rdx+0x10],al        list[i] + 16 = types[i]        (char type)
12b5: add    DWORD PTR [rbp-0xc],0x1       i++
12bc: cmp    eax,DWORD PTR [rbp-0x14] ; 12bf: jl 1221      while (i < count)
12c5: mov    rax,QWORD PTR [rbp-0x8]       return list
```

```c
/* reconstructed: 24-byte record {int at +0, double at +8, char at +16} */
struct rec *f_11c9(int count) {
    if (count <= 0 || count > 6) return NULL;
    struct rec *list = calloc(count, 24);
    if (list == NULL) return NULL;
    for (int i = 0; i < count; i++) {
        list[i].id     = 1001 + i;
        list[i].amount = table_2220[i];     /* 2500.0, 800.0, 1200.5, 300.25, 5000.0, 750.0 */
        list[i].type   = table_2250[i];     /* "DWDWWD" */
    }
    return list;
}
```

The struct layout comes straight from the offsets: 4-byte `int` at +0, 4 bytes of padding, 8-byte `double` at +8, 1-byte `char` at +16, and padding up to 24 bytes. The table values were decoded from `objdump -s -j .rodata`: for example `0088a340` at 0x2220 is 0x40a3880000000000 = 2500.0.

#### `process_transactions` (0x12cb–0x1531)

```
12d7: mov QWORD PTR [rbp-0x18],rdi ; 12db: mov DWORD PTR [rbp-0x1c],esi    list, count
12de..1316: printf("%-6s %-11s %10s %11s  %s\n","ID","Type","Amount","Balance","Status")
131b: mov    DWORD PTR [rbp-0xc],0x0       i = 0
1327..1344:  t = list + i*24  -> [rbp-0x8]
134c: movzx  eax,BYTE PTR [rax+0x10]       t->type
1350: cmp    al,0x44                       'D'?
1352: jne    13da                          no -> try 'W'
1361: movsd  xmm0,[rip+0x2ca7]  # 4010 ; addsd xmm0,xmm1 ; movsd [4010],xmm0   balance  += amount
137e: movsd  xmm0,[rip+0x2caa]  # 4030 ; addsd xmm0,xmm1 ; movsd [4030],xmm0   deposits += amount
13a8..13d0:  printf(fmt_2063, t->id, "Deposit", t->amount, balance, "OK")    (eax = 2)
13d5: jmp    151e                          skip the other branches
13e2: cmp    al,0x57                       'W'?
13e4: jne    14db                          no -> "Unknown ... SKIPPED"
13fb: comisd xmm0,xmm1                     compare balance (xmm0) with amount (xmm1)
13ff: jb     1487                          balance < amount -> rejected
1416: subsd ... [4010]                     balance     -= amount
1433: addsd ... [4038]                     withdrawals += amount
1447..147d:  printf(fmt_2063, t->id, "Withdrawal", t->amount, balance, "OK")
1487: mov eax,[rip+0x2bb3] # 4040 ; add eax,0x1 ; mov [4040],eax           rejected++ (int)
14ac..14d4:  printf(fmt_2063, t->id, "Withdrawal", ..., "REJECTED (insufficient funds)")
151e: add    DWORD PTR [rbp-0xc],0x1       i++
1522: mov    eax,DWORD PTR [rbp-0xc]
1525: cmp    eax,DWORD PTR [rbp-0x1c]
1528: jl     1327                          while (i < count)
```

```c
/* reconstructed */
void f_12cb(struct rec *list, int count) {
    printf("%-6s %-11s %10s %11s  %s\n", "ID", "Type", "Amount", "Balance", "Status");
    for (int i = 0; i < count; i++) {
        struct rec *t = &list[i];
        if (t->type == 'D') {
            g_4010 += t->amount;  g_4030 += t->amount;                 /* balance, total_deposits */
            printf(fmt, t->id, "Deposit", t->amount, g_4010, "OK");
        } else if (t->type == 'W') {
            if (!(g_4010 < t->amount)) {                               /* amount <= balance */
                g_4010 -= t->amount;  g_4038 += t->amount;             /* total_withdrawals */
                printf(fmt, t->id, "Withdrawal", t->amount, g_4010, "OK");
            } else {
                g_4040++;                                              /* rejected_count (int) */
                printf(fmt, t->id, "Withdrawal", t->amount, g_4010, "REJECTED (insufficient funds)");
            }
        } else
            printf(fmt, t->id, "Unknown", t->amount, g_4010, "SKIPPED");
    }
}
```

#### `print_summary` (0x1532–0x15e7)

```
153e: mov    DWORD PTR [rbp-0x4],edi                       count
1541: lea    rax,[rip+0xb78]   # 20c0 ; call puts@plt      "\n---------------- Summary ..."
1553: lea    rdx,[rip+0xb91]   # 20eb ; mov eax,0x0 ; call printf@plt   ("Transactions processed : %d\n", count)
1569: mov    rax,[rip+0x2ac0]  # 4030 ; movq xmm0,rax ; mov eax,0x1 ; call printf@plt  ("Total deposits ... %10.2f\n")
1589: mov    rax,[rip+0x2aa8]  # 4038 ; ...                                             ("Total withdrawals ...")
15a9: mov    eax,[rip+0x2a91]  # 4040 ; mov esi,eax ; mov eax,0x0 ; call printf@plt   ("Rejected withdrawals : %d\n")
15c5: mov    rax,[rip+0x2a44]  # 4010 ; ... ; call printf@plt                         ("Final account balance ...")
```

`print_summary` takes one `int` argument and only reads the four globals, so it is a reporting function. The names of the globals follow from how the code uses them. 0x4010 starts at 1500.0 and is both added to and subtracted from, so it is the **balance**. 0x4030 is only increased by deposits, and 0x4038 only by accepted withdrawals. 0x4040 is an `int` incremented on rejection.

### B5. One conditional branch and one loop

**Conditional branch: deposit or not?** (in `process_transactions`)
```
1348: mov    rax,QWORD PTR [rbp-0x8]    ; rax = t (the current record)
134c: movzx  eax,BYTE PTR [rax+0x10]    ; load the 1-byte field at offset 16 (type), zero-extended
1350: cmp    al,0x44                    ; compute al - 0x44 ('D') and set the flags
1352: jne    13da                       ; ZF = 0 (not equal) -> jump to the 'W' test at 0x13da
1358: ...                               ; fall through: the deposit block
13d5: jmp    151e                       ; end of the deposit block: jump over the else branches
```
`cmp` subtracts without storing the result. It only sets the flags, and `jne` jumps when the zero flag is clear. The compiler inverts the C condition: `if (type == 'D') {A} else {B}` becomes "if type != 'D' jump to B". Block A runs on the fall-through path and ends with an unconditional `jmp` over B. The ASCII constant also gives the meaning away: 0x44 is `'D'` and the next test, `cmp al,0x57`, is `'W'`.

The withdrawal test uses floating point: `comisd xmm0,xmm1` compares the balance with the amount and sets CF like an unsigned compare. `jb` ("jump if below", CF = 1) goes to the rejection block when balance < amount, which is the inverse of `amount <= balance`. A NaN compares as "unordered", sets CF and would also be rejected, which is the safe outcome.

**Loop: the `for` loop over the records**
```
131b: mov    DWORD PTR [rbp-0xc],0x0    ; i = 0              (initialisation)
1322: jmp    1522                       ; test the condition before the first iteration
1327: ...                               ; loop body (t = list + i*24, the if/else above)
151e: add    DWORD PTR [rbp-0xc],0x1    ; i++                (increment)
1522: mov    eax,DWORD PTR [rbp-0xc]    ; eax = i
1525: cmp    eax,DWORD PTR [rbp-0x1c]   ; compare i with count
1528: jl     1327                       ; signed i < count -> back to the body
152e: nop / leave / ret                 ; loop finished
```
GCC puts the condition at the **bottom** of the loop and jumps to it once before the first iteration. The backward jump `jl 1327` (from 0x1528 to a lower address) is what marks this as a loop. `jl` is a signed comparison (SF ≠ OF), which matches the `int` types of `i` and `count`. Both live on the stack (`[rbp-0xc]`, `[rbp-0x1c]`) because `-O0` keeps every local variable in memory.

**Calling convention seen in the excerpts (System V AMD64 ABI).** Integer and pointer arguments go in `rdi, rsi, rdx, rcx, r8, r9`, and `double` arguments go in `xmm0`, `xmm1`, and so on. For a variadic function such as `printf`, `al` holds the number of vector registers used. That is why there is `mov eax,0x2` before the per-transaction `printf` (amount and balance), `mov eax,0x1` before a single `%.2f`, and `mov eax,0x0` when there is no `double`. Return values come back in `rax`.

### B6. How `printf()` and `calloc()` are reached through dynamic linking

The program does not know where libc will be loaded, so each library call takes four steps (example: `printf`):

1. **Call site:** the program makes a direct, PC-relative call to its own stub: `1316: call 10b0 <printf@plt>`.
2. **PLT stub (`.plt.sec`):** the stub jumps indirectly through the GOT:
   ```
   10b0: endbr64                              ; CET landing pad
   10b4: jmp    QWORD PTR [rip+0x2f06]        ; 0x10ba + 0x2f06 = 0x3fc0  (GOT slot of printf)
   ```
3. **Relocation:** `.rela.plt` tells the loader what goes in that slot:
   ```
   0000000000003fc0  ... R_X86_64_JUMP_SLOT  printf@GLIBC_2.2.5 + 0
   0000000000003fc8  ... R_X86_64_JUMP_SLOT  calloc@GLIBC_2.2.5 + 0
   ```
4. **The loader fills the GOT.** In the file, the slot still points back into the old lazy stub: `objdump -s -j .got` shows `0x1050` at 0x3fc0 (`push 0x2; jmp PLT0`). The binary is marked `BIND_NOW` (`FLAGS_1: NOW`), so `ld-linux-x86-64.so.2` resolves **every** jump slot during start-up, before `main` runs, instead of on the first call. GDB confirms this at the program's `_start`:
   ```
   0x555555557fc0 <printf@got.plt>:  0x00007ffff7c64080 ...
   printf in section .text of /usr/lib/x86_64-linux-gnu/libc.so.6
   calloc in section .text of /usr/lib/x86_64-linux-gnu/libc.so.6
   ```
   The loader then makes the GOT read-only. The `GNU_RELRO` segment (0x3d98–0x4000) covers `.init_array`, `.dynamic` and `.got`. In `strace` this step is the call `mprotect(<base>+0x3000, 4096, PROT_READ)`. Full RELRO stops an attacker from overwriting GOT entries later.

`calloc` (and `malloc`, which the program does not call) follows exactly the same route: `11fb: call 10c0 <calloc@plt>` → `jmp [0x3fc8]` → libc. `__libc_start_main` is reached differently: `_start` calls it straight through its `GLOB_DAT` GOT slot (`call QWORD PTR [rip+0x2ed3]` → 0x3fd8), without a PLT stub. The global `stderr` uses a third mechanism, an `R_X86_64_COPY` relocation. The loader copies libc's `stderr` pointer into the program's own `.bss` at 0x4020, and `main` reads it with an ordinary PC-relative load (`mov rax,[rip+0x2a03] # 4020`).

---

## Part C – Dynamic analysis with `strace`

`strace ./program` was run in a terminal (evidence/10_strace_terminal.txt). The run made **50 system calls of 19 different kinds**. `strace -c` (evidence/12_strace_summary.txt) lists 49 because it leaves out the final `exit_group`, which never returns. In the excerpt below the program's own text that strace echoes after each `write` has been removed for clarity:

```
execve("./program", ["./program"], 0x7ffe9ded3190 /* 103 vars */) = 0
brk(NULL)                               = 0x59c33e017000
mmap(NULL, 8192, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0) = 0x787e9ec22000
access("/etc/ld.so.preload", R_OK)      = -1 ENOENT (No such file or directory)
openat(AT_FDCWD, "/etc/ld.so.cache", O_RDONLY|O_CLOEXEC) = 3
openat(AT_FDCWD, "/usr/lib/x86_64-linux-gnu/libc.so.6", O_RDONLY|O_CLOEXEC) = 3
read(3, "\177ELF\2\1\1\3\0\0\0\0\0\0\0\0\3\0>\0\1\0\0\0 \250\2\0\0\0\0\0"..., 832) = 832
mmap(0x787e9e828000, 1671168, PROT_READ|PROT_EXEC, MAP_PRIVATE|MAP_FIXED|MAP_DENYWRITE, 3, 0x28000) = 0x787e9e828000
close(3)                                = 0
arch_prctl(ARCH_SET_FS, 0x787e9ec07740) = 0
mprotect(0x59c3371bd000, 4096, PROT_READ) = 0
getrandom("\xcb\x22\x13\x60\xe2\x04\x30\x26", 8, GRND_NONBLOCK) = 8
brk(NULL)                               = 0x59c33e017000
brk(0x59c33e038000)                     = 0x59c33e038000
fstat(1, {st_mode=S_IFCHR|0600, st_rdev=makedev(0x88, 0x2), ...}) = 0
write(1, "===== Simple Bank Transaction Pr"..., 46) = 46
write(1, "1001   Deposit        2500.00   "..., 46) = 46
...
write(1, "Final account balance  :    4850"..., 36) = 36
exit_group(0)                           = ?
+++ exited with 0 +++
```

### C1 and C2. System calls observed and their categories

| Category | System calls (count) | What they do in this run |
|---|---|---|
| **Program start-up** (kernel + dynamic loader) | `execve` (1), `access` (1), `openat` (2), `read` (1), `pread64` (2), `fstat` on fd 3 (2), `close` (2), `arch_prctl` (1), `set_tid_address` (1), `set_robust_list` (1), `rseq` (1), `prlimit64` (1), `getrandom` (1) | `execve` replaces the shell's child with `./program`. The kernel maps the ELF and its interpreter. `ld.so` checks `/etc/ld.so.preload`, finds libc through `/etc/ld.so.cache`, then reads libc's ELF header (`read` 832 bytes) and program headers (`pread64`). `arch_prctl(ARCH_SET_FS)` sets the thread pointer used for thread-local storage, and `set_tid_address`, `set_robust_list` and `rseq` register the main thread with the kernel. `prlimit64` reads the 8 MiB stack limit. `getrandom` is called by `__ptmalloc_init` (shown by `strace -k`) and seeds malloc's random tcache key, the value seen in a freed block in Part D |
| **Memory management** | `mmap` (8), `mprotect` (3), `munmap` (1), `brk` (3) | `mmap` maps the loader cache and libc's four segments (r--, r-x, r--, rw-) plus anonymous memory. `mprotect(..., PROT_READ)` applies RELRO to libc, the program and `ld.so`. `munmap` drops the cache. The first `brk(NULL)` comes from `ld.so`, which records the initial program break. The later `brk(NULL)` + `brk(+0x21000)` pair creates the **heap** for `calloc` |
| **Input/output** | `fstat(1)` (1), `write(1, …)` (16) | stdio checks what stdout is, then writes the report |
| **Program termination** | `exit_group(0)` (1) | Ends the process with status 0 |

Most of the system calls happen before the first line of `main` runs. Only `brk` ×2, `fstat(1)`, the 16 `write`s and `exit_group` come from the program's own work.

### C3. How `calloc()`/`malloc()` and `printf()` relate to the system calls

`calloc` and `printf` are **library functions**, not system calls. They run in user space and call the kernel only when they have to. `strace -k` prints the user-space call stack behind each system call, which makes the link visible (evidence/13_strace_stack_traces.txt):

```
brk(0x555886df3000)                     = 0x555886df3000
 > libc.so.6(__brk+0xb)
 > libc.so.6(__GI___sbrk+0x68)
 > libc.so.6(__glibc_morecore+0x16)
 > libc.so.6(_int_malloc+0x14b4)
 > libc.so.6(__libc_calloc2+0x40)
 > program() [0x1200]        <- return address after "11fb: call calloc@plt" in create_transactions
 > program() [0x160b]        <- return address after "1606: call 11c9" in main
 > libc.so.6(__libc_start_call_main+0x81)
 > program() [0x1105]        <- return address after the call in _start
```

- **Memory allocation:** the first `calloc(6, 24)` finds no heap. The allocator calls `sbrk`, which issues `brk(NULL)` to read the current program break and then `brk(old + 0x21000)` to move it up by **132 KiB**. The program asked for only 144 bytes (one 160-byte chunk with its header). `malloc` takes memory from the kernel in large blocks and serves later requests, such as stdout's 1024-byte buffer (checked in GDB: `stdout->_IO_buf_end - stdout->_IO_buf_base = 1024`), from that arena **without further system calls**. `free()` made **no** system call either. The chunk went onto glibc's per-thread free list (tcache, visible in Part D), and the memory is returned to the kernel only when the process exits. Very large requests (≥ 128 KiB by default) would use `mmap` instead of `brk`.
- **Terminal output:** `printf` formats into the stdout buffer in user space. The first output operation allocates that buffer and calls `fstat(1)` to see what stdout is (`_IO_file_doallocate` in the stack trace). `S_IFCHR` on `/dev/pts/2` is a terminal, so stdout is **line-buffered**, and every completed line is flushed with one `write(1, …)`. The stack for the first transaction line ends in `printf → __vfprintf_internal → _IO_file_xsputn → _IO_do_write → write`, called from `program() [0x13d5]`, just after the deposit branch's `call printf@plt` at 0x13d0.
- **Experiment: output to a pipe.** Running `strace ./program | cat` changes the result. `fstat(1)` reports `S_IFIFO`, stdout becomes **fully buffered**, and the whole 630-byte report leaves in **one** `write(1, …, 630)`, issued from `exit → __run_exit_handlers → _IO_cleanup → _IO_flush_all` (evidence/11_strace_pipe.txt and 13_strace_stack_traces.txt). The same 15 `printf`/`puts` calls produce 16 `write`s or 1 `write` depending on buffering, so `printf` calls and `write` system calls do not map one to one.

### C4. Termination

```
exit_group(0)                           = ?
+++ exited with 0 +++
 > libc.so.6(__GI__exit+0x18)
 > libc.so.6(__run_exit_handlers+0x176)
 > libc.so.6(__GI_exit+0x1e)
 > libc.so.6(__libc_start_call_main+0x88)
```
When `main` returns 0, `__libc_start_call_main` calls `exit(0)`. `exit` runs the `atexit` handlers and flushes the stdio buffers, then `_exit` issues **`exit_group(0)`**, which ends every thread of the process. strace prints `= ?` because this system call never returns.

---

## Part D – Debugging and memory inspection with GDB

`program_debug` was built with `gcc -Wall -O0 -g -fno-inline`. The commands are in `gdb_commands.gdb`, and the full session is in evidence/14_gdb_session.txt.

### D1. Breakpoints at `_start`, `main()` and a user-defined function

```
(gdb) break _start
Breakpoint 1 at 0x10e0
(gdb) break main
Breakpoint 2 at 0x15f4: file program.c, line 133.
(gdb) break process_transactions
Breakpoint 3 at 0x12de: file program.c, line 88.
(gdb) run
Breakpoint 1.2, 0x00007ffff7fe32c0 in _start () from /lib64/ld-linux-x86-64.so.2
(gdb) x/3gx $sp
0x7fffffffd8b0:	0x0000000000000001	0x00007fffffffddaf     <- argc = 1, argv[0]
0x7fffffffd8c0:	0x0000000000000000                         <- argv[1] = NULL
(gdb) continue
Breakpoint 1.1, 0x00005555555550e0 in _start ()
=> 0x5555555550e0 <_start>:	endbr64
   0x5555555550f8 <_start+24>:	lea    rdi,[rip+0x4e9]        # 0x5555555555e8 <main>
   0x5555555550ff <_start+31>:	call   QWORD PTR [rip+0x2ed3]        # 0x555555557fd8
(gdb) continue
Breakpoint 2, main () at program.c:133
```

`break _start` resolved to **two locations**, because the dynamic loader also has a `_start`. The first stop is `ld-linux-x86-64.so.2`'s `_start`. The kernel transfers control to the `PT_INTERP` program first, and the stack it prepared holds `argc` and `argv`. The loader maps libc and resolves the GOT, and only then jumps to the program's own entry point: `0x10e0` + load base `0x555555554000` = `0x5555555550e0`. GDB disables ASLR, which is why the base is the same on every run. The breakpoints on `main` and `process_transactions` sit just after each function's prologue (0x15f4, 0x12de).

### D2. The call stack

```
(gdb) bt                                   # inside process_transactions
#0  process_transactions (list=0x555555559010, count=6) at program.c:88
#1  0x000055555555567a in main () at program.c:145
#2  0x00007ffff7c2a601 in __libc_start_call_main (main=main@entry=0x5555555555e8 <main>, argc=argc@entry=1, ...)
#3  0x00007ffff7c2a718 in __libc_start_main_impl (main=0x5555555555e8 <main>, argc=1, ...)
#4  0x0000555555555105 in _start ()
(gdb) x/2gx $rbp
0x7fffffffd760:	0x00007fffffffd780	0x000055555555567a
(gdb) info symbol *(long *)($rbp + 8)
main + 146 in section .text of .../program_debug
```

The stack shows the whole call chain: `_start → __libc_start_main → main → process_transactions`. `set backtrace past-main on` shows the frames below `main`. The frame is laid out exactly as the prologue builds it: `[rbp]` holds main's saved `rbp` (0x7fffffffd780), and `[rbp+8]` holds the return address 0x55555555567a. That is `main + 146`, the instruction after `call process_transactions` (file offset 0x167a, the same return address `strace -k` reported).

### D3. Inspecting a global variable, the heap records and a stack variable

**Global variable (`.data` and `.bss`):**
```
(gdb) print account_balance
$1 = 1500
(gdb) print &account_balance
$2 = (double *) 0x555555558010 <account_balance>
(gdb) info symbol &account_balance
account_balance in section .data of .../program_debug
(gdb) x/gx &account_balance
0x555555558010 <account_balance>:	0x4097700000000000        <- the same bytes objdump found in .data
(gdb) info symbol &total_deposits
total_deposits in section .bss of .../program_debug
```
A hardware watchpoint (`watch account_balance`) stopped the program every time the global changed inside the loop: 1500 → 4000 → 3200 → 4400.5 → 4100.25 → 4850.25. There were five changes for six transactions. At the last stop `i` was 5, which confirms that transaction 1005 (index 4) was rejected and left the balance untouched. `rejected_count` was 1.

**Heap: the records returned by `calloc()`:**
```
(gdb) print transactions
$9 = (struct Transaction *) 0x555555559010
(gdb) print sizeof(struct Transaction)
$10 = 24
(gdb) print *transactions@6
$11 = {{id = 1001, amount = 2500, type = 68 'D'}, {id = 1002, amount = 800, type = 87 'W'},
       {id = 1003, amount = 1200.5, type = 68 'D'}, {id = 1004, amount = 300.25, type = 87 'W'},
       {id = 1005, amount = 5000, type = 87 'W'}, {id = 1006, amount = 750, type = 68 'D'}}
(gdb) print (char *)&transactions[1] - (char *)&transactions[0]
$14 = 24
(gdb) x/18gx transactions
0x555555559010:	0x00000000000003e9	0x40a3880000000000    <- id 1001 (+padding) | amount 2500.0
0x555555559020:	0x0000000000000044	0x00000000000003ea    <- type 'D' (+7 padding) | next record
...
```
The raw dump shows the layout found in Part B: `id` at +0, `amount` at +8, `type` at +16, a 24-byte stride, and padding bytes that are zero because `calloc` clears the block.

After `free(transactions)` the same address showed `0x0000000555555559  0x282888c30a014fa0`. glibc reused the first 16 bytes of the freed block for its tcache free-list pointer (protected by "safe-linking", `address >> 12`) and a random key that detects double frees. So `transactions[0]` was already corrupted after `free()`, which is why the program sets the pointer to `NULL`.

**Local variables on the stack:**
```
(gdb) info locals                      # in main, after create_transactions returned
opening_balance = 1500
transactions = 0x555555559010
(gdb) print &opening_balance
$5 = (double *) 0x7fffffffd770         <- rbp - 0x10   ([rbp-0x10] in the disassembly)
(gdb) print &transactions
$6 = (struct Transaction **) 0x7fffffffd778   <- rbp - 0x8
(gdb) print &i                         # in process_transactions
$16 = (int *) 0x7fffffffd754           <- rbp - 0xc    ([rbp-0xc] in the disassembly)
```

### D4. Stack, heap and global memory in this program

`info proc mappings` places each address in a different region:

```
0x0000555555558000 0x0000555555559000  rw-p  .../program_debug   <- .data/.bss: account_balance 0x555555558010
0x0000555555559000 0x000055555557a000  rw-p  [heap]              <- transactions  0x555555559010 (132 KiB = the brk)
0x00007ffffffdd000 0x00007ffffffff000  rw-p  [stack]             <- opening_balance 0x7fffffffd770, i 0x7fffffffd754
```

| | Global (`.data`/`.bss`) | Heap | Stack |
|---|---|---|---|
| Example | `account_balance`, `total_deposits`, `rejected_count` | the 6 × 24-byte `struct Transaction` block | `opening_balance`, the `transactions` pointer, `i`, `t` |
| Created | at load time: `.data` is copied from the file, `.bss` is zero-filled | at run time by `calloc`, which grew the heap with `brk` | when a function is entered (`push rbp; sub rsp,N`) |
| Lifetime | the whole run | until `free()` | until the function returns (`leave; ret`) |
| Size fixed at | compile time | run time (`count` × 24) | compile time, per frame |
| Accessed in assembly by | RIP-relative address `[rip+0x2a14]` | pointer + offset `[rax+0x8]` | frame offset `[rbp-0xc]` |
| Managed by | linker and loader | the programmer (`calloc`/`free`) | the compiler |
| Address seen | 0x5555555580xx (just above the code) | 0x5555555590xx (grows **up**) | 0x7fffffffd7xx (near the top of user space, grows **down**) |

All three regions hold one transaction's money at different times. Six records live in the heap because their number is decided at run time and must outlive `create_transactions()`. The running totals are globals because three functions share them. `i` and `t` are stack locals that exist only while `process_transactions()` runs. The stack also stores the return address (`main + 146`), which links the frames together.

---

## The whole run, from ELF loading to termination

1. **`execve`** – the kernel reads the ELF and program headers, maps the four `LOAD` segments at a random base, finds `PT_INTERP` and starts `ld-linux-x86-64.so.2` at its own `_start` (GDB stop 1).
2. **Dynamic loading** – `ld.so` finds and maps `libc.so.6` (`openat`, `read`, `mmap`). It applies all relocations at once because of `BIND_NOW`: `RELATIVE`, `GLOB_DAT`, `JUMP_SLOT`, and the `COPY` of `stderr`. It sets up TLS (`arch_prctl`) and makes the RELRO pages read-only (`mprotect`).
3. **Entry point 0x10e0** – the program's `_start` calls `__libc_start_main(main = 0x15e8, …)` through the GOT (GDB stop 2).
4. **`main`** – `create_transactions` → `calloc` → `brk` (the heap appears); `process_transactions` and `print_summary` → `printf` → `write`; `free` (no system call).
5. **`return 0`** – `exit(0)` flushes stdio and runs the exit handlers, then `exit_group(0)` ends the process.
