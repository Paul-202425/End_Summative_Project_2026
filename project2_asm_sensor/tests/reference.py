"""reference.py - independent Python model of sensor_stats' validation rules.

It is used only for testing: fuzz_test.py compares the assembly program with it
on random files, and it can print the expected output for any input file:

    python3 -I tests/reference.py FILE [-v]

Rules (the same as in sensor_stats.asm):
  * records are separated by LF; a final LF does not start an extra record
  * spaces, tabs and CR (from CRLF) around the number are ignored
  * optional sign, then one or more digits; value must be 0..100
  * an empty or blank-only line is an invalid record
"""
import re
import sys

BLANKS = b" \t\r"
INTEGER = re.compile(rb"[+-]?[0-9]+")
LINE_SHOW = 40          # -v echoes at most this many characters of a record


def split_records(data: bytes) -> list[bytes]:
    records = data.split(b"\n")
    if records and records[-1] == b"":
        records.pop()           # text after the last LF is empty: no extra record
    return records


def classify(record: bytes) -> tuple[str, int | None]:
    """Return (reason, value): reason is valid / empty / not_int / range."""
    text = record.strip(BLANKS)
    if not text:
        return "empty", None
    if not INTEGER.fullmatch(text):
        return "not_int", None
    value = int(text)
    if 0 <= value <= 100:
        return "valid", value
    return "range", None


def echo(record: bytes) -> bytes:
    """Printable copy of a record, as sensor_stats -v shows it."""
    shown = bytearray()
    cut = False
    for byte in record:
        if len(shown) >= LINE_SHOW:
            cut = True
            continue
        if byte == 13:
            shown += b"\\r"
        elif byte == 9:
            shown += b"\\t"
        else:
            shown.append(byte)
    return bytes(shown) + (b"..." if cut else b"")


def expected_output(data: bytes, verbose: bool = False) -> bytes:
    out = bytearray()
    valid = []
    records = split_records(data)
    for number, record in enumerate(records, start=1):
        reason, value = classify(record)
        if reason == "valid":
            valid.append(value)
        if verbose:
            out += b"Record %d: \"%s\" -> " % (number, echo(record))
            out += {
                "valid": b"valid (%d)\n" % value if value is not None else b"",
                "empty": b"INVALID: empty record\n",
                "not_int": b"INVALID: not an integer\n",
                "range": b"INVALID: out of range (0-100)\n",
            }[reason]
    if verbose:
        out += b"\n"
    out += b"Total records: %d\n" % len(records)
    out += b"Valid measurements: %d\n" % len(valid)
    out += b"Invalid measurements: %d\n" % (len(records) - len(valid))
    out += b"Sum of valid measurements: %d\n" % sum(valid)
    if valid:
        out += b"Minimum measurement: %d\n" % min(valid)
        out += b"Maximum measurement: %d\n" % max(valid)
    else:
        out += b"Minimum measurement: N/A\nMaximum measurement: N/A\n"
    return bytes(out)


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if a != "-v"]
    if len(args) != 1:
        sys.exit("usage: reference.py FILE [-v]")
    with open(args[0], "rb") as handle:
        sys.stdout.buffer.write(expected_output(handle.read(), "-v" in sys.argv[1:]))
