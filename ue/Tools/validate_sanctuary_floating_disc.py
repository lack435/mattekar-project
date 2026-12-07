"""Check saved disc geometry, automatic LODs, surface tiers and shader costs."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_sanctuary_floating_disc import payload, SOURCE, ROOT, SCREENS
from manifest_io import write_json_atomic
from validate_sho_inn import validate_building


def validate():
    report = validate_building(payload, SOURCE, ROOT, 'Floating Sanctuary disc', 'FloatingSanctuaryDisc',
                               emissive_materials=(ROOT+'M_Energy',), pixel_budget=2000)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name in report['meshes']:
        mesh = unreal.load_asset(ROOT+'SM_'+name)
        if mesh.get_editor_property('lod_for_collision') != 2 or (
                unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh) != 2):
            raise RuntimeError('Floating disc must use validated query LOD2: '+name)
        if any(abs(a-b) > .0001 for a, b in zip(editor.get_lod_screen_sizes(mesh), SCREENS)):
            raise RuntimeError('Incorrect floating disc LOD screens: '+name)
    tiers = {}
    for name in ('Stone', 'Energy'):
        tiers[name] = {}
        for level in ('Off', 'Low', 'High', 'Ultra'):
            path = ROOT+'SurfaceTiers/MI_'+name+'_Surface'+level
            material = unreal.load_asset(path)
            if not material or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material):
                raise RuntimeError('Missing or invalid floating disc surface tier: '+path)
            stats = unreal.MaterialEditingLibrary.get_statistics(material)
            tiers[name][level] = dict(pixel=stats.num_pixel_shader_instructions,
                                     vertex=stats.num_vertex_shader_instructions, samplers=stats.num_samplers)
    report['tier_costs'] = tiers
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'FloatingSanctuaryDiscValidation.json',
                      report, indent=2, encoding='ascii', trailing_newline=True)
    print('FLOATING_DISC_VALIDATED', json.dumps(report))
    return report


if __name__ == '__main__':
    validate()
