"""Rebuild the accepted smaller twin-trunk variant from public SourceArt."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_twin_trunk_tree import build

build('temperate-small-twin-broadleaf', 'M_temperate_small_twin_broadleaf')
