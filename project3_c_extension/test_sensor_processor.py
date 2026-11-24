"""test_sensor_processor.py - demonstrates and tests the sensor_processor C extension.

Build the extension first, then run:
    python3 setup.py build_ext --inplace
    python3 test_sensor_processor.py

The script prints every result and ends with a PASS/FAIL count. Its exit
status is 0 only if every check passed.
"""
import math
import random
import statistics
import sys
import tracemalloc

import sensor_processor as sp

passed = 0
failed = 0


def section(title):
    print(f"\n=== {title} ===")


def check(label, actual, expected, close=False):
    """Compare a result with the expected value (close=True: floats within 1e-9)."""
    global passed, failed
    if close:
        ok = len(actual) == len(expected) and all(
            math.isclose(a, e, rel_tol=1e-9, abs_tol=1e-12) for a, e in zip(actual, expected))
    else:
        ok = actual == expected and type(actual) is type(expected)
    passed += ok
    failed += not ok
    print(f"  {'PASS' if ok else 'FAIL'}  {label}: {actual!r}" + ("" if ok else f"  (expected {expected!r})"))


def check_raises(label, exc_type, func, *args, **kwargs):
    """The call must raise exc_type; print the exception message."""
    global passed, failed
    try:
        result = func(*args, **kwargs)
    except exc_type as exc:
        passed += 1
        print(f"  PASS  {label}: {exc_type.__name__}: {exc}")
    except Exception as exc:  # wrong exception type
        failed += 1
        print(f"  FAIL  {label}: raised {type(exc).__name__}: {exc} (expected {exc_type.__name__})")
    else:
        failed += 1
        print(f"  FAIL  {label}: returned {result!r} (expected {exc_type.__name__})")


# Pure-Python versions of the five functions, used to check the C results.
# They use math.fsum, which rounds the exact sum once, so they are as accurate as possible.
def py_filter(data, lo, hi):
    return [float(x) for x in data if lo <= x <= hi]


def py_count(data, lo, hi):
    return sum(1 for x in data if not (lo <= x <= hi))


def py_moving(data, w):
    return [math.fsum(data[k:k + w]) / w for k in range(len(data) - w + 1)]


def py_maxdiff(data):
    return float(max(data) - min(data))


def py_summary(data):
    mean = math.fsum(data) / len(data)
    return {"samples": len(data), "minimum": float(min(data)), "maximum": float(max(data)),
            "average": mean, "above_average": sum(1 for x in data if x > mean)}


print(f"sensor_processor {sp.__version__} loaded from {sp.__file__}")
print("functions:", ", ".join(n for n in dir(sp) if not n.startswith("_")))

# ---------------------------------------------------------------------------
section("1. Sample readings: greenhouse temperature (deg C) from 12 IoT sensors")
readings = [22.4, 23.1, 24.8, 85.0, 25.3, -12.5, 26.7, 24.1, 23.9, 31.2, 22.8, 25.0]
LOW, HIGH = 15.0, 35.0                        # acceptable operating range
print("  readings:", readings)
print(f"  acceptable range: {LOW} .. {HIGH}")
print("  filter_readings(readings, 15.0, 35.0) ->", sp.filter_readings(readings, LOW, HIGH))
print("  count_outliers(readings, 15.0, 35.0)  ->", sp.count_outliers(readings, LOW, HIGH))
print("  moving_average(readings, 3)           ->",
      [round(x, 3) for x in sp.moving_average(readings, 3)])
print("  maximum_difference(readings)          ->", sp.maximum_difference(readings))
print("  sensor_summary(readings)              ->", sp.sensor_summary(readings))
clean = sp.filter_readings(readings, LOW, HIGH)
print("  sensor_summary(filtered readings)     ->", sp.sensor_summary(clean))

check("filter_readings on the sample", sp.filter_readings(readings, LOW, HIGH),
      py_filter(readings, LOW, HIGH))
check("count_outliers on the sample", sp.count_outliers(readings, LOW, HIGH), 2)
check("moving_average on the sample", sp.moving_average(readings, 3), py_moving(readings, 3), close=True)
check("maximum_difference on the sample", sp.maximum_difference(readings), 97.5)
check("sensor_summary on the sample", sp.sensor_summary(readings), py_summary(readings))

# ---------------------------------------------------------------------------
section("2. Examples from the brief")
check("filter_readings([10.5, 25.0, 110.0, 35.5], 20.0, 40.0)",
      sp.filter_readings([10.5, 25.0, 110.0, 35.5], 20.0, 40.0), [25.0, 35.5])
check("count_outliers([10.5, 25.0, 110.0, 35.5], 20.0, 40.0)",
      sp.count_outliers([10.5, 25.0, 110.0, 35.5], 20.0, 40.0), 2)
check("moving_average([10.0, 20.0, 30.0, 40.0], 2)",
      sp.moving_average([10.0, 20.0, 30.0, 40.0], 2), [15.0, 25.0, 35.0])
check("maximum_difference([10.0, 25.0, 40.0, 15.0])",
      sp.maximum_difference([10.0, 25.0, 40.0, 15.0]), 30.0)
check("sensor_summary([10.0, 20.0, 30.0, 40.0])",
      sp.sensor_summary([10.0, 20.0, 30.0, 40.0]),
      {"samples": 4, "minimum": 10.0, "maximum": 40.0, "average": 25.0, "above_average": 2})

# ---------------------------------------------------------------------------
section("3. Lists, tuples, ints and keyword arguments")
check("tuple input", sp.filter_readings((10.5, 25.0, 110.0, 35.5), 20.0, 40.0), [25.0, 35.5])
check("int readings are returned as floats", sp.filter_readings([10, 25, 110, 35], 20, 40), [25.0, 35.0])
check("mixed int/float", sp.moving_average((10, 20.0, 30, 40.0), 2), [15.0, 25.0, 35.0])
check("keyword arguments", sp.count_outliers(data=[1, 2, 3], minimum=2, maximum=2), 2)
check("summary of a tuple of ints", sp.sensor_summary((1, 2, 3, 4, 100)),
      {"samples": 5, "minimum": 1.0, "maximum": 100.0, "average": 22.0, "above_average": 1})
original = [5.0, 1.0, 9.0]
sp.filter_readings(original, 0.0, 6.0)
check("input list is not modified", original, [5.0, 1.0, 9.0])

# ---------------------------------------------------------------------------
section("4. Empty input")
check("filter_readings([]) -> empty list", sp.filter_readings([], 0.0, 1.0), [])
check("filter_readings(()) -> empty list", sp.filter_readings((), 0.0, 1.0), [])
check("count_outliers([]) -> 0", sp.count_outliers([], 0.0, 1.0), 0)
check_raises("moving_average([])", ValueError, sp.moving_average, [], 1)
check_raises("maximum_difference([])", ValueError, sp.maximum_difference, [])
check_raises("sensor_summary(())", ValueError, sp.sensor_summary, ())

# ---------------------------------------------------------------------------
section("5. Invalid input")
check_raises("data is a string", TypeError, sp.sensor_summary, "12.5")
check_raises("data is a dict", TypeError, sp.count_outliers, {1: 2.0}, 0.0, 1.0)
check_raises("data is a set", TypeError, sp.maximum_difference, {1.0, 2.0})
check_raises("data is None", TypeError, sp.filter_readings, None, 0.0, 1.0)
check_raises("data is a generator", TypeError, sp.sensor_summary, (x for x in [1.0, 2.0]))
check_raises("non-numeric reading", TypeError, sp.filter_readings, [1.0, "2.5", 3.0], 0.0, 5.0)
check_raises("None reading", TypeError, sp.moving_average, [1.0, None, 3.0], 2)
check_raises("bool reading", TypeError, sp.sensor_summary, [1.0, True, 3.0])
check_raises("complex reading", TypeError, sp.maximum_difference, [1.0, 2j])
check_raises("int too large for a double", OverflowError, sp.sensor_summary, [1.0, 10 ** 400])
check_raises("window = 0", ValueError, sp.moving_average, [1.0, 2.0, 3.0], 0)
check_raises("window = -2", ValueError, sp.moving_average, [1.0, 2.0, 3.0], -2)
check_raises("window larger than the data", ValueError, sp.moving_average, [1.0, 2.0, 3.0], 4)
check_raises("window is a float", TypeError, sp.moving_average, [1.0, 2.0, 3.0], 2.0)
check_raises("window is a bool", TypeError, sp.moving_average, [1.0, 2.0, 3.0], True)
check_raises("window is a string", TypeError, sp.moving_average, [1.0, 2.0, 3.0], "2")
check_raises("minimum > maximum", ValueError, sp.filter_readings, [1.0, 2.0], 40.0, 20.0)
check_raises("minimum > maximum (count_outliers)", ValueError, sp.count_outliers, [1.0], 5, 1)
check_raises("NaN as a limit", ValueError, sp.count_outliers, [1.0], float("nan"), 2.0)
check_raises("non-numeric limit", TypeError, sp.filter_readings, [1.0], "low", 2.0)
check_raises("NaN reading in sensor_summary", ValueError, sp.sensor_summary, [1.0, float("nan")])
check_raises("infinite reading in moving_average", ValueError, sp.moving_average, [1.0, float("inf")], 1)
check_raises("missing argument", TypeError, sp.filter_readings, [1.0], 0.0)
check_raises("too many arguments", TypeError, sp.maximum_difference, [1.0], [2.0])

# ---------------------------------------------------------------------------
section("6. Boundary conditions")
check("range limits are inclusive", sp.filter_readings([20.0, 40.0, 19.999, 40.001], 20.0, 40.0), [20.0, 40.0])
check("readings on the limits are not outliers", sp.count_outliers([20.0, 40.0], 20.0, 40.0), 0)
check("minimum == maximum", sp.filter_readings([5.0, 5.0, 6.0], 5.0, 5.0), [5.0, 5.0])
check("NaN reading is excluded by filter_readings", sp.filter_readings([1.0, float("nan")], 0.0, 2.0), [1.0])
check("NaN reading counts as an outlier", sp.count_outliers([1.0, float("nan")], 0.0, 2.0), 1)
check("infinite limits keep everything", sp.filter_readings([-1e300, 0.0, 1e300], float("-inf"), float("inf")),
      [-1e300, 0.0, 1e300])
check("window == len(data)", sp.moving_average([1.0, 2.0, 3.0, 4.0], 4), [2.5])
check("window == 1 returns the readings", sp.moving_average([3.0, 1.0, 2.0], 1), [3.0, 1.0, 2.0])
check("single reading: difference 0.0", sp.maximum_difference([7.5]), 0.0)
check("single reading summary", sp.sensor_summary([7.5]),
      {"samples": 1, "minimum": 7.5, "maximum": 7.5, "average": 7.5, "above_average": 0})
check("all readings equal: none above average", sp.sensor_summary([3.0] * 5)["above_average"], 0)
check("negative readings", sp.maximum_difference((-30.0, -5.0, -12.0)), 25.0)
check("numerical accuracy: 0.1 repeated 10 times", sp.sensor_summary([0.1] * 10)["average"], 0.1)
check("moving average does not drift (1e8 + small values)",
      sp.moving_average([1e8, 1.0, 1.0, 1.0, 1.0], 2)[-1], 1.0)

# ---------------------------------------------------------------------------
section("7. Agreement with pure Python on random data (200 datasets)")
rng = random.Random(2026)
mismatches = 0
for trial in range(200):
    n = rng.randint(1, 300)
    data = [rng.uniform(-50.0, 150.0) if rng.random() < 0.9 else rng.randint(-50, 150) for _ in range(n)]
    if trial % 2:
        data = tuple(data)
    lo, hi = sorted((rng.uniform(-20, 120), rng.uniform(-20, 120)))
    w = rng.randint(1, n)
    s_c, s_py = sp.sensor_summary(data), py_summary(data)
    ok = (sp.filter_readings(data, lo, hi) == py_filter(data, lo, hi)
          and sp.count_outliers(data, lo, hi) == py_count(data, lo, hi)
          and all(math.isclose(a, b, rel_tol=1e-12, abs_tol=1e-9)
                  for a, b in zip(sp.moving_average(data, w), py_moving(data, w)))
          and sp.maximum_difference(data) == py_maxdiff(data)
          and s_c["samples"] == s_py["samples"] and s_c["minimum"] == s_py["minimum"]
          and s_c["maximum"] == s_py["maximum"]
          and math.isclose(s_c["average"], s_py["average"], rel_tol=1e-14, abs_tol=1e-12)
          and s_c["above_average"] == s_py["above_average"])
    mismatches += not ok
check("random datasets that disagree with Python", mismatches, 0)
big = [rng.gauss(25.0, 5.0) for _ in range(100_000)]
check("100,000 readings: mean equals statistics.fmean",
      math.isclose(sp.sensor_summary(big)["average"], statistics.fmean(big), rel_tol=1e-15), True)

# ---------------------------------------------------------------------------
section("8. Reference counting and memory")
data = [float(i) for i in range(1000)]
item = data[150]
list_refs, item_refs = sys.getrefcount(data), sys.getrefcount(item)
kept = sp.filter_readings(data, 100.0, 200.0)
check("filter_readings shares the original float objects", kept[50] is item, True)
check("...which adds one reference to that float", sys.getrefcount(item) - item_refs, 1)
del kept
for _ in range(5000):
    sp.filter_readings(data, 100.0, 200.0)
    sp.count_outliers(data, 100.0, 200.0)
    sp.moving_average(data, 10)
    sp.maximum_difference(data)
    sp.sensor_summary(data)
    for bad in ([1.0, "x"], [1.0, float("nan")]):   # error paths must release references too
        try:
            sp.sensor_summary(bad)
        except (TypeError, ValueError):
            pass
check("list refcount unchanged after 5,000 rounds of calls", sys.getrefcount(data) - list_refs, 0)
check("item refcount unchanged after 5,000 rounds of calls", sys.getrefcount(item) - item_refs, 0)

small = [float(i) for i in range(100)]
tracemalloc.start()
for _ in range(500):                        # warm-up (free lists, caches)
    sp.moving_average(small, 10)
    sp.sensor_summary(small)
before = tracemalloc.get_traced_memory()[0]
for _ in range(5000):
    sp.filter_readings(small, 10.0, 60.0)
    sp.moving_average(small, 10)
    sp.sensor_summary(small)
    try:
        sp.moving_average(small, 0)
    except ValueError:
        pass
growth = tracemalloc.get_traced_memory()[0] - before
tracemalloc.stop()
print(f"  traced memory growth after 5,000 rounds: {growth} bytes "
      "(a leak of one float per call would show as hundreds of kilobytes)")
check("no memory growth (< 4 KiB) after 5,000 rounds", growth < 4096, True)

# ---------------------------------------------------------------------------
print(f"\nResult: {passed} passed, {failed} failed")
sys.exit(1 if failed else 0)
