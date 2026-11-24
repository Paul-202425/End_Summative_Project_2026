"""benchmark.py - compare sensor_processor (C) with equivalent pure-Python code.

    python3 benchmark.py

The Python versions are written the way a Python programmer would write them
(list comprehensions, built-in min/max/sum, an O(n) sliding window), so the
comparison is fair. Each timing is the best of 5 runs.
"""
import math
import random
import sys
import timeit

import sensor_processor as sp

LOW, HIGH, WINDOW = 15.0, 35.0, 10


def py_filter(data, lo, hi):
    return [float(x) for x in data if lo <= x <= hi]


def py_count(data, lo, hi):
    return sum(1 for x in data if not (lo <= x <= hi))


def py_moving(data, w):
    total = sum(data[:w])
    out = [total / w]
    for i in range(w, len(data)):
        total += data[i] - data[i - w]
        out.append(total / w)
    return out


def py_maxdiff(data):
    return float(max(data) - min(data))


def py_summary(data):
    n = len(data)
    mean = sum(data) / n
    return {"samples": n, "minimum": float(min(data)), "maximum": float(max(data)),
            "average": mean, "above_average": sum(1 for x in data if x > mean)}


CASES = [
    ("filter_readings",    lambda d: sp.filter_readings(d, LOW, HIGH), lambda d: py_filter(d, LOW, HIGH)),
    ("count_outliers",     lambda d: sp.count_outliers(d, LOW, HIGH),  lambda d: py_count(d, LOW, HIGH)),
    ("moving_average",     lambda d: sp.moving_average(d, WINDOW),     lambda d: py_moving(d, WINDOW)),
    ("maximum_difference", sp.maximum_difference,                      py_maxdiff),
    ("sensor_summary",     sp.sensor_summary,                          py_summary),
]


def best_time(func, data):
    number = max(1, 200_000 // len(data))
    return min(timeit.repeat(lambda: func(data), number=number, repeat=5)) / number


def accuracy():
    """Moving average of readings with a large offset: compensated vs plain running sum."""
    rng = random.Random(7)
    data = [1e9 + rng.uniform(-0.5, 0.5) for _ in range(200_000)]   # e.g. a counter with noise
    w = 50
    exact = [math.fsum(data[k:k + w]) / w for k in range(len(data) - w + 1)]
    c_err = max(abs(a - b) for a, b in zip(sp.moving_average(data, w), exact))
    naive_err = max(abs(a - b) for a, b in zip(py_moving(data, w), exact))
    print("\nNumerical accuracy: moving_average of 200,000 readings near 1e9, window 50")
    print("  largest error compared with exactly rounded sums (math.fsum):")
    print(f"    C extension (Neumaier compensated sliding sum): {c_err:.3e}")
    print(f"    plain running sum (total += new - old):          {naive_err:.3e}")


def main():
    rng = random.Random(42)
    print(f"Python {sys.version.split()[0]}, best of 5 runs, times per call")
    for size in (1_000, 100_000, 1_000_000):
        data = [rng.gauss(25.0, 6.0) for _ in range(size)]    # greenhouse temperatures
        print(f"\n{size:,} readings")
        print(f"  {'function':<20}{'C extension':>14}{'pure Python':>14}{'speed-up':>10}")
        for name, c_func, py_func in CASES:
            c_time, py_time = best_time(c_func, data), best_time(py_func, data)
            print(f"  {name:<20}{c_time * 1e3:>11.3f} ms{py_time * 1e3:>11.3f} ms{py_time / c_time:>9.1f}x")
    accuracy()


if __name__ == "__main__":
    main()
