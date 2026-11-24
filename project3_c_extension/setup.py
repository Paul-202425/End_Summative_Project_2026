"""Build configuration for the sensor_processor C extension.

Build in place (creates sensor_processor.cpython-*.so next to this file):
    python3 setup.py build_ext --inplace
"""
from setuptools import Extension, setup

sensor_processor = Extension(
    name="sensor_processor",
    sources=["sensor_processor.c"],
    extra_compile_args=["-O2", "-Wall", "-Wextra"],
)

setup(
    name="sensor_processor",
    version="1.0.0",
    description="C extension for filtering and analysing IoT sensor readings",
    ext_modules=[sensor_processor],
)
