"""Import the fitted, closed oak framing for the fletcher's attic."""
from pathlib import Path
import runpy
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_tavern_source import validate as tavern_source
from holtburg_town_remaster_source import validate as town_source
from preview_holtburg_tavern_patch import material as make_material
from material_graph_edit import mesh_position

ROOT = '/Game/Mattekar/Rendition/Holtburg'
MESH = ROOT + '/Town/Remaster/SM_FletcherUpper'


def fit_floor_edges(candidate):
    """Close millimetre source gaps visually without changing the physics mesh."""
    mel = unreal.MaterialEditingLibrary
    def node(kind):
        return mel.create_material_expression(candidate, kind)
    world = node(unreal.MaterialExpressionWorldPosition)
    model = mesh_position(candidate, world)
    fit = node(unreal.MaterialExpressionCustom)
    inp = unreal.CustomInput()
    inp.set_editor_property('input_name', 'Model')
    fit.set_editor_property('inputs', [inp])
    fit.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    # The landing stops 1 mm short of x=-410 and 2.73 mm short of y=-185.
    # Shift only those opening-edge vertices, and seat the floor at landing Z.
    fit.set_editor_property('code',
        'return float3(abs(Model.x+410)<.01 ? -.15 : 0, '
        'abs(Model.y+185)<.01 ? .30 : 0, .49055);')
    mel.connect_material_expressions(model, '', fit, 'Model')
    transform = node(unreal.MaterialExpressionTransform)
    transform.set_editor_property('transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL)
    transform.set_editor_property('transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    mel.connect_material_expressions(fit, '', transform, '')
    if not mel.connect_material_property(transform, '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET):
        raise RuntimeError('Cannot connect floor fit')
    mel.recompile_material(candidate)


def build(*, floor_only=False):
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved framing')
    source, tavern = town_source(), tavern_source()
    maps = {channel: unreal.load_asset(ROOT + '/Tavern/T_Board_floor_' + channel)
            for channel in ('base', 'normal', 'orm')}
    if not all(maps.values()):
        raise RuntimeError('Missing accepted floor maps')
    candidate = make_material({'floor': maps}, source / 'fletcher-floor.hlsl', 0, model_space=True)
    fit_floor_edges(candidate)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(candidate)
    if errors:
        raise RuntimeError('Fletcher floor: ' + '; '.join(errors))
    floor = unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(
        candidate, ROOT + '/Town/Remaster/M_FletcherFloor')
    if not floor or not unreal.EditorAssetLibrary.save_loaded_asset(floor):
        raise RuntimeError('Cannot save fletcher floor')
    print('FLETCHER_FLOOR_SAVED')
    if floor_only:
        return
    material = unreal.load_asset(ROOT + '/Tavern/M_EaveFascia')
    if not material:
        raise RuntimeError('Missing accepted oak material')
    data = runpy.run_path(str(source / 'fletcher-upper.py'))['build'](tavern)
    if len(data['vertices']) > 10000 or len(data['triangles']) > 9000:
        raise ValueError('Fletcher framing exceeds its 3000 triangle budget')
    mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*p) for p in data['vertices']], data['triangles'],
        [unreal.LinearColor(*p) for p in data['colors']],
        [unreal.Vector2D(*p) for p in data['uvs']], material, MESH, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:
        raise RuntimeError('Cannot create fletcher framing')
    mesh.set_editor_property('generate_mesh_distance_field', True)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    options.reduction_settings = [
        unreal.StaticMeshReductionSettings(percent_triangles=p, screen_size=s)
        for p, s in ((1, 1), (.5, .24), (.2, .08))]
    if editor.set_lods(mesh, options) < 0 or mesh.get_num_lods() != 3:
        raise RuntimeError('Fletcher framing LOD generation failed')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
        raise RuntimeError('Cannot save fletcher framing')
    print('FLETCHER_UPPER_SAVED', len(data['triangles']) // 3, 'triangles')


if __name__ == '__main__':
    build(floor_only='floor' in sys.argv[1:])
