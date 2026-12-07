"""Verify saved family assets and live native placement/variation bindings."""
import hashlib
import json
from pathlib import Path
import struct
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
sys.path.insert(0,str(HERE.parents[1]))
from tools.world_art.desert_sandstone_catalog import SOURCE, ASSET_ROOT, mesh_path, validate_source, validate_cluster_grounding
from art_preview_session import TAG

# A mirrored rock renders above its native placement by at most the road-paving rise.
MAX_PRESENTATION_LIFT_CM = 100


def saved():
    payload = validate_source()
    for asset,spec in payload['assets'].items():
        mesh = unreal.load_asset(mesh_path(asset))
        if not mesh or mesh.get_num_lods()!=4:
            raise RuntimeError('Missing saved LOD chain '+asset)
        counts = [mesh.get_num_triangles(level) for level in range(4)]
        if counts!=spec['triangles'] or any(mesh.get_num_sections(level)!=1 for level in range(4)):
            raise RuntimeError('Saved sandstone topology mismatch '+asset)
        if mesh.get_editor_property('nanite_settings').enabled:
            raise RuntimeError('Unexpected Nanite build '+asset)
        if spec['canonical_identity']=='0200068B':
            for level in range(4):
                description = mesh.get_static_mesh_description(level)
                points = [description.get_vertex_position(unreal.VertexID(index))
                          for index in range(description.get_vertex_count())]
                indices = [description.get_vertex_instance_vertex(description.get_triangle_vertex_instance(
                    unreal.TriangleID(index),corner)).id_value
                    for index in range(description.get_triangle_count()) for corner in range(3)]
                ranges = validate_cluster_grounding(dict(
                    vertices=[(p.x,p.y,p.z) for p in points],triangles=indices))
                print('SANDSTONE_CLUSTER_CONTACT',level,ranges)
        for slot in range(len(mesh.get_editor_property('static_materials'))):
            if not mesh.get_material(slot).get_path_name().startswith(ASSET_ROOT+'/M_DesertSandstone'):
                raise RuntimeError('Unexpected saved material '+asset)
    import surface_shader_variants as contract
    master = ASSET_ROOT+'/M_DesertSandstone'
    surfaces = [master]+[contract.authored_variant_path(master,tier) for tier in contract.TIERS]
    for path in surfaces:
        surface = unreal.load_asset(path)
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(surface)
        if errors:
            raise RuntimeError(path+': '+str(errors))
        print('SANDSTONE_SHADER',path,unreal.MaterialEditingLibrary.get_statistics(surface))
    print('SANDSTONE_SAVED_PASS',len(payload['assets']),'meshes, 44 LODs, 5 material shader maps')


def live():
    payload = validate_source()
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE before inspecting permanent placement bindings')
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    routes = {'AcSource_0x'+key:(int(key,16),mesh_path(asset)) for key,asset in payload['routes'].items()}
    records = []
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('Temporary art preview is still active')
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            route = next((routes[str(tag)] for tag in component.component_tags if str(tag) in routes),None)
            if not route:
                continue
            identity,expected_path = route
            if not component.static_mesh or component.static_mesh.get_path_name()!=expected_path:
                raise RuntimeError('Native route did not select saved sandstone '+hex(identity))
            instanced = isinstance(component,unreal.InstancedStaticMeshComponent)
            width = component.get_editor_property('num_custom_data_floats') if instanced else 0
            values = list(component.get_editor_property('per_instance_sm_custom_data')) if instanced else list(unreal.AcHoltburgPreviewLibrary.get_custom_primitive_data(component))
            if instanced and width!=3:
                raise RuntimeError('Sandstone lost native snow channels or its appended seed')
            for index in range(component.get_instance_count() if instanced else 1):
                transform = component.get_instance_transform(index,True) if instanced else component.get_world_transform()
                absolute = [getattr(transform.translation,axis)+getattr(origin,axis) for axis in ('x','y','z')]
                actual = values[index*width+2] if instanced else values[7]
                records.append((identity,absolute,actual))
    # Streamed copies render at their native placement, so their seed hashes their own
    # transform. A mirrored rock may render road-lifted or a float sum away from it, but
    # must carry the seed of the native copy the streamer hides beneath it.
    native,presented = [],[]
    for identity,absolute,actual in records:
        coordinates = tuple(round(value) for value in absolute)
        message = struct.pack('<I3q',identity,*coordinates)
        expected = int.from_bytes(hashlib.blake2s(message,digest_size=4).digest(),'little')&0xffff
        (native if actual==expected else presented).append((identity,absolute,actual,coordinates))
    for identity,absolute,actual,coordinates in presented:
        if not any(identity==other and actual==seed and abs(absolute[0]-at[0])<=1 and
                abs(absolute[1]-at[1])<=1 and -1<=absolute[2]-at[2]<=MAX_PRESENTATION_LIFT_CM
                for other,at,seed,_ in native):
            raise RuntimeError(f'Placement seed mismatch {identity:08X} {coordinates}: {actual} '
                'matches neither its transform nor a native copy beneath it')
    placements,identities = {},{}
    for identity,_,actual,coordinates in native:
        key = str(identity)+':'+','.join(str(value) for value in coordinates)
        # The streamer hides a static copy while its mirrored object is authoritative.
        if key in placements:
            continue
        placements[key] = actual
        identities[f'{identity:08X}'] = identities.get(f'{identity:08X}',0)+1
    if not placements:
        raise RuntimeError('No resident family placements to verify')
    old_path = Path(unreal.Paths.project_saved_dir())/'ArtPreview/desert-sandstone-seeds.json'
    previous = json.loads(old_path.read_bytes()) if old_path.is_file() else {}
    common = placements.keys()&previous.keys()
    if any(placements[key]!=previous[key] for key in common):
        raise RuntimeError('Permanent promotion rerolled an accepted placement')
    print('SANDSTONE_LIVE_PASS',json.dumps(dict(placements=len(placements),identities=identities,
        distinct_seeds=len(set(placements.values())),presented_copies=len(presented),
        accepted_seeds_preserved=len(common))))


if __name__=='__main__':
    live() if len(sys.argv)>1 and sys.argv[1]=='live' else saved()
