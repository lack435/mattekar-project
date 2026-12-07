"""Import and validate the approved global estate sign from public source art."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_shared_town_art import save_material
from wall_decor_material import material
from holtburg_texture_settings import configure
import authored_roof_weather as weather

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/EstateSign'
ROOT = '/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/'
ROLES = ('oak', 'iron', 'paint')


def validate_source():
    manifest = json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.estate-sign.payload.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid estate sign payload')
    for name, digest in manifest['files'].items():
        path = (SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Estate sign payload mismatch: '+name)
    data = json.loads((SOURCE/'estate-sign.mesh.json').read_text(encoding='ascii'))
    if data['schema'] != 'mattekar.estate-sign.v1' or [part['name'] for part in data['meshes']] != list(ROLES):
        raise ValueError('Invalid estate sign mesh identity')
    return data


def create_mesh(part, finish, path):
    mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*v) for v in part['vertices']], part['triangles'],
        [unreal.LinearColor(*v) for v in part['colors']],
        [unreal.Vector2D(*v) for v in part['uvs']], finish, path, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:
        raise RuntimeError('Cannot create '+path)
    return mesh


def paint_material(texture):
    # The mirrored sign's weather pass wraps its parts in the object's coverage (#2770).
    return save_material(weather.compose_exterior(material(texture), {'response': weather.OAK}),
                         ROOT+'M_EstateSignPaint')


def build_materials():
    """Rebuild the painted board from the saved painting (#2770)."""
    texture = unreal.load_asset(ROOT+'T_EstateSign')
    if not texture:
        raise RuntimeError('Missing saved estate sign painting')
    return paint_material(texture)


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the estate sign')
    data = validate_source()
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE/'estate-sign.png')
    task.destination_path = ROOT.rstrip('/')
    task.destination_name = 'T_EstateSign'
    task.automated = True
    task.replace_existing = True
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(ROOT+'T_EstateSign')
    if not texture:
        raise RuntimeError('Cannot import estate sign painting')
    configure(texture, True, stream=True)
    texture.set_editor_property('max_texture_size', 2048)
    if not unreal.EditorAssetLibrary.save_loaded_asset(texture):
        raise RuntimeError('Cannot save estate sign painting')
    finishes = {
        'oak': unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Town/TowerHouse/M_oak'),
        'iron': unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor/M_iron'),
        'paint': paint_material(texture),
    }
    if not all(finishes.values()):
        raise RuntimeError('Missing shared estate sign finish')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for part in data['meshes']:
        mesh = create_mesh(part, finishes[part['name']], ROOT+'SM_estate_sign_'+part['name'])
        mesh.set_editor_property('generate_mesh_distance_field', True)
        options = unreal.StaticMeshReductionOptions()
        options.auto_compute_lod_screen_size = False
        options.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=1, screen_size=1)]
        if editor.set_lods(mesh, options) < 0:
            raise RuntimeError('Cannot initialize estate sign LODs')
        for level, geometry in enumerate(part['lods'], 1):
            scratch_path = ROOT+'SM_EstateSignImportLOD'
            scratch = create_mesh(geometry, finishes[part['name']], scratch_path)
            if editor.set_lod_from_static_mesh(mesh, level, scratch, 0, True) != level:
                raise RuntimeError('Cannot import estate sign LOD '+str(level))
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
        if not editor.set_lod_screen_sizes(mesh, [1, .35, .16, .07]):
            raise RuntimeError('Cannot set estate sign LOD coverage')
        for level in range(4):
            settings = editor.get_lod_build_settings(mesh, level)
            settings.use_full_precision_u_vs = True
            settings.use_mikk_t_space = False
            editor.set_lod_build_settings(mesh, level, settings)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError('Cannot save estate sign '+part['name'])
    validate()


def validate():
    data = validate_source()
    triangles, costs = {}, {}
    for part in data['meshes']:
        mesh = unreal.load_asset(ROOT+'SM_estate_sign_'+part['name'])
        if not mesh or mesh.get_num_lods() != 4:
            raise RuntimeError('Missing saved estate sign LODs')
        triangles[part['name']] = [mesh.get_num_triangles(level) for level in range(4)]
        expected = [len(p['triangles'])//3 for p in [part]+part['lods']]
        if triangles[part['name']] != expected or any(mesh.get_num_sections(level) != 1 for level in range(4)):
            raise RuntimeError('Saved sign differs from authored LODs')
        finish = mesh.get_material(0)
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
        if errors:
            raise RuntimeError(str(errors))
        stats = unreal.MaterialEditingLibrary.get_statistics(finish)
        cost = dict(pixel=stats.num_pixel_shader_instructions, vertex=stats.num_vertex_shader_instructions,
                    samplers=stats.num_samplers)
        # The painted board's budget includes its #2770 weather stage (about 400 instructions).
        if not 0 < cost['pixel'] <= 1300 or cost['samplers'] > 6:
            raise RuntimeError('Estate sign material cost exceeds budget: '+str(cost))
        if finish.get_editor_property('blend_mode') != unreal.BlendMode.BLEND_OPAQUE:
            raise RuntimeError('Estate sign must be opaque')
        if part['name'] == 'paint' and finish.get_editor_property('two_sided'):
            raise RuntimeError('Paint has outward faces and must retain backface culling')
        costs[part['name']] = cost
    texture = unreal.load_asset(ROOT+'T_EstateSign')
    if texture.get_editor_property('never_stream') or texture.get_editor_property('max_texture_size') != 2048:
        raise RuntimeError('Painting streaming budget is not set')
    print('ESTATE_SIGN_VALIDATED', json.dumps(dict(triangles=triangles, materials=costs), sort_keys=True))


if __name__ == '__main__':
    validate() if len(sys.argv) > 1 and sys.argv[1] == 'validate' else build()
