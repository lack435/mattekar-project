"""Saved shrine topology, material dependencies, shader tiers and camera body."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_sanctuary_low_shrine import payload, SOURCE, ROOT, FINISH, SCREENS
from manifest_io import write_json_atomic
from validate_sho_inn import validate_building


def validate():
    report = validate_building(payload, SOURCE, ROOT, 'Low Sanctuary shrine', 'SanctuaryLowShrine', pixel_budget=1900)
    mesh = unreal.load_asset(ROOT+'SM_shrine')
    if mesh.get_editor_property('lod_for_collision') != 3 or (
            unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh) != 3):
        raise RuntimeError('Shrine must retain its validated query LOD3')
    if mesh.get_material(0) != unreal.load_asset(FINISH):
        raise RuntimeError('Shrine must share the saved Lighthouse finish')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if any(abs(a-b) > .0001 for a, b in zip(editor.get_lod_screen_sizes(mesh), SCREENS)):
        raise RuntimeError('Incorrect shrine LOD screens')
    tiers = {}
    for level in ('Off', 'Low', 'High', 'Ultra'):
        material = unreal.load_asset(FINISH.rsplit('/', 1)[0]+'/SurfaceTiers/MI_Stone_Surface'+level)
        if not material or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material):
            raise RuntimeError('Missing or invalid shared Lighthouse tier: '+level)
        stats = unreal.MaterialEditingLibrary.get_statistics(material)
        tiers[level] = dict(pixel=stats.num_pixel_shader_instructions,
                            vertex=stats.num_vertex_shader_instructions, samplers=stats.num_samplers)
    report['shared_tier_costs'] = tiers
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'SanctuaryLowShrineValidation.json',
                      report, indent=2, encoding='ascii', trailing_newline=True)
    print('LOW_SHRINE_VALIDATED', json.dumps(report))
    return report


if __name__ == '__main__':
    validate()
