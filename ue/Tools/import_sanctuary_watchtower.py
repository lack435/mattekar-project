"""Save the accepted watchtower from its self-contained original-art payload."""
import hashlib
import json
import math
from pathlib import Path
import sys

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_shared_town_art import save_material
from import_trader_shack import create_mesh
from material_graph_edit import require_no_play_session
from preview_sanctuary_watchtower import coastal_material, stair_materials

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/SanctuaryWatchtower'
ROOT='/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Watchtower/'


def validate_source():
    record=json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))
    if record['schema']!='mattekar.sanctuary-watchtower.v1' or record['spdx_license']!='MIT':
        raise ValueError('Invalid watchtower payload identity/license')
    if set(record['files'])!={'geometry.mesh.json','coastal-interior.hlsl'}:
        raise ValueError('Incomplete watchtower payload')
    for name,digest in record['files'].items():
        if hashlib.sha256((SOURCE/name).read_bytes()).hexdigest()!=digest:
            raise ValueError('Watchtower payload mismatch: '+name)
    parts=json.loads((SOURCE/'geometry.mesh.json').read_text(encoding='ascii'))['parts']
    for name,part in parts.items():
        if len(part['lods'])!=4:
            raise ValueError('Four watchtower LODs required: '+name)
        for data in part['lods']:
            count=len(data['vertices']); indices=data['triangles']
            if not count or count>100000 or not indices or len(indices)>300000 or len(indices)%3:
                raise ValueError('Watchtower mesh exceeds import budget: '+name)
            if any(type(i)!=int or not 0<=i<count for i in indices):
                raise ValueError('Invalid watchtower index')
            for channel,width in (('vertices',3),('colors',4),('uvs',2)):
                if len(data[channel])!=count or any(len(v)!=width or not all(math.isfinite(x) for x in v) for v in data[channel]):
                    raise ValueError('Invalid watchtower vertex channel')
    return record,parts


def build():
    require_no_play_session('Saving the Sanctuary watchtower')
    record,parts=validate_source()
    unreal.load_module('StaticMeshEditor')
    saved=save_material(coastal_material(),ROOT+'M_Coastal',two_sided=True)
    timber=stair_materials()
    for role in ('stringer_west','stringer_north','stringer_south'):
        save_material(timber[role],ROOT+'M_'+role,two_sided=True)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    report={}
    for name,part in parts.items():
        finish=unreal.load_asset(part['material'])
        if not finish:
            raise RuntimeError('Missing saved watchtower finish: '+part['material'])
        path=ROOT+'SM_'+name
        mesh=create_mesh(part['lods'][0],finish,path)
        for level,data in enumerate(part['lods'][1:],1):
            scratch_path=ROOT+'SM_ImportLOD'
            scratch=create_mesh(data,finish,scratch_path)
            if editor.set_lod_from_static_mesh(mesh,level,scratch,0,True)!=level:
                raise RuntimeError('Cannot install watchtower LOD '+str(level))
            if not unreal.EditorAssetLibrary.delete_asset(scratch_path):
                raise RuntimeError('Cannot remove watchtower import scratch')
        if mesh.get_num_lods()!=4 or not editor.set_lod_screen_sizes(mesh,record['screen_sizes']):
            raise RuntimeError('Cannot configure watchtower LODs')
        for level in range(4):
            settings=editor.get_lod_build_settings(mesh,level)
            settings.use_full_precision_u_vs=True
            settings.use_mikk_t_space=False
            settings.generate_lightmap_u_vs=False
            editor.set_lod_build_settings(mesh,level,settings)
        editor.remove_collisions(mesh)
        mesh.set_editor_property('generate_mesh_distance_field',True)
        actual=[mesh.get_num_triangles(level) for level in range(4)]
        expected=[len(row['triangles'])//3 for row in part['lods']]
        if actual!=expected or any(mesh.get_num_sections(level)!=1 for level in range(4)):
            raise RuntimeError('Watchtower import changed topology: '+name)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
            raise RuntimeError('Cannot save watchtower mesh')
        report[name]=actual
    print('WATCHTOWER_IMPORT_PASS',report,'saved coastal finish',saved.get_path_name())


if __name__=='__main__':
    build()
