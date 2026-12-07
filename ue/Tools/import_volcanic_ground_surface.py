"""Narrow editor import for the authored volcanic beautiful-corner materials."""
import importlib
import os
import sys

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if TOOLS_DIR not in sys.path:
    sys.path.insert(0, TOOLS_DIR)

# The editor persists imported modules between material iterations.
if "volcanic_contact_blend" in sys.modules:
    importlib.reload(sys.modules["volcanic_contact_blend"])

os.environ["AC_IMPORT_VOLCANIC_GROUND_ONLY"] = "1"
if not os.environ.get("AC_IMPORT_SRC"):
    repo_root = os.path.abspath(os.path.join(TOOLS_DIR, "..", ".."))
    os.environ["AC_IMPORT_SRC"] = os.path.join(
        repo_root, "ue", "SourceArt", "Mattekar", "Rendition", "WorldArt", "R3",
        "VolcanicGroundSurface")

if "import_assets" in sys.modules:
    importlib.reload(sys.modules["import_assets"])
else:
    import import_assets  # noqa: E402,F401
