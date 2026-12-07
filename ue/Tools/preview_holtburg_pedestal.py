"""Audition an explicit authored statue plinth at every live placement of the source shell.

Run with the authored study directory; restore undoes the preview. Each source
plinth keeps its collision, its doorway and the basement stair; only its visible
shell is replaced, and only while World Art is Remastered. The same monument is
placed several times in the world, so the finder matches the mesh, not a spot.
"""
import json
from pathlib import Path
import sys
import unreal

PLINTH_SLOTS=['surface_0x08000725','surface_0x0800073B']
ENVELOPE=((-330,330),(-440,440),(-12,692))


def valid(obj):
    try: return unreal.SystemLibrary.is_valid(obj)
    except (TypeError,ReferenceError): return False


def material(code):
    """World-space bronze material: base colour, normal, roughness and metallic from
    the authored shader."""
    m=unreal.new_object(unreal.Material)
    m.set_editor_property('two_sided',True)
    m.set_editor_property('used_with_instanced_static_meshes',True)
    m.set_editor_property('tangent_space_normal',False)
    mel=unreal.MaterialEditingLibrary
    node=mel.create_material_expression(m,unreal.MaterialExpressionCustom)
    node.set_editor_property('code','Normal=normalize(Normal); Normal*=dot(Normal,Camera)<0.0?-1.0:1.0; SurfaceNormal=Normal; SurfaceRoughness=.8; SurfaceMetallic=0;\n'+code)
    node.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs=[]
    bindings=[('World',unreal.MaterialExpressionWorldPosition,''),
              ('Normal',unreal.MaterialExpressionVertexNormalWS,''),
              ('Camera',unreal.MaterialExpressionCameraVectorWS,''),
              ('Tint',unreal.MaterialExpressionVertexColor,''),
              ('Rim',unreal.MaterialExpressionVertexColor,'A'),
              ('UV',unreal.MaterialExpressionTextureCoordinate,'')]
    for name,cls,pin in bindings:
        item=unreal.CustomInput();item.set_editor_property('input_name',name);inputs.append(item)
    node.set_editor_property('inputs',inputs)
    outputs=[]
    for name,kind in [('SurfaceNormal',unreal.CustomMaterialOutputType.CMOT_FLOAT3),
                      ('SurfaceRoughness',unreal.CustomMaterialOutputType.CMOT_FLOAT1),
                      ('SurfaceMetallic',unreal.CustomMaterialOutputType.CMOT_FLOAT1)]:
        item=unreal.CustomOutput();item.set_editor_property('output_name',name)
        item.set_editor_property('output_type',kind);outputs.append(item)
    node.set_editor_property('additional_outputs',outputs)
    for name,cls,pin in bindings:
        source=mel.create_material_expression(m,cls)
        if not mel.connect_material_expressions(source,pin,node,name):
            raise RuntimeError('Material input failed: '+name)
    mel.connect_material_property(node,'',unreal.MaterialProperty.MP_BASE_COLOR)
    mel.connect_material_property(node,'SurfaceRoughness',unreal.MaterialProperty.MP_ROUGHNESS)
    mel.connect_material_property(node,'SurfaceMetallic',unreal.MaterialProperty.MP_METALLIC)
    mel.connect_material_property(node,'SurfaceNormal',unreal.MaterialProperty.MP_NORMAL)
    mel.recompile_material(m)
    return m


def load_mesh(path,envelope):
    data=json.loads(Path(path).read_text())
    if data['schema']!='mattekar.authored-static-mesh.v1' or data['spdx_license']!='MIT':
        raise ValueError('Expected authored MIT mesh')
    (x0,x1),(y0,y1),(z0,z1)=envelope
    if not all(x0<x<x1 and y0<y<y1 and z0<=z<z1 for x,y,z in data['vertices']):
        raise ValueError('Mesh exceeds reviewed envelope')
    return data


def find_shells(world,origin,slots,keep):
    """Every loaded source component carrying exactly these surface slots, filtered by
    keep(low, extent) where low is the bounds bottom relative to the component origin."""
    found=[]
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        for c in actor.get_components_by_class(unreal.StaticMeshComponent):
            if not c.static_mesh: continue
            names=sorted(str(n) for n in c.get_material_slot_names())
            if names!=sorted(slots): continue
            center,extent,radius=unreal.SystemLibrary.get_component_bounds(c)
            low=center.z-extent.z-c.get_world_location().z
            if keep(low,extent): found.append(c)
    return found


def rendition_subsystem():
    return next(r for r in unreal.ObjectIterator(unreal.MattekarRenditionSubsystem)
                if 'GameInstance_' in r.get_path_name())


def remastered(rendition):
    return any(f.family==unreal.MattekarRenditionFamily.WORLD_ART and
               f.effective==unreal.MattekarRenditionChoiceV1.REMASTERED
               for f in rendition.get_status_snapshot().families)


def audition(world,originals,data,mat,tag,state_name):
    """Place the authored mesh at each source transform; hide the sources while
    Remastered; follow origin rebases. Each copy mirrors its own source's live custom
    primitive data, so one copy per source."""
    mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*v) for v in data['vertices']],
        [i for t in data['triangles'] for i in t],
        [unreal.LinearColor(*v) for v in data['colors']],
        [unreal.Vector2D(*v) for v in data['uvs']],mat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:raise RuntimeError('Could not build authored mesh')
    state=dict(originals=list(originals),visible=[c.is_visible() for c in originals],clones=[],mesh=mesh,material=mat,tick=None)
    setattr(unreal,state_name,state)
    for c in originals:
        clone=unreal.AcHoltburgPreviewLibrary.create_grass_preview(world,mesh,[c.get_world_transform()],False)
        if not clone:
            restore_state(state_name);raise RuntimeError('Could not instance authored mesh')
        clone.get_owner().tags=[tag]
        state['clones'].append(clone)
        assert clone.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION
    rendition=rendition_subsystem()
    def tick(_delta):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=world or not all(valid(c) for c in state['originals']):
            restore_state(state_name);return
        enabled=remastered(rendition)
        for c,was in zip(state['originals'],state['visible']): c.set_visibility(False if enabled else was)
        for c,clone in zip(originals,state['clones']):
            clone.set_visibility(enabled)
            unreal.AcHoltburgPreviewLibrary.copy_custom_primitive_data(c,clone)
            target=c.get_world_transform()
            current=clone.get_instance_transform(0,True)
            if (current.translation-target.translation).length()>.01:
                clone.update_instance_transform(0,target,True,True,True)
    state['tick']=unreal.register_slate_post_tick_callback(tick)
    tick(0)
    return state


def restore_state(state_name):
    state=getattr(unreal,state_name,None)
    if not state:return
    if state['tick'] is not None:unreal.unregister_slate_post_tick_callback(state['tick'])
    # Earlier sessions of this tool stored one clone and one original under singular keys.
    for clone in state.get('clones',[state.get('clone')]):
        if valid(clone):clone.get_owner().destroy_actor()
    originals=state.get('originals',[state.get('original')])
    visibles=state.get('visible',[True])
    if not isinstance(visibles,list): visibles=[visibles]
    for c,was in zip(originals,visibles):
        if valid(c):c.set_visibility(was)
    setattr(unreal,state_name,None)


def restore(): restore_state('_holtburg_pedestal_study')


def preview(directory,surface='surface.hlsl'):
    restore()
    directory=Path(directory).resolve()
    if 'reference' in {p.lower() for p in directory.parts}:raise ValueError('Authored sources only')
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start PIE first')
    origin=unreal.GameplayStatics.get_world_origin_location(world)
    originals=find_shells(world,origin,PLINTH_SLOTS,lambda low,extent: low>-5 and extent.z>300)
    if not originals:raise RuntimeError('No loaded plinth shells')
    data=load_mesh(directory.parents[2]/'exports/holtburg-pedestal-study/pedestal.mesh.json',ENVELOPE)
    m=material((directory/surface).read_text(encoding='ascii'))
    audition(world,originals,data,m,'HoltburgPedestalAudition','_holtburg_pedestal_study')
    print('PEDESTAL_STUDY',len(data['triangles']),'triangles at',len(originals),'placements; source transform, collision and doorway retained')


if __name__=='__main__':
    if sys.argv[1]=='restore':restore()
    else:preview(sys.argv[1],sys.argv[2] if len(sys.argv)>2 else 'surface.hlsl')
