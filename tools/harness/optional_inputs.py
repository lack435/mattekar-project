"""Skip decorators for tests whose inputs are not in every checkout.

The public mirror omits the LFS-backed authored art and the checked-in ADR 0025 audio
evidence. Tests that read them skip there instead of failing; in a full checkout they
run as before.
"""
from __future__ import annotations

import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
AUTHORED_ART = (
    ROOT / "ue" / "SourceArt" / "Mattekar" / "Rendition" / "WorldArt",
    ROOT / "ue" / "SourceArt" / "Mattekar" / "Rendition" / "Holtburg",
)
AUDIO_EVIDENCE = (ROOT / "tests" / "audio" / "adr-0025-contract.json",)


def requires(*paths: Path):
    missing = [p.relative_to(ROOT).as_posix() for p in paths if not p.exists()]
    return unittest.skipIf(bool(missing), "not in this checkout: " + ", ".join(missing))


requires_authored_art = requires(*AUTHORED_ART)
requires_audio_evidence = requires(*AUDIO_EVIDENCE)
