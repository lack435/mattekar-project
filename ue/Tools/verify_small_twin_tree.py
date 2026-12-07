"""Verify saved smaller-tree LODs, motion attributes, stem thickness and dependencies."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from verify_twin_trunk_tree import verify

verify('temperate-small-twin-broadleaf', 'M_temperate_small_twin_broadleaf',
       stem_x=(-80,70), stem_height=100, minimum_depth=87.5)
