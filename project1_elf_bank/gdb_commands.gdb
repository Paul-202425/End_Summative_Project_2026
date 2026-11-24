# gdb_commands.gdb - Part D: debugging and memory inspection of program_debug
#
# Run non-interactively (collect_evidence.sh does this inside a pseudo-terminal
# so that the program's own output stays line-buffered and in order):
#     gdb -q -batch -x gdb_commands.gdb ./program_debug
#
# GDB disables ASLR for the program it starts, so the addresses are the same on
# every run (the PIE is loaded at 0x555555554000).

set pagination off
set confirm off
set style enabled off
set debuginfod enabled off
set disassembly-flavor intel
set backtrace past-main on

echo \n================ D1. Breakpoints ================\n
break _start
break main
break process_transactions
info breakpoints

echo \n================ Stop 1: _start of the dynamic loader ================\n
run
info symbol $pc
x/2i $pc
echo --- initial process stack built by the kernel: argc, argv[0], argv[1]=NULL ---\n
x/3gx $sp
x/s *(char **)($sp + 8)

echo \n================ Stop 2: _start of the program (ELF entry point 0x10e0) ================\n
continue
info symbol $pc
x/12i $pc
bt
echo --- GOT jump slots 0x3fb0-0x3fd0 (free, puts, printf, calloc, fwrite) after the loader ran ---\n
echo --- (BIND_NOW: already resolved before main; the file itself holds 0x1030..0x1070 here) ---\n
x/5gx 0x555555557fb0
info symbol *(long *)0x555555557fb0
info symbol *(long *)0x555555557fc0
info symbol *(long *)0x555555557fc8

echo \n================ Stop 3: main() ================\n
continue
echo --- D2. call stack at main (backtrace past-main is on) ---\n
bt
info frame

echo \n================ D3a. Global variables ================\n
print account_balance
print &account_balance
info symbol &account_balance
x/gx &account_balance
print total_deposits
print &total_deposits
info symbol &total_deposits

echo \n================ D3c. Local variables on main's stack ================\n
next
next
info locals
print &opening_balance
print &transactions
print $rsp
print $rbp

echo \n================ D3b. Heap: the transaction records returned by calloc() ================\n
print transactions
ptype struct Transaction
print sizeof(struct Transaction)
print *transactions@6
print transactions[4]
print &transactions[1]
print (char *)&transactions[1] - (char *)&transactions[0]
echo --- raw dump: 6 records x 24 bytes = 18 quadwords ---\n
x/18gx transactions

echo \n================ Which memory region holds each address? ================\n
info proc mappings

echo \n================ Stop 4: process_transactions() ================\n
continue
echo --- D2. call stack inside a user-defined function ---\n
bt
info args
info frame
echo --- saved rbp and return address at the top of this stack frame ---\n
x/2gx $rbp
info symbol *(long *)($rbp + 8)

echo \n================ Watching the global balance change inside the loop ================\n
watch account_balance
continue
bt 2
print i
print &i
print t
print *t
info locals
continue
print i
continue
print i
continue
print i
continue
echo --- transaction 1005 (index 4) was rejected, so the balance did not change for it ---\n
print i
print rejected_count
delete

echo \n================ Back in main after process_transactions returns ================\n
finish
bt
print total_deposits
print total_withdrawals
print account_balance
echo --- stdout's buffer (allocated from the heap by the first puts) and its line-buffered flag ---\n
print stdout->_IO_buf_end - stdout->_IO_buf_base
print/x stdout->_flags & 0x200
next

echo \n================ Heap block before and after free() ================\n
set $blk = transactions
x/6gx $blk
next
echo --- after free(): the allocator reuses the first 16 bytes for its free-list pointer and key ---\n
x/6gx $blk
next
print transactions

echo \n================ Program termination ================\n
catch syscall exit_group
continue
bt
continue
