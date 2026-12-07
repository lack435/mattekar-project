"""Audition an explicit authored well mesh at its original live transform.

Run with a candidate source directory; restore undoes the preview. The original
client collision and interaction remain authoritative; the added mesh has none.
"""
import json
from pathlib import Path
import sys
import unreal
sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import clear_expressions


def valid(obj):
    try: return unreal.SystemLibrary.is_valid(obj)
    except (TypeError,ReferenceError): return False


def restore():
    state=getattr(unreal,'_holtburg_well_study',None)
    if not state:return
    if state['tick'] is not None:unreal.unregister_slate_post_tick_callback(state['tick'])
    if valid(state['clone']):state['clone'].get_owner().destroy_actor()
    if valid(state['original']):state['original'].set_visibility(state['visible'])
    unreal._holtburg_well_study=None


def material(code,asset_path=None):
    m=(unreal.load_asset(asset_path) or unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        asset_path.rsplit('/',1)[1],asset_path.rsplit('/',1)[0],unreal.Material,unreal.MaterialFactoryNew())
       ) if asset_path else unreal.new_object(unreal.Material)
    if asset_path:clear_expressions(m)
    m.set_editor_property('two_sided',True)
    m.set_editor_property('used_with_instanced_static_meshes',True)
    m.set_editor_property('tangent_space_normal',False)
    mel=unreal.MaterialEditingLibrary
    node=mel.create_material_expression(m,unreal.MaterialExpressionCustom)
    # Shading normal faces the viewer in WORLD space, not a TwoSidedSign multiply: that multiply
    # cancelled UE's own back-face flip on a two-sided master and froze every face to its authored
    # normal, lit correctly only from the room it was authored for (#1425/#1427). Matches the shipped
    # masters (surface_weather_graph.apply_two_sided_normal): Normal * sign(dot(Normal, CameraVectorWS)).
    # The prefix local is ViewN, not W: the authored well shader declares its own `WellSurface W`, and a
    # `float3 W` here shadowed it, so the concatenated Custom node failed to compile for SM6 in a cook
    # (redefinition of 'W'; the editor's cached/preview compile hid it) and the packaged well fell back to
    # the default material (#1446). ViewN does not collide with any authored identifier.
    node.set_editor_property('code','float3 ViewN=normalize(Normal); SurfaceNormal=ViewN*(dot(ViewN,Camera)<0.0?-1.0:1.0); SurfaceRoughness=.88;\n'+code)
    node.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs=[]
    bindings=[('World',unreal.MaterialExpressionWorldPosition,''),
              ('Normal',unreal.MaterialExpressionVertexNormalWS,''),
              ('Camera',unreal.MaterialExpressionCameraVectorWS,''),
              ('Tint',unreal.MaterialExpressionVertexColor,''),
              ('UV',unreal.MaterialExpressionTextureCoordinate,'')]
    for name,cls,pin in bindings:
        item=unreal.CustomInput();item.set_editor_property('input_name',name);inputs.append(item)
    node.set_editor_property('inputs',inputs)
    outputs=[]
    for name,kind in [('SurfaceNormal',unreal.CustomMaterialOutputType.CMOT_FLOAT3),
                      ('SurfaceRoughness',unreal.CustomMaterialOutputType.CMOT_FLOAT1)]:
        item=unreal.CustomOutput();item.set_editor_property('output_name',name)
        item.set_editor_property('output_type',kind);outputs.append(item)
    node.set_editor_property('additional_outputs',outputs)
    for name,cls,pin in bindings:
        source=mel.create_material_expression(m,cls)
        if not mel.connect_material_expressions(source,pin,node,name):
            raise RuntimeError('Material input failed: '+name)
    mel.connect_material_property(node,'',unreal.MaterialProperty.MP_BASE_COLOR)
    mel.connect_material_property(node,'SurfaceRoughness',unreal.MaterialProperty.MP_ROUGHNESS)
    mel.connect_material_property(node,'SurfaceNormal',unreal.MaterialProperty.MP_NORMAL)
    mel.recompile_material(m)
    return m


def preview(directory,surface='surface.hlsl'):
    restore()
    directory=Path(directory).resolve()
    if 'reference' in {p.lower() for p in directory.parts}:raise ValueError('Authored sources only')
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start PIE first')
    origin=unreal.GameplayStatics.get_world_origin_location(world)
    originals=[]
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.StaticMeshActor):
        c=actor.get_component_by_class(unreal.StaticMeshComponent)
        p=c.get_world_location()
        if abs(p.x+origin.x-3253812)<3 and abs(p.y+origin.y+3471780)<3:
            originals.append(c)
    if len(originals)!=1:raise RuntimeError('Expected one loaded common well')
    data=json.loads((directory.parents[2]/'exports/holtburg-well-study/well.mesh.json').read_text())
    if data['schema']!='mattekar.authored-static-mesh.v1' or data['spdx_license']!='MIT':
        raise ValueError('Expected authored MIT mesh')
    if not all(abs(x)<80 and abs(y)<100 and 0<=z<270 for x,y,z in data['vertices']):
        raise ValueError('Well exceeds reviewed envelope')
    m=material((directory/surface).read_text(encoding='ascii'))
    mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*v) for v in data['vertices']],
        [i for t in data['triangles'] for i in t],
        [unreal.LinearColor(*v) for v in data['colors']],
        [unreal.Vector2D(*v) for v in data['uvs']],m, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:raise RuntimeError('Could not build well mesh')
    original=originals[0]
    clone=unreal.AcHoltburgPreviewLibrary.create_grass_preview(world,mesh,[original.get_world_transform()])
    if not clone:raise RuntimeError('Could not instance well')
    clone.get_owner().tags=['HoltburgWellAudition']
    assert clone.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION
    state=dict(original=original,visible=original.is_visible(),clone=clone,mesh=mesh,material=m,tick=None)
    unreal._holtburg_well_study=state
    rendition=next(r for r in unreal.ObjectIterator(unreal.MattekarRenditionSubsystem)
                   if 'GameInstance_' in r.get_path_name())
    def tick(_delta):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=world or not valid(original):
            restore();return
        enabled=any(f.family==unreal.MattekarRenditionFamily.WORLD_ART and
                    f.effective==unreal.MattekarRenditionChoiceV1.REMASTERED
                    for f in rendition.get_status_snapshot().families)
        original.set_visibility(False if enabled else state['visible'])
        clone.set_visibility(enabled)
        target=original.get_world_transform()
        current=clone.get_instance_transform(0,True)
        if (current.translation-target.translation).length()>.01:
            clone.update_instance_transform(0,target,True,True,True)
    state['tick']=unreal.register_slate_post_tick_callback(tick)
    tick(0)
    print('WELL_STUDY',len(data['triangles']),'triangles; source transform retained')


if __name__=='__main__':
    if sys.argv[1]=='restore':restore()
    else:preview(sys.argv[1],sys.argv[2] if len(sys.argv)>2 else 'surface.hlsl')
