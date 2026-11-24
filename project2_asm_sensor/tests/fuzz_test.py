"""fuzz_test.py - compare sensor_stats with the Python reference model on random files.

Each random file mixes valid numbers, boundary values, signs, blanks, CR/LF and
CRLF endings, junk characters, huge numbers and raw bytes. Every file is run
through sensor_stats builds with different read-buffer sizes, in normal and -v
mode, and the output must match reference.py byte for byte.

    python3 -I tests/fuzz_test.py [number_of_files] [seed]
"""
import os
import random
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
from reference import expected_output  # noqa: E402

BUFFER_SIZES = [1, 2, 3, 7, 64, 4096]
FRAGMENTS = [b"0", b"7", b"42", b"99", b"100", b"101", b"250", b"-0", b"-5", b"+8",
             b"007", b"123456789012345678901234567890", b" ", b"  ", b"\t", b"\r",
             b"abc", b"x", b".", b"1.5", b"+", b"-", b"--1", b"5 5", b"", b"\x00", b"\xc3\xa9"]


def random_file(rng: random.Random) -> bytes:
    lines = []
    for _ in range(rng.randint(0, 40)):
        if rng.random() < 0.6:   # mostly plausible readings, sometimes padded with blanks
            text = rng.choice([b"", b" ", b"\t"]) + str(rng.randint(-20, 130)).encode() + rng.choice([b"", b" ", b"\t"])
            if rng.random() < 0.1:
                text = b"+" + text.strip()
        else:                    # a random mixture of fragments
            text = b"".join(rng.choice(FRAGMENTS) for _ in range(rng.randint(0, 4)))
        lines.append(text + rng.choice([b"\n", b"\n", b"\r\n"]))
    data = b"".join(lines)
    if data and rng.random() < 0.3:          # sometimes drop the final line ending
        data = data.rstrip(b"\n").rstrip(b"\r")
    return data


def build(size: int) -> str:
    exe = os.path.join(HERE, "build", f"fuzz_buf{size}")
    os.makedirs(os.path.dirname(exe), exist_ok=True)
    subprocess.run(["nasm", "-f", "elf64", f"-DBUF_SIZE={size}", "-o", exe + ".o",
                    os.path.join(ROOT, "sensor_stats.asm")], check=True)
    subprocess.run(["ld", "-o", exe, exe + ".o"], check=True)
    return exe


def main() -> int:
    count = int(sys.argv[1]) if len(sys.argv) > 1 else 300
    seed = int(sys.argv[2]) if len(sys.argv) > 2 else 2026
    rng = random.Random(seed)
    exes = {size: build(size) for size in BUFFER_SIZES}
    path = os.path.join(HERE, "build", "fuzz_input.txt")
    runs = failures = 0
    for case in range(count):
        data = random_file(rng)
        with open(path, "wb") as handle:
            handle.write(data)
        for verbose in (False, True):
            want = expected_output(data, verbose)
            for size, exe in exes.items():
                args = [exe] + (["-v"] if verbose else []) + [path]
                got = subprocess.run(args, capture_output=True).stdout
                runs += 1
                if got != want:
                    failures += 1
                    if failures <= 3:
                        print(f"MISMATCH case {case} BUF_SIZE={size} verbose={verbose}")
                        print("input:", data[:200])
                        print("got:  ", got[-300:])
                        print("want: ", want[-300:])
    print(f"{count} random files x {len(BUFFER_SIZES)} buffer sizes x 2 modes = {runs} runs, "
          f"{failures} mismatches (seed {seed})")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
