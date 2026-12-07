"""Reversible cottage eave deformation study; no collision changes."""
import math
import sys
import unreal


def smooth(a,b,x):
    t=max(0,min(1,(x-a)/(b-a)))
    return t*t*(3-2*t)


def noise(x,y,scale):
    x,y=x/scale,y/scale
    ix,iy=math.floor(x),math.floor(y)
    fx,fy=smooth(0,1,x-ix),smooth(0,1,y-iy)
    def h(a,b):
        v=math.sin(a*127.1+b*311.7)*43758.5453
        return v-math.floor(v)
    return (h(ix,iy)*(1-fx)+h(ix+1,iy)*fx)*(1-fy)+(h(ix,iy+1)*(1-fx)+h(ix+1,iy+1)*fx)*fy


def valid(obj):
    try: return unreal.SystemLibrary.is_valid(obj)
    except (TypeError,ReferenceError): return False


def restore():
    state=getattr(unreal,'_holtburg_eave_shape',None)
    if not state: return
    if state['tick'] is not None:
        unreal.unregister_slate_post_tick_callback(state['tick'])
    for source,preview,visible,shadow in state['copies']:
        if valid(preview): preview.destroy_component(preview)
        if valid(source):
            source.set_visibility(visible,False)
            source.set_cast_shadow(shadow)
    unreal._holtburg_eave_shape=None


def preview():
    restore()
    w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not w: raise RuntimeError('Start PIE first')
    o=unreal.GameplayStatics.get_world_origin_location(w)
    targets=[]
    for a in unreal.GameplayStatics.get_all_actors_of_class(w,unreal.Actor):
        for c in a.get_components_by_class(unreal.StaticMeshComponent):
            if 'HoltburgBuildingDetail' not in str(c.component_tags): continue
            p,e,r=unreal.SystemLibrary.get_component_bounds(c)
            if abs(p.x+o.x-3255205.58)<5 and abs(p.y+o.y+3469580.01)<5:
                targets.append((c,2,301))
            if any(abs(p.x+o.x-x)<10 and abs(p.y+o.y-y)<10 for x,y in
                   ((3247883.7,-3472002.15),(3252683.7,-3459802.15))):
                for section in range(c.get_num_materials()):
                    mat=c.get_material(section)
                    if isinstance(mat,unreal.MaterialInstance) and abs(mat.get_scalar_parameter_value('BuildingRole')-3)<.1:
                        # This source model emits 140790 grid vertices (the
                        # source triangle subdivision at RoofSpacing), then its
                        # skirt. Recover Low from the grid only, where the warp
                        # has full amplitude near the original Z=300 edge.
                        vs,_,ns,_,_=unreal.ProceduralMeshLibrary.get_section_from_static_mesh(c.static_mesh,0,section)
                        lows=[v.z+4+noise(v.x,v.y,23)*32+noise(v.x+17,v.y-23,8)*12
                              for v in vs[:140790] if 250<v.z<310]
                        low=min(lows)
                        if not 300<=low<=303:
                            raise RuntimeError('Repeated roof grid differs from measured source')
                        targets.append((c,section,low))
    if not targets: raise RuntimeError('Reference cottage roofs are not loaded')
    state=dict(copies=[],tick=None)
    unreal._holtburg_eave_shape=state
    copies={}
    try:
        for source,section,low in targets:
            key=source.get_path_name()
            component=copies.get(key)
            if component is None:
                component=unreal.AcHoltburgPreviewLibrary.create_building_detail_preview(source)
                if not component: raise RuntimeError('Could not copy static building detail')
                state['copies'].append((source,component,source.is_visible(),source.get_editor_property('cast_shadow')))
                copies[key]=component
            vertices,indices,normals,uvs,tangents=unreal.ProceduralMeshLibrary.get_section_from_procedural_mesh(component,section)
            updated,new_normals=reshape_section(vertices,normals,low)
            component.update_mesh_section_linear_color(section,updated,new_normals,[],[],[],[],[],[])
        for source,component,visible,shadow in state['copies']:
            source.set_visibility(False,False)
            source.set_cast_shadow(False)
            component.set_visibility(visible,False)
    except Exception:
        restore()
        raise
    def tick(_):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w:
            restore()
    state['tick']=unreal.register_slate_post_tick_callback(tick)
    print('EAVE_SHAPE',len(targets),'roofs, visual sections only',[(s,round(low,2)) for c,s,low in targets])


def reshape_section(vertices,normals,low):
    cache={}
    def reshape(x,y,z):
        if z>low+200: return z
        amplitude=4+noise(x,y,23)*32+noise(x+17,y-23,8)*12
        lo,hi=z,z+48
        for _ in range(14):
            raw=(lo+hi)*.5
            if raw-amplitude*(1-smooth(low+45,low+200,raw))<z: lo=raw
            else: hi=raw
        raw=(lo+hi)*.5
        return z+.8*amplitude*(1-smooth(low+45,low+200,raw))
    updated=[]
    new_normals=[]
    for p,n in zip(vertices,normals):
        key=(p.x,p.y,p.z)
        if key not in cache:
            z=reshape(*key)
            dx=(reshape(p.x+1,p.y,p.z)-reshape(p.x-1,p.y,p.z))*.5
            dy=(reshape(p.x,p.y+1,p.z)-reshape(p.x,p.y-1,p.z))*.5
            dz=(reshape(p.x,p.y,p.z+1)-reshape(p.x,p.y,p.z-1))*.5
            cache[key]=(z,dx,dy,dz)
        z,dx,dy,dz=cache[key]
        nz=n.z/max(dz,.1)
        normal=unreal.Vector(n.x-nz*dx,n.y-nz*dy,nz)
        length=math.sqrt(normal.x**2+normal.y**2+normal.z**2)
        updated.append(unreal.Vector(p.x,p.y,z))
        new_normals.append(normal/length)
    return updated,new_normals


if __name__=='__main__':
    if len(sys.argv)>1 and sys.argv[1]=='restore': restore()
    else: preview()
