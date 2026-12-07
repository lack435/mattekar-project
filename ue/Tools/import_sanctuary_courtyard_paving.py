"""Save the accepted crowned courtyard dressing and its four authored LODs."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import collision_lod
from import_cottage_props import save
from import_cragstone_structures import payload, save_mesh
from material_graph_edit import require_no_play_session


def build():
    require_no_play_session('Saving Sanctuary courtyard paving')
    unreal.load_module('StaticMeshEditor')
    for name, part in payload('CourtyardPaving').items():
        finish = unreal.load_asset(part['material'])
        if not finish:
            raise RuntimeError('Missing accepted paving finish')
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
        if errors:
            raise RuntimeError('; '.join(errors))
        mesh = save_mesh('CourtyardPaving', name, part, finish)
        expected = [len(level['triangles'])//3 for level in [part['geometry'], *part['lods']]]
        counts = [mesh.get_num_triangles(level) for level in range(mesh.get_num_lods())]
        if counts != expected or any(mesh.get_num_sections(level) != 1 for level in range(4)):
            raise RuntimeError('Saved paving differs from the accepted source')
        collision_lod.apply(mesh)
        save(mesh)
        print('COURTYARD_PAVING_SAVED', mesh.get_path_name(), counts)


if __name__ == '__main__':
    build()
