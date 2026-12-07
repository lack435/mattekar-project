"""Save reduced deck trim with the approved analytic weathered iron finish."""
from pathlib import Path
import importlib
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_tavern_source import validate
import holtburg_tavern_exterior_geometry
from preview_holtburg_tavern_patch import material
import authored_roof_weather as weather

ROOT = '/Game/Mattekar/Rendition/Holtburg/Tavern'


def build_material(source):
    """Save M_Balcony alone, keeping the meshes that bind it."""
    textures = {family: {channel: unreal.load_asset(ROOT+'/T_Board_'+family+'_'+channel)
                        for channel in ('base', 'normal', 'orm')} for family in ('floor', 'wall')}
    if not all(texture for maps in textures.values() for texture in maps.values()):
        raise RuntimeError('Import the floor and wall board assets first')
    textures['stone'] = textures['wall']  # Kind 7 never samples the stone branch.
    transient = material(textures, source/'study/tavern_surface.hlsl', 7)
    mel = unreal.MaterialEditingLibrary
    axis = mel.create_material_expression(transient, unreal.MaterialExpressionConstant3Vector)
    axis.set_editor_property('constant', unreal.LinearColor(0, -1, 0, 0))
    transform = mel.create_material_expression(transient, unreal.MaterialExpressionTransform)
    transform.set_editor_property('transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
    transform.set_editor_property('transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    if not mel.connect_material_expressions(axis, '', transform, ''):
        raise RuntimeError('Rim axis connection failed')
    code = ((source/'study/tavern_surface.hlsl').read_text(encoding='ascii')+'\n'+
            (source/'study/balcony_rim_finish.hlsl').read_text(encoding='ascii'))
    for expression in unreal.ObjectIterator(unreal.MaterialExpressionCustom):
        if expression.get_outer() != transient:
            continue
        tail = expression.get_editor_property('code').rsplit('\n', 1)[1]
        inp = unreal.CustomInput()
        inp.set_editor_property('input_name', 'RimOutward')
        expression.set_editor_property('inputs', list(expression.get_editor_property('inputs'))+[inp])
        if not mel.connect_material_expressions(transform, '', expression, 'RimOutward'):
            raise RuntimeError('Rim normal connection failed')
        expression.set_editor_property('code', code+'\n'+tail)
    # After the rim edit, which rewrites every custom node: the bound exterior deck trim (#2770).
    weather.compose(transient, weather.IRON, walls=True, owner_gate=weather.EXTERIOR_GATE)
    mel.recompile_material(transient)
    saved = unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(transient, ROOT+'/M_Balcony')
    if not saved or not unreal.EditorAssetLibrary.save_loaded_asset(saved):
        raise RuntimeError('Balcony material save failed')
    return saved


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing balcony assets')
    source = validate()
    geometry = importlib.reload(holtburg_tavern_exterior_geometry)
    pieces = geometry.balcony(source)
    total = sum(len(data['triangles'])//3 for data, _, _ in pieces)
    if total > 7000:
        raise ValueError(f'Balcony exceeds 7000 triangles: {total}')
    saved = build_material(source)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for i, (data, _, _) in enumerate(pieces):
        mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*p) for p in data['vertices']], data['triangles'],
            [unreal.LinearColor(*c) for c in data['colors']],
            [unreal.Vector2D(*uv) for uv in data['uvs']], saved, ROOT+f'/SM_Balcony_{i}', vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh:
            raise RuntimeError('Balcony mesh creation failed')
        options = unreal.StaticMeshReductionOptions()
        options.auto_compute_lod_screen_size = False
        settings = []
        for fraction, screen in ((1.0, 1.0), (.5, .2), (.2, .07)):
            setting = unreal.StaticMeshReductionSettings()
            setting.percent_triangles = fraction
            setting.screen_size = screen
            settings.append(setting)
        options.reduction_settings = settings
        if editor.set_lods(mesh, options) < 0 or mesh.get_num_lods() != 3:
            raise RuntimeError('Balcony LOD generation failed')
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError('Balcony mesh save failed')
    print('TAVERN_BALCONY_SAVED', total, 'triangles; five spans; three LODs')


if __name__ == '__main__':
    build()
