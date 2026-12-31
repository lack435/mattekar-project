"""Import the leaf-atlas small broadleaf trees that replace retail's small "shrub" trees."""
from pathlib import Path
import sys

assets = {
    'temperate-wide-broadleaf-tree': 'M_WideBroadleafTree',
    'temperate-round-broadleaf-tree': 'M_RoundBroadleafTree',
    'temperate-open-broadleaf-tree': 'M_OpenBroadleafTree',
}
importer = Path(__file__).with_name('import_temperate_wind_tree.py')
sys.path.insert(0, str(importer.parent))

for asset, material in assets.items():
    scope = {
        '__file__': str(importer), 'TREE_ASSET': asset,
        'TREE_FOLDER': 'TemperateCorner', 'TREE_MATERIAL': material,
    }
    exec(compile(importer.read_text(), str(importer), 'exec'), scope)

# The woodland pair has authored bare levels as well as leafy ones.
from import_twin_trunk_tree import build

build('temperate-woodland-broadleaf-tree', 'M_WoodlandBroadleafTree')
