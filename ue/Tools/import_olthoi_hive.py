"""Save the original hive profile kit; no private checkout or preview is required."""
from pathlib import Path
import hashlib
import json
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_tower_house import create_mesh
from import_cottage_props import save,promote
from material_graph_edit import require_no_play_session
import collision_lod
import dungeon_lod
import olthoi_hive_materials as finishes

SOURCE=finishes.SOURCE
ROOT=finishes.ROOT


def payload():
    manifest=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema']!='mattekar.olthoi-hive.payload.v1' or manifest['spdx_license']!='MIT':raise ValueError('Invalid hive payload')
    for name,digest in manifest['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:raise ValueError('Hive payload mismatch: '+name)
    data=json.loads((SOURCE/'modules.json').read_text(encoding='ascii'))
    if data['schema']!='mattekar.olthoi-hive.v1' or len(data['groups'])!=14:raise ValueError('Invalid hive profile groups')
    return data['groups']


def prepare():
    require_no_play_session('Preparing permanent Olthoi finishes')
    groups=payload();textures=finishes.maps()
    for name,group in groups.items():
        roles={p['finish'] for p in group['pieces']}
        if group['native_floor']:roles.add(group['native_floor'])
        for role in sorted(roles):
            path=ROOT+'M_'+name+'_'+role
            if unreal.load_asset(path):continue
            finishes.create(name,role,group['frame'],textures)
        print('OLTHOI_FINISHES_SAVED',name,sorted(roles))
    for path in unreal.EditorAssetLibrary.list_assets(ROOT+'Textures',recursive=True,include_folder=False):
        texture=unreal.load_asset(path)
        if texture and not unreal.EditorAssetLibrary.save_loaded_asset(texture):raise RuntimeError('Cannot save hive texture '+path)


def geometry(name,levels,material,moving,root=ROOT,projected_repeat_centimeters=300):
    path=root+'SM_'+name;existing=unreal.load_asset(path)
    if existing:return existing
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    def converted(data):
        result=dict(data);t=data['triangles'];result['triangles']=[v for i in range(0,len(t),3) for v in (t[i],t[i+2],t[i+1])]
        return result
    mesh=create_mesh(converted(levels[0]),material,path,projected_repeat_centimeters=projected_repeat_centimeters)
    options=unreal.StaticMeshReductionOptions();options.auto_compute_lod_screen_size=False
    options.reduction_settings=[unreal.StaticMeshReductionSettings(percent_triangles=1,screen_size=1)]
    if editor.set_lods(mesh,options)!=1:raise RuntimeError('Cannot initialize '+name)
    for lod in range(1,4):
        scratch=create_mesh(converted(levels[lod]),material,root+'SM_ImportLOD',projected_repeat_centimeters=projected_repeat_centimeters)
        if editor.set_lod_from_static_mesh(mesh,lod,scratch,0,True)!=lod:raise RuntimeError('Cannot import hive detail '+name)
        unreal.EditorAssetLibrary.delete_asset(root+'SM_ImportLOD')
    mesh.set_editor_property('allow_cpu_access',True)
    for lod in range(4):
        settings=editor.get_lod_build_settings(mesh,lod);settings.use_full_precision_u_vs=True;settings.use_mikk_t_space=False
        settings.recompute_normals=False;settings.recompute_tangents=False
        if lod==0:settings.max_lumen_mesh_cards=16
        editor.set_lod_build_settings(mesh,lod,settings)
    if moving:
        fall=float(moving.get('FallDistance',0.))
        mesh.set_editor_property('positive_bounds_extension',unreal.Vector(80,80,40))
        mesh.set_editor_property('negative_bounds_extension',unreal.Vector(80,80,max(80,fall+20)))
    collision_lod.apply(mesh);dungeon_lod.apply(mesh);save(mesh)
    return mesh


def group(name):
    require_no_play_session('Importing permanent Olthoi geometry')
    spec=payload()[name]
    for piece in spec['pieces']:
        levels=json.loads((SOURCE/'Meshes'/(piece['name']+'.json')).read_text(encoding='ascii'))['levels']
        material=unreal.load_asset(ROOT+'M_'+name+'_'+piece['finish'])
        if not material:raise RuntimeError('Prepare hive finish '+name+' '+piece['finish'])
        mesh=geometry(piece['name'],levels,material,piece.get('parameters'))
        print('OLTHOI_MESH_SAVED',mesh.get_name(),[mesh.get_num_triangles(i) for i in range(4)])


def style():
    require_no_play_session('Saving the Olthoi profile style')
    groups=payload()
    from import_earth_tunnel_materials import hidden_material
    hidden_material(ROOT)
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    saved=Path(unreal.Paths.project_content_dir())/'Mattekar/Rendition/WorldArt/Dungeons/OlthoiHive/DA_HiveStyle.uasset'
    previous=saved.stat().st_mtime_ns if saved.exists() else None
    unreal.SystemLibrary.execute_console_command(world,'ac.Olthoi.ImportStyle "'+str(SOURCE/'modules.json')+'"')
    if not saved.exists() or saved.stat().st_mtime_ns==previous:raise RuntimeError('Olthoi style was not saved; inspect the editor import error')
    result=unreal.load_asset(ROOT+'DA_HiveStyle')
    if not result:raise RuntimeError('Cannot create saved hive style')
    print('OLTHOI_STYLE_SAVED',len(groups),'profile groups; saved dependencies only')
    return result


def build():
    prepare()
    for name in payload():group(name)
    return style()


if __name__=='__main__':build()
