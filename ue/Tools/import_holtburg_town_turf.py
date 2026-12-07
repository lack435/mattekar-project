"""Narrow editor import for the authored Holtburg town turf material set."""
import os
import sys
import importlib

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if TOOLS_DIR not in sys.path:
    sys.path.insert(0, TOOLS_DIR)

os.environ["AC_IMPORT_HOLTBURG_TURF_ONLY"] = "1"
if not os.environ.get("AC_IMPORT_SRC"):
    repo_root = os.path.abspath(os.path.join(TOOLS_DIR, "..", ".."))
    os.environ["AC_IMPORT_SRC"] = os.path.join(
        repo_root, "ue", "SourceArt", "Mattekar", "Rendition", "Holtburg", "HoltburgTownTurf")

# import_assets.py intentionally invokes main() at module load. Reload it for repeated
# in-editor art iteration; Unreal keeps Python modules alive for the editor process, so the
# terrain builder and the Holtburg ground node module are reloaded first or a rebuild would
# wire the node from stale code against the promoted expression.
import holtburg_authored
holtburg_authored._sources.cache_clear()
for name in ("holtburg_ground_material", "import_assets_terrain"):
    if name in sys.modules:
        importlib.reload(sys.modules[name])
if "import_assets" in sys.modules:
    importlib.reload(sys.modules["import_assets"])
else:
    import import_assets  # noqa: E402,F401
