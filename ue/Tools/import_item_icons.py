"""Dedicated headless UE entry point for the item-icon import pass."""
import os
import sys

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if TOOLS_DIR not in sys.path:
    sys.path.append(TOOLS_DIR)

os.environ["AC_IMPORT_ITEM_ICONS_ONLY"] = "1"
import import_assets  # noqa: E402,F401
