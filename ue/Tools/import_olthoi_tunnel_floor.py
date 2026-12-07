"""Save the accepted floor in the existing geometry-and-finish tunnel bundle."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_shared_town_art import save_material
from import_olthoi_hive import geometry
from import_cottage_props import save
from material_graph_edit import require_no_play_session
import olthoi_tunnel_floor_materials as finishes

SOURCE=finishes.SOURCE
ROOT=finishes.ROOT


def payload():
    record=json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))
    if record['schema']!='mattekar.olthoi-tunnel-floor.v1' or record['spdx_license']!='MIT':
        raise ValueError('Invalid floor payload')
    for name,digest in record['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Floor payload mismatch: '+name)
    return record


def finish_floor_mesh(mesh):
    mesh.set_editor_property('generate_mesh_distance_field',False)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    settings=editor.get_lod_build_settings(mesh,0);settings.max_lumen_mesh_cards=0
    editor.set_lod_build_settings(mesh,0,settings)
    save(mesh)


def build():
    require_no_play_session('Save the accepted tunnel floor')
    record=payload()
    material=save_material(finishes.create(),ROOT+'M_floor')
    save_material(finishes.create_native_ground(),ROOT+'M_native_ground')
    save_material(finishes.create_native_ceiling(),ROOT+'M_native_ceiling')
    for profile,parts in record['profiles'].items():
        for part in parts:
            levels=json.loads((SOURCE/(profile+'_'+part+'.mesh.json')).read_bytes())
            mesh=geometry(profile+'_floor_'+part,levels,material,None,root=ROOT,projected_repeat_centimeters=160)
            finish_floor_mesh(mesh)
            print('TUNNEL_FLOOR_SAVED',mesh.get_name(),[mesh.get_num_triangles(i) for i in range(4)])


if __name__=='__main__':build()
