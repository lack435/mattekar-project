"""Save the approved stepped fortress from its standalone public payload."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import collision_lod
from coastal_fortress_materials import detail_tier
import dungeon_lod
import dungeon_lod_budget as budget
from import_cottage_props import promote, save
from import_cragstone_structures import ROOT, SOURCE, payload, save_mesh
from manifest_io import write_json_atomic
from material_graph_edit import quiet
from material_weather_intent import exempt
from preview_holtburg_tavern_patch import material

FAMILY = 'SteppedFortress'


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the stepped fortress')
    parts = payload(FAMILY)
    unreal.load_module('StaticMeshEditor')
    mineral = unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/T_OpenWell_Stone')
    if not mineral:
        raise RuntimeError('Missing shared Sanctuary mineral source')
    finishes = []
    for kind in range(4):
        def extend(candidate):
            detail_tier(candidate)
            quiet(candidate, 'two_sided', False)
        candidate = material({'stone': {'base': mineral}}, SOURCE/FAMILY/'interior-stone.hlsl',
                             kind, model_space=True, extend=extend)
        finishes.append(promote(exempt(candidate, 'interior'), ROOT+FAMILY+'/M_Interior'+str(kind)))
    report = dict(meshes={}, materials={})
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name, data in parts.items():
        finish = unreal.load_asset(data['material'])
        if not finish:
            raise RuntimeError('Missing accepted finish: '+data['material'])
        mesh = save_mesh(FAMILY, name, data, finish)
        levels = [data['geometry'], *data['lods']]
        counts = [mesh.get_num_triangles(level) for level in range(mesh.get_num_lods())]
        if counts != [len(level['triangles'])//3 for level in levels] or [mesh.get_num_sections(i) for i in range(4)] != [1]*4:
            raise RuntimeError('Saved LODs differ from source: '+name)
        row = dict(triangles=counts)
        if data['owner'] == 'interior':
            # Overworld-connected cells use the same measured pixel budget and
            # minimum room-view distances as dungeon architecture.
            moves = dungeon_lod.measure(mesh)
            distances = budget.swap_distances(moves)
            mesh.modify()
            if not editor.set_lod_screen_sizes(mesh, budget.screen_sizes(mesh.get_bounds().sphere_radius, distances)):
                raise RuntimeError('Cannot set room LOD distances: '+name)
            row.update(moves_cm=moves, swaps_m=[distance/100 for distance in distances])
        # The continuous native shell still supplies the room's camera backing;
        # shallow authored dressing needs only its far query body.
        mesh.set_editor_property('lod_for_collision', 3)
        collision_lod.apply(mesh)
        save(mesh)
        row['collision_lod'] = mesh.get_editor_property('lod_for_collision')
        report['meshes'][mesh.get_path_name()] = row
        print('STEPPED_SAVED_MESH', name, counts)
    for finish in finishes:
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
        if errors:
            raise RuntimeError(str(errors))
        report['materials'][finish.get_path_name()] = str(unreal.MaterialEditingLibrary.get_statistics(finish))
    destination = Path(unreal.Paths.project_saved_dir())/'SteppedFortressImportReport.json'
    write_json_atomic(destination, report, indent=2, encoding='ascii', trailing_newline=True)
    print('STEPPED_FORTRESS_SAVED', destination)


if __name__ == '__main__':
    build()
