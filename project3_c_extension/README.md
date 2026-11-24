# Project 3 – Python C Extension for IoT Sensor Data Filtering and Analysis

`sensor_processor` is a native Python module written in C with the Python C API. A smart-agriculture platform can pass it a list or tuple of sensor readings, and it filters, counts, averages and summarises them in C, using `double` arithmetic.

| File | Purpose |
|---|---|
| `sensor_processor.c` | The extension: the five functions, method table, module definition, `PyInit_sensor_processor` (deliverable 1) |
| `setup.py` | setuptools build configuration (deliverable 2) |
| `test_sensor_processor.py` | Test and demonstration program: 67 checks (deliverable 3) |
| `benchmark.py` | Timing against equivalent pure-Python code, plus a numerical-accuracy check |
| `evidence/test_output.txt` | Full output of the test program |
| `evidence/benchmark_results.txt` | Full benchmark output |

## Requirements

- Python 3 with its development headers (`Python.h`; Ubuntu package `python3-dev`). Tested with Python 3.14.4.
- setuptools (tested with 78.1.1) and a C compiler (tested with GCC 15.2).

## Build

```bash
cd project3_c_extension
python3 setup.py build_ext --inplace
```

This compiles `sensor_processor.c` with `-O2 -Wall -Wextra` (no warnings) and places `sensor_processor.cpython-314-x86_64-linux-gnu.so` in this folder; the exact name depends on the Python version. `pip install .` also works if pip is installed.

## Use

```python
import sensor_processor as sp

sp.filter_readings([10.5, 25.0, 110.0, 35.5], 20.0, 40.0)   # [25.0, 35.5]
sp.count_outliers([10.5, 25.0, 110.0, 35.5], 20.0, 40.0)    # 2
sp.moving_average([10.0, 20.0, 30.0, 40.0], 2)              # [15.0, 25.0, 35.0]
sp.maximum_difference([10.0, 25.0, 40.0, 15.0])             # 30.0
sp.sensor_summary([10.0, 20.0, 30.0, 40.0])
# {'samples': 4, 'minimum': 10.0, 'maximum': 40.0, 'average': 25.0, 'above_average': 2}
```

| Function | Input | Returns |
|---|---|---|
| `filter_readings(data, minimum, maximum)` | list/tuple of numbers, two limits | new list of the readings with `minimum <= r <= maximum`, as floats |
| `count_outliers(data, minimum, maximum)` | same | `int`: readings outside the range (NaN counts as an outlier) |
| `moving_average(data, window)` | list/tuple, `int` window with `1 <= window <= len(data)` | list of `len(data) - window + 1` averages |
| `maximum_difference(data)` | non-empty list/tuple | `float`: `max - min` |
| `sensor_summary(data)` | non-empty list/tuple | `dict`: `samples`, `minimum`, `maximum`, `average`, `above_average` |

Arguments may also be given by keyword, e.g. `filter_readings(data=..., minimum=20, maximum=40)`. `help(sp.moving_average)` shows each function's documentation, and `inspect.signature` works.

### Input rules and errors

| Situation | Behaviour |
|---|---|
| `data` is not a list or tuple (str, dict, set, None, generator, …) | `TypeError: data must be a list or tuple of numbers, not str` |
| A reading is not an int/float (`"2.5"`, `None`, `2j`, `True`) | `TypeError: data[1] must be an int or float, not str`. `bool` is rejected on purpose: `True` is never a sensor reading |
| An int too large for a double (`10**400`) | `OverflowError` |
| Empty data | `filter_readings` → `[]`, `count_outliers` → `0` (both have a natural empty answer). `moving_average`, `maximum_difference`, `sensor_summary` → `ValueError`, like Python's own `min([])` |
| `window` < 1 or > `len(data)` | `ValueError: window (4) cannot be larger than the number of readings (3)` |
| `window` not an int (`2.0`, `"2"`, `True`) | `TypeError: window must be an int, not float` |
| `minimum > maximum`, or a NaN limit | `ValueError: minimum (40) must not be greater than maximum (20)` |
| NaN or ±inf reading | Range functions: NaN is never inside a range (left out by the filter, counted as an outlier). The arithmetic functions (`moving_average`, `maximum_difference`, `sensor_summary`) raise `ValueError: data[1] is nan; readings must be finite numbers` |

## Test program

```bash
python3 test_sensor_processor.py
```

Expected: the program prints every result and ends with `Result: 67 passed, 0 failed` (exit status 0). Full output: `evidence/test_output.txt`. Sections:

1. **Sample readings:** greenhouse temperatures from 12 sensors, `[22.4, 23.1, 24.8, 85.0, 25.3, -12.5, 26.7, 24.1, 23.9, 31.2, 22.8, 25.0]`, with acceptable range 15–35 °C. All five functions are called and printed:
   ```
   filter_readings(readings, 15.0, 35.0) -> [22.4, 23.1, 24.8, 25.3, 26.7, 24.1, 23.9, 31.2, 22.8, 25.0]
   count_outliers(readings, 15.0, 35.0)  -> 2
   moving_average(readings, 3)           -> [23.433, 44.3, 45.033, 32.6, 13.167, 12.767, 24.9, 26.4, 25.967, 26.333]
   maximum_difference(readings)          -> 97.5
   sensor_summary(readings)              -> {'samples': 12, 'minimum': -12.5, 'maximum': 85.0, 'average': 26.816666666666666, 'above_average': 2}
   ```
2. **The examples from the brief**, with exact results.
3. **Lists, tuples, ints, keyword arguments**, and a check that the input is never modified.
4. **Empty input** for all five functions.
5. **Invalid input:** 24 cases, such as wrong container types, non-numeric/None/bool/complex readings, a huge int, bad windows, `min > max`, a NaN limit, NaN/inf readings, and missing or extra arguments.
6. **Boundary conditions:** inclusive limits, `minimum == maximum`, NaN and infinite limits, `window == len(data)` and `window == 1`, a single reading, equal readings, negative readings, numerical accuracy.
7. **Agreement with pure Python** on 200 random datasets (lists and tuples), plus `statistics.fmean` on 100,000 readings.
8. **Reference counting and memory:** `filter_readings` shares the original float objects. Reference counts of the input list and its items are unchanged after 5,000 rounds of calls, including calls that raise errors. `tracemalloc` shows 0 bytes of growth.

The test program also passes with the extension compiled under AddressSanitizer and UndefinedBehaviorSanitizer (`-fsanitize=address,undefined`), with no memory errors reported.

## How it works

### Python C API structure

- **Method table:** `sensor_processor_methods[]` lists the five functions. `filter_readings`, `count_outliers` and `moving_average` use `METH_VARARGS | METH_KEYWORDS` and parse with `PyArg_ParseTupleAndKeywords` (`"Odd"`: object, double, double). `maximum_difference` and `sensor_summary` take one argument (`METH_O`).
- **Module definition:** `struct PyModuleDef sensor_processor_module`: name, docstring, `m_size = -1` (no per-module state), methods.
- **Initialisation:** `PyInit_sensor_processor()` calls `PyModule_Create` and adds `__version__`.

### From Python objects to C values

`get_readings()` accepts only `list`/`tuple` and calls `PySequence_Fast()`, which returns a new reference to the same object. `PySequence_Fast_ITEMS()` then gives a C array of the item pointers. These are borrowed references and are never DECREF'd. `read_reading()` converts and checks one item. For a `float` it uses `PyFloat_AS_DOUBLE` (reads the `double` stored inside the object); for an `int` it uses `PyLong_AsDouble` (with an overflow check). Only these two types are accepted, so converting an item never runs Python code, and the list cannot change under the C loop. Each reading is checked the first time a function reads it, in the same pass that does the arithmetic. A second pass, where one is needed, uses the unchecked `reading_value()`.

### References and memory

- The fast-sequence reference is released with `Py_DECREF` on every path, including every error path.
- Result lists are allocated once at their exact size with `PyList_New(n)` and filled with `PyList_SET_ITEM`, which steals the reference to the value.
- `filter_readings` stores the **original float objects** (`Py_INCREF`) instead of creating new ones. For float input it therefore allocates only the result list. `moving_average` must create new floats, because its values are new.
- No function allocates a temporary C buffer. Extra memory is O(1) besides the result.
- If an error occurs after a result list was created, the list is released. `PyList_New` fills it with `NULL`, so a partly filled list is freed safely.
- `sensor_summary` builds its dict with `Py_BuildValue("{s:n,s:d,s:d,s:d,s:n}", ...)`, which creates the dict and its values in one call.

### Formulas and time complexity

| Function | Formula | Time | Extra memory |
|---|---|---|---|
| `filter_readings` | keep r if `minimum <= r <= maximum` | O(n): one pass to check and count, one to fill | O(1) + result |
| `count_outliers` | count r if `r < minimum or r > maximum` (written `!(r >= min && r <= max)` so NaN counts) | O(n), single pass | O(1) |
| `moving_average` | `avg[k] = (x[k] + … + x[k+w−1]) / w`. Sliding window: `S[k+1] = S[k] + x[k+w] − x[k]` | **O(n) for any w** (the direct method is O(n·w)) | O(1) + result |
| `maximum_difference` | `max(x) − min(x)`, both found in the same pass | O(n), single pass | O(1) |
| `sensor_summary` | `mean = Σx / n`; `above_average = #{x : x > mean}` | O(n), two passes | O(1) + dict |

### Numerical accuracy

All sums use **Neumaier compensated summation** (`neumaier_add`). This matters most for the moving average, which adds and subtracts every reading: in a plain running sum `total += new − old` the rounding errors pile up. The benchmark checks this on 200,000 readings near 10⁹ (window 50), against exactly rounded sums from `math.fsum`:

```
C extension (Neumaier compensated sliding sum): 0.000e+00
plain running sum (total += new - old):          1.884e-05
```

If the readings were so large (near ±1.8 × 10³⁰⁸) that the total overflowed, `sensor_summary` falls back to summing `x/n`, so the mean stays finite.

### Performance

`python3 benchmark.py` times each function against an equivalent pure-Python version. The Python versions use list comprehensions, built-in `min`/`max`/`sum` and an O(n) sliding window, so the comparison is fair. Best of 5 runs:

| Function | 1,000 readings | 100,000 readings | 1,000,000 readings (C / Python) |
|---|---|---|---|
| `filter_readings` | 4.6× | 6.0× | 13.4 ms / 52.0 ms = 3.9× |
| `count_outliers` | 15.6× | 11.1× | 4.1 ms / 32.5 ms = 7.8× |
| `moving_average` | 5.7× | 5.5× | 30.8 ms / 100.5 ms = 3.3× |
| `maximum_difference` | 4.6× | 2.6× | 4.3 ms / 18.4 ms = 4.3× |
| `sensor_summary` | 10.2× | 11.1× | 7.2 ms / 63.2 ms = 8.8× |

*(from `evidence/benchmark_results.txt`. Timings vary between runs, most for the 1,000-reading calls, which take only a few microseconds.)*

Why the C version is faster on large datasets:
- **No interpreter overhead per element.** A Python loop decodes bytecode, looks up names and creates a temporary object for every comparison and addition. The C loop is a few machine instructions that read the `double` straight out of each float object.
- **Unboxed arithmetic.** Running sums, minimum and maximum stay in CPU registers as plain `double`s. Python would create a new float object for every intermediate result.
- **Fewer passes and allocations.** One pass does checking and arithmetic together, and results are allocated once at their exact size. `filter_readings` reuses the existing float objects.

The speed-up is smaller for 1,000,000 readings. The list and its float objects (~32 MB) no longer fit in the CPU caches, so both versions spend much of their time waiting for memory. The functions that return lists (`filter_readings`, `moving_average`) also gain less, because creating or touching a Python object per result costs the same in C and in Python. The largest gains come from reductions that return a single number (`count_outliers`, `sensor_summary`).
