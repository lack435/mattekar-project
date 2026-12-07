"""Validate saved lighthouse LODs, collision policy, opaque shaders and dependencies."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_sanctuary_lighthouse import payload, SOURCE, ROOT, SCREENS, SOURCES, BASE
from validate_sho_inn import validate_building
from manifest_io import write_json_atomic


def validate(floating=False):
    source = SOURCES / 'FloatingLighthouse' if floating else SOURCE
    root = BASE + 'FloatingLighthouse/' if floating else ROOT
    stem = 'FloatingSanctuaryLighthouse' if floating else 'SanctuaryLighthouse'
    read_payload = (lambda: payload('FloatingLighthouse', '01002A06')) if floating else payload
    report = validate_building(read_payload, source, root, 'Sanctuary lighthouse', stem, pixel_budget=1800)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name in report['meshes']:
        mesh = unreal.load_asset(root + 'SM_' + name)
        if mesh.get_editor_property('lod_for_collision') != 2:
            raise RuntimeError('Lighthouse camera body must use the validated third LOD: ' + name)
        if mesh.get_editor_property('lod_for_collision') != unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh):
            raise RuntimeError('Lighthouse collision LOD differs from shared policy: ' + name)
        if any(abs(a-b) > .0001 for a, b in zip(editor.get_lod_screen_sizes(mesh), SCREENS)):
            raise RuntimeError('Lighthouse automatic LOD screens differ: ' + name)
    tiers = {}
    for level in ('Off', 'Low', 'High', 'Ultra'):
        path = root + 'SurfaceTiers/MI_Stone_Surface' + level
        material = unreal.load_asset(path)
        if not material or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material):
            raise RuntimeError('Missing or invalid lighthouse surface tier: ' + path)
        stats = unreal.MaterialEditingLibrary.get_statistics(material)
        tiers[level] = dict(pixel=stats.num_pixel_shader_instructions,
                            vertex=stats.num_vertex_shader_instructions, samplers=stats.num_samplers)
    report['tier_costs'] = tiers
    write_json_atomic(Path(unreal.Paths.project_saved_dir()) / (stem+'Validation.json'),
                      report, indent=2, encoding='ascii', trailing_newline=True)
    print('LIGHTHOUSE_VALIDATED', json.dumps(report))
    return report


if __name__ == '__main__':
    validate('floating' in sys.argv[1:])
