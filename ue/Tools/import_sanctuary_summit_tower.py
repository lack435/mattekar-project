"""Save the accepted summit tower from its standalone public payload."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import collision_lod
import dungeon_lod
import dungeon_lod_budget as budget
from import_cottage_props import save
from import_cragstone_structures import payload, save_mesh
from manifest_io import write_json_atomic

FAMILY = 'SummitTower'


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the summit tower')
    unreal.load_module('StaticMeshEditor')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    report = {}
    for name, data in payload(FAMILY).items():
        finish = unreal.load_asset(data['material'])
        if not finish:
            raise RuntimeError('Missing accepted lighthouse stone: '+data['material'])
        mesh = save_mesh(FAMILY, name, data, finish)
        counts = [mesh.get_num_triangles(level) for level in range(mesh.get_num_lods())]
        if counts != [len(level['triangles'])//3 for level in [data['geometry'], *data['lods']]]:
            raise RuntimeError('Saved levels differ from accepted source: '+name)
        row = dict(triangles=counts, material=finish.get_path_name())
        if data['owner'] == 'interior':
            moves = dungeon_lod.measure(mesh)
            distances = budget.swap_distances(moves)
            mesh.modify()
            if not editor.set_lod_screen_sizes(mesh, budget.screen_sizes(mesh.get_bounds().sphere_radius, distances)):
                raise RuntimeError('Cannot set room LOD distances: '+name)
            row.update(moves_cm=moves, swaps_m=[value/100 for value in distances])
        mesh.set_editor_property('lod_for_collision', 3)
        collision_lod.apply(mesh)
        save(mesh)
        report[mesh.get_path_name()] = row
        print('SUMMIT_SAVED_MESH', name, counts)
    destination = Path(unreal.Paths.project_saved_dir())/'SummitTowerImportReport.json'
    write_json_atomic(destination, report, indent=2, encoding='ascii', trailing_newline=True)
    print('SUMMIT_TOWER_SAVED', destination)


if __name__ == '__main__':
    build()
