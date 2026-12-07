"""Add collisionless authored low scrub to the checked hillside audition."""
import json
from pathlib import Path
import unreal
import preview_holtburg_fine_grass as fine
import preview_holtburg_hillside as hill

TAG='HoltburgScrubAudition'


def preview(payload_path):
    current=fine.world()
    if getattr(unreal,'_hill_world',None)!=current:
        raise RuntimeError('Apply the hillside audition first')
    path=Path(payload_path).resolve()
    if 'reference' in {p.lower() for p in path.parts}:
        raise ValueError('Only authored payloads may enter the audition')
    data=json.loads(path.read_text())
    if data.get('schema')!='mattekar.authored-static-mesh.v1' or data.get('spdx_license')!='MIT':
        raise ValueError('Expected an authored MIT mesh')
    if any(x*x+y*y+z*z>1.3**2 for x,y,z in data['vertices']):
        raise ValueError('Scrub exceeds the checked placement envelope')
    if max(z for x,y,z in data['vertices'])>.75:
        raise ValueError('The scrub audition must remain low')
    base=unreal.load_asset('/Game/Mattekar/Rendition/Biome/P2/M_BiomeFoliage')
    mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(x*100,-y*100,z*100) for x,y,z in data['vertices']],
        [i for triangle in data['triangles'] for i in triangle],
        [unreal.LinearColor(*row) for row in data['colors']],
        [unreal.Vector2D(*row) for row in data['uvs']],base, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:
        raise RuntimeError('Scrub mesh build failed')
    layout=json.loads((Path(unreal.Paths.project_saved_dir())/'HoltburgGrassStudy/hillside-layout.json').read_text())
    origin=unreal.GameplayStatics.get_world_origin_location(current)
    rows=[]
    for r in layout['scrub']:
        p=r['position']
        tilt=unreal.Rotator(pitch=r['pitch']*360/32768,roll=r['roll']*360/32768).quaternion()
        yaw=unreal.Rotator(yaw=r['yaw']).quaternion()
        rows.append(unreal.Transform(location=unreal.Vector(p[0]-origin.x,p[1]-origin.y,p[2]-origin.z),
                    rotation=(tilt*yaw).rotator(),scale=unreal.Vector(r['scale'],r['scale'],r['scale'])))
    if not rows:
        raise RuntimeError('No checked scrub placements')
    for a in unreal.GameplayStatics.get_all_actors_with_tag(current,TAG):
        a.destroy_actor()
    component=unreal.AcHoltburgPreviewLibrary.create_grass_preview(current,mesh,rows)
    if not component:
        raise RuntimeError('Scrub placement failed')
    component.get_owner().tags=[hill.TAG,TAG]
    material=unreal.MaterialLibrary.create_dynamic_material_instance(current,base)
    material.copy_material_instance_parameters(unreal._hill_originals[0].get_material(0))
    material.set_vector_parameter_value('BiomeColorTint',unreal.LinearColor(.72,.78,.55,1))
    for name,value in [('BiomeShortGrass',0),('BiomeRooted',1),('BiomeRootHeightCm',15),('BiomeMaximumOffsetCm',4)]:
        material.set_scalar_parameter_value(name,value)
    component.set_material(0,material)
    source=unreal._hill_originals[0]
    count=source.get_editor_property('num_custom_data_floats')
    values=source.get_editor_property('per_instance_sm_custom_data')
    component.set_num_custom_data_floats(count)
    custom=[values[i%len(values)] for i in range(len(rows)*count)] if values else []
    component.set_editor_property('per_instance_sm_custom_data',custom)
    if custom:
        component.set_custom_data_value(0,0,custom[0],True)
    assert component.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION
    unreal.log('HOLT_SCRUB collisionless clumps='+str(len(rows)))
