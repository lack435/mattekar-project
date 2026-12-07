"""Rebuild only the two approved flowering bushes from public SourceArt."""
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))


def build():
    importer = HERE / 'import_temperate_wind_tree.py'
    masters = []
    for asset in ('temperate-low-bush', 'temperate-violet-bush'):
        scope = {'__file__': str(importer), 'TREE_ASSET': asset,
                 'TREE_FOLDER': 'TemperateCorner', 'TREE_BARK': False,
                 'TREE_MATERIAL': 'M_' + asset.replace('-', '_')}
        exec(compile(importer.read_text(), str(importer), 'exec'), scope)
        masters.append(scope['master'])
    print('FLOWERING_BUSHES_IMPORTED', masters)


if __name__ == '__main__':
    build()
