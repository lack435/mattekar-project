"""Import the accepted acid basin from its public, original source payload."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_shared_town_art import save_material
from import_tower_house import create_mesh
from import_cottage_props import save
from material_graph_edit import require_no_play_session
import dungeon_lod
import collision_lod
import olthoi_acid_basin_materials as finishes

SOURCE=finishes.SOURCE
ROOT=finishes.ROOT
ROLES=dict(structure='body',bowl='bowl',pool='pool',bubbles='bubbles',vapor='vapor',
           cradle='body',risers='body',network_left='body',network_right='body',roots='roots')


def payload():
    record=json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))
    if record['schema']!='mattekar.olthoi-acid-basin.v1' or record['spdx_license']!='MIT':
        raise ValueError('Invalid acid basin payload')
    for name,digest in record['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Acid basin payload mismatch: '+name)
    data=json.loads((SOURCE/'geometry.mesh.json').read_bytes())
    if set(data)!=set(ROLES):
        raise ValueError('Incomplete acid basin geometry')
    return record,data


def save_geometry(name,levels,material):
    """Rebuild changed saved geometry rather than reusing an older basin package."""
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    def converted(source):
        result=dict(source);triangles=source['triangles']
        result['triangles']=[v for i in range(0,len(triangles),3) for v in (triangles[i],triangles[i+2],triangles[i+1])]
        return result
    mesh=create_mesh(converted(levels[0]),material,ROOT+'SM_'+name,projected_repeat_centimeters=60)
    options=unreal.StaticMeshReductionOptions();options.auto_compute_lod_screen_size=False
    options.reduction_settings=[unreal.StaticMeshReductionSettings(percent_triangles=1,screen_size=1)]
    if editor.set_lods(mesh,options)!=1:raise RuntimeError('Cannot initialize basin '+name)
    for level in range(1,4):
        scratch=create_mesh(converted(levels[level]),material,ROOT+'SM_ImportLOD',projected_repeat_centimeters=60)
        if editor.set_lod_from_static_mesh(mesh,level,scratch,0,True)!=level:raise RuntimeError('Cannot import basin level '+name)
        unreal.EditorAssetLibrary.delete_asset(ROOT+'SM_ImportLOD')
    mesh.set_editor_property('allow_cpu_access',True)
    for level in range(4):
        settings=editor.get_lod_build_settings(mesh,level)
        settings.use_full_precision_u_vs=True;settings.use_mikk_t_space=False
        settings.recompute_normals=False;settings.recompute_tangents=False
        editor.set_lod_build_settings(mesh,level,settings)
    collision_lod.apply(mesh)
    return mesh


def build():
    require_no_play_session('Saving the accepted acid basin')
    record,data=payload()
    # Light organs still share the first chitin finish; the grown body has its own.
    if not unreal.load_asset(ROOT+'M_chitin'):
        save_material(finishes.create('chitin'),ROOT+'M_chitin')
    materials={role:save_material(finishes.create(role),ROOT+'M_'+role,two_sided=role=='vapor')
               for role in ('body','bowl','pool','bubbles','vapor')}
    materials['roots']=finishes.create('roots')
    for part,levels in data.items():
        mesh=save_geometry(part,levels,materials[ROLES[part]])
        if part in ('pool','bubbles','vapor','roots'):
            extension=unreal.Vector(20,20,20) if part=='vapor' else unreal.Vector(8,8,8)
            mesh.set_editor_property('positive_bounds_extension',extension)
            mesh.set_editor_property('negative_bounds_extension',extension)
            mesh.set_editor_property('generate_mesh_distance_field',False)
        dungeon_lod.apply(mesh);save(mesh)
        counts=[mesh.get_num_triangles(level) for level in range(4)]
        if counts!=record['triangles'][part]:raise RuntimeError('Acid basin topology changed: '+part)
        print('ACID_BASIN_SAVED',part,counts)
    print('ACID_BASIN_PERMANENT_BUNDLE_SAVED')


if __name__=='__main__':build()
