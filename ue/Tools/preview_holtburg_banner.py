"""Local surface audition preserving the source banner mesh and illustration.

Pass authored HLSL or restore. Runtime source textures remain runtime-only;
no authored texture or mesh export is produced from them.
"""
from pathlib import Path
import sys
import unreal
from material_graph_edit import clear_expressions


def valid(obj):
    try:return unreal.SystemLibrary.is_valid(obj)
    except (TypeError,ReferenceError):return False


def restore():
    s=getattr(unreal,'_holtburg_banner',None)
    if not s:return
    if s['tick'] is not None:unreal.unregister_slate_post_tick_callback(s['tick'])
    if valid(s['component']):
        for i,m in enumerate(s['originals']):s['component'].set_material(i,m)
    unreal._holtburg_banner=None


def material(code,texture,kind,origin,asset_path=None):
    m=(unreal.load_asset(asset_path) or unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        asset_path.rsplit('/',1)[1],asset_path.rsplit('/',1)[0],unreal.Material,unreal.MaterialFactoryNew())
       ) if asset_path else unreal.new_object(unreal.Material)
    if asset_path:clear_expressions(m)
    m.set_editor_property('two_sided',True)
    m.set_editor_property('tangent_space_normal',False)
    mel=unreal.MaterialEditingLibrary
    node=mel.create_material_expression(m,unreal.MaterialExpressionCustom)
    node.set_editor_property('code',code)
    node.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    bindings=[('World',unreal.MaterialExpressionWorldPosition),
              ('Normal',unreal.MaterialExpressionVertexNormalWS),
              ('FaceSign',unreal.MaterialExpressionTwoSidedSign),
              ('UV',unreal.MaterialExpressionTextureCoordinate),
              ('Source',unreal.MaterialExpressionTextureObjectParameter),
              ('Kind',unreal.MaterialExpressionScalarParameter),
              ('Origin',unreal.MaterialExpressionVectorParameter)]
    inputs=[]
    for name,_ in bindings:
        item=unreal.CustomInput();item.set_editor_property('input_name',name);inputs.append(item)
    node.set_editor_property('inputs',inputs)
    outputs=[]
    for name,size in [('NormalOut',3),('Roughness',1),('Metallic',1)]:
        item=unreal.CustomOutput();item.set_editor_property('output_name',name)
        item.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3 if size==3 else unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        outputs.append(item)
    node.set_editor_property('additional_outputs',outputs)
    for name,cls in bindings:
        e=mel.create_material_expression(m,cls)
        if name in ('Source','Kind','Origin'):e.set_editor_property('parameter_name',name)
        if name=='Source':e.set_editor_property('texture',texture)
        if name=='Kind':e.set_editor_property('default_value',float(kind))
        if name=='Origin':e.set_editor_property('default_value',unreal.LinearColor(origin.x,origin.y,origin.z,0))
        if not mel.connect_material_expressions(e,'',node,name):raise RuntimeError('Input failed: '+name)
    for pin,prop in [('',unreal.MaterialProperty.MP_BASE_COLOR),('NormalOut',unreal.MaterialProperty.MP_NORMAL),
                     ('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),('Metallic',unreal.MaterialProperty.MP_METALLIC)]:
        mel.connect_material_property(node,pin,prop)
    mel.recompile_material(m)
    return m


def preview(path,artwork=None):
    restore()
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start PIE first')
    origin=unreal.GameplayStatics.get_world_origin_location(world)
    matches=[]
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.StaticMeshActor):
        c=actor.get_component_by_class(unreal.StaticMeshComponent);p=c.get_world_location()
        if abs(p.x+origin.x-3254259.7)<3 and abs(p.y+origin.y+3471603.3)<3:matches.append(c)
    if len(matches)!=1:raise RuntimeError('Expected one common banner')
    c=matches[0]
    originals=[c.get_material(i) for i in range(c.get_num_materials())]
    if len(originals)!=3:raise RuntimeError('Expected three source surfaces')
    code=Path(path).read_text(encoding='ascii')
    painted=unreal.RenderingLibrary.import_file_as_texture2d(world,str(Path(artwork).resolve())) if artwork else None
    if artwork and not painted:raise RuntimeError('Could not load authored banner artwork')
    if painted:
        # PNG import already has the UE orientation; retail runtime uploads flip V.
        code=code.replace('float2(UV.x,1-UV.y)','UV')
    bases=[material(code,painted if painted and i==2 else m.get_texture_parameter_value('BaseColor'),i,c.get_world_location())
           for i,m in enumerate(originals)]
    mids=[unreal.MaterialLibrary.create_dynamic_material_instance(world,m) for m in bases]
    rendition=next(r for r in unreal.ObjectIterator(unreal.MattekarRenditionSubsystem)
                   if 'GameInstance_' in r.get_path_name())
    s=dict(component=c,originals=originals,bases=bases,mids=mids,artwork=painted,tick=None)
    unreal._holtburg_banner=s
    def tick(_delta):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=world or not valid(c):
            restore();return
        enabled=any(f.family==unreal.MattekarRenditionFamily.WORLD_ART and
                    f.effective==unreal.MattekarRenditionChoiceV1.REMASTERED
                    for f in rendition.get_status_snapshot().families)
        p=c.get_world_location()
        for i,m in enumerate(mids):
            m.set_vector_parameter_value('Origin',unreal.LinearColor(p.x,p.y,p.z,0))
            wanted=m if enabled else originals[i]
            if c.get_material(i)!=wanted:c.set_material(i,wanted)
    s['tick']=unreal.register_slate_post_tick_callback(tick)
    tick(0)
    print('BANNER_STUDY original mesh;', 'authored illustration' if painted else 'source illustration')


if __name__=='__main__':
    if sys.argv[1]=='restore':restore()
    else:preview(sys.argv[1],sys.argv[2] if len(sys.argv)>2 else None)
