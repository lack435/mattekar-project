"""Save the accepted leaning tower with shared Sanctuary finishes."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_cragstone_structures import payload,save_mesh
from manifest_io import write_json_atomic


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the leaning tower')
    unreal.load_module('StaticMeshEditor')
    report={}
    for name,part in payload('LeaningTower').items():
        material=unreal.load_asset(part['material'])
        if not material:
            raise RuntimeError('Missing saved Sanctuary finish: '+part['material'])
        errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors:
            raise RuntimeError('; '.join(errors))
        mesh=save_mesh('LeaningTower',name,part,material,83.)
        expected=[len(level['triangles'])//3 for level in [part['geometry'],*part['lods']]]
        if [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]!=expected:
            raise RuntimeError('Saved topology differs: '+name)
        report[mesh.get_path_name()]=expected
    destination=Path(unreal.Paths.project_saved_dir())/'LeaningTowerImportReport.json'
    write_json_atomic(destination,report,indent=2,encoding='ascii',trailing_newline=True)
    print('LEANING_TOWER_SAVED',report)


if __name__=='__main__':
    build()
