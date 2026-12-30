"""Rebuild both autumn-birch forms from public SourceArt."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_twin_trunk_tree import build


if __name__ == '__main__':
    build('temperate-autumn-birch', 'M_temperate_autumn_birch')
