; =============================================================================
; sensor_stats.asm - Sensor data validation and analysis in x86-64 assembly
;
; Project 2: Assembly-Based Sensor Data Validation and Analysis
;
; Assembler   : NASM (tested with NASM 3.01), 64-bit ELF output
; Linker      : GNU ld (tested with binutils 2.46)
; Environment : Linux x86-64. The program uses Linux system calls directly
;               (open, read, write, close, exit); it does not use the C library.
;
; Build:   nasm -f elf64 -g -F dwarf -o sensor_stats.o sensor_stats.asm
;          ld -o sensor_stats sensor_stats.o
; Run:     ./sensor_stats                 read sensor_readings.txt
;          ./sensor_stats FILE            read FILE instead
;          ./sensor_stats -v [FILE]       also print how every record was classified
;
; A record is one line of the file. Validation rules:
;   * A line ends with LF ("\n") or CRLF ("\r\n"); the CR is never part of the value.
;   * Spaces and tabs before and after the number are ignored.
;   * An optional sign ('+' or '-') may come directly before the digits.
;   * Everything else must be decimal digits (at least one).
;   * The value must be in the range 0..100 inclusive ("-0" is 0, so it is valid).
;   * An empty line, or a line holding only spaces/tabs, is an invalid record.
;   * A last line without a newline is still a record. A newline at the very end
;     of the file does not create an extra, empty record.
;
; Exit status: 0 success | 1 file cannot be opened or bad arguments | 2 read error
; =============================================================================

default rel                     ; every [label] memory reference is RIP-relative

%ifndef BUF_SIZE
%define BUF_SIZE 4096           ; bytes per read() call (tests rebuild with tiny sizes)
%endif

; ---- Linux x86-64 system call numbers (number in rax, arguments in rdi, rsi, rdx)
SYS_READ        equ 0
SYS_WRITE       equ 1
SYS_OPEN        equ 2
SYS_CLOSE       equ 3
SYS_EXIT        equ 60

STDOUT          equ 1
STDERR          equ 2
O_RDONLY        equ 0

; ---- validation limits
MAX_VALID       equ 100         ; valid measurements are 0..100
CLAMP_VALUE     equ MAX_VALID + 1   ; larger numbers are stored as 101 (invalid, no overflow)

; ---- parser states, kept in rbx while one record is being read
ST_START        equ 0           ; only blanks so far (empty if the line ends now)
ST_SIGN         equ 1           ; read a '+' or '-'; a digit must come next
ST_DIGITS       equ 2           ; inside the digits
ST_TRAIL        equ 3           ; blanks after the digits; only more blanks may follow
ST_BAD          equ 4           ; a character that is not allowed; skip to end of line

; ---- classification of a finished record (for the -v listing)
R_VALID         equ 0
R_EMPTY         equ 1
R_NOT_INT       equ 2
R_RANGE         equ 3

LINE_SHOW       equ 40          ; -v echoes at most this many characters of a record
OUT_SIZE        equ 4096        ; size of the stdout output buffer

; -----------------------------------------------------------------------------
; Register usage in the main loop (all of these survive syscall and the helpers):
;   r12 = file descriptor of the open input file
;   r13 = address of the next unread byte in buffer
;   r14 = address one past the last valid byte in buffer
;   r15 = numeric value of the current record (never above 101)
;   rbx = parser state (ST_*)
;   rbp = 1 if the current record has a '-' sign, otherwise 0
; The counters and statistics are kept in memory (section .bss).
; -----------------------------------------------------------------------------

; STRING name, "text"  ->  label 'name' plus the constant 'name_len'
%macro STRING 2+
%1:     db %2
%1_len  equ $ - %1
%endmacro

section .data
default_file:   db "sensor_readings.txt", 0

STRING lbl_total,     "Total records: "
STRING lbl_valid,     "Valid measurements: "
STRING lbl_invalid,   "Invalid measurements: "
STRING lbl_sum,       "Sum of valid measurements: "
STRING lbl_min,       "Minimum measurement: "
STRING lbl_max,       "Maximum measurement: "
STRING txt_na,        "N/A"
STRING txt_newline,   10

STRING txt_record,    "Record "
STRING txt_open_q,    ': "'
STRING txt_close_q,   '" -> '
STRING txt_dots,      "..."
STRING why_valid,     "valid ("
STRING why_valid_end, ")", 10
STRING why_empty,     "INVALID: empty record", 10
STRING why_not_int,   "INVALID: not an integer", 10
STRING why_range,     "INVALID: out of range (0-100)", 10

STRING err_open,      "Error: cannot open '"
STRING err_read,      "Error: cannot read '"
STRING err_sep,       "': "
STRING err_code,      "error code "
STRING err_usage,     "Usage: sensor_stats [-v] [FILE]", 10, "  FILE defaults to sensor_readings.txt; -v lists every record", 10

; errno values the program explains in words; anything else is printed as a number
STRING e_noent,       "No such file or directory"       ; ENOENT  = 2
STRING e_acces,       "Permission denied"               ; EACCES  = 13
STRING e_notdir,      "Not a directory"                 ; ENOTDIR = 20
STRING e_isdir,       "Is a directory"                  ; EISDIR  = 21

section .bss
buffer:         resb BUF_SIZE   ; file data, refilled by every read()
outbuf:         resb OUT_SIZE   ; text waiting to be written to stdout
numbuf:         resb 24         ; scratch space for number-to-text conversion
line_text:      resb LINE_SHOW + 4  ; printable copy of the current record (-v)

outpos:         resq 1          ; number of bytes waiting in outbuf
filename:       resq 1          ; address of the file name string
line_len:       resq 1          ; bytes used in line_text

total_count:    resq 1          ; records seen
valid_count:    resq 1          ; records that passed validation
invalid_count:  resq 1          ; records that failed validation
sum_valid:      resq 1          ; sum of the valid measurements
min_valid:      resq 1          ; smallest valid measurement
max_valid:      resq 1          ; largest valid measurement

verbose:        resb 1          ; 1 when -v was given
file_given:     resb 1          ; 1 once a file name argument was seen
line_pending:   resb 1          ; 1 if the current line has at least one character
line_cut:       resb 1          ; 1 if the record was too long to echo in full

section .text
global _start

; =============================================================================
; _start: read the command line, open the file, process it, print the report
; =============================================================================
_start:
    ; ---- Command line. The kernel leaves argc at [rsp] and the argv pointers
    ; ---- after it: argv[0] at [rsp+8], argv[1] at [rsp+16], ...
    mov     rcx, [rsp]                  ; rcx = argc
    lea     rsi, [default_file]
    mov     [filename], rsi             ; default input file
    mov     r8, 1                       ; r8 = index of the argument being checked
.next_arg:
    cmp     r8, rcx
    jae     .args_done                  ; loop over argv[1] .. argv[argc-1]
    mov     rdi, [rsp + 8 + r8*8]       ; rdi = argv[r8]
    cmp     byte [rdi], '-'
    jne     .file_arg
    cmp     byte [rdi + 1], 'v'         ; the only option is exactly "-v"
    jne     usage_error
    cmp     byte [rdi + 2], 0
    jne     usage_error
    mov     byte [verbose], 1
    jmp     .arg_checked
.file_arg:
    cmp     byte [file_given], 0        ; only one file name is allowed
    jne     usage_error
    mov     byte [file_given], 1
    mov     [filename], rdi
.arg_checked:
    inc     r8
    jmp     .next_arg
.args_done:

    ; ---- FILE HANDLING 1: open(filename, O_RDONLY).
    ; ---- On success rax holds a file descriptor (>= 0); on failure the
    ; ---- kernel returns -errno, so a negative rax means the open failed.
    mov     eax, SYS_OPEN
    mov     rdi, [filename]
    mov     esi, O_RDONLY
    xor     edx, edx                    ; mode (unused for O_RDONLY)
    syscall
    test    rax, rax
    js      open_failed
    mov     r12, rax                    ; keep the file descriptor in r12

    ; ---- start the first record with a clean parser state
    mov     rbx, ST_START
    xor     r15d, r15d
    xor     ebp, ebp

; -----------------------------------------------------------------------------
; FILE HANDLING 2: read(fd, buffer, BUF_SIZE) in a loop. The file is processed
; one buffer at a time, so it can be larger than the buffer. The parser state
; lives in registers, so a record may start in one buffer and end in the next.
; -----------------------------------------------------------------------------
read_chunk:
    mov     eax, SYS_READ
    mov     rdi, r12
    lea     rsi, [buffer]
    mov     edx, BUF_SIZE
    syscall                             ; rax = bytes read, 0 at end of file, < 0 on error
    test    rax, rax
    js      read_failed
    jz      end_of_file
    lea     r13, [buffer]               ; r13 = first byte of the new data
    lea     r14, [r13 + rax]            ; r14 = one past the last byte

; -----------------------------------------------------------------------------
; MEMORY TRAVERSAL: examine the buffer one character at a time.
; Each character is first sorted into a class (newline, blank, digit, sign,
; other); the class and the current state decide the next state.
; -----------------------------------------------------------------------------
next_char:
    cmp     r13, r14
    jae     read_chunk                  ; buffer used up -> read the next block
    movzx   eax, byte [r13]             ; al = current character
    inc     r13

    cmp     al, 10                      ; LF marks a line boundary: the record ends
    je      end_of_line

    mov     byte [line_pending], 1      ; this line has content (matters at EOF)
    call    remember_char               ; keep a printable copy for -v

    cmp     al, 13                      ; CR: part of a CRLF line ending -> treat as blank
    je      blank_char
    cmp     al, ' '
    je      blank_char
    cmp     al, 9                       ; tab
    je      blank_char
    cmp     al, '0'                     ; digits are '0'..'9' (0x30..0x39)
    jb      not_a_digit
    cmp     al, '9'
    ja      not_a_digit

    ; ---- NUMERIC CONVERSION: a digit.
    ; ---- A digit is allowed in ST_START, ST_SIGN and ST_DIGITS. After the
    ; ---- trailing blanks (ST_TRAIL) or in a bad record (ST_BAD) it is illegal.
    cmp     rbx, ST_TRAIL
    jae     bad_char
    mov     rbx, ST_DIGITS
    sub     eax, '0'                    ; ASCII code -> digit value 0..9
    imul    r15, r15, 10                ; value = value * 10 + digit
    add     r15, rax
    cmp     r15, MAX_VALID
    jbe     next_char
    mov     r15, CLAMP_VALUE            ; above 100 is invalid anyway; clamping keeps
    jmp     next_char                   ; the value small, so huge numbers cannot overflow

not_a_digit:
    cmp     al, '+'
    je      plus_sign
    cmp     al, '-'
    jne     bad_char                    ; any other character makes the record invalid
    cmp     rbx, ST_START               ; a sign is only allowed before the digits
    jne     bad_char
    mov     ebp, 1                      ; remember that the number is negative
    mov     rbx, ST_SIGN
    jmp     next_char
plus_sign:
    cmp     rbx, ST_START
    jne     bad_char
    mov     rbx, ST_SIGN
    jmp     next_char

blank_char:
    cmp     rbx, ST_DIGITS
    jne     .not_after_digits
    mov     rbx, ST_TRAIL               ; first blank after the number
    jmp     next_char
.not_after_digits:
    cmp     rbx, ST_SIGN                ; "- 5": a blank between sign and digits
    je      bad_char
    jmp     next_char                   ; START, TRAIL or BAD: a blank changes nothing

bad_char:
    mov     rbx, ST_BAD
    jmp     next_char

end_of_line:
    call    finish_record               ; classify the record, update the statistics
    jmp     next_char

end_of_file:
    cmp     byte [line_pending], 0      ; a last line without '\n' is still a record
    je      .close_file
    call    finish_record
.close_file:
    ; ---- FILE HANDLING 3: close(fd), then report and exit with status 0
    mov     eax, SYS_CLOSE
    mov     rdi, r12
    syscall
    call    print_report
    xor     edi, edi
    jmp     exit_program

; =============================================================================
; finish_record: called at every line boundary (and at EOF for a final line
; without '\n'). VALIDATION happens here, then the STATISTICS are updated:
;   ST_START             -> empty record                      (invalid)
;   ST_SIGN or ST_BAD    -> not an integer                    (invalid)
;   ST_DIGITS / ST_TRAIL -> an integer; check 0 <= value <= 100
; For a valid value v:  sum += v;  min = smaller(min, v);  max = larger(max, v)
; =============================================================================
finish_record:
    inc     qword [total_count]
    cmp     rbx, ST_START
    je      .empty
    cmp     rbx, ST_SIGN
    je      .not_integer
    cmp     rbx, ST_BAD
    je      .not_integer

    ; ---- well-formed integer: range check
    test    ebp, ebp
    jz      .check_upper
    test    r15, r15                    ; negative and not zero -> below 0
    jnz     .out_of_range
.check_upper:
    cmp     r15, MAX_VALID              ; unsigned compare: value > 100 ?
    ja      .out_of_range

    ; ---- valid measurement: update min, max, sum and the valid counter
    cmp     qword [valid_count], 0
    jne     .compare_min
    mov     [min_valid], r15            ; the first valid value is both min and max
    mov     [max_valid], r15
    jmp     .add_to_sum
.compare_min:
    cmp     r15, [min_valid]
    jae     .compare_max                ; not smaller -> keep the old minimum
    mov     [min_valid], r15
.compare_max:
    cmp     r15, [max_valid]
    jbe     .add_to_sum                 ; not larger -> keep the old maximum
    mov     [max_valid], r15
.add_to_sum:
    add     [sum_valid], r15            ; 64-bit sum: cannot overflow in practice
    inc     qword [valid_count]
    mov     eax, R_VALID
    jmp     .listed

.empty:
    mov     eax, R_EMPTY
    jmp     .count_invalid
.not_integer:
    mov     eax, R_NOT_INT
    jmp     .count_invalid
.out_of_range:
    mov     eax, R_RANGE
.count_invalid:
    inc     qword [invalid_count]

.listed:
    cmp     byte [verbose], 0
    je      .reset
    call    print_record_line           ; eax = classification

.reset:
    ; ---- prepare for the next record
    mov     rbx, ST_START
    xor     r15d, r15d
    xor     ebp, ebp
    mov     byte [line_pending], 0
    mov     byte [line_cut], 0
    mov     qword [line_len], 0
    ret

; =============================================================================
; remember_char: in -v mode keep a printable copy of the current record.
; in:  al = character (never LF). CR and tab are stored as "\r" and "\t".
; Keeps rax intact. Uses rcx, rdx.
; =============================================================================
remember_char:
    cmp     byte [verbose], 0
    je      .done
    mov     rcx, [line_len]
    cmp     rcx, LINE_SHOW
    jae     .too_long
    lea     rdx, [line_text]
    cmp     al, 13
    je      .escape_r
    cmp     al, 9
    je      .escape_t
    mov     [rdx + rcx], al
    inc     rcx
    jmp     .stored
.escape_r:
    mov     byte [rdx + rcx], 92        ; '\'
    mov     byte [rdx + rcx + 1], 'r'
    add     rcx, 2
    jmp     .stored
.escape_t:
    mov     byte [rdx + rcx], 92
    mov     byte [rdx + rcx + 1], 't'
    add     rcx, 2
.stored:
    mov     [line_len], rcx
    ret
.too_long:
    mov     byte [line_cut], 1
.done:
    ret

; =============================================================================
; print_record_line (-v):  Record N: "text" -> classification
; in: eax = R_VALID / R_EMPTY / R_NOT_INT / R_RANGE (value in r15 if valid)
; =============================================================================
print_record_line:
    push    rax
    lea     rsi, [txt_record]
    mov     edx, txt_record_len
    call    out_str
    mov     rax, [total_count]
    call    out_num
    lea     rsi, [txt_open_q]
    mov     edx, txt_open_q_len
    call    out_str
    lea     rsi, [line_text]
    mov     rdx, [line_len]
    call    out_str
    cmp     byte [line_cut], 0
    je      .quote_closed
    lea     rsi, [txt_dots]
    mov     edx, txt_dots_len
    call    out_str
.quote_closed:
    lea     rsi, [txt_close_q]
    mov     edx, txt_close_q_len
    call    out_str
    pop     rax
    cmp     eax, R_VALID
    je      .valid
    cmp     eax, R_EMPTY
    je      .empty
    cmp     eax, R_NOT_INT
    je      .not_int
    lea     rsi, [why_range]
    mov     edx, why_range_len
    jmp     out_str                     ; tail call: out_str returns to our caller
.empty:
    lea     rsi, [why_empty]
    mov     edx, why_empty_len
    jmp     out_str
.not_int:
    lea     rsi, [why_not_int]
    mov     edx, why_not_int_len
    jmp     out_str
.valid:
    lea     rsi, [why_valid]
    mov     edx, why_valid_len
    call    out_str
    mov     rax, r15
    call    out_num
    lea     rsi, [why_valid_end]
    mov     edx, why_valid_end_len
    jmp     out_str

; =============================================================================
; print_report: the six summary lines in the required format.
; Minimum and maximum are "N/A" when there is no valid measurement.
; =============================================================================
print_report:
    cmp     byte [verbose], 0           ; in -v mode, separate the listing from the summary
    je      .summary
    lea     rsi, [txt_newline]
    mov     edx, txt_newline_len
    call    out_str
.summary:
    lea     rsi, [lbl_total]
    mov     edx, lbl_total_len
    mov     rax, [total_count]
    call    print_label_number
    lea     rsi, [lbl_valid]
    mov     edx, lbl_valid_len
    mov     rax, [valid_count]
    call    print_label_number
    lea     rsi, [lbl_invalid]
    mov     edx, lbl_invalid_len
    mov     rax, [invalid_count]
    call    print_label_number
    lea     rsi, [lbl_sum]
    mov     edx, lbl_sum_len
    mov     rax, [sum_valid]
    call    print_label_number

    cmp     qword [valid_count], 0
    je      .no_valid_values
    lea     rsi, [lbl_min]
    mov     edx, lbl_min_len
    mov     rax, [min_valid]
    call    print_label_number
    lea     rsi, [lbl_max]
    mov     edx, lbl_max_len
    mov     rax, [max_valid]
    call    print_label_number
    jmp     out_flush

.no_valid_values:
    lea     rsi, [lbl_min]
    mov     edx, lbl_min_len
    call    print_label_na
    lea     rsi, [lbl_max]
    mov     edx, lbl_max_len
    call    print_label_na
    jmp     out_flush

; print_label_number: rsi/rdx = label, rax = value  ->  "label<value>\n"
print_label_number:
    push    rax
    call    out_str
    pop     rax
    call    out_num
    lea     rsi, [txt_newline]
    mov     edx, txt_newline_len
    jmp     out_str

; print_label_na: rsi/rdx = label  ->  "labelN/A\n"
print_label_na:
    call    out_str
    lea     rsi, [txt_na]
    mov     edx, txt_na_len
    call    out_str
    lea     rsi, [txt_newline]
    mov     edx, txt_newline_len
    jmp     out_str

; =============================================================================
; Output helpers. Text for stdout is collected in outbuf and written with as
; few write() calls as possible. Error messages go straight to stderr.
; =============================================================================

; out_num: append the unsigned value in rax as decimal text
out_num:
    call    utoa
    jmp     out_str

; utoa: unsigned 64-bit rax -> decimal digits. Out: rsi = first digit, rdx = count.
; Repeated division by 10 produces the digits from right to left.
utoa:
    lea     rsi, [numbuf + 20]          ; 20 digits are enough for any 64-bit value
    mov     r8, rsi
    mov     ecx, 10
.next_digit:
    xor     edx, edx
    div     rcx                         ; rax = rax / 10, rdx = remainder (the digit)
    add     dl, '0'
    dec     rsi
    mov     [rsi], dl
    test    rax, rax
    jnz     .next_digit                 ; runs at least once, so 0 becomes "0"
    mov     rdx, r8
    sub     rdx, rsi
    ret

; out_str: append rdx bytes from address rsi to outbuf, flushing when it is full
out_str:
    test    rdx, rdx
    jz      .done
.copy_byte:
    mov     rax, [outpos]
    cmp     rax, OUT_SIZE
    jb      .has_room
    push    rsi
    push    rdx
    call    out_flush
    pop     rdx
    pop     rsi
    xor     eax, eax
.has_room:
    lea     rdi, [outbuf]
    mov     cl, [rsi]
    mov     [rdi + rax], cl
    inc     rax
    mov     [outpos], rax
    inc     rsi
    dec     rdx
    jnz     .copy_byte
.done:
    ret

; out_flush: write everything waiting in outbuf to stdout
out_flush:
    mov     rdx, [outpos]
    lea     rsi, [outbuf]
    mov     edi, STDOUT
    call    write_all
    mov     qword [outpos], 0
    ret

; err_str: write rdx bytes at rsi to stderr
err_str:
    mov     edi, STDERR
    ; fall through into write_all

; write_all: write(edi, rsi, rdx), repeated until every byte is written
write_all:
    test    rdx, rdx
    jz      .done
    mov     eax, SYS_WRITE
    syscall                             ; the kernel keeps rdi, rsi, rdx (only rcx, r11, rax change)
    test    rax, rax
    jle     .done                       ; error: nothing more can be done
    add     rsi, rax                    ; skip what was written
    sub     rdx, rax
    jmp     write_all
.done:
    ret

; err_cstr: write the zero-terminated string at rsi to stderr
err_cstr:
    mov     rdx, rsi
.find_end:
    cmp     byte [rdx], 0
    je      .found
    inc     rdx
    jmp     .find_end
.found:
    sub     rdx, rsi                    ; length = end - start
    jmp     err_str

; err_errno: describe the error number in rax (positive) on stderr
err_errno:
    cmp     rax, 2
    je      .noent
    cmp     rax, 13
    je      .acces
    cmp     rax, 20
    je      .notdir
    cmp     rax, 21
    je      .isdir
    push    rax                         ; unknown: "error code N"
    lea     rsi, [err_code]
    mov     edx, err_code_len
    call    err_str
    pop     rax
    call    utoa
    jmp     err_str
.noent:
    lea     rsi, [e_noent]
    mov     edx, e_noent_len
    jmp     err_str
.acces:
    lea     rsi, [e_acces]
    mov     edx, e_acces_len
    jmp     err_str
.notdir:
    lea     rsi, [e_notdir]
    mov     edx, e_notdir_len
    jmp     err_str
.isdir:
    lea     rsi, [e_isdir]
    mov     edx, e_isdir_len
    jmp     err_str

; =============================================================================
; Error exits
; =============================================================================

; open() failed: rax = -errno. Message: Error: cannot open 'FILE': reason
open_failed:
    neg     rax
    push    rax
    lea     rsi, [err_open]
    mov     edx, err_open_len
    call    err_str
    mov     rsi, [filename]
    call    err_cstr
    lea     rsi, [err_sep]
    mov     edx, err_sep_len
    call    err_str
    pop     rax
    call    err_errno
    lea     rsi, [txt_newline]
    mov     edx, txt_newline_len
    call    err_str
    mov     edi, 1
    jmp     exit_program

; read() failed: rax = -errno. Close the file, then report and exit with 2.
read_failed:
    neg     rax
    push    rax
    mov     eax, SYS_CLOSE
    mov     rdi, r12
    syscall
    lea     rsi, [err_read]
    mov     edx, err_read_len
    call    err_str
    mov     rsi, [filename]
    call    err_cstr
    lea     rsi, [err_sep]
    mov     edx, err_sep_len
    call    err_str
    pop     rax
    call    err_errno
    lea     rsi, [txt_newline]
    mov     edx, txt_newline_len
    call    err_str
    mov     edi, 2
    jmp     exit_program

usage_error:
    lea     rsi, [err_usage]
    mov     edx, err_usage_len
    call    err_str
    mov     edi, 1
    ; fall through

; exit_program: edi = exit status
exit_program:
    mov     eax, SYS_EXIT
    syscall
