"""Tiny fixture ground-cover regions for tests that are not about the checked-in ones.

Every biome tier's `source_versions()` and a tier bake with no region directory read the default
region directory (`ground_cover_regions_v1.REGION_DIRECTORY`), and rasterizing the checked-in
regions takes seconds in every process. `fixture_regions()` points that directory at one small
region written under a fresh temporary directory, so tests running at the same time share no path.
"""
from __future__ import annotations

import contextlib
import tempfile
from pathlib import Path
from unittest import mock

from tools.biome import ground_cover_regions_v1 as regions
from tools.harness.test_biome_ground_cover_fields_v1 import layer, region_document
from ue.Tools.manifest_io import write_json_atomic


def write_regions(directory: Path, value: float = 2.5) -> Path:
    """One lawn region over 0xA9B4 that multiplies coverage density by `value`."""
    directory.mkdir(parents=True, exist_ok=True)
    document = region_document("lawn", layers=[layer(value=value)])
    write_json_atomic(str(directory / "lawn.json"), document, encoding="ascii")
    return directory


@contextlib.contextmanager
def fixture_regions(value: float = 2.5):
    """While open, the default region directory is a fixture region set; yields that directory.

    Use it as `self.enterContext(fixture_regions())` at the top of a test."""
    with tempfile.TemporaryDirectory() as temporary:
        directory = write_regions(Path(temporary) / "regions", value)
        with mock.patch.object(regions, "REGION_DIRECTORY", directory):
            yield directory
