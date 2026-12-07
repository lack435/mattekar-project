"""Overlay authored flowers on a subset of the checked broadleaf audition roots."""
import json
from pathlib import Path

import unreal
import preview_holtburg_fine_grass as fine

TAG = 'HoltburgWhiteFlowersAudition'


def preview(payload_path):
    current = fine.world()
    path = Path(payload_path).resolve()
    if 'reference' in {p.lower() for p in path.parts}:
        raise ValueError('Only authored payloads may enter the audition')
    data = json.loads(path.read_text())
    if data.get('schema') != 'mattekar.authored-static-mesh.v1' or data.get('spdx_license') != 'MIT':
        raise ValueError('Expected an authored MIT mesh')
    if any(x*x+y*y+z*z > .4**2 for x,y,z in data['vertices']):
        raise ValueError('Flowers exceed the broadleaf clearance sphere')
    source = next((c for a in unreal.GameplayStatics.get_all_actors_with_tag(current,fine.TAG)
                   for c in a.get_components_by_class(unreal.HierarchicalInstancedStaticMeshComponent)
                   if c.static_mesh.get_name() == 'SM_HoltburgCreepingWeed'),None)
    if not source:
        raise RuntimeError('Apply the broadleaf layout audition first')
    base = unreal.load_asset('/Game/Mattekar/Rendition/Biome/P2/M_BiomeFoliage')
    mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(x*100,-y*100,z*100) for x,y,z in data['vertices']],
        [i for triangle in data['triangles'] for i in triangle],
        [unreal.LinearColor(*row) for row in data['colors']],
        [unreal.Vector2D(*row) for row in data['uvs']],base, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:
        raise RuntimeError('Flower mesh build failed')
    for actor in unreal.GameplayStatics.get_all_actors_with_tag(current,TAG):
        actor.destroy_actor()
    indices = [i for i in range(source.get_instance_count()) if ((i*2654435761)&65535)<23000]
    rows = [source.get_instance_transform(i,True) for i in indices]
    component = unreal.AcHoltburgPreviewLibrary.create_grass_preview(current,mesh,rows)
    if not component:
        raise RuntimeError('Flower instance creation failed')
    component.get_owner().tags = [fine.TAG,TAG]
    material = unreal.MaterialLibrary.create_dynamic_material_instance(current,base)
    material.copy_material_instance_parameters(source.get_material(0))
    material.set_vector_parameter_value('BiomeColorTint',unreal.LinearColor(1,1,1,1))
    component.set_material(0,material)
    count = source.get_editor_property('num_custom_data_floats')
    custom = source.get_editor_property('per_instance_sm_custom_data')
    component.set_num_custom_data_floats(count)
    values = [custom[i*count+k] for i in indices for k in range(count)]
    component.set_editor_property('per_instance_sm_custom_data',values)
    if values:
        component.set_custom_data_value(0,0,values[0],True)
    assert component.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION
    unreal.log('HOLT_WHITE_FLOWERS clumps='+str(len(rows)))
