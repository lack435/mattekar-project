"""Validate saved guardian topology, shader cost, dependencies and distance LODs."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_sanctuary_guardian import payload, SOURCE, ROOT, SCREENS
from validate_sho_inn import validate_building
from manifest_io import write_json_atomic


def validate():
    report = validate_building(payload, SOURCE, ROOT, 'Sanctuary guardian',
                               'SanctuaryGuardian', pixel_budget=1800)
    mesh = unreal.load_asset(ROOT+'SM_guardian')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if any(abs(a-b) > .0001 for a, b in zip(editor.get_lod_screen_sizes(mesh), SCREENS)):
        raise RuntimeError('Guardian automatic LOD screens differ')
    if (mesh.get_editor_property('lod_for_collision') != 2 or
            mesh.get_editor_property('lod_for_collision') != unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh)):
        raise RuntimeError('Guardian query body differs from shared LOD policy')
    tiers = {}
    for level in ('Off', 'Low', 'High', 'Ultra'):
        material = unreal.load_asset(ROOT+'SurfaceTiers/MI_Stone_Surface'+level)
        if not material or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material):
            raise RuntimeError('Missing or invalid guardian surface tier: '+level)
        stats = unreal.MaterialEditingLibrary.get_statistics(material)
        tiers[level] = dict(pixel=stats.num_pixel_shader_instructions,
                            vertex=stats.num_vertex_shader_instructions, samplers=stats.num_samplers)
    report['tier_costs'] = tiers
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'SanctuaryGuardianValidation.json',
                      report, indent=2, encoding='ascii', trailing_newline=True)
    print('GUARDIAN_VALIDATED', json.dumps(report))
    return report


if __name__ == '__main__':
    validate()
