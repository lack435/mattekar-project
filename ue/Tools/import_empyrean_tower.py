"""Save the four-spire tower and its surface tiers from the public payload."""
import sys
from pathlib import Path
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_roof_weather as weather
from import_cragstone_structures import ROOT, SOURCE, payload, save_mesh
from import_cottage_props import promote
from manifest_io import write_json_atomic
from material_graph_edit import model_normal, quiet
from preview_holtburg_tavern_patch import material


def build(family='Tower'):
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing tower art')
    if family not in ('Tower', 'FloatingTower'):
        raise ValueError('Unsupported tower family: '+family)
    parts = payload(family)
    unreal.load_module('StaticMeshEditor')
    stone = unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/T_OpenWell_Stone')
    if not stone:
        raise RuntimeError('Missing shared sanctuary mineral texture')

    def extend(candidate):
        surface = model_normal(candidate)
        editing = unreal.MaterialEditingLibrary
        high = editing.create_material_expression(candidate, unreal.MaterialExpressionConstant)
        low = editing.create_material_expression(candidate, unreal.MaterialExpressionConstant)
        quiet(high, 'r', 1)
        quiet(low, 'r', 0)
        gate = editing.create_material_expression(candidate, unreal.MaterialExpressionStaticSwitchParameter)
        quiet(gate, 'parameter_name', 'SurfaceTierHigh')
        quiet(gate, 'default_value', True)
        pin = unreal.CustomInput()
        quiet(pin, 'input_name', 'FineDetail')
        quiet(surface, 'inputs', [*surface.get_editor_property('inputs'), pin])
        if not (editing.connect_material_expressions(high, '', gate, 'True') and
                editing.connect_material_expressions(low, '', gate, 'False') and
                editing.connect_material_expressions(gate, '', surface, 'FineDetail')):
            raise RuntimeError('Cannot connect tower detail tier')
        quiet(candidate, 'two_sided', False)

    candidate = material({'stone': {'base': stone}}, SOURCE/family/'stone.hlsl', 1,
                         model_space=True, exterior_weather={'response': weather.STONE}, extend=extend)
    saved = promote(candidate, ROOT+family+'/M_Stone')
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(saved)
    if errors:
        raise RuntimeError(saved.get_path_name()+': '+str(errors))
    report = dict(meshes={}, materials={saved.get_path_name(): str(unreal.MaterialEditingLibrary.get_statistics(saved))})
    for name, data in parts.items():
        finish = unreal.load_asset(data['material'])
        if not finish:
            raise RuntimeError('Missing shared finish '+data['material'])
        mesh = save_mesh(family, name, data, finish)
        expected = [len(geometry['triangles'])//3 for geometry in [data['geometry'], *data['lods']]]
        actual = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
        sections = [mesh.get_num_sections(i) for i in range(mesh.get_num_lods())]
        if actual != expected or sections != [1]*4:
            raise RuntimeError('Saved tower LODs differ from the authored payload: '+name)
        report['meshes'][mesh.get_path_name()] = dict(
            triangles=actual, sections=sections)
    report_name = 'EmpyreanTower' if family == 'Tower' else family
    destination = Path(unreal.Paths.project_saved_dir())/(report_name+'ImportReport.json')
    write_json_atomic(destination, report, indent=2, encoding='ascii', trailing_newline=True)
    print('EMPYREAN_TOWER_SAVED', destination)


if __name__ == '__main__':
    build(sys.argv[1] if len(sys.argv) > 1 else 'Tower')
