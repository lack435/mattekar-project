"""Import the globally reused tower house from its hashed public payload."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_shared_town_art import save_material
from preview_holtburg_tavern_patch import material
import authored_roof_weather as weather
from material_weather_intent import exempt
import section_preserving_lods

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/TowerHouse'
ROOT = '/Game/Mattekar/Rendition/Holtburg/Town/TowerHouse/'
GUARDED_PARTS = frozenset(('footing', 'stone', 'slate', 'iron'))
FINISHES = ('stone', 'plaster', 'oak', 'slate', 'mortar', 'iron', 'glass', 'footing')
# Exterior parts take rain once the runtime binds them to the native shell's coverage (#2770); the
# interior rooms reuse the oak finish unbound, so it stays dry there. Slate is the roof skin.
WEATHER = {'stone': {'response': weather.STONE}, 'plaster': {'response': weather.PLASTER},
           'oak': {'response': weather.OAK}, 'slate': {'response': weather.ACCEPTED_RESPONSE, 'walls': False},
           'mortar': {'response': weather.STONE}, 'iron': {'response': weather.IRON},
           'footing': {'response': weather.STONE}}
DRY = {'glass': 'glass', 'interior_stone': 'interior'}


def validate_source():
    manifest = json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.tower-house.payload.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid tower-house payload identity/license')
    for name, digest in manifest['files'].items():
        path = (SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Tower-house payload mismatch: '+name)
    data = json.loads((SOURCE/'tower-house.mesh.json').read_text(encoding='ascii'))
    if data['schema'] != 'mattekar.tower-house.v1':
        raise ValueError('Invalid tower-house mesh schema')
    return data


def create_mesh(part, finish, path, projected_repeat_centimeters=0):
    mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*v) for v in part['vertices']], part['triangles'],
        [unreal.LinearColor(*c) for c in part['colors']],
        [unreal.Vector2D(*uv) for uv in part['uvs']], finish, path,
        projected_repeat_centimeters=projected_repeat_centimeters, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:
        raise RuntimeError('Failed to create '+path)
    return mesh


def set_lods(mesh, part):
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    # Aggregate reduction at distance deletes disconnected stones/slates. Use
    # authored, coverage-preserving LODs and only reduce the close source mesh.
    fraction = 1 if part['name'] in ('plaster','mortar','glass') else .65
    if part['name'] in GUARDED_PARTS:
        # Authored coarse levels for stone, footing, slate and iron shifted/flipped
        # at 24-27 m (#9871); reduce from the kept 0.65 LOD0 under the surface guard.
        # SM_stone keeps a 0.77 L1 share (~17.8k tris) at 24 m so wall blocks stay crisp.
        if part['name'] == 'stone':
            section_preserving_lods.build(mesh, ((fraction, 1.), (.77, .50)), weighted=True, preserve_surfaces=False)
            section_preserving_lods.weigh(editor, mesh, 1, highest=True)
        else:
            levels = tuple((round(scale * fraction, 4), screen)
                           for scale, screen in ((1., 1.), (.65, .50), (.40, .22), (.20, .085)))
            section_preserving_lods.build(mesh, levels, preserve_surfaces=True)
        for lod in range(mesh.get_num_lods()):
            settings = editor.get_lod_build_settings(mesh, lod)
            settings.use_full_precision_u_vs = True
            settings.use_mikk_t_space = False
            editor.set_lod_build_settings(mesh, lod, settings)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError('Failed to save '+mesh.get_path_name())
        print('TOWER_HOUSE_MESH', mesh.get_name(), [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())])
        return
    options.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=fraction, screen_size=1)]
    if editor.set_lods(mesh, options) < 0 or mesh.get_num_lods() != 1:
        raise RuntimeError('Failed to build tower-house LODs: '+mesh.get_path_name())
    for lod, geometry in enumerate(part['lods'], 1):
        scratch_path = ROOT+'SM_ImportLOD'
        scratch = create_mesh(geometry, mesh.get_material(0), scratch_path)
        if editor.set_lod_from_static_mesh(mesh, lod, scratch, 0, True) != lod:
            raise RuntimeError('Failed to import authored LOD '+str(lod))
        unreal.EditorAssetLibrary.delete_asset(scratch_path)
    if not editor.set_lod_screen_sizes(mesh, [1,.5,.22,.085]):
        raise RuntimeError('Failed to set tower-house LOD screen sizes')
    for lod in range(4):
        settings = editor.get_lod_build_settings(mesh, lod)
        settings.use_full_precision_u_vs = True
        settings.use_mikk_t_space = False
        editor.set_lod_build_settings(mesh, lod, settings)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
        raise RuntimeError('Failed to save '+mesh.get_path_name())
    print('TOWER_HOUSE_MESH', mesh.get_name(), [mesh.get_num_triangles(i) for i in range(4)])


def finish_material(textures, role, name):
    candidate = material(textures, SOURCE/'tower-house.hlsl', role, model_space=True,
                         exterior_weather=WEATHER.get(name))
    return exempt(candidate, DRY[name]) if name in DRY else candidate


def build_materials():
    """Save every tower-house finish, keeping the meshes that bind them."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved architecture')
    validate_source()
    textures = {name:{'base':unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Tavern/T_'+asset+'_base')}
                for name, asset in (('floor','Board_floor'), ('stone','Plaster'))}
    if not all(tex for maps in textures.values() for tex in maps.values()):
        raise RuntimeError('Missing shared house finish maps')
    result = {name:save_material(finish_material(textures, role, name), ROOT+'M_'+name, two_sided=True)
              for role, name in enumerate((*FINISHES, 'interior_stone')) if name != 'plaster'}
    result['plaster'] = unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Aluvian/Plaster/M_Wall')
    if not result['plaster']:
        raise RuntimeError('Import the accepted Aluvian plaster before the tower house')
    return result


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved architecture')
    data = validate_source()
    finishes = build_materials()
    for part in data['meshes']:
        path = ROOT+'SM_'+part['name']
        finish = finishes['oak' if part['name'].startswith('interior_') else part['name']]
        mesh = create_mesh(part, finish, path)
        mesh.set_editor_property('generate_mesh_distance_field', True)
        set_lods(mesh, part)
    print('TOWER_HOUSE_IMPORTED')


def build_trim():
    """Update only the accepted trim owners, preserving all other saved assets."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved architecture')
    data = validate_source()
    finish = unreal.load_asset(ROOT+'M_oak')
    if not finish:
        raise RuntimeError('Missing accepted oak finish')
    for part in data['meshes']:
        if part['name'] not in ('oak', 'interior_tower'):
            continue
        path = ROOT+'SM_'+part['name']
        unreal.load_asset(path)
        mesh = create_mesh(part, finish, path)
        mesh.set_editor_property('generate_mesh_distance_field', True)
        set_lods(mesh, part)
    print('TOWER_HOUSE_TRIM_IMPORTED')


if __name__ == '__main__':
    mode = sys.argv[1] if len(sys.argv) > 1 else ''
    build_trim() if mode == 'trim' else build_materials() if mode == 'materials' else build()
