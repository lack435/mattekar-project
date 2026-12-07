"""Rebuild the accepted Holtburg refinement assets from public repository inputs."""
import hashlib
import json
from pathlib import Path
import runpy
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'ue/Tools'))
import holtburg_authored

# Editor Python persists between imports. A new promotion must not reuse the
# previous payload cached by an earlier preview or content build.
holtburg_authored._sources.cache_clear()

for name in ('holtburg-surfaces', 'holtburg-fixtures'):
    directory = ROOT / 'ue/SourceArt/Mattekar/Rendition/Holtburg'
    record = json.loads((directory / (name + '.provenance.json')).read_text())
    if hashlib.sha256((directory / (name + '.json')).read_bytes()).hexdigest() != record['promotion']['sha256']:
        raise RuntimeError('Promotion hash mismatch: ' + name)

runpy.run_path(str(ROOT / 'ue/Tools/import_holtburg_ground.py'), run_name='__main__')
import importlib
import holtburg_building_material
build_building = importlib.reload(holtburg_building_material).build
from import_holtburg_fixtures import build as build_fixtures
from import_holtburg_common_stones import build as build_stones
build_building()
build_fixtures()
build_stones()
from import_holtburg_common_props import build as build_common_props
build_common_props()
print('HOLT_REFINEMENTS_IMPORT PASS: promoted hashes verified and assets saved')
