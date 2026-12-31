"""Import remastered 0x02000258 shaggy layered fir (V0 + V1) and M_PerkyTieredFir."""
import importlib
import json
from pathlib import Path
import sys
import unreal

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))

ROOT = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner'
SOURCE = Path(unreal.Paths.project_dir()) / 'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'


def build(material_only=False):
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing temperate-perky-tiered-fir')
    for mod_name in (
        'bark_micro_detail',
        'tiered_fir_bark_material',
        'tree_needle_atlas',
        'temperate_conifer_authored_lods',
        'weathered_fir_material',
        'seasonal_vegetation_material',
    ):
        if mod_name in sys.modules:
            importlib.reload(sys.modules[mod_name])
    ns = {
        '__file__': str(TOOLS / 'import_temperate_wind_tree.py'),
        'TREE_ASSET': 'temperate-perky-tiered-fir',
        'TREE_FOLDER': 'TemperateCorner',
        'TREE_MATERIAL': 'M_PerkyTieredFir',
        'TREE_MATERIAL_ONLY': material_only,
    }
    exec((TOOLS / 'import_temperate_wind_tree.py').read_text(encoding='ascii'), ns)

    material = unreal.load_asset(ROOT + '/M_PerkyTieredFir')
    if not isinstance(material, unreal.Material):
        raise RuntimeError('Missing M_PerkyTieredFir after import')
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError('M_PerkyTieredFir shader map errors: ' + str(errors))

    mel = unreal.MaterialEditingLibrary
    eal = unreal.EditorAssetLibrary
    for tier in ('Off', 'Low', 'High', 'Ultra'):
        mi = unreal.load_asset(f'{ROOT}/SurfaceTiers/MI_PerkyTieredFir_Surface{tier}')
        if mi:
            mel.update_material_instance(mi)
            eal.save_loaded_asset(mi, only_if_is_dirty=False)

    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for asset in ('temperate-perky-tiered-fir', 'temperate-perky-tiered-fir-v1'):
        mesh = unreal.load_asset(f'{ROOT}/{asset}/StaticMeshes/{asset}')
        if not isinstance(mesh, unreal.StaticMesh):
            raise RuntimeError('Missing imported mesh: ' + asset)
        assert mesh.get_num_lods() == 4, f'{asset}: expected 4 LODs'
        tris = []
        for level in range(4):
            name = asset + (f'-lod{level}' if level else '')
            rec = json.loads((SOURCE / (name + '.provenance.json')).read_text(encoding='ascii'))
            assert mesh.get_num_triangles(level) == rec['geometry']['triangles'], (
                f'{asset} LOD{level} triangle mismatch'
            )
            assert editor.get_num_uv_channels(mesh, level) == 4, (
                f'{asset} LOD{level} expected 4 UV channels (including SkyVisibility UV3)'
            )
            tris.append(mesh.get_num_triangles(level))
        unused = f'{ROOT}/{asset}/Materials'
        if unreal.EditorAssetLibrary.does_directory_exist(unused):
            assert unreal.EditorAssetLibrary.delete_directory(unused)
        unreal.log(f'LAYERED_FIR_IMPORT PASS {asset} tris={tris}')


if __name__ == '__main__':
    build(material_only='--material-only' in sys.argv)
