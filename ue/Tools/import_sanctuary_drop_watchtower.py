"""Save the accepted drop-entry tower from its standalone authored payload."""
import hashlib
import json
import math
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_cottage_props import save
from import_shared_town_art import save_material
from import_trader_shack import create_mesh
from material_graph_edit import quiet,require_no_play_session
from material_weather_intent import exempt
from preview_holtburg_tavern_patch import material
import dungeon_lod

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/SanctuaryDropWatchtower'
ROOT='/Game/Mattekar/Rendition/WorldArt/Dungeons/SanctuaryDropWatchtower/'
PARTS=('drop_exterior','drop_lining','drop_shaft','basement_wall0','basement_wall1',
       'basement_wall2','basement_wall3','basement_shell')


def validate_source():
    record=json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))
    if record['schema']!='mattekar.sanctuary-drop-watchtower.v1' or record['spdx_license']!='MIT':
        raise ValueError('Invalid drop watchtower payload identity/license')
    if set(record['files'])!={'geometry.mesh.json','basement.hlsl'}:
        raise ValueError('Incomplete drop watchtower payload')
    for name,digest in record['files'].items():
        if hashlib.sha256((SOURCE/name).read_bytes()).hexdigest()!=digest:
            raise ValueError('Payload hash mismatch: '+name)
    parts=json.loads((SOURCE/'geometry.mesh.json').read_text(encoding='ascii'))['parts']
    if set(parts)!=set(PARTS):
        raise ValueError('Expected eight accepted mesh parts')
    for name,part in parts.items():
        if len(part['lods'])!=3:
            raise ValueError('Four distance levels required: '+name)
        for row in [part['geometry'],*part['lods']]:
            count=len(row['vertices'])
            indices=row['triangles']
            if not count or count>100000 or not indices or len(indices)>300000 or len(indices)%3:
                raise ValueError('Mesh exceeds import budget: '+name)
            if any(type(i)!=int or not 0<=i<count for i in indices):
                raise ValueError('Invalid index: '+name)
            for key,width in (('vertices',3),('uvs',2),('colors',4)):
                if len(row[key])!=count or any(len(v)!=width or not all(math.isfinite(x) for x in v) for v in row[key]):
                    raise ValueError('Invalid vertex channel: '+name)
    return parts


def basement_material():
    texture=unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/T_OpenWell_Stone')
    if not texture:
        raise RuntimeError('Missing shared Sanctuary mineral plate')
    def extend(candidate):
        editing=unreal.MaterialEditingLibrary
        surface=next(n for n in editing.get_material_expressions(candidate)
                     if isinstance(n,unreal.MaterialExpressionCustom) and 'CoastalSanctuary' in n.get_editor_property('code'))
        position=editing.create_material_expression(candidate,unreal.MaterialExpressionWorldPosition)
        quiet(position,'world_position_shader_offset',unreal.WorldPositionIncludedOffsets.WPT_CAMERA_RELATIVE)
        editing.connect_material_expressions(position,'',surface,'P')
    candidate=material({'stone':{'base':texture}},SOURCE/'basement.hlsl',1,model_space=True,extend=extend)
    return save_material(exempt(candidate,'interior'),ROOT+'M_Basement',two_sided=True)


def save_part(name,part):
    require_no_play_session('Saving a drop-entry watchtower part')
    unreal.load_module('StaticMeshEditor')
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    finish=unreal.load_asset(part['material'])
    if not finish:
        raise RuntimeError('Missing saved finish: '+part['material'])
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
    if errors:
        raise RuntimeError('; '.join(errors))
    path=ROOT+'SM_'+name
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        unreal.load_asset(path)
    mesh=create_mesh(part['geometry'],finish,path)
    for level,data in enumerate(part['lods'],1):
        scratch_path=ROOT+'SM_ImportLOD'
        scratch=create_mesh(data,finish,scratch_path)
        if editor.set_lod_from_static_mesh(mesh,level,scratch,0,True)!=level:
            raise RuntimeError('Cannot install authored LOD: '+name)
        if not unreal.EditorAssetLibrary.delete_asset(scratch_path):
            raise RuntimeError('Cannot remove import scratch mesh')
    mesh.set_editor_property('generate_mesh_distance_field',True)
    for level in range(4):
        settings=editor.get_lod_build_settings(mesh,level)
        settings.use_full_precision_u_vs=True
        settings.use_mikk_t_space=False
        settings.generate_lightmap_u_vs=False
        editor.set_lod_build_settings(mesh,level,settings)
    expected=[len(row['triangles'])//3 for row in [part['geometry'],*part['lods']]]
    actual=[mesh.get_num_triangles(level) for level in range(mesh.get_num_lods())]
    if actual!=expected or any(mesh.get_num_sections(level)!=1 for level in range(4)):
        raise RuntimeError('Saved mesh topology differs: '+name)
    result=dict(triangles=actual,lod=dungeon_lod.apply(mesh))
    save(mesh)
    return result


def build():
    require_no_play_session('Saving the drop-entry watchtower')
    parts=validate_source()
    basement_material()
    report={name:save_part(name,part) for name,part in parts.items()}
    print('DROP_WATCHTOWER_SAVED',json.dumps(report))


if __name__=='__main__':
    build()
