"""Save the accepted cave and shared boulder from the public three-LOD payload."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_roof_weather as weather
from holtburg_texture_settings import compress
from import_cottage_props import promote, save
from import_trader_shack import create_mesh
from material_graph_edit import model_normal, quiet, mesh_position, surface_node, require_no_play_session
from material_weather_intent import exempt
from preview_holtburg_tavern_patch import material
from manifest_io import write_json_atomic

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/Cave11A9'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Gharundim/Cave11A9/'
NAMES = {'Exterior', 'Boulder', 'Fragments', 'BottomJoins', 'TopLedges', 'LeftFillet', 'PortalFillets'}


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
    compress(texture)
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
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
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
        if mesh.get_num_lods() != 3 or not editor.set_lod_screen_sizes(mesh, [1, .35, .12]):
            raise RuntimeError('Cannot configure cave LODs')
        for index in range(3):
            settings = editor.get_lod_build_settings(mesh, index)
            settings.use_full_precision_u_vs = True; settings.use_mikk_t_space = False
            editor.set_lod_build_settings(mesh, index, settings)
        counts = [mesh.get_num_triangles(index) for index in range(3)]
        if counts != [len(level[name]['triangles'])//3 for level in levels]:
            raise RuntimeError('Cave import changed authored topology: '+name+' '+str(counts))
        save(mesh); report['meshes'][name] = counts
    for role, finish in materials.items():
        report['materials'][role] = str(unreal.MaterialEditingLibrary.get_statistics(finish))
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'GharundimCaveImportReport.json',
                      report, indent=2, encoding='ascii', trailing_newline=True)
    print('GHARUNDIM_CAVE_SAVED', json.dumps(report))


if __name__ == '__main__':
    build()
