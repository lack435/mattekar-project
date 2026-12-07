"""Dedicated headless UE entry point for the real DAT spell-icon import pass."""
import os
import sys

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if TOOLS_DIR not in sys.path:
    sys.path.append(TOOLS_DIR)

# import_assets.py intentionally invokes main() at module load. Set its narrow gate
# first so this entry point cannot fan out into the full static-asset pipeline.
os.environ["AC_IMPORT_SPELL_ICONS_ONLY"] = "1"
import import_assets  # noqa: E402,F401
