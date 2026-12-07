"""Build the permanent coastal fortress from its public authored payload."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import coastal_fortress_materials
from import_cragstone_structures import payload, save_mesh
from manifest_io import write_json_atomic


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing coastal fortress art')
    parts = payload('Coastal')
    unreal.load_module('StaticMeshEditor')
    finishes = coastal_fortress_materials.build()
    report = dict(meshes={}, materials={})
    for name, data in parts.items():
        finish = unreal.load_asset(data['material'])
        if not finish:
            raise RuntimeError('Missing coastal finish '+data['material'])
        mesh = save_mesh('Coastal', name, data, finish)
        counts = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
        expected = [len(level['triangles'])//3 for level in [data['geometry'], *data['lods']]]
        if counts != expected or [mesh.get_num_sections(i) for i in range(4)] != [1]*4:
            raise RuntimeError('Saved coastal LODs differ from source: '+name)
        report['meshes'][mesh.get_path_name()] = counts
    for finish in finishes:
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
        if errors:
            raise RuntimeError(str(errors))
        report['materials'][finish.get_path_name()] = str(unreal.MaterialEditingLibrary.get_statistics(finish))
    destination = Path(unreal.Paths.project_saved_dir())/'CoastalFortressImportReport.json'
    write_json_atomic(destination, report, indent=2, encoding='ascii', trailing_newline=True)
    print('COASTAL_FORTRESS_SAVED', destination)


def build_shell():
    """Reimport only the repaired shell, reusing its accepted saved finish."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before repairing the coastal shell')
    part=payload('Coastal')['sanctuary']
    finish=unreal.load_asset(part['material'])
    if not finish:
        raise RuntimeError('Missing accepted coastal stone')
    unreal.load_module('StaticMeshEditor')
    mesh=save_mesh('Coastal','sanctuary',part,finish)
    expected=[len(level['triangles'])//3 for level in [part['geometry'],*part['lods']]]
    counts=[mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
    if counts!=expected or any(mesh.get_num_sections(i)!=1 for i in range(4)):
        raise RuntimeError('Saved coastal shell differs from the corrected source')
    print('COASTAL_SHELL_SAVED',mesh.get_path_name(),counts)


if __name__ == '__main__':
    build_shell() if '--shell-only' in sys.argv else build()
