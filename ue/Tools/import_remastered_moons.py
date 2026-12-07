"""Narrow editor import for the promoted Remastered moon discs (issue #1478)."""
import importlib
import os
import sys

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if TOOLS_DIR not in sys.path:
    sys.path.insert(0, TOOLS_DIR)

os.environ["AC_IMPORT_REMASTERED_MOONS_ONLY"] = "1"
if not os.environ.get("AC_IMPORT_SRC"):
    repo_root = os.path.abspath(os.path.join(TOOLS_DIR, "..", ".."))
    os.environ["AC_IMPORT_SRC"] = os.path.join(
        repo_root, "ue", "SourceArt", "Mattekar", "Rendition", "Environment", "Sky",
        "RemasteredMoons")

# import_assets.py intentionally invokes main() at module load. Reload it for repeated
# in-editor art iteration; Unreal keeps Python modules alive for the editor process.
if "import_assets" in sys.modules:
    importlib.reload(sys.modules["import_assets"])
else:
    import import_assets  # noqa: E402,F401
