"""Headless/live-editor entrypoint for ADR 0031 P2 terrain/water ownership materials."""

from __future__ import annotations

import os
import sys

import unreal


TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
if TOOLS_DIR not in sys.path:
    sys.path.insert(0, TOOLS_DIR)

os.environ["AC_IMPORT_SURFACE_ONLY"] = "1"
import import_assets  # noqa: E402
