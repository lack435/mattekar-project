"""Import both forms of the two sizes of young fir with the shared corner importer."""
import importlib
import json
from pathlib import Path
import sys
import unreal

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))

ROOT = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner'
SOURCE = Path(unreal.Paths.project_dir()) / 'SourceArt/Mattekar/Rendition/WorldArt/TemperateCorner'


def build(stem, master):
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing young firs')
    for mod_name in ('tree_needle_atlas', 'bark_micro_detail', 'tiered_fir_bark_material',
                     'young_fir_bark', 'temperate_conifer_authored_lods'):
        if mod_name in sys.modules:
            importlib.reload(sys.modules[mod_name])
    ns = {
        '__file__': str(TOOLS / 'import_temperate_wind_tree.py'),
        'TREE_ASSET': stem,
        'TREE_FOLDER': 'TemperateCorner',
        'TREE_MATERIAL': master,
    }
    exec((TOOLS / 'import_temperate_wind_tree.py').read_text(encoding='ascii'), ns)

    material = unreal.load_asset(ROOT + '/' + master)
    if not isinstance(material, unreal.Material):
        raise RuntimeError('Missing young fir material after import: ' + master)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError('young fir shader map errors: ' + str(errors))

    # The save hook refreshes the four weather tiers from this master.
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for asset in ([stem] if stem.startswith('snow-laden-') else [stem, stem + '-v1']):
        mesh = unreal.load_asset(f'{ROOT}/{asset}/StaticMeshes/{asset}')
        if not isinstance(mesh, unreal.StaticMesh):
            raise RuntimeError('Missing imported mesh: ' + asset)
        assert mesh.get_num_lods() == 4, f'{asset}: expected 4 LODs'
        assert len(mesh.get_editor_property('static_materials')) == 2, f'{asset}: unexpected material slots'
        assert mesh.get_material(0) == mesh.get_material(1) == material, f'{asset}: wrong wind master'
        tris = []
        for level in range(4):
            name = asset + (f'-lod{level}' if level else '')
            rec = json.loads((SOURCE / (name + '.provenance.json')).read_text(encoding='ascii'))
            assert mesh.get_num_sections(level) == 2, f'{asset} LOD{level} missing wood or needle section'
            assert not editor.get_lod_build_settings(mesh, level).generate_lightmap_u_vs
            assert mesh.get_num_triangles(level) == rec['geometry']['triangles'], (
                f'{asset} LOD{level} triangle mismatch'
            )
            assert editor.get_num_uv_channels(mesh, level) == 5, (
                f'{asset} LOD{level} expected UV0 through UV4'
            )
            tris.append(mesh.get_num_triangles(level))
        unreal.log(f'YOUNG_FIR_IMPORT PASS {asset} tris={tris}')


if __name__ == '__main__':
    build('temperate-perky-sapling', 'M_PerkySapling')
    build('temperate-perky-large-sapling', 'M_PerkyLargeSapling')
    build('snow-laden-sapling', 'M_SnowLadenSapling')
    build('snow-laden-large-sapling', 'M_SnowLadenLargeSapling')
