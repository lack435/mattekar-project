"""Import the approved bronze plinth and basement within their reviewed budgets."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from holtburg_town_source import validate
from preview_holtburg_pedestal import material, load_mesh, ENVELOPE as PLINTH_ENVELOPE
from preview_holtburg_basement import ENVELOPE as BASEMENT_ENVELOPE
import authored_roof_weather as weather
from material_weather_intent import exempt

ROOT = '/Game/Mattekar/Rendition/Holtburg/Town'
DOOR_ENVELOPE = ((-165,165),(-185,5),(-12,600))


def door_material(code):
    """Same bronze finish, with the native whole-object dissolve contract."""
    from surface_weather_graph import build_dissolve_dither
    from material_graph_edit import batch, quiet
    result = material(code)
    # One batch: the dissolve stage compiles once, wired, when it ends (#2547).
    with batch(result):
        quiet(result,'blend_mode',unreal.BlendMode.BLEND_MASKED)
        editing = unreal.MaterialEditingLibrary
        fade = editing.create_material_expression(result,unreal.MaterialExpressionScalarParameter)
        fade.set_editor_property('parameter_name','AcDissolve')
        fade.set_editor_property('default_value',0.0)
        coverage = editing.create_material_expression(result,unreal.MaterialExpressionOneMinus)
        editing.connect_material_expressions(fade,'',coverage,'')
        mask = build_dissolve_dither(result,coverage)
        editing.connect_material_property(mask,'',unreal.MaterialProperty.MP_OPACITY_MASK)
    return result


def bronze_material(source, name):
    """One finish with its weather intent (#2770): the plinth's owner binds it to the native shell's
    weather, the door's mirrored object wraps it, and the basement is a room."""
    code = (source/(name+'.hlsl')).read_text(encoding='ascii')
    if name == 'basement':
        return exempt(material(code), 'interior')
    candidate = door_material(code) if name == 'bronze_door' else material(code)
    weather.compose_exterior(candidate, {'response': weather.IRON if name == 'bronze_door' else weather.STONE})
    unreal.MaterialEditingLibrary.recompile_material(candidate)
    return candidate


def build_materials():
    """Rebuild the three finishes; the meshes keep their bindings."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before rebuilding bronze materials')
    source = validate()
    for name in ('pedestal', 'basement', 'bronze_door'):
        saved = unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(bronze_material(source, name), ROOT+'/M_'+name)
        if not saved or not unreal.EditorAssetLibrary.save_loaded_asset(saved):
            raise RuntimeError('Bronze material save failed: '+name)


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing bronze assets')
    source = validate()
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name,envelope in (('pedestal',PLINTH_ENVELOPE),('basement',BASEMENT_ENVELOPE),('bronze_door',DOOR_ENVELOPE)):
        data = load_mesh(source/(name+'.mesh.json'),envelope)
        if len(data['triangles']) > (1800 if name=='bronze_door' else 10000):
            raise ValueError('Bronze mesh exceeds 10000 triangles: '+name)
        saved = unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(bronze_material(source,name),ROOT+'/M_'+name)
        if not saved or not unreal.EditorAssetLibrary.save_loaded_asset(saved):
            raise RuntimeError('Bronze material save failed: '+name)
        mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*v) for v in data['vertices']], [i for t in data['triangles'] for i in t],
            [unreal.LinearColor(*v) for v in data['colors']], [unreal.Vector2D(*v) for v in data['uvs']],
            saved,ROOT+'/SM_'+name, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh:
            raise RuntimeError('Bronze mesh creation failed: '+name)
        options = unreal.StaticMeshReductionOptions()
        options.auto_compute_lod_screen_size = False
        settings = []
        for fraction,screen in ((1.0,1.0),(.5,.2),(.2,.07)):
            setting = unreal.StaticMeshReductionSettings()
            setting.percent_triangles = fraction
            setting.screen_size = screen
            settings.append(setting)
        options.reduction_settings = settings
        if editor.set_lods(mesh,options) < 0 or mesh.get_num_lods() != 3:
            raise RuntimeError('Bronze LOD generation failed: '+name)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError('Bronze mesh save failed: '+name)
        print('TOWN_BRONZE_SAVED',name,len(data['triangles']))


if __name__ == '__main__':
    build()
