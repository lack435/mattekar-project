"""Reversible exterior plinth audition; dimensional placement lives in product."""
from pathlib import Path
import math
import runpy
import sys
import unreal
sys.path.insert(0,str(Path(__file__).resolve().parent))
from preview_holtburg_tavern_patch import valid,material

PERIMETER=[(-1050,-500),(-950,-500),(-950,-750),(-580,-1125),(75,-1125),
           (450,-750),(450,-500),(1050,-500),(1050,500),(1050,800),
           (750,1100),(450,1100),(-550,1100),(-550,500),(-1050,500)]


def restore():
    s=getattr(unreal,'_tavern_foundation',None)
    if not s:return
    if s['tick'] is not None:unreal.unregister_slate_post_tick_callback(s['tick'])
    for a in s['actors']:
        if valid(a):a.destroy_actor()
    unreal._tavern_foundation=None


def preview(source):
    restore()
    patch=unreal._holtburg_tavern_patch;exterior=unreal._tavern_exterior
    owners=list({c.get_path_name():c for c,_,_,_ in exterior['originals']}.values())
    if len(owners)!=1:raise RuntimeError('Expected one exterior shell')
    owner=owners[0]
    w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    o=unreal.GameplayStatics.get_world_origin_location(w)
    source=Path(source)
    maps={}
    for channel in ('base','normal','orm'):
        task=unreal.AssetImportTask()
        for k,v in dict(filename=str(source/'foundation-maps-v1'/('stone_'+channel+'.png')),
                       destination_path='/Game/_LocalArtAuditions/Foundation',destination_name=channel,
                       automated=True,replace_existing=True,save=False,factory=unreal.TextureFactory()).items():task.set_editor_property(k,v)
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        tex=unreal.load_asset('/Game/_LocalArtAuditions/Foundation/'+channel)
        tex.set_editor_property('srgb',channel=='base')
        tex.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_DEFAULT if channel=='base' else unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
        tex.set_editor_property('never_stream',True)
        maps[channel]=tex
    textures=dict(patch['textures']);textures['stone']=maps
    mat=material(textures,source/'relief_surface.hlsl',2)
    build=runpy.run_path(str(Path(source)/'foundation.py'))['build']
    s=dict(patch=patch,actors=[],meshes=[],material=mat,textures=maps,tick=None,restore=restore)
    unreal._tavern_foundation=s
    data=dict(vertices=[],triangles=[],uvs=[],colors=[])
    def direction(a,b):
        l=math.dist(a,b);return ((b[0]-a[0])/l,(b[1]-a[1])/l)
    def miter(u,v):return (u[0]*v[1]-u[1]*v[0])/(1+u[0]*v[0]+u[1]*v[1])
    perimeter_distance=0
    for i,a in enumerate(PERIMETER):
        b=PERIMETER[(i+1)%len(PERIMETER)];u=direction(a,b);length=math.dist(a,b)
        sm=-miter(direction(PERIMETER[i-1],a),u)
        em=-miter(u,direction(b,PERIMETER[(i+2)%len(PERIMETER)]))
        spans=[(0,length,sm,em)]
        if a[0]==b[0] and abs(a[0])==1050 and min(a[1],b[1])<-95 and max(a[1],b[1])>95:
            door=sorted(((y-a[1])/u[1] for y in (-95,95)))
            spans=[(0,door[0],sm,0),(door[1],length,0,em)]
        for start,end,m0,m1 in spans:
            d=build(end-start,seed=100+i*13+int(start),start_miter=m0,end_miter=m1,uv_start=perimeter_distance+start)
            offset=len(data['vertices'])
            data['vertices'].extend((a[0]+u[0]*(start+x)-u[1]*y,a[1]+u[1]*(start+x)+u[0]*y,z) for x,y,z in d['vertices'])
            data['triangles'].extend(offset+j for j in d['triangles'])
            data['uvs'].extend(d['uvs']);data['colors'].extend(d['colors'])
        perimeter_distance+=length
    try:
        t=unreal.Transform(location=unreal.Vector(3255600-o.x,-3459600-o.y,9400-o.z))
        for start in range(0,len(data['triangles']),18000):
            ids=data['triangles'][start:start+18000]
            mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh([unreal.Vector(*data['vertices'][j]) for j in ids],list(range(len(ids))),[unreal.LinearColor(*data['colors'][j]) for j in ids],[unreal.Vector2D(*data['uvs'][j]) for j in ids],mat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            if not mesh:raise RuntimeError('Foundation mesh failed')
            s['meshes'].append(mesh)
            c=unreal.AcHoltburgPreviewLibrary.create_grass_preview(w,mesh,[t])
            if not c:raise RuntimeError('Foundation placement failed')
            a=c.get_owner();a.tags=['TavernFoundationAudition'];s['actors'].append(a)
        def tick(_):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w or getattr(unreal,'_holtburg_tavern_patch',None) is not patch or getattr(unreal,'_tavern_exterior',None) is not exterior:
                restore();return
            for a in s['actors']:a.set_actor_hidden_in_game(not valid(owner) or not owner.is_visible())
        s['tick']=unreal.register_slate_post_tick_callback(tick)
        print('TAVERN_FOUNDATION',len(data['triangles'])//3,'triangles;',len(s['actors']),'chunks; full perimeter with two doorway gaps')
    except Exception:restore();raise


if __name__=='__main__':
    if sys.argv[1]=='restore':restore()
    else:preview(sys.argv[1])
