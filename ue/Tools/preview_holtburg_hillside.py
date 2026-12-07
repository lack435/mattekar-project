"""Audition the checked hillside grass layout without replacing foreground plants."""
import json
from pathlib import Path
import unreal
import preview_holtburg_fine_grass as fine

TAG='HoltburgHillsideAudition'


def restore():
    current=fine.world()
    for a in unreal.GameplayStatics.get_all_actors_with_tag(current,TAG):
        a.destroy_actor()
    if getattr(unreal,'_hill_world',None)==current:
        for c in getattr(unreal,'_hill_originals',[]):
            c.set_visibility(True)
    unreal._hill_originals=[]


def preview():
    current=fine.world()
    if getattr(unreal,'_fine_grass_world',None)!=current:
        raise RuntimeError('Apply the fine-grass audition first')
    data=json.loads((Path(unreal.Paths.project_saved_dir())/'HoltburgGrassStudy/hillside-layout.json').read_text())
    origin=unreal.GameplayStatics.get_world_origin_location(current)
    rows=[]
    for r in data['placements']:
        p=r['position']
        tilt=unreal.Rotator(pitch=r['pitch']*360/32768,roll=r['roll']*360/32768).quaternion()
        yaw=unreal.Rotator(yaw=r['yaw']).quaternion()
        rows.append(unreal.Transform(location=unreal.Vector(p[0]-origin.x,p[1]-origin.y,p[2]-origin.z),
                    rotation=(tilt*yaw).rotator(),scale=unreal.Vector(r['scale'],r['scale'],r['scale']*1.6)))
    restore()
    unreal._hill_world=current
    for a in unreal.GameplayStatics.get_all_actors_of_class(current,unreal.Actor):
        if a.tags:
            continue
        for c in a.get_components_by_class(unreal.HierarchicalInstancedStaticMeshComponent):
            if c.static_mesh and c.static_mesh.get_name()=='SM_ForestShortGrass' and c.get_instance_count():
                positions=[c.get_instance_transform(i,True).translation for i in range(c.get_instance_count())]
                if all(3244800<=p.x+origin.x<3264000 and 0<-p.y-origin.y-3456000<13000 for p in positions):
                    unreal._hill_originals.append(c)
    if not unreal._hill_originals:
        raise RuntimeError('No existing Holtburg hillside batches found')
    source=max(unreal._hill_originals,key=lambda c:c.get_instance_count())
    component=unreal.AcHoltburgPreviewLibrary.create_grass_preview(current,unreal._fine_grass_mesh,rows)
    if not component:
        raise RuntimeError('Hillside preview failed')
    component.get_owner().tags=[TAG]
    base=unreal.load_asset('/Game/Mattekar/Rendition/Biome/P2/M_BiomeFoliage')
    material=unreal.MaterialLibrary.create_dynamic_material_instance(current,base)
    material.copy_material_instance_parameters(source.get_material(0))
    material.set_vector_parameter_value('BiomeColorTint',unreal.LinearColor(.53,.63,.36,1))
    component.set_material(0,material)
    count=source.get_editor_property('num_custom_data_floats')
    values=source.get_editor_property('per_instance_sm_custom_data')
    component.set_num_custom_data_floats(count)
    custom=[values[i%len(values)] for i in range(len(rows)*count)] if values else []
    component.set_editor_property('per_instance_sm_custom_data',custom)
    if custom:
        component.set_custom_data_value(0,0,custom[0],True)
    for c in unreal._hill_originals:
        c.set_visibility(False)
    assert component.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION
    fern=unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/ForestFernClump/forest-fern-clump-v2/StaticMeshes/forest-fern-clump-v2')
    fern_rows=[]
    for r in data.get('ferns',[]):
        p=r['position']
        tilt=unreal.Rotator(pitch=r['pitch']*360/32768,roll=r['roll']*360/32768).quaternion()
        yaw=unreal.Rotator(yaw=r['yaw']).quaternion()
        fern_rows.append(unreal.Transform(location=unreal.Vector(p[0]-origin.x,p[1]-origin.y,p[2]-origin.z),
                         rotation=(tilt*yaw).rotator(),scale=unreal.Vector(r['scale'],r['scale'],r['scale'])))
    if fern_rows:
        accent=unreal.AcHoltburgPreviewLibrary.create_grass_preview(current,fern,fern_rows)
        if not accent:
            raise RuntimeError('Hillside fern creation failed')
        accent.get_owner().tags=[TAG]
        fern_material=unreal.MaterialLibrary.create_dynamic_material_instance(current,fern.get_material(0))
        fern_material.set_vector_parameter_value('BiomeColorTint',unreal.LinearColor(.64,.69,.40,1))
        accent.set_material(0,fern_material)
        assert accent.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION
    unreal.log('HOLT_HILLSIDE clumps='+str(len(rows)))
