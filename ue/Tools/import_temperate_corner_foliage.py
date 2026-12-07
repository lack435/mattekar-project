"""Import original retained-placement foliage and its separate stone surfaces."""
from pathlib import Path
import sys

assets = ('temperate-woodland-shrub', 'temperate-open-shrub', 'temperate-round-shrub',
          'temperate-low-bush', 'temperate-violet-bush', 'temperate-gold-bush',
          'temperate-sparse-grass', 'temperate-world-fern', 'temperate-shrub-stones')
importer = Path(__file__).with_name('import_temperate_wind_tree.py')
sys.path.insert(0, str(importer.parent))

for asset in assets:
    if asset == 'temperate-world-fern':
        # The world fern and the fern-stones (#4298), and the brush's fern master, which the
        # shrub-stones below binds.
        from import_world_fern import build
        build()
        continue
    if asset == 'temperate-shrub-stones':
        from import_shrub_stones_brush import build
        build()
        continue
    scope = {
        '__file__': str(importer), 'TREE_ASSET': asset,
        'TREE_FOLDER': 'TemperateCorner', 'TREE_BARK': False,
        'TREE_MATERIAL': 'M_' + asset.replace('-', '_'),
    }
    exec(compile(importer.read_text(), str(importer), 'exec'), scope)
