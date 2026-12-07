"""Refresh the approved Holtburg assets without rebuilding unrelated content."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from holtburg_ground_material import find_node, refresh_node
from import_holtburg_lifestone import build

build()
material=unreal.load_asset('/Game/Mattekar/RuntimeContent/M_AcTerrainSplat')
if not material:
    raise RuntimeError('Build authored runtime content before the focused Holtburg refresh')
refresh_node(material, find_node(material))
unreal.MaterialEditingLibrary.recompile_material(material)
if not unreal.EditorAssetLibrary.save_loaded_asset(material):
    raise RuntimeError('Holtburg ground save failed')
print('HOLT_APPROVED_IMPORT Life Stone and ground assets saved')
