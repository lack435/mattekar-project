"""Save the approved town interior master and shared role instances outside PIE."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_town_source import validate
from preview_holtburg_interiors import build_material
from material_weather_intent import exempt

ROOT = '/Game/Mattekar/Rendition/Holtburg/Town'


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved materials')
    source = validate()
    # Interiors are dry: the promote gate refuses a lit world material without a weather intent.
    candidate = exempt(build_material(source / 'interior.hlsl', 0), 'interior')
    master = unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(candidate, ROOT+'/M_Interior')
    if not master or not unreal.EditorAssetLibrary.save_loaded_asset(master):
        raise RuntimeError('Interior master save failed')
    assets = unreal.AssetToolsHelpers.get_asset_tools()
    for kind in range(34):
        name = 'MI_Interior_'+str(kind)
        material = unreal.load_asset(ROOT+'/'+name) if unreal.EditorAssetLibrary.does_asset_exist(ROOT+'/'+name) else None
        if not material:
            material = assets.create_asset(name, ROOT, unreal.MaterialInstanceConstant,
                                           unreal.MaterialInstanceConstantFactoryNew())
        unreal.MaterialEditingLibrary.set_material_instance_parent(material, master)
        unreal.MaterialEditingLibrary.set_material_instance_scalar_parameter_value(material, 'SurfaceKind', kind)
        if not unreal.EditorAssetLibrary.save_loaded_asset(material):
            raise RuntimeError('Interior instance save failed: '+name)
    print('TOWN_INTERIORS_SAVED 1 master, 34 shared instances')


if __name__ == '__main__':
    build()
