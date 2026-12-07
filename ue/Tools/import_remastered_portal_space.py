"""Narrow editor import for the authored Remastered portal-space prototype."""
import os
import sys
import importlib

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if TOOLS_DIR not in sys.path:
    sys.path.insert(0, TOOLS_DIR)

os.environ["AC_IMPORT_REMASTERED_PORTAL_ONLY"] = "1"

# import_assets.py intentionally invokes main() at module load. Reload it for repeated
# in-editor iteration because Unreal keeps Python modules alive for the editor process.
if "import_assets" in sys.modules:
    importlib.reload(sys.modules["import_assets"])
else:
    import import_assets  # noqa: E402,F401
