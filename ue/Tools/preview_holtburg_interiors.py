"""Audition authored cottage interiors, preserving mesh, physics and cell ambient."""
from pathlib import Path
import sys
import importlib
import time
import unreal
sys.path.insert(0,str(Path(__file__).resolve().parent))
import holtburg_interior_bindings
from material_graph_edit import interpolated
read_bindings=importlib.reload(holtburg_interior_bindings).read_bindings
import holtburg_stone
# The interior masonry shares the exterior walls' promoted fieldstone layout.
FIELDSTONE=importlib.reload(holtburg_stone).FIELDSTONE

# Classified from private reference swatches; authored patterns use no source pixels.
SURFACE_KINDS={
    0x0800032A:0,0x080006E8:0,0x08000371:1,0x0800074E:2,
    0x080001A5:3,0x0800074C:4,0x080002D2:4,0x080006E7:5,
    0x080007E4:5,0x080007E3:6,0x080008DE:6,0x080007E5:7,
    0x080007E2:8,0x08000722:9,0x080007D6:10,0x08000372:11,
    0x0800011B:12,0x0800034F:13,0x08000724:14,0x08000723:15,
    0x08000753:4,0x080007D8:4,
    0x08000188:16,0x080005AB:17,0x08000203:18,0x08000233:19,
    0x08000427:20,0x080006C8:21,0x08000725:22,0x08000909:23,
    0x080011FC:24,0x08000914:28,0x080008F3:29,
    0x08000426:30,0x080001F7:31,0x080006E3:32,0x0800073B:33,
}


def valid(obj):
    try: return unreal.SystemLibrary.is_valid(obj)
    except (TypeError,ReferenceError): return False


def restore():
    state=getattr(unreal,'_holtburg_interiors',None)
    if not state: return
    patch=getattr(unreal,'_holtburg_tavern_patch',None)
    if patch and patch['interiors'] is state: patch['restore']()
    if state['tick'] is not None: unreal.unregister_slate_post_tick_callback(state['tick'])
    for component,slot,material in state['originals']:
        if valid(component) and component.get_material(slot) in state['materials']:
            component.set_material(slot,material)
    for light,radius in state.get('light_originals',[]):
        if valid(light) and abs(light.get_editor_property('attenuation_radius')-1200)<.1:
            light.set_attenuation_radius(radius)
    unreal._holtburg_interiors=None


def build_material(path,kind):
    mat=unreal.new_object(unreal.Material)
    mat.set_editor_property('two_sided',True)
    mel=unreal.MaterialEditingLibrary
    def node(cls): return mel.create_material_expression(mat,cls)
    def link(a,b,pin):
        if not mel.connect_material_expressions(a,'',b,pin): raise RuntimeError(pin)
    uv=node(unreal.MaterialExpressionTextureCoordinate)
    position=node(unreal.MaterialExpressionWorldPosition)
    center=node(unreal.MaterialExpressionObjectPositionWS)
    local=node(unreal.MaterialExpressionSubtract); link(position,local,'A'); link(center,local,'B')
    # Interpolated: the interior and facing nodes derive face frames from ddx/ddy of it.
    local=interpolated(mat,local)
    extent=node(unreal.MaterialExpressionObjectBounds)
    role=node(unreal.MaterialExpressionScalarParameter)
    role.set_editor_property('parameter_name','SurfaceKind'); role.set_editor_property('default_value',kind)
    bindings={'UV':uv,'Local':local,'Extent':extent,'Kind':role}
    inputs=[]
    for name in bindings:
        entry=unreal.CustomInput(); entry.set_editor_property('input_name',name); inputs.append(entry)
    helper=FIELDSTONE+Path(path).read_text(encoding='ascii').split('Interior d;',1)[0]
    height_path=Path(path).with_name('interior_height.hlsl')
    if height_path.exists():
        # Optional authored height: parallax the surface so raised plates and
        # recessed frames read with depth, not only with a normal.
        height=node(unreal.MaterialExpressionCustom)
        height.set_editor_property('code',helper+height_path.read_text(encoding='ascii'))
        height.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        height.set_editor_property('inputs',inputs)
        for name,source in bindings.items(): link(source,height,name)
        bump=node(unreal.MaterialExpressionBumpOffset)
        bump.set_editor_property('height_ratio',.04)
        bump.set_editor_property('reference_plane',1.0)
        link(uv,bump,'Coordinate'); link(height,bump,'Height')
        bindings['UV']=bump
    color=node(unreal.MaterialExpressionCustom)
    color.set_editor_property('code',FIELDSTONE+Path(path).read_text(encoding='ascii'))
    color.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    color.set_editor_property('inputs',inputs)
    for name,source in bindings.items(): link(source,color,name)
    normal_path=Path(path).with_name('interior_normal.hlsl')
    if normal_path.exists():
        normal=node(unreal.MaterialExpressionCustom)
        normal.set_editor_property('code',helper+normal_path.read_text(encoding='ascii'))
        normal.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        normal.set_editor_property('inputs',inputs)
        for name,source in bindings.items(): link(source,normal,name)
        mel.connect_material_property(normal,'',unreal.MaterialProperty.MP_NORMAL)
    else:
        normal=node(unreal.MaterialExpressionConstant3Vector)
        normal.set_editor_property('constant',unreal.LinearColor(0,0,1,0))
    # Retail smooths normals across architectural corners. Facing those interpolated
    # normals toward the camera flips patches inside a flat face (moving dark ovals).
    # Build an architectural face/UV basis from geometry, then apply authored relief.
    camera=node(unreal.MaterialExpressionCameraVectorWS)
    facing=node(unreal.MaterialExpressionCustom)
    facing.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    facing_inputs=[]
    for name in ('N','P','UV','C'):
        item=unreal.CustomInput(); item.set_editor_property('input_name',name)
        facing_inputs.append(item)
    facing.set_editor_property('inputs',facing_inputs)
    facing.set_editor_property('code','''
float3 px=ddx(P), py=ddy(P);
float3 G=normalize(cross(px,py));
G*=dot(G,C)<0 ? -1 : 1;
float2 ux=ddx(UV), uy=ddy(UV);
float det=ux.x*uy.y-ux.y*uy.x;
float3 U=abs(det)>1e-10 ? (px*uy.y-py*ux.y)/det : px;
float3 V=abs(det)>1e-10 ? (py*ux.x-px*uy.x)/det : py;
float3 T=normalize(U-G*dot(G,U));
float3 B=normalize(cross(G,T));
B*=dot(B,V)<0 ? -1 : 1;
return normalize(T*N.x+B*N.y+G*N.z);
''')
    for name,source in (('N',normal),('P',local),('UV',uv),('C',camera)):
        link(source,facing,name)
    mel.connect_material_property(facing,'',unreal.MaterialProperty.MP_NORMAL)
    mat.set_editor_property('tangent_space_normal',False)
    mel.connect_material_property(color,'',unreal.MaterialProperty.MP_BASE_COLOR)
    # Optional authored surface response per pixel (shares the Interior helper and
    # the colour node's inputs); constants otherwise. Metallic lets patinated
    # bronze expose bare metal where its crust wears through.
    for name,prop,default in (('interior_roughness.hlsl',unreal.MaterialProperty.MP_ROUGHNESS,.9),
                              ('interior_specular.hlsl',unreal.MaterialProperty.MP_SPECULAR,.15),
                              ('interior_metallic.hlsl',unreal.MaterialProperty.MP_METALLIC,0)):
        source=Path(path).with_name(name)
        if source.exists():
            custom=node(unreal.MaterialExpressionCustom)
            custom.set_editor_property('code',helper+source.read_text(encoding='ascii'))
            custom.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT1)
            custom.set_editor_property('inputs',inputs)
            for name_,source_ in bindings.items(): link(source_,custom,name_)
            mel.connect_material_property(custom,'',prop)
        else:
            constant=node(unreal.MaterialExpressionConstant); constant.set_editor_property('r',default)
            mel.connect_material_property(constant,'',prop)
    mel.recompile_material(mat)
    return mat


def preview(path,binary_path=None,shape_path=None):
    restore()
    w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not w: raise RuntimeError('Start PIE first')
    o=unreal.GameplayStatics.get_world_origin_location(w)
    bindings,cells=read_bindings(binary_path,shape_path) if binary_path else ({},0)
    state=dict(originals=[],materials=[],light_originals=[],tick=None)
    unreal._holtburg_interiors=state
    try:
        master=build_material(path,0)
        state['master']=master
        for kind in range(34):
            material=unreal.MaterialLibrary.create_dynamic_material_instance(w,master)
            material.set_scalar_parameter_value('SurfaceKind',kind)
            state['materials'].append(material)
        def scan():
            # Rebase origin and components can both change while walking town.
            o=unreal.GameplayStatics.get_world_origin_location(w)
            originals={(c.get_path_name(),slot):(c,slot,m)
                       for c,slot,m in state['originals'] if valid(c)}
            changed=0
            lights={c:r for c,r in state['light_originals'] if valid(c)}
            for a in unreal.GameplayStatics.get_all_actors_of_class(w,unreal.Actor):
                # Measured ground-floor wall lamp in the hillside house. Its
                # original 450 cm cutoff misses the opposite occupied corner.
                # Preserve intensity, animation and shadows; only extend reach.
                # Matched by its placement: the authored lantern moves the light.
                p=a.get_actor_location()
                for light in a.get_components_by_class(unreal.PointLightComponent):
                    if (abs(p.x+o.x-3255816.80)<1 and abs(p.y+o.y+3460030.19)<1
                        and abs(p.z+o.z-9705.0)<1):
                        radius=light.get_editor_property('attenuation_radius')
                        if abs(radius-1200)>.1:
                            lights.setdefault(light,radius)
                            light.set_attenuation_radius(1200)
                for c in a.get_components_by_class(unreal.StaticMeshComponent):
                    if not c.static_mesh: continue
                    if bindings:
                        location=c.get_world_location()
                        key=tuple(round(v,1) for v in (location.x+o.x,location.y+o.y,location.z+o.z))
                        slots=bindings.get(key)
                        column_surfaces=('surface_0x080001F7','surface_0x08000233',
                                         'surface_0x08000426','surface_0x08000427')
                        if (slots is None and abs(key[0]-3260617.8)<1200 and abs(key[1]+3459770.6)<1200
                            and tuple(str(n) for n in c.get_material_slot_names())==column_surfaces):
                            # Ten verified freestanding temple columns are outdoor
                            # placements, separate from the cell surface meshes.
                            slots={name:int(name.split('0x')[-1],16) for name in column_surfaces}
                        if slots is None: continue
                        if abs(key[0]-3260992.9)<1 and abs(key[1]+3456750.3)<1:
                            slots=dict(slots)
                            slots['surface_0x08000914']=0x08000914
                            slots['surface_0x080008F3']=0x080008F3
                        if abs(key[0]-3251321.4)<1 and abs(key[1]+3471663.4)<1:
                            slots=dict(slots)
                            slots['surface_0x0800073B']=0x0800073B
                        if abs(key[0]-3260617.8)<1 and abs(key[1]+3459770.6)<1:
                            slots=dict(slots)
                            for surface in (0x08000426,0x080001F7,0x080006E3):
                                slots[f'surface_0x{surface:08X}']=surface
                    else:
                        center,extent,r=unreal.SystemLibrary.get_component_bounds(c)
                        # Measured reference cottage, useful for isolated iteration.
                        if abs(center.x+o.x-3255250)>2 or abs(center.y+o.y+3469580)>2 or extent.x<500: continue
                        slots={str(name):int(str(name).split('0x')[-1],16) for name in c.get_material_slot_names()}
                    for slot,name in enumerate(c.get_material_slot_names()):
                        kind=SURFACE_KINDS.get(slots.get(str(name)))
                        if kind is None: continue
                        target=state.get('patch_overrides',{}).get((c.get_path_name(),slot),state['materials'][kind])
                        current=c.get_material(slot)
                        if current==target: continue
                        identity=(c.get_path_name(),slot)
                        if current not in state['materials']:
                            originals[identity]=(c,slot,current)
                        c.set_material(slot,target)
                        changed+=1

                # The turret accent is an exterior-only authored counterpart.
                # Follow the visible detail section, not its hidden source shell.
                shells=[c for c in a.get_components_by_class(unreal.StaticMeshComponent)
                        if 'HoltburgBuildingShell' in str(c.component_tags)]
                for shell in shells:
                    names=[str(n) for n in shell.get_material_slot_names()]
                    families={'surface_0x080007EC':25,'surface_0x080007D6':26,'surface_0x08000B21':27}
                    accents={i:families[name] for i,name in enumerate(names) if name in families}
                    for slot,kind in accents.items():
                        for c in a.get_components_by_class(unreal.ProceduralMeshComponent):
                            if 'HoltburgBuildingDetail' not in str(c.component_tags): continue
                            if slot>=c.get_num_sections(): continue
                            current=c.get_material(slot); target=state['materials'][kind]
                            if current==target: continue
                            if current not in state['materials']:
                                originals[(c.get_path_name(),slot)]=(c,slot,current)
                            c.set_material(slot,target); changed+=1
            state['originals']=list(originals.values())
            state['light_originals']=list(lights.items())
            return changed
        scan()
        state['scan']=scan
        state['next_scan']=time.monotonic()+2
        def tick(_):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w:
                restore(); return
            if time.monotonic()<state['next_scan']: return
            state['next_scan']=time.monotonic()+2
            changed=scan()
            if changed: print('HOLTBURG_INTERIORS_STREAM',changed,'slots refreshed')
        state['tick']=unreal.register_slate_post_tick_callback(tick)
        print('HOLTBURG_INTERIORS',len(state['originals']),'slots from',cells or 2,'survey cells; source collision and CPD retained')
    except Exception:
        restore(); raise


if __name__=='__main__':
    if sys.argv[1]=='restore': restore()
    else: preview(*sys.argv[1:])
