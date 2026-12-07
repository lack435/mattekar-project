"""Save the accepted EDC tent, preserving all three authored cloth LODs."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_cottage_props import save
from import_trader_shack import create_mesh
from material_graph_edit import require_no_play_session
from manifest_io import write_json_atomic

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/TentEDC'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Gharundim/TentEDC/'
OWNERS = {'exterior': '01000EDC', 'entry': '03BF0000', 'interior': '03BF0001'}
MATERIAL = '/Game/Mattekar/Rendition/WorldArt/Gharundim/TentF06/M_Canvas'


def payload():
    manifest = json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if (manifest['schema'] != 'mattekar.gharundim-tent-edc.v1' or
            manifest['spdx_license'] != 'MIT' or manifest['owners'] != OWNERS or
            manifest.get('material') != MATERIAL or set(manifest['files']) != {'tent.mesh.json'}):
        raise ValueError('Invalid EDC payload identity/license')
    for name, digest in manifest['files'].items():
        if hashlib.sha256((SOURCE/name).read_bytes()).hexdigest() != digest:
            raise ValueError('EDC payload mismatch: '+name)
    levels = json.loads((SOURCE/'tent.mesh.json').read_text(encoding='ascii'))['lods']
    if len(levels) != 3 or any(set(level) != set(OWNERS) for level in levels):
        raise ValueError('EDC requires three owners at three authored LODs')
    return levels


def build():
    require_no_play_session('Importing the Gharundim EDC tent')
    levels = payload()
    finish = unreal.load_asset(MATERIAL)
    if not finish:
        raise RuntimeError('Missing accepted F06 canvas material')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    report = {}
    for name in OWNERS:
        path = ROOT+'SM_'+name
        mesh = create_mesh(levels[0][name], finish, path)
        options = unreal.StaticMeshReductionOptions()
        options.auto_compute_lod_screen_size = False
        options.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=1, screen_size=1)]
        if editor.set_lods(mesh, options) < 0:
            raise RuntimeError('Cannot initialize '+path)
        for index, level in enumerate(levels[1:], 1):
            scratch_path = ROOT+'SM_ImportLOD'
            scratch = create_mesh(level[name], finish, scratch_path)
            if editor.set_lod_from_static_mesh(mesh, index, scratch, 0, True) != index:
                raise RuntimeError('Cannot install authored EDC LOD '+str(index))
            if not unreal.EditorAssetLibrary.delete_asset(scratch_path):
                raise RuntimeError('Cannot remove EDC import scratch')
        if mesh.get_num_lods() != 3 or not editor.set_lod_screen_sizes(mesh, [1, .42, .15]):
            raise RuntimeError('Cannot configure EDC LODs')
        for index in range(3):
            settings = editor.get_lod_build_settings(mesh, index)
            settings.use_full_precision_u_vs = True
            settings.use_mikk_t_space = False
            editor.set_lod_build_settings(mesh, index, settings)
        # Maximum capped billow is 23.625 cm outside and 16.2 cm inside.
        mesh.set_editor_property('positive_bounds_extension', unreal.Vector(25, 25, 25))
        mesh.set_editor_property('negative_bounds_extension', unreal.Vector(25, 25, 25))
        counts = [mesh.get_num_triangles(index) for index in range(3)]
        if counts != [len(level[name]['triangles'])//3 for level in levels]:
            raise RuntimeError('EDC import changed authored topology: '+name+' '+str(counts))
        save(mesh)
        report[name] = counts
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'GharundimEDCImportReport.json',
                      report, indent=2, encoding='ascii', trailing_newline=True)
    print('GHARUNDIM_EDC_SAVED', json.dumps(report))


if __name__ == '__main__':
    build()
