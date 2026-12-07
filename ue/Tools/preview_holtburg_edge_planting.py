"""Show contact planting in live PIE, using existing promoted biome assets."""
import importlib
from pathlib import Path
import sys
import time
import unreal

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT))
from tools.biome import holtburg_edge_planting as recipe, production_v1 as production
importlib.reload(recipe)
TAG='MattekarHoltburgEdgePlantingPreview'


def admitted(rendition):
    return all(any(f.family==family and f.effective==unreal.MattekarRenditionChoiceV1.REMASTERED
                   for f in rendition.get_status_snapshot().families)
               for family in (unreal.MattekarRenditionFamily.WORLD_ART,
                              unreal.MattekarRenditionFamily.ENVIRONMENT))


def preview():
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world: raise RuntimeError('Start PIE before previewing contact planting')
    rendition=next(r for r in unreal.ObjectIterator(unreal.MattekarRenditionSubsystem)
                   if 'GameInstance_' in r.get_path_name())
    if not admitted(rendition): raise RuntimeError('Contact preview requires Remastered World Art and Environment')
    previous=getattr(unreal,'_holtburg_contact_tick',None)
    if previous is not None: unreal.unregister_slate_post_tick_callback(previous)
    for component,index,transform in getattr(unreal,'_holtburg_pen_originals',[]):
        if unreal.SystemLibrary.is_valid(component):
            component.update_instance_transform(index,transform,True,True,True)
    unreal._holtburg_pen_originals=[]
    for actor in unreal.GameplayStatics.get_all_actors_with_tag(world,TAG): actor.destroy_actor()
    content=ROOT/'ue/Content/AcAssets'
    source=production.read_source(content/'biome_production_source_v1.acbs')
    control=production.read_terrain_control(content/'terrain_control.bin')
    rows=recipe.layout(source,control)
    scenery=production.read_scenery_footprints(content/'biome_scenery_footprints_v1.acbf',required_targets=(recipe.WORD,))
    if recipe.WORD in scenery.failed_words: raise RuntimeError('Contact scenery footprint unavailable')
    rows+=recipe.candle_fringe(source,control,scenery)
    rows+=recipe.pen_grass(source,control,scenery)
    profile=unreal.load_asset('/Game/Mattekar/Rendition/Biome/P2/DA_TemperateRemastered')
    bindings={str(b.get_editor_property('species_key')):b
              for b in profile.get_editor_property('authored_species_bindings')}
    origin=unreal.GameplayStatics.get_world_origin_location(world)
    components=[]
    residents=[c for a in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor)
               for c in a.get_components_by_class(unreal.HierarchicalInstancedStaticMeshComponent)
               if TAG not in a.tags and c.get_instance_count()]
    # Graze the small amount of already-streamed grass inside the pen as well.
    # Cache original transforms so rerunning this transient preview never compounds it.
    grass_mesh=bindings['species/holtburg-fine-grass'].get_editor_property('mesh')
    grazed_transforms=[]
    # One manual scan of loaded fine-grass instances. Keep it out of the tick;
    # the toggle callback below only revisits the small affected pen subset.
    for component in residents:
        if component.static_mesh!=grass_mesh: continue
        for index in range(component.get_instance_count()):
            transform=component.get_instance_transform(index,True)
            pos=transform.translation
            x,y=pos.x+origin.x-0xA9*19200,-pos.y-origin.y-0xB4*19200
            grazed=recipe.pen_grazing(x,y)
            if grazed<=0: continue
            unreal._holtburg_pen_originals.append((component,index,component.get_instance_transform(index,True)))
            scale=transform.scale3d
            transform.scale3d=unreal.Vector(scale.x,scale.y,scale.z*(1-.84*grazed))
            component.update_instance_transform(index,transform,True,True,True)
            grazed_transforms.append((component,index,transform))
    for kind,key in (('grass','species/holtburg-fine-grass'),('dry','species/holtburg-dry-grass'),('weed','species/holtburg-creeping-weed')):
        mesh=bindings[key].get_editor_property('mesh')
        template_component=next((c for c in residents if c.static_mesh==mesh),None)
        if template_component is None: raise RuntimeError('Missing production material source: '+key)
        bounds=mesh.get_bounding_box()
        radius=max(abs(bounds.min.x),abs(bounds.max.x),abs(bounds.min.y),abs(bounds.max.y))*1.414214
        transforms=[]
        for row in rows:
            if row['kind']!=kind: continue
            x,y,z=row['position']
            scale=min(row['radius']/max(radius,1),row['height']/max(bounds.max.z,1))
            height_scale=row['height']/max(bounds.max.z,1) if kind=='grass' else scale
            if row['group']=='pen' and kind=='grass':
                scale=min(row['town_scale'],row['radius']/max(radius,1))
                height_scale=scale*row['town_height_factor']
            transforms.append(unreal.Transform(location=unreal.Vector(x-origin.x,y-origin.y,z-origin.z),
                rotation=unreal.Rotator(pitch=0,yaw=row['yaw'],roll=0),
                scale=unreal.Vector(scale,scale,height_scale)))
        if not transforms: continue
        component=unreal.AcHoltburgPreviewLibrary.create_grass_preview(world,mesh,transforms)
        if not component: raise RuntimeError('Could not create planting batch')
        component.get_owner().tags=[TAG]
        component.set_material(0,template_component.get_material(0))
        count=template_component.get_editor_property('num_custom_data_floats')
        values=template_component.get_editor_property('per_instance_sm_custom_data')
        component.set_num_custom_data_floats(count)
        custom=[values[i%len(values)] for i in range(len(transforms)*count)] if values else []
        component.set_editor_property('per_instance_sm_custom_data',custom)
        if custom: component.set_custom_data_value(0,0,custom[0],True)
        assert component.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION
        components.append(component)
    last=[0.0]
    active=[True]
    original_transforms=list(unreal._holtburg_pen_originals)
    def tick(_delta):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=world:
            unreal.unregister_slate_post_tick_callback(unreal._holtburg_contact_tick)
            unreal._holtburg_contact_tick=None
            return
        if time.monotonic()-last[0]>=.5:
            last[0]=time.monotonic()
            enabled=admitted(rendition)
            for component in components: component.set_visibility(enabled)
            if enabled!=active[0]:
                for component,index,transform in (grazed_transforms if enabled else original_transforms):
                    if unreal.SystemLibrary.is_valid(component) and index<component.get_instance_count():
                        component.update_instance_transform(index,transform,True,True,True)
                active[0]=enabled
    unreal._holtburg_contact_tick=unreal.register_slate_post_tick_callback(tick)
    from collections import Counter
    unreal.log('HOLT_EDGE_PLANTING %s collisionless=1' % dict(Counter(r['group'] for r in rows)))


if __name__=='__main__': preview()
