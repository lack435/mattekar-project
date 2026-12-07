"""The checked-in Base sidecars as a test fixture.

Tests of the Base publish, release and tier transactions need a valid Base source but never
read its content. Copying the checked-in sidecars costs nothing, where `build_p2_base.build`
regenerates the whole shipped catalog (seconds per call, many times that under a parallel
run). `test_rendition_p2_base` is what proves these bytes are the ones the builder generates;
tests of the builder's own output keep calling it.
"""
from __future__ import annotations

import shutil
from pathlib import Path

CHECKED_IN_BASE = (
    Path(__file__).resolve().parents[2] / "ue" / "Content" / "Mattekar" / "Rendition" / "Base")


def copy_checked_in_base(destination: Path) -> Path:
    """Copy the checked-in Base sidecars into `destination` (created; must not exist)."""
    shutil.copytree(CHECKED_IN_BASE, destination)
    return destination
