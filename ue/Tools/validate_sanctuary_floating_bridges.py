"""Validate saved bridge geometry, opaque tiers, query body and dependencies."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_sanctuary_floating_bridges import payload, SOURCE, ROOT, SCREENS
from manifest_io import write_json_atomic
from validate_sho_inn import validate_building


def validate():
    report = validate_building(payload, SOURCE, ROOT, 'Floating Sanctuary bridges', 'FloatingSanctuaryBridges',
                               pixel_budget=1800)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name in report['meshes']:
        mesh = unreal.load_asset(ROOT+'SM_'+name)
        if mesh.get_editor_property('lod_for_collision') != 3 or (
                unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh) != 3):
            raise RuntimeError('Floating bridge must use validated query LOD3: '+name)
        if any(abs(a-b) > .0001 for a, b in zip(editor.get_lod_screen_sizes(mesh), SCREENS)):
            raise RuntimeError('Incorrect floating bridge LOD screens: '+name)
    tiers = {}
    for level in ('Off', 'Low', 'High', 'Ultra'):
        path = ROOT+'SurfaceTiers/MI_Stone_Surface'+level
        material = unreal.load_asset(path)
        if not material or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material):
            raise RuntimeError('Missing or invalid floating bridge tier: '+path)
        stats = unreal.MaterialEditingLibrary.get_statistics(material)
        tiers[level] = dict(pixel=stats.num_pixel_shader_instructions,
                            vertex=stats.num_vertex_shader_instructions, samplers=stats.num_samplers)
    report['tier_costs'] = tiers
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'FloatingSanctuaryBridgesValidation.json',
                      report, indent=2, encoding='ascii', trailing_newline=True)
    print('FLOATING_BRIDGES_VALIDATED', json.dumps(report))
    return report


if __name__ == '__main__':
    validate()
