"""Validate saved post LODs, query body, opaque tiers and public dependencies."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_sanctuary_floating_posts import payload, SOURCE, ROOT, SCREENS
from manifest_io import write_json_atomic
from validate_sho_inn import validate_building


def validate():
    report = validate_building(payload, SOURCE, ROOT, 'Floating Sanctuary posts', 'FloatingSanctuaryPosts',
                               pixel_budget=1700)
    mesh = unreal.load_asset(ROOT+'SM_post')
    if mesh.get_editor_property('lod_for_collision') != 3 or (
            unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh) != 3):
        raise RuntimeError('Floating post must use validated query LOD3')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if any(abs(a-b) > .0001 for a, b in zip(editor.get_lod_screen_sizes(mesh), SCREENS)):
        raise RuntimeError('Incorrect floating post LOD screens')
    tiers = {}
    for level in ('Off', 'Low', 'High', 'Ultra'):
        path = ROOT+'SurfaceTiers/MI_Stone_Surface'+level
        material = unreal.load_asset(path)
        if not material or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material):
            raise RuntimeError('Missing or invalid floating post tier: '+path)
        stats = unreal.MaterialEditingLibrary.get_statistics(material)
        tiers[level] = dict(pixel=stats.num_pixel_shader_instructions,
                            vertex=stats.num_vertex_shader_instructions, samplers=stats.num_samplers)
    report['tier_costs'] = tiers
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'FloatingSanctuaryPostsValidation.json',
                      report, indent=2, encoding='ascii', trailing_newline=True)
    print('FLOATING_POSTS_VALIDATED', json.dumps(report))
    return report


if __name__ == '__main__':
    validate()
