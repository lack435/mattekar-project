"""Audition an authored fine-grass payload over the production Holtburg layout.

Call preview(path_to_authored_mesh_json, optional_layout_json) in PIE. No saved
assets or runtime bindings change. restore() removes the audition; ending PIE
also discards it. Layouts come from tools.biome.holtburg_grass_study.
"""
import json
from pathlib import Path

import unreal
from tools.biome.holtburg_common import noise, smooth

TAG = 'HoltburgFineGrassAudition'
GRASSES = {'SM_ForestSpreadingGrass', 'SM_ForestDenseGrass'}
SPECIES = {'SM_ForestSpreadingGrass': 'species/short-grass-spreading',
           'SM_ForestDenseGrass': 'species/short-grass-dense',
           'SM_HoltburgDryGrass': 'species/holtburg-dry-grass',
           'SM_HoltburgCreepingWeed': 'species/holtburg-creeping-weed'}


def world():
    result = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not result:
        raise RuntimeError('Start PIE before auditioning fine grass')
    return result


def restore():
    current = world()
    for actor in unreal.GameplayStatics.get_all_actors_with_tag(current, TAG):
        actor.destroy_actor()
    if getattr(unreal, '_fine_grass_world', None) == current:
        for component in getattr(unreal, '_fine_grass_originals', []):
            component.set_visibility(True)
    unreal._fine_grass_originals = []


def preview(payload_path, layout_path=None):
    current = world()
    path = Path(payload_path).resolve()
    if 'reference' in {p.lower() for p in path.parts}:
        raise ValueError('Only an authored mesh payload may enter the audition')
    data = json.loads(path.read_text())
    layout = json.loads(Path(layout_path).read_text())['placements'] if layout_path else None
    if layout is not None and not layout:
        raise ValueError('The audition layout is empty')
    origin = unreal.GameplayStatics.get_world_origin_location(current)
    if data.get('schema') != 'mattekar.authored-static-mesh.v1' or data.get('spdx_license') != 'MIT':
        raise ValueError('Expected an authored MIT mesh payload')
    # Include the audition's taller blades in the existing full-sphere clearance.
    if any(x*x+y*y+(z*3.25)**2 > 1.1**2 for x, y, z in data['vertices']):
        raise ValueError('The taller fine-grass mesh exceeds the baked clearance')
    base = unreal.load_asset('/Game/Mattekar/Rendition/Biome/P2/M_BiomeFoliage')
    mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(x*100, -y*100, z*100) for x, y, z in data['vertices']],
        [i for triangle in data['triangles'] for i in triangle],
        [unreal.LinearColor(*row) for row in data['colors']],
        [unreal.Vector2D(*row) for row in data['uvs']], base, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:
        raise RuntimeError('Could not build the fine-grass preview mesh')
    restore()
    unreal._fine_grass_world = current
    unreal._fine_grass_mesh = mesh
    counts = {}
    for actor in unreal.GameplayStatics.get_all_actors_of_class(current, unreal.Actor):
        if actor.tags:
            continue
        for original in actor.get_components_by_class(unreal.HierarchicalInstancedStaticMeshComponent):
            old_mesh = original.get_editor_property('static_mesh')
            name = old_mesh.get_name() if old_mesh else ''
            if name not in SPECIES or (not layout and name == 'SM_HoltburgCreepingWeed'):
                continue
            is_grass = name in GRASSES
            rows = []
            source_rows = [r for r in layout if r['species'] == SPECIES[name]] if layout else None
            for index in range(len(source_rows) if source_rows is not None else original.get_instance_count()):
                old = original.get_instance_transform(index, True) if source_rows is None else None
                if source_rows is not None:
                    row = source_rows[index]
                    p = row['position']
                    tilt = unreal.Rotator(pitch=row['pitch']*360/32768,
                                          roll=row['roll']*360/32768).quaternion()
                    yaw = unreal.Rotator(yaw=row['yaw']).quaternion()
                    old = unreal.Transform(
                        location=unreal.Vector(p[0]-origin.x,p[1]-origin.y,p[2]-origin.z),
                        rotation=(tilt*yaw).rotator(),
                        scale=unreal.Vector(row['scale'],row['scale'],
                                            row['scale']*(.55 if name == 'SM_HoltburgDryGrass' else 1)))
                height = .4 if name == 'SM_HoltburgDryGrass' else .65
                if is_grass:
                    x = old.translation.x+origin.x-3244800
                    y = -old.translation.y-origin.y-3456000
                    # Metre-scale growth patches with smaller individual variation.
                    growth = .7*noise(x/230+31,y/230+17)+.3*noise(x/73,y/73+53)
                    height = (.7+2.1*smooth(.36,.64,growth))*(.85+.3*noise(x/19+11,y/19))
                rows.append(unreal.Transform(
                    location=old.translation+unreal.Vector(0, 0, 2.5 if is_grass else 0),
                    rotation=old.rotation.rotator(),
                    scale=old.scale3d*unreal.Vector(1, 1, height)))
            clone = unreal.AcHoltburgPreviewLibrary.create_grass_preview(
                current, mesh if is_grass else old_mesh, rows)
            if not clone:
                raise RuntimeError('Could not create fine-cover preview instances')
            clone.get_owner().tags = [TAG]
            # A dynamic instance cannot be another dynamic instance's parent.
            material = unreal.MaterialLibrary.create_dynamic_material_instance(current, base)
            material.copy_material_instance_parameters(original.get_material(0))
            if is_grass or name == 'SM_HoltburgDryGrass':
                tint = (.71, .76, .46) if is_grass else (1.55, 1.30, .82)
                material.set_vector_parameter_value('BiomeColorTint', unreal.LinearColor(*tint, 1))
            clone.set_material(0, material)
            custom_count = original.get_editor_property('num_custom_data_floats')
            custom = original.get_editor_property('per_instance_sm_custom_data')
            if source_rows is not None and custom:
                custom = [custom[i % len(custom)] for i in range(len(rows)*custom_count)]
            clone.set_num_custom_data_floats(custom_count)
            clone.set_editor_property('per_instance_sm_custom_data', custom)
            if custom:
                clone.set_custom_data_value(0, 0, custom[0], True)
            original.set_visibility(False)
            unreal._fine_grass_originals.append(original)
            counts[name] = len(rows)
            assert clone.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION
    unreal.log('HOLT_FINE_GRASS collisionless=1 counts='+str(counts))
