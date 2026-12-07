"""Reversible roof shake audition. Authored modules; measured placement only here."""
from pathlib import Path
import math
import runpy
import sys
import unreal
sys.path.insert(0,str(Path(__file__).resolve().parent))
from preview_holtburg_tavern_patch import material,valid


def restore():
    s=getattr(unreal,'_tavern_roof',None)
    if not s:return
    if s['tick'] is not None:unreal.unregister_slate_post_tick_callback(s['tick'])
    for a in s['actors']:
        if valid(a):a.destroy_actor()
    for c,old,new in s['originals']:
        if valid(c) and c.get_material(1)==new:c.set_material(1,old)
    unreal._tavern_roof=None


def preview(source):
    restore();source=Path(source)
    patch=unreal._holtburg_tavern_patch
    exterior=unreal._tavern_exterior
    owners=list({c.get_path_name():c for c,slot,_,_ in exterior['originals']}.values())
    if len(owners)!=1:raise RuntimeError('Expected one exterior tavern shell')
    owner=owners[0]
    w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    o=unreal.GameplayStatics.get_world_origin_location(w)
    maps={}
    for channel in ('base','normal'):
        filename='shingle-albedo-v1.png' if channel=='base' else 'shingle-normal-v1.png'
        task=unreal.AssetImportTask()
        for key,value in dict(filename=str(source/filename),destination_path='/Game/_LocalArtAuditions/Roof',destination_name=channel,automated=True,replace_existing=True,save=False,factory=unreal.TextureFactory()).items():task.set_editor_property(key,value)
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        tex=unreal.load_asset('/Game/_LocalArtAuditions/Roof/'+channel)
        tex.set_editor_property('srgb',channel=='base')
        tex.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_DEFAULT if channel=='base' else unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
        tex.set_editor_property('never_stream',True)
        maps[channel]=tex
    mat=material({'floor':maps},source/'roof.hlsl',0,roof_weather=True)
    build=runpy.run_path(str(source/'shingles.py'))['build']
    length=math.hypot(500,650)
    # Independently authored courses fitted to measured spans and intersecting pitches.
    zones=[]
    for sign in (-1,1):
        for boundary in ([(-1150,0),(-550,0),(-50,length),(-1150,length)],[(450,0),(1150,0),(1150,length),(-50,length)]):
            zones.append((boundary,(0,sign*500,350),(1,0,0),(0,-sign*500/length,650/length),'main'))
    for side in (-1,1):
        base=-50+side*500
        for boundary in ([(-500,0),(-600,length),(0,length)],[ (500,0),(1200,0),(1200,length),(0,length)]):
            zones.append((boundary,(base,0,350),(0,1,0),(-side*500/length,0,650/length),'cross'))
    # Narrow overlapping folded caps conceal the ridge seam.
    for sign in (-1,1):
        zones.append(([(-1150,0),(1150,0),(1150,24),(-1150,24)],(0,0,1005),(1,0,0),(0,sign*500/length,-650/length),'main_cap'))
        zones.append(([(-600,0),(1200,0),(1200,24),(-600,24)],(-50,0,1006),(0,1,0),(sign*500/length,0,-650/length),'cross_cap'))
    all_data=dict(vertices=[],triangles=[],uvs=[],colors=[])
    for zone,(boundary,origin,u,v,kind) in enumerate(zones):
        d=build(boundary,seed=19+zone)
        normal=(u[1]*v[2]-u[2]*v[1],u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0])
        if normal[2]<0:normal=tuple(-q for q in normal)
        positions=[]
        for a,b,h in d['vertices']:
            p=[origin[i]+u[i]*a+v[i]*b+normal[i]*(h+1.5) for i in range(3)]
            # Match the existing upturned rake without pushing through it.
            if kind.startswith('main'):p[2]+=max(0,(abs(p[0])-1050)/100)*(25 if kind.endswith('cap') else 20+5*b/length)
            else:
                p[2]+=max(0,(p[1]-1100)/100)*(25 if kind.endswith('cap') else 20+5*b/length)
                if p[1]<-500:p[2]+=(-p[1]-500)*.25
                if kind=='cross':
                    # The front rake also rises 20 cm at its lower end,
                    # tapering to zero at the ridge. Cover that raised lip,
                    # easing back into the main pitch behind the rake.
                    rake_blend=max(0,min(1,(-a-460)/40))
                    p[2]+=20*(1-b/length)*rake_blend
            positions.append(p)
        offset=len(all_data['vertices']);all_data['vertices'].extend(positions)
        triangles=d['triangles']
        if u[0]*v[1]-u[1]*v[0]<0:
            triangles=[q for i in range(0,len(triangles),3) for q in (triangles[i],triangles[i+2],triangles[i+1])]
        all_data['triangles'].extend(q+offset for q in triangles)
        all_data['uvs'].extend(d['uvs']);all_data['colors'].extend(d['colors'])
    # The audition helper caps each mesh at 20k vertices; partition by triangle.
    s=dict(patch=patch,actors=[],originals=[],meshes=[],material=mat,textures=maps,tick=None,restore=restore)
    unreal._tavern_roof=s
    try:
        t=unreal.Transform(location=unreal.Vector(3255600-o.x,-3459600-o.y,9400-o.z))
        for start in range(0,len(all_data['triangles']),18000):
            ids=all_data['triangles'][start:start+18000]
            mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh([unreal.Vector(*all_data['vertices'][i]) for i in ids],list(range(len(ids))),[unreal.LinearColor(*all_data['colors'][i]) for i in ids],[unreal.Vector2D(*all_data['uvs'][i]) for i in ids],mat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            if not mesh:raise RuntimeError('Roof mesh failed')
            s['meshes'].append(mesh)
            c=unreal.AcHoltburgPreviewLibrary.create_grass_preview(w,mesh,[t])
            if not c:raise RuntimeError('Roof placement failed')
            a=c.get_owner();a.tags=['TavernRoofAudition'];s['actors'].append(a)
            if c.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION:raise RuntimeError('Roof collision')
        old=owner.get_material(1);backing=owner.get_material(7)
        s['originals'].append((owner,old,backing));owner.set_material(1,backing)
        def tick(_):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w or getattr(unreal,'_holtburg_tavern_patch',None) is not patch:
                restore();return
            for a in s['actors']:a.set_actor_hidden_in_game(not valid(owner) or not owner.is_visible())
        s['tick']=unreal.register_slate_post_tick_callback(tick)
        print('TAVERN_ROOF',len(all_data['triangles'])//3,'triangles; eight roof zones plus ridge caps; NoCollision')
    except Exception:restore();raise


if __name__=='__main__':
    if sys.argv[1]=='restore':restore()
    else:preview(sys.argv[1])
