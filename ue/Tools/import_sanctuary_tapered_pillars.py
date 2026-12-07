"""Save accepted tapered Sanctuary pedestals from their standalone public payload."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import authored_roof_weather as weather
from import_cottage_props import promote
from import_cragstone_structures import ROOT,SOURCE,payload,save_mesh
from material_graph_edit import model_normal,quiet,require_no_play_session
from preview_holtburg_tavern_patch import material
from preview_sanctuary_watchtower import batches

FAMILY = 'Tapered'
FINISH = ROOT+FAMILY+'/M_Stone'


def make_finish(shader_path,stone=None):
    if stone is None:
        stone = unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/T_OpenWell_Stone')
    if not stone:
        raise RuntimeError('Missing shared Sanctuary mineral texture')

    def extend(candidate):
        surface = model_normal(candidate)
        editing = unreal.MaterialEditingLibrary
        high = editing.create_material_expression(candidate,unreal.MaterialExpressionConstant)
        low = editing.create_material_expression(candidate,unreal.MaterialExpressionConstant)
        quiet(high,'r',1)
        quiet(low,'r',0)
        gate = editing.create_material_expression(candidate,unreal.MaterialExpressionStaticSwitchParameter)
        quiet(gate,'parameter_name','SurfaceTierHigh')
        quiet(gate,'default_value',True)
        pin = unreal.CustomInput()
        quiet(pin,'input_name','FineDetail')
        quiet(surface,'inputs',[*surface.get_editor_property('inputs'),pin])
        if not (editing.connect_material_expressions(high,'',gate,'True') and
                editing.connect_material_expressions(low,'',gate,'False') and
                editing.connect_material_expressions(gate,'',surface,'FineDetail')):
            raise RuntimeError('Cannot connect Sanctuary detail tier')
        quiet(candidate,'two_sided',False)

    return material({'stone':{'base':stone}},shader_path,1,model_space=True,
                    exterior_weather={'response':weather.STONE},extend=extend)


def build():
    require_no_play_session('Saving tapered Sanctuary pillars')
    parts = payload(FAMILY)
    if set(parts)!={'pedestal'}:
        raise ValueError('Expected the standalone tapered Sanctuary pedestal')
    part = parts['pedestal']
    if part['identity']!='02000248' or part['material']!=FINISH or len(part['lods'])!=3:
        raise ValueError('Invalid tapered pedestal identity, finish or LOD count')
    expected = []
    for data in [part['geometry'],*part['lods']]:
        list(batches(data))
        if not data['vertices'] or len(data['vertices'])>20000 or len(data['triangles'])>90000:
            raise ValueError('Tapered pedestal exceeds its mesh budget')
        expected.append(len(data['triangles'])//3)
    if any(a<=b for a,b in zip(expected,expected[1:])):
        raise ValueError('Tapered pedestal LODs must reduce')
    finish = promote(make_finish(SOURCE/FAMILY/'stone.hlsl'),FINISH)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
    if errors:
        raise RuntimeError('; '.join(errors))
    unreal.load_module('StaticMeshEditor')
    mesh = save_mesh(FAMILY,'pedestal',part,finish)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('generate_mesh_distance_field',True)
    actual = [mesh.get_num_triangles(level) for level in range(mesh.get_num_lods())]
    if actual!=expected or any(mesh.get_num_sections(level)!=1 for level in range(4)):
        raise RuntimeError('Tapered pedestal import changed topology')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
        raise RuntimeError('Cannot save tapered Sanctuary pedestal')
    print('SANCTUARY_TAPERED_SAVED',mesh.get_path_name(),actual)


if __name__=='__main__':
    build()
