"""Save the accepted ascending Sanctuary assembly from its public payload."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import collision_lod
from import_cottage_props import save
from import_cragstone_structures import payload,save_mesh
from manifest_io import write_json_atomic

FAMILY = 'AscendingTowers'


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the ascending towers')
    unreal.load_module('StaticMeshEditor')
    report = {}
    for name,data in payload(FAMILY).items():
        finish = unreal.load_asset(data['material'])
        if not finish:
            raise RuntimeError('Missing accepted lighthouse finish: '+data['material'])
        mesh = save_mesh(FAMILY,name,data,finish,projected_repeat_centimeters=83)
        counts = [mesh.get_num_triangles(level) for level in range(mesh.get_num_lods())]
        if counts != [len(level['triangles'])//3 for level in [data['geometry'],*data['lods']]]:
            raise RuntimeError('Saved authored levels differ: '+name)
        mesh.set_editor_property('generate_mesh_distance_field',True)
        collision_lod.apply(mesh)
        save(mesh)
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
        if errors:
            raise RuntimeError('; '.join(errors))
        report[mesh.get_path_name()] = dict(identity=data['identity'],triangles=counts,
                                           material=finish.get_path_name())
        print('ASCENDING_SAVED_MESH',name,counts)
    destination = Path(unreal.Paths.project_saved_dir())/'AscendingTowersImportReport.json'
    write_json_atomic(destination,report,indent=2,encoding='ascii',trailing_newline=True)
    print('ASCENDING_TOWERS_SAVED',destination)


if __name__=='__main__':
    build()
