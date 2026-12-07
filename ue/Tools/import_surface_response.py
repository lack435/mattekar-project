"""Narrow ADR 0016 material pass for the Unreal PythonScript commandlet."""

import os
import sys

os.environ["AC_IMPORT_SURFACE_ONLY"] = "1"
sys.path.insert(0, os.path.dirname(__file__))

# import_assets intentionally invokes main() at module load.
import import_assets  # noqa: F401,E402
