"""Import the shared trader shack from its self-contained authored payload."""
import hashlib
import json
import math
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_shared_town_art import save_material
from preview_holtburg_tavern_patch import material
from holtburg_texture_settings import configure as configure_texture
import authored_roof_weather as weather

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/TraderShack'
ROOT='/Game/Mattekar/Rendition/Holtburg/Town/TraderShack/'
TAVERN='/Game/Mattekar/Rendition/Holtburg/Tavern/'
PARTS=('oak','deck','roof','interior')


def validate_source():
    manifest=json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))
    if manifest['schema']!='mattekar.trader-shack.payload.v1' or manifest['spdx_license']!='MIT':
        raise ValueError('Invalid trader-shack payload identity/license')
    if set(manifest['files'])!={'trader-shack.mesh.json','oak.hlsl',
                               'rough-timber-albedo-v2.png','rough-timber-normal-v2.png'}:
        raise ValueError('Incomplete trader-shack payload')
    for name,digest in manifest['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Trader-shack payload mismatch: '+name)
    data=json.loads((SOURCE/'trader-shack.mesh.json').read_text(encoding='ascii'))
    if data['schema']!='mattekar.trader-shack.v1' or tuple(p['name'] for p in data['meshes'])!=PARTS:
        raise ValueError('Invalid trader-shack geometry')
    for part in data['meshes']:
        if len(part['lods'])!=2:
            raise ValueError('Three authored LODs required')
        for mesh in (part,*part['lods']):
            count=len(mesh['vertices']); indices=mesh['triangles']
            if not count or not indices or len(indices)%3 or len(indices)>30000:
                raise ValueError('Trader-shack geometry exceeds budget')
            if any(type(i)!=int or not 0<=i<count for i in indices):
                raise ValueError('Invalid trader-shack triangle index')
            for channel,width in (('vertices',3),('colors',4),('uvs',2)):
                if len(mesh[channel])!=count or any(len(row)!=width or any(not math.isfinite(v) for v in row) for row in mesh[channel]):
                    raise ValueError('Invalid trader-shack vertex channel')
    return data


def create_mesh(data,finish,path):
    mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*v) for v in data['vertices']],data['triangles'],
        [unreal.LinearColor(*v) for v in data['colors']],
        [unreal.Vector2D(*v) for v in data['uvs']],finish,path, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:
        raise RuntimeError('Cannot create '+path)
    return mesh


def finish_materials(maps):
    """The oak and deck (#2770): both take the native shell's weather outdoors; the room shares
    the oak and stays dry."""
    finishes={}
    for name,kind in (('oak',0),('deck',1)):
        candidate=material({'floor':maps},SOURCE/'oak.hlsl',kind,exterior_weather={'response':weather.OAK})
        errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(candidate)
        if errors:
            raise RuntimeError('Shack finish: '+'; '.join(errors))
        finishes[name]=save_material(candidate,ROOT+'M_'+name,two_sided=True)
    return finishes


def build_materials():
    """Rebuild the oak and deck from the saved rough-timber maps."""
    maps={channel:unreal.load_asset(ROOT+'T_Rough_'+channel) for channel in ('base','normal')}
    if not all(maps.values()):
        raise RuntimeError('Missing saved rough-timber maps')
    return finish_materials(maps)


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved trader-shack assets')
    data=validate_source()
    maps={}
    for channel,filename in (('base','rough-timber-albedo-v2.png'),('normal','rough-timber-normal-v2.png')):
        task=unreal.AssetImportTask()
        for key,value in dict(filename=str(SOURCE/filename),destination_path=ROOT.rstrip('/'),
                              destination_name='T_Rough_'+channel,automated=True,
                              replace_existing=True,save=False,factory=unreal.TextureFactory()).items():
            task.set_editor_property(key,value)
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture=unreal.load_asset(ROOT+'T_Rough_'+channel)
        if not texture:
            raise RuntimeError('Cannot import rough timber '+channel)
        configure_texture(texture,channel=='base')
        if not unreal.EditorAssetLibrary.save_loaded_asset(texture):
            raise RuntimeError('Cannot save rough timber '+channel)
        maps[channel]=texture
    finishes=finish_materials(maps)
    finishes['interior']=finishes['oak']
    finishes['roof']=unreal.load_asset(TAVERN+'M_Roof')
    if not finishes['roof']:
        raise RuntimeError('Missing accepted shingle material')
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for part in data['meshes']:
        path=ROOT+'SM_'+part['name']
        mesh=create_mesh(part,finishes[part['name']],path)
        mesh.set_editor_property('generate_mesh_distance_field',True)
        for level,geometry in enumerate(part['lods'],1):
            scratch_path=ROOT+'SM_ImportLOD'
            scratch=create_mesh(geometry,finishes[part['name']],scratch_path)
            if editor.set_lod_from_static_mesh(mesh,level,scratch,0,True)!=level:
                raise RuntimeError('Cannot install authored shack LOD')
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
        if mesh.get_num_lods()!=3 or not editor.set_lod_screen_sizes(mesh,[1,.3,.10]):
            raise RuntimeError('Cannot configure shack LODs')
        for level in range(3):
            settings=editor.get_lod_build_settings(mesh,level)
            settings.use_full_precision_u_vs=True
            settings.use_mikk_t_space=False
            editor.set_lod_build_settings(mesh,level,settings)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError('Cannot save '+path)
        print('TRADER_SHACK_SAVED',part['name'],[mesh.get_num_triangles(i) for i in range(3)])
    print('TRADER_SHACK_IMPORT_COMPLETE')


if __name__=='__main__':
    build()
