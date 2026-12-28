"""Save the accepted cave and shared boulder from the public three-LOD payload."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_roof_weather as weather
from import_cottage_props import promote, save
from import_trader_shack import create_mesh
import lod_budget
from material_graph_edit import model_normal, quiet, mesh_position, surface_node, require_no_play_session
from material_weather_intent import exempt
from preview_holtburg_tavern_patch import material
from manifest_io import write_json_atomic

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/Cave11A9'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Gharundim/Cave11A9/'
NAMES = {'Exterior', 'Boulder', 'Fragments', 'BottomJoins', 'TopLedges', 'LeftFillet', 'PortalFillets'}
FLOOR_SCREEN_SIZES = (0.35, 0.12)
# 1.75 px target gives clean headroom under the 2.0 px budget across both combined parts and sub-shells.
BUDGET_PX = 1.75


def _triangles(mesh_data):
    vertices, indices = mesh_data['vertices'], mesh_data['triangles']
    return [(vertices[indices[i]], vertices[indices[i + 1]], vertices[indices[i + 2]])
            for i in range(0, len(indices), 3)]


def screen_sizes_for(levels, name, radius_cm):
    """Derive per-part LOD screen sizes from lod_budget surface movement, keeping floors."""
    moves = [lod_budget.surface_move(_triangles(levels[i - 1][name]), _triangles(levels[i][name]))
             for i in range(1, len(levels))]
    floors = [lod_budget.distance_for_size(radius_cm, size) for size in FLOOR_SCREEN_SIZES]
    distances = lod_budget.swap_distances(moves, floors, budget_px=BUDGET_PX)
    return lod_budget.screen_sizes(radius_cm, distances), moves, distances


def payload():
    manifest = json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    expected = {'cave.mesh.json', 'exterior.hlsl', 'interior.hlsl', 'native-cut.hlsl', 'rock-source-v1.png'}
    if (manifest['schema'] != 'mattekar.gharundim-cave.v1' or manifest['spdx_license'] != 'MIT'
            or set(manifest['files']) != expected):
        raise ValueError('Invalid cave payload identity/license')
    for name, digest in manifest['files'].items():
        if hashlib.sha256((SOURCE/name).read_bytes()).hexdigest() != digest:
            raise ValueError('Cave payload mismatch: '+name)
    levels = json.loads((SOURCE/'cave.mesh.json').read_text(encoding='ascii'))['lods']
    if len(levels) != 3 or any(set(level) != NAMES for level in levels):
        raise ValueError('Cave requires seven meshes at three authored levels')
    return levels


def finishes():
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE/'rock-source-v1.png')
    task.destination_path = ROOT.rstrip('/'); task.destination_name = 'T_Rock'
    task.automated = task.replace_existing = True; task.save = False
    task.factory = unreal.TextureFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(ROOT+'T_Rock')
    if not texture:
        raise RuntimeError('Missing original cave mineral plate')
    # The original non-power-of-two plate remains intact in SourceArt; its runtime
    # copy is resized, retaining the accepted projection.
    texture.set_editor_property('power_of_two_mode', unreal.TexturePowerOfTwoSetting.RESIZE_TO_SPECIFIC_RESOLUTION)
    texture.set_editor_property('resize_during_build_x', 1024)
    texture.set_editor_property('resize_during_build_y', 1024)
    texture.set_editor_property('srgb', True)
    texture.set_editor_property('never_stream', False)
    texture.set_editor_property('address_x', unreal.TextureAddress.TA_WRAP)
    texture.set_editor_property('address_y', unreal.TextureAddress.TA_WRAP)
    texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
    texture.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE)
    save(texture)
    def extend(mat):
        model_normal(mat); quiet(mat, 'two_sided', False)
    def carve(mat):
        extend(mat); quiet(mat, 'blend_mode', unreal.BlendMode.BLEND_MASKED)
        mel = unreal.MaterialEditingLibrary
        world = mel.create_material_expression(mat, unreal.MaterialExpressionWorldPosition)
        mask = surface_node(mat, (SOURCE/'native-cut.hlsl').read_text(encoding='ascii'),
                            {'Model': mesh_position(mat, world)}, (('Mask', 1),))['Mask']
        if not mel.connect_material_property(mask, '', unreal.MaterialProperty.MP_OPACITY_MASK):
            raise RuntimeError('Cannot connect cave fillet cut')
    result = {}
    for role in ('Exterior', 'Interior', 'Native'):
        candidate = material({'stone': {'base': texture}}, SOURCE/('exterior.hlsl' if role == 'Exterior' else 'interior.hlsl'),
                             0, model_space=True, extend=carve if role == 'Native' else extend,
                             exterior_weather={'response': weather.STONE} if role == 'Exterior' else None)
        if role != 'Exterior':
            exempt(candidate, 'interior')
        result[role] = promote(candidate, ROOT+'M_'+role)
    return result


def build():
    require_no_play_session('Importing the Gharundim cave')
    levels = payload(); materials = finishes()
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem) or unreal.StaticMeshEditorSubsystem()
    report = {'meshes': {}, 'materials': {}}
    for name in sorted(NAMES):
        finish = materials['Exterior' if name in ('Exterior', 'Boulder') else 'Interior']
        path = ROOT+'SM_'+name
        mesh = create_mesh(levels[0][name], finish, path)
        options = unreal.StaticMeshReductionOptions()
        options.auto_compute_lod_screen_size = False
        options.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=1, screen_size=1)]
        if editor.set_lods(mesh, options) < 0:
            raise RuntimeError('Cannot initialize '+path)
        for index, level in enumerate(levels[1:], 1):
            scratch_path = ROOT+'SM_ImportLOD'
            scratch = create_mesh(level[name], finish, scratch_path)
            if editor.set_lod_from_static_mesh(mesh, index, scratch, 0, True) != index:
                raise RuntimeError('Cannot install cave LOD '+str(index))
            if not unreal.EditorAssetLibrary.delete_asset(scratch_path):
                raise RuntimeError('Cannot remove cave import scratch')
        sizes, moves, distances = screen_sizes_for(levels, name, float(mesh.get_bounds().sphere_radius))
        if mesh.get_num_lods() != 3 or not editor.set_lod_screen_sizes(mesh, sizes):
            raise RuntimeError('Cannot configure cave LODs')
        for index in range(3):
            settings = editor.get_lod_build_settings(mesh, index)
            settings.use_full_precision_u_vs = True; settings.use_mikk_t_space = False
            editor.set_lod_build_settings(mesh, index, settings)
        counts = [mesh.get_num_triangles(index) for index in range(3)]
        if counts != [len(level[name]['triangles'])//3 for level in levels]:
            raise RuntimeError('Cave import changed authored topology: '+name+' '+str(counts))
        save(mesh)
        report['meshes'][name] = {'triangles': counts, 'screen_sizes': sizes,
                                  'moves_cm': [round(m, 3) for m in moves],
                                  'distances_m': [round(d / 100.0, 2) for d in distances]}
    for role, finish in materials.items():
        report['materials'][role] = str(unreal.MaterialEditingLibrary.get_statistics(finish))
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'GharundimCaveImportReport.json',
                      report, indent=2, encoding='ascii', trailing_newline=True)
    print('GHARUNDIM_CAVE_SAVED', json.dumps(report))


def refit_lods(names=('Exterior', 'Fragments')):
    """Update LOD1/LOD2 and measured screen sizes on existing saved cave meshes, keeping LOD0/materials/collision intact."""
    require_no_play_session('Refitting Gharundim cave LODs')
    levels = payload()
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem) or unreal.StaticMeshEditorSubsystem()
    report = {'meshes': {}}
    for name in names:
        path = ROOT + 'SM_' + name
        mesh = unreal.load_asset(path)
        if not mesh:
            raise RuntimeError('Missing saved cave mesh: ' + path)
        finish = mesh.get_material(0)
        lod0_tris_before = mesh.get_num_triangles(0)
        lod0_verts_before = mesh.get_num_vertices(0)
        collision_lod_before = mesh.get_editor_property('lod_for_collision')
        for index, level in enumerate(levels[1:], 1):
            scratch_path = ROOT + 'SM_ImportLOD'
            scratch = create_mesh(level[name], finish, scratch_path)
            unreal.AcSharedMeshVertices.share_vertices(scratch)
            if editor.set_lod_from_static_mesh(mesh, index, scratch, 0, True) != index:
                raise RuntimeError('Cannot install cave LOD ' + str(index))
            if not unreal.EditorAssetLibrary.delete_asset(scratch_path):
                raise RuntimeError('Cannot remove cave import scratch')
            settings = editor.get_lod_build_settings(mesh, index)
            settings.use_full_precision_u_vs = True
            settings.use_mikk_t_space = False
            editor.set_lod_build_settings(mesh, index, settings)
        sizes, moves, distances = screen_sizes_for(levels, name, float(mesh.get_bounds().sphere_radius))
        if mesh.get_num_lods() != 3 or not editor.set_lod_screen_sizes(mesh, sizes):
            raise RuntimeError('Cannot configure cave LODs: ' + path)
        mesh.set_editor_property('lod_for_collision', collision_lod_before)
        problem = unreal.AcArchitectureLightingLibrary.check_dungeon_mesh_winding(mesh)
        if problem:
            raise RuntimeError(path + ': ' + problem)
        counts = [mesh.get_num_triangles(index) for index in range(3)]
        if counts != [len(level[name]['triangles']) // 3 for level in levels]:
            raise RuntimeError('Cave refit changed topology: ' + name + ' ' + str(counts))
        if mesh.get_num_triangles(0) != lod0_tris_before or mesh.get_num_vertices(0) != lod0_verts_before:
            raise RuntimeError('Cave refit mutated LOD0: ' + name)
        if mesh.get_material(0).get_path_name() != finish.get_path_name():
            raise RuntimeError('Cave refit mutated material: ' + name)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError('Cannot save refit cave mesh: ' + path)
        report['meshes'][name] = {'triangles': counts, 'screen_sizes': sizes,
                                  'moves_cm': [round(m, 3) for m in moves],
                                  'distances_m': [round(d / 100.0, 2) for d in distances],
                                  'collision_lod': int(mesh.get_editor_property('lod_for_collision'))}
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'GharundimCaveImportReport.json',
                      report, indent=2, encoding='ascii', trailing_newline=True)
    print('GHARUNDIM_CAVE_REFIT', json.dumps(report))


if __name__ == '__main__':
    if '--refit' in sys.argv:
        refit_lods()
    else:
        build()
