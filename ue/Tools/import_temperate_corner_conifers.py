"""Import the corner's additional original conifers outside PIE."""
from pathlib import Path
import sys

assets = ('temperate-green-fir', 'temperate-sapling', 'temperate-tiered-fir', 'temperate-blue-fir',
          'temperate-ochre-fir', 'temperate-great-fir')
importer = Path(__file__).with_name('import_temperate_wind_tree.py')
sys.path.insert(0, str(importer.parent))

for asset in assets:
    scope = {
        '__file__': str(importer), 'TREE_ASSET': asset,
        'TREE_FOLDER': 'TemperateCorner',
        'TREE_MATERIAL': 'M_' + asset.replace('-', '_'),
    }
    exec(compile(importer.read_text(), str(importer), 'exec'), scope)
