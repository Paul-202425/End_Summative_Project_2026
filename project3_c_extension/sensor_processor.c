/*
 * sensor_processor.c - Python C extension for IoT sensor data filtering and analysis
 *
 * Project 3: Developing a Python C Extension for IoT Sensor Data Filtering and Analysis
 *
 * Functions exposed to Python (all numerical work is done in C with double):
 *   filter_readings(data, minimum, maximum) -> list   readings inside [minimum, maximum]
 *   count_outliers(data, minimum, maximum)  -> int    readings outside [minimum, maximum]
 *   moving_average(data, window)            -> list   averages of every window of readings
 *   maximum_difference(data)                -> float  maximum - minimum
 *   sensor_summary(data)                    -> dict   samples, minimum, maximum, average,
 *                                                     above_average
 * 'data' must be a list or tuple of int/float values.
 *
 * Build:  python3 setup.py build_ext --inplace
 *
 * ---------------------------------------------------------------------------
 * How Python objects become C values
 *   PySequence_Fast() gives direct access to the item array of a list or tuple
 *   (PySequence_Fast_ITEMS). The items are *borrowed* references: they belong
 *   to the list, so this module never DECREFs them.
 *   read_reading() converts one item: PyFloat_AS_DOUBLE for a float (reads the
 *   C double stored inside the object, no function call) or PyLong_AsDouble
 *   for an int. Only int and float are accepted, and converting them never
 *   runs Python code, so nothing can change the list while its item array is
 *   being read. Each item is checked the first time a function reads it; a
 *   second pass, where one is needed, uses the unchecked reading_value().
 *
 * Reference and memory management
 *   - PySequence_Fast() returns a NEW reference (for a list or tuple it is the
 *     same object with its reference count raised). Every path, including the
 *     error paths, releases it with Py_DECREF.
 *   - Result lists are created with PyList_New(exact size) and filled with
 *     PyList_SET_ITEM, which STEALS the reference to the value put in.
 *   - filter_readings() puts the original float objects into the result list
 *     (Py_INCREF + SET_ITEM) instead of creating new ones, so for float input
 *     it allocates only the list itself.
 *   - No function allocates a temporary C array: values are read straight
 *     from the Python objects, so the extra memory used is O(1).
 *   - If an error happens after a result list was created, that list is
 *     DECREF'd. PyList_New fills it with NULL, which list deallocation skips,
 *     so a partly filled list is freed safely.
 *
 * Errors raised
 *   TypeError     data is not a list/tuple; an item is not int/float (bool is
 *                 rejected on purpose: True/False is never a sensor reading);
 *                 window is not an int
 *   ValueError    empty data where at least one reading is needed; window < 1
 *                 or window > len(data); minimum > maximum; NaN as a limit;
 *                 NaN/inf readings in functions that do arithmetic on the data
 *   OverflowError an int too large to be represented as a double
 *
 * Time complexity (n = number of readings): every function is O(n) and uses
 * O(1) extra memory besides its result. See each function for details.
 * ---------------------------------------------------------------------------
 */
#define PY_SSIZE_T_CLEAN
#include <Python.h>
#include <math.h>

#if defined(__GNUC__)
#define UNLIKELY(x) __builtin_expect(!!(x), 0)
#else
#define UNLIKELY(x) (x)
#endif

/* ========================================================================== */
/* Helpers                                                                     */
/* ========================================================================== */

/*
 * get_readings - accept only a list or tuple. On success return a new
 * reference to a "fast sequence" (the same object) and store its length.
 */
static PyObject *
get_readings(PyObject *data, Py_ssize_t *count)
{
    PyObject *seq;

    if (!PyList_Check(data) && !PyTuple_Check(data)) {
        PyErr_Format(PyExc_TypeError,
                     "data must be a list or tuple of numbers, not %.100s",
                     Py_TYPE(data)->tp_name);
        return NULL;
    }
    seq = PySequence_Fast(data, "data must be a list or tuple");  /* new reference */
    if (seq == NULL)
        return NULL;
    *count = PySequence_Fast_GET_SIZE(seq);
    return seq;
}

/* reading_error - set the exception for an item that read_reading() rejected. */
static int
reading_error(PyObject *item, Py_ssize_t index, int not_finite)
{
    if (not_finite)
        PyErr_Format(PyExc_ValueError,
                     "data[%zd] is %R; readings must be finite numbers", index, item);
    else
        PyErr_Format(PyExc_TypeError,
                     "data[%zd] must be an int or float, not %.100s",
                     index, Py_TYPE(item)->tp_name);
    return -1;
}

/*
 * read_reading - convert item number 'index' to a C double and check it.
 * finite_only: also reject NaN and +/-infinity (used by the functions that
 * average or subtract readings, where one NaN would make the result NaN).
 * Returns 0 on success, -1 with a Python exception set.
 */
static inline int
read_reading(PyObject *item, Py_ssize_t index, int finite_only, double *out)
{
    double value;

    if (PyFloat_Check(item)) {
        value = PyFloat_AS_DOUBLE(item);
    } else if (PyLong_Check(item) && !PyBool_Check(item)) {
        value = PyLong_AsDouble(item);
        if (UNLIKELY(value == -1.0 && PyErr_Occurred())) {   /* |int| >= 2**1024 */
            PyErr_Clear();
            PyErr_Format(PyExc_OverflowError,
                         "data[%zd] is too large to convert to a float", index);
            return -1;
        }
    } else {
        return reading_error(item, index, 0);
    }
    if (finite_only && UNLIKELY(!isfinite(value)))
        return reading_error(item, index, 1);
    *out = value;
    return 0;
}

/* reading_value - C double of an item that read_reading() already accepted. */
static inline double
reading_value(PyObject *item)
{
    if (PyFloat_Check(item))
        return PyFloat_AS_DOUBLE(item);
    return PyLong_AsDouble(item);  /* already checked: cannot fail */
}

/* check_range - the limits of an acceptable range must be numbers in order. */
static int
check_range(double minimum, double maximum)
{
    char message[160];

    if (isnan(minimum) || isnan(maximum)) {
        PyErr_SetString(PyExc_ValueError, "minimum and maximum must not be NaN");
        return -1;
    }
    if (minimum > maximum) {
        PyOS_snprintf(message, sizeof(message),
                      "minimum (%.6g) must not be greater than maximum (%.6g)",
                      minimum, maximum);
        PyErr_SetString(PyExc_ValueError, message);
        return -1;
    }
    return 0;
}

/*
 * Neumaier (improved Kahan) compensated summation. 'sum' holds the running
 * total and 'comp' the low-order bits that rounding dropped; the accurate
 * total is sum + comp. The error stays about one rounding step however many
 * values are added, whereas a plain running sum loses accuracy with every
 * addition (and a moving average adds AND subtracts every reading).
 */
static inline void
neumaier_add(double *sum, double *comp, double x)
{
    double t = *sum + x;

    if (fabs(*sum) >= fabs(x))
        *comp += (*sum - t) + x;   /* low bits of x were lost */
    else
        *comp += (x - t) + *sum;   /* low bits of *sum were lost */
    *sum = t;
}

/* ========================================================================== */
/* 1. filter_readings(data, minimum, maximum)                                 */
/*    Keep r where minimum <= r <= maximum.                                    */
/*    Pass 1 checks every item and counts the readings to keep; pass 2 fills   */
/*    a list allocated once at exactly that size.                              */
/*    Time O(n), extra memory O(1) besides the result.                         */
/* ========================================================================== */
PyDoc_STRVAR(filter_readings_doc,
"filter_readings(data, minimum, maximum)\n--\n\n"
"Return a new list with the readings r of data for which\n"
"minimum <= r <= maximum (both limits included). Values are returned as floats.\n"
"NaN readings are never inside a range, so they are left out.\n\n"
">>> filter_readings([10.5, 25.0, 110.0, 35.5], 20.0, 40.0)\n"
"[25.0, 35.5]");

static PyObject *
filter_readings(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *kwlist[] = {"data", "minimum", "maximum", NULL};
    PyObject *data, *seq, *result, **items;
    double minimum, maximum, v;
    Py_ssize_t n, kept = 0, j = 0;

    (void)self;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "Odd:filter_readings", kwlist,
                                     &data, &minimum, &maximum))
        return NULL;
    if (check_range(minimum, maximum) < 0)
        return NULL;
    seq = get_readings(data, &n);
    if (seq == NULL)
        return NULL;
    items = PySequence_Fast_ITEMS(seq);

    /* Pass 1: check every reading and count the ones to keep. */
    for (Py_ssize_t i = 0; i < n; i++) {
        if (read_reading(items[i], i, 0, &v) < 0) {
            Py_DECREF(seq);
            return NULL;
        }
        if (v >= minimum && v <= maximum)
            kept++;
    }

    result = PyList_New(kept);
    if (result == NULL) {
        Py_DECREF(seq);
        return NULL;
    }

    /* Pass 2: fill the list. */
    for (Py_ssize_t i = 0; i < n && j < kept; i++) {
        PyObject *item = items[i], *value;

        v = reading_value(item);
        if (!(v >= minimum && v <= maximum))
            continue;
        if (PyFloat_CheckExact(item)) {
            Py_INCREF(item);                /* share the existing float object */
            value = item;
        } else {
            value = PyFloat_FromDouble(v);  /* int (or float subclass) -> new float */
            if (value == NULL) {
                Py_DECREF(result);
                Py_DECREF(seq);
                return NULL;
            }
        }
        PyList_SET_ITEM(result, j++, value);  /* steals the reference to value */
    }
    Py_DECREF(seq);
    return result;
}

/* ========================================================================== */
/* 2. count_outliers(data, minimum, maximum)                                   */
/*    Count r where r < minimum or r > maximum (NaN counts as an outlier).     */
/*    One pass. Time O(n), extra memory O(1).                                  */
/* ========================================================================== */
PyDoc_STRVAR(count_outliers_doc,
"count_outliers(data, minimum, maximum)\n--\n\n"
"Return the number of readings outside [minimum, maximum].\n"
"A NaN reading is abnormal, so it is counted as an outlier.\n\n"
">>> count_outliers([10.5, 25.0, 110.0, 35.5], 20.0, 40.0)\n"
"2");

static PyObject *
count_outliers(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *kwlist[] = {"data", "minimum", "maximum", NULL};
    PyObject *data, *seq, **items;
    double minimum, maximum, v;
    Py_ssize_t n, outliers = 0;

    (void)self;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "Odd:count_outliers", kwlist,
                                     &data, &minimum, &maximum))
        return NULL;
    if (check_range(minimum, maximum) < 0)
        return NULL;
    seq = get_readings(data, &n);
    if (seq == NULL)
        return NULL;
    items = PySequence_Fast_ITEMS(seq);

    for (Py_ssize_t i = 0; i < n; i++) {
        if (read_reading(items[i], i, 0, &v) < 0) {
            Py_DECREF(seq);
            return NULL;
        }
        if (!(v >= minimum && v <= maximum))   /* written this way so NaN is an outlier */
            outliers++;
    }
    Py_DECREF(seq);
    return PyLong_FromSsize_t(outliers);
}

/* ========================================================================== */
/* 3. moving_average(data, window)                                             */
/*    avg[k] = (x[k] + x[k+1] + ... + x[k+w-1]) / w,   k = 0 .. n-w            */
/*    Sliding window: S[k+1] = S[k] + x[k+w] - x[k], so each step costs O(1)  */
/*    and the whole function is O(n) for ANY window size (the direct method,  */
/*    summing every window again, is O(n*w)). Each reading is checked when it */
/*    enters the window. Extra memory O(1) besides the n-w+1 result floats.   */
/* ========================================================================== */
PyDoc_STRVAR(moving_average_doc,
"moving_average(data, window)\n--\n\n"
"Return the averages of every run of 'window' consecutive readings\n"
"(len(data) - window + 1 values). window must be an int with\n"
"1 <= window <= len(data); readings must be finite.\n\n"
">>> moving_average([10.0, 20.0, 30.0, 40.0], 2)\n"
"[15.0, 25.0, 35.0]");

static PyObject *
moving_average(PyObject *self, PyObject *args, PyObject *kwargs)
{
    static char *kwlist[] = {"data", "window", NULL};
    PyObject *data, *window_obj, *seq, *result = NULL, **items;
    Py_ssize_t n, window;
    double sum = 0.0, comp = 0.0, v;

    (void)self;
    if (!PyArg_ParseTupleAndKeywords(args, kwargs, "OO:moving_average", kwlist,
                                     &data, &window_obj))
        return NULL;
    if (!PyLong_Check(window_obj) || PyBool_Check(window_obj)) {
        PyErr_Format(PyExc_TypeError, "window must be an int, not %.100s",
                     Py_TYPE(window_obj)->tp_name);
        return NULL;
    }
    window = PyLong_AsSsize_t(window_obj);
    if (window == -1 && PyErr_Occurred()) {     /* does not fit in Py_ssize_t */
        PyErr_Clear();
        PyErr_SetString(PyExc_ValueError, "window is far larger than any dataset");
        return NULL;
    }

    seq = get_readings(data, &n);
    if (seq == NULL)
        return NULL;
    if (n == 0) {
        PyErr_SetString(PyExc_ValueError, "moving_average() needs at least one reading");
        goto fail;
    }
    if (window < 1) {
        PyErr_Format(PyExc_ValueError, "window must be at least 1, got %zd", window);
        goto fail;
    }
    if (window > n) {
        PyErr_Format(PyExc_ValueError,
                     "window (%zd) cannot be larger than the number of readings (%zd)",
                     window, n);
        goto fail;
    }
    items = PySequence_Fast_ITEMS(seq);

    /* Sum of the first window (each reading checked as it is added). */
    for (Py_ssize_t i = 0; i < window; i++) {
        if (read_reading(items[i], i, 1, &v) < 0)
            goto fail;
        neumaier_add(&sum, &comp, v);
    }

    result = PyList_New(n - window + 1);
    if (result == NULL)
        goto fail;

    for (Py_ssize_t k = 0; ; k++) {
        PyObject *avg = PyFloat_FromDouble((sum + comp) / (double)window);
        if (avg == NULL)
            goto fail;
        PyList_SET_ITEM(result, k, avg);
        if (k + window >= n)
            break;
        /* Slide one step: add the reading that enters, drop the one that leaves. */
        if (read_reading(items[k + window], k + window, 1, &v) < 0)
            goto fail;
        neumaier_add(&sum, &comp, v);
        neumaier_add(&sum, &comp, -reading_value(items[k]));
    }
    Py_DECREF(seq);
    return result;

fail:
    Py_XDECREF(result);             /* frees a partly filled list too */
    Py_DECREF(seq);
    return NULL;
}

/* ========================================================================== */
/* 4. maximum_difference(data)                                                 */
/*    max(x) - min(x), both found in the same single pass.                     */
/*    Time O(n), memory O(1).                                                  */
/* ========================================================================== */
PyDoc_STRVAR(maximum_difference_doc,
"maximum_difference(data)\n--\n\n"
"Return max(data) - min(data) as a float (0.0 for a single reading).\n"
"data must contain at least one finite reading.\n\n"
">>> maximum_difference([10.0, 25.0, 40.0, 15.0])\n"
"30.0");

static PyObject *
maximum_difference(PyObject *self, PyObject *arg)
{
    PyObject *seq, **items;
    Py_ssize_t n;
    double lowest, highest, v;

    (void)self;
    seq = get_readings(arg, &n);
    if (seq == NULL)
        return NULL;
    if (n == 0) {
        PyErr_SetString(PyExc_ValueError, "maximum_difference() needs at least one reading");
        Py_DECREF(seq);
        return NULL;
    }
    items = PySequence_Fast_ITEMS(seq);
    if (read_reading(items[0], 0, 1, &v) < 0) {
        Py_DECREF(seq);
        return NULL;
    }
    lowest = highest = v;
    for (Py_ssize_t i = 1; i < n; i++) {
        if (read_reading(items[i], i, 1, &v) < 0) {
            Py_DECREF(seq);
            return NULL;
        }
        if (v < lowest)
            lowest = v;
        else if (v > highest)
            highest = v;
    }
    Py_DECREF(seq);
    return PyFloat_FromDouble(highest - lowest);
}

/* ========================================================================== */
/* 5. sensor_summary(data)                                                     */
/*    mean = (x[0] + ... + x[n-1]) / n          (compensated sum, see above)   */
/*    above_average = number of readings strictly greater than the mean        */
/*    Pass 1 checks the items and finds min, max and the sum; pass 2 compares  */
/*    every reading with the mean. Time O(n), memory O(1) + a 5-entry dict.    */
/* ========================================================================== */
PyDoc_STRVAR(sensor_summary_doc,
"sensor_summary(data)\n--\n\n"
"Return a dict with 'samples', 'minimum', 'maximum', 'average' (arithmetic\n"
"mean) and 'above_average' (readings strictly greater than the mean).\n"
"data must contain at least one finite reading.\n\n"
">>> sensor_summary([10.0, 20.0, 30.0, 40.0])\n"
"{'samples': 4, 'minimum': 10.0, 'maximum': 40.0, 'average': 25.0, 'above_average': 2}");

static PyObject *
sensor_summary(PyObject *self, PyObject *arg)
{
    PyObject *seq, **items;
    Py_ssize_t n, above = 0;
    double lowest = 0.0, highest = 0.0, sum = 0.0, comp = 0.0, mean, v;

    (void)self;
    seq = get_readings(arg, &n);
    if (seq == NULL)
        return NULL;
    if (n == 0) {
        PyErr_SetString(PyExc_ValueError, "sensor_summary() needs at least one reading");
        Py_DECREF(seq);
        return NULL;
    }
    items = PySequence_Fast_ITEMS(seq);

    for (Py_ssize_t i = 0; i < n; i++) {
        if (read_reading(items[i], i, 1, &v) < 0) {
            Py_DECREF(seq);
            return NULL;
        }
        if (i == 0 || v < lowest)
            lowest = v;
        if (i == 0 || v > highest)
            highest = v;
        neumaier_add(&sum, &comp, v);
    }
    mean = (sum + comp) / (double)n;
    if (!isfinite(mean)) {
        /* The sum overflowed (readings near +/-1.8e308): add up x/n instead. */
        sum = comp = 0.0;
        for (Py_ssize_t i = 0; i < n; i++)
            neumaier_add(&sum, &comp, reading_value(items[i]) / (double)n);
        mean = sum + comp;
    }

    for (Py_ssize_t i = 0; i < n; i++)
        if (reading_value(items[i]) > mean)
            above++;
    Py_DECREF(seq);

    /* Py_BuildValue creates the dict and its int/float values (NULL on failure). */
    return Py_BuildValue("{s:n,s:d,s:d,s:d,s:n}",
                         "samples", n,
                         "minimum", lowest,
                         "maximum", highest,
                         "average", mean,
                         "above_average", above);
}

/* ========================================================================== */
/* Method table, module definition and initialisation                         */
/* ========================================================================== */
static PyMethodDef sensor_processor_methods[] = {
    {"filter_readings",    (PyCFunction)(void (*)(void))filter_readings,
     METH_VARARGS | METH_KEYWORDS, filter_readings_doc},
    {"count_outliers",     (PyCFunction)(void (*)(void))count_outliers,
     METH_VARARGS | METH_KEYWORDS, count_outliers_doc},
    {"moving_average",     (PyCFunction)(void (*)(void))moving_average,
     METH_VARARGS | METH_KEYWORDS, moving_average_doc},
    {"maximum_difference", maximum_difference, METH_O, maximum_difference_doc},
    {"sensor_summary",     sensor_summary,     METH_O, sensor_summary_doc},
    {NULL, NULL, 0, NULL}                       /* sentinel */
};

PyDoc_STRVAR(module_doc,
"Fast filtering and analysis of IoT sensor readings, implemented in C.\n\n"
"Every function takes a list or tuple of int/float readings and does all\n"
"of its arithmetic in C doubles.");

static struct PyModuleDef sensor_processor_module = {
    .m_base    = PyModuleDef_HEAD_INIT,
    .m_name    = "sensor_processor",        /* module name                   */
    .m_doc     = module_doc,                /* module docstring              */
    .m_size    = -1,                        /* no per-module state           */
    .m_methods = sensor_processor_methods,  /* the functions (others: NULL)  */
};

PyMODINIT_FUNC
PyInit_sensor_processor(void)
{
    PyObject *module = PyModule_Create(&sensor_processor_module);

    if (module == NULL)
        return NULL;
    if (PyModule_AddStringConstant(module, "__version__", "1.0.0") < 0) {
        Py_DECREF(module);
        return NULL;
    }
    return module;
}
