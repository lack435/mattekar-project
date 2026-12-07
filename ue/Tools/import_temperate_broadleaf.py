"""Import the original compact broadleaf using the shared temperate tree pipeline."""
from pathlib import Path
import runpy

runpy.run_path(str(Path(__file__).with_name('import_temperate_wind_tree.py')),
              init_globals={'TREE_ASSET': 'temperate-wind-broadleaf',
                            'TREE_FOLDER': 'TemperateBroadleaf',
                            'TREE_MATERIAL': 'M_TemperateBroadleaf'})
