"""Check saved Sanctuary LODs, opaque shader cost, collision and public dependencies."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_sanctuary_ruin_assemblies import payload, SOURCE, ROOT
from validate_sho_inn import validate_building
from manifest_io import write_json_atomic


def validate():
    # The accepted shared Sanctuary stone compiles at 1778 pixel instructions.
    # Preserve that finish; the Sho plaster/wood budget is not its baseline.
    report = validate_building(payload, SOURCE, ROOT, 'Sanctuary ruin assemblies',
                               'SanctuaryRuinAssemblies', pixel_budget=1800)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name in report['meshes']:
        mesh = unreal.load_asset(ROOT + 'SM_' + name)
        expected = unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh)
        if mesh.get_editor_property('lod_for_collision') != expected:
            raise RuntimeError('Sanctuary collision LOD differs from shared policy: ' + name)
        if any(abs(a-b) > .0001 for a, b in zip(editor.get_lod_screen_sizes(mesh), (1, .48, .20, .08))):
            raise RuntimeError('Sanctuary automatic LOD screens differ: ' + name)
    tiers = {}
    for directory, name in ((ROOT, 'Capital'), (ROOT.replace('RuinAssemblies/', 'Tapered/'), 'Stone')):
        for level in ('Off', 'Low', 'High', 'Ultra'):
            path = directory + 'SurfaceTiers/MI_' + name + '_Surface' + level
            material = unreal.load_asset(path)
            if not material or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material):
                raise RuntimeError('Missing or invalid Sanctuary surface tier: ' + path)
            stats = unreal.MaterialEditingLibrary.get_statistics(material)
            tiers[path] = dict(pixel=stats.num_pixel_shader_instructions,
                               vertex=stats.num_vertex_shader_instructions, samplers=stats.num_samplers)
    report['tier_costs'] = tiers
    write_json_atomic(Path(unreal.Paths.project_saved_dir()) / 'SanctuaryRuinAssembliesValidation.json',
                      report, indent=2, encoding='ascii', trailing_newline=True)
    print('SANCTUARY_RUIN_VALIDATED', json.dumps(report))
    return report


if __name__ == '__main__':
    validate()
