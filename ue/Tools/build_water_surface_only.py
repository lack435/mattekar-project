"""Narrow editor entry: refresh MPC_AcWorld / MPC_AcWeather (append-only) and rebuild only the
dedicated water surface master M_AcWaterSurface. Run inside the editor:

  py ue/Tools/build_water_surface_only.py

or through import_warm.py with AC_IMPORT_WATER_SURFACE_ONLY=1. The full surface-only path
(build_water_p2_assets.py) regenerates about forty masters; this touches two assets.
"""
import importlib
import os
import sys

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if TOOLS_DIR not in sys.path:
    sys.path.insert(0, TOOLS_DIR)

os.environ["AC_IMPORT_WATER_SURFACE_ONLY"] = "1"
if "import_assets" in sys.modules:
    importlib.reload(sys.modules["import_assets"])
else:
    import import_assets  # noqa: E402,F401
