"""Verify the saved floating tower and its permanent live presentation."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_cragstone_structures import ROOT, payload

FOLDER = ROOT+'FloatingTower/'


def saved(family='FloatingTower'):
    folder = ROOT+family+'/'
    parts = payload(family)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name, part in parts.items():
        mesh = unreal.load_asset(folder+'SM_'+name)
        if not mesh or mesh.get_num_lods() != 4:
            raise RuntimeError('Missing saved tower mesh/levels: '+name)
        levels = [part['geometry'], *part['lods']]
        if [mesh.get_num_triangles(i) for i in range(4)] != [len(data['triangles'])//3 for data in levels]:
            raise RuntimeError('Saved topology differs: '+name)
        if any(mesh.get_num_sections(i) != 1 for i in range(4)):
            raise RuntimeError('Unexpected saved sections: '+name)
        if any(abs(a-b) > .0001 for a,b in zip(editor.get_lod_screen_sizes(mesh), (1,.65,.25,.09))):
            raise RuntimeError('Automatic LOD thresholds differ: '+name)
        if mesh.get_material(0) != unreal.load_asset(part['material']):
            raise RuntimeError('Wrong saved finish: '+name)
        if mesh.get_editor_property('lod_for_collision') != unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh):
            raise RuntimeError('Camera query level differs: '+name)
        bounds = mesh.get_bounding_box()
        for actual, choose in ((bounds.min,min),(bounds.max,max)):
            if any(abs(value-choose(p[k] for p in levels[0]['vertices'])) > .1
                   for k,value in enumerate((actual.x,actual.y,actual.z))):
                raise RuntimeError('Saved fit differs: '+name)
        description = mesh.get_static_mesh_description(0)
        actual_uv = [[float('inf')]*2,[-float('inf')]*2]
        for index in range(description.get_vertex_instance_count()):
            value = description.get_vertex_instance_uv(unreal.VertexInstanceID(index),0)
            for axis,number in enumerate((value.x,value.y)):
                actual_uv[0][axis] = min(actual_uv[0][axis],number)
                actual_uv[1][axis] = max(actual_uv[1][axis],number)
        for values,choose in zip(actual_uv,(min,max)):
            if any(abs(value-choose(uv[axis] for uv in levels[0]['uvs'])) > .002
                   for axis,value in enumerate(values)):
                raise RuntimeError('Saved role UVs differ: '+name)
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True, include_hard_package_references=True)
    pending = [str(row.package_name) for row in registry.get_assets_by_path(folder.rstrip('/'),recursive=True)]
    visited = set()
    while pending:
        path = pending.pop()
        if path in visited:
            continue
        if not path.startswith('/Game/Mattekar/') or not unreal.EditorAssetLibrary.does_asset_exist(path):
            raise RuntimeError('Missing or non-public dependency: '+path)
        visited.add(path)
        asset = unreal.load_asset(path)
        if isinstance(asset, unreal.MaterialInterface):
            errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset)
            if errors:
                raise RuntimeError(str(errors))
        pending.extend(str(item) for item in registry.get_dependencies(path,options) or ()
                       if not str(item).startswith(('/Engine/','/Script/')))
    print('FLOATING_TOWER_SAVED_PASS',len(parts),'meshes;',len(visited),'public packages')


def live(classic=False,family='FloatingTower',native_identity=0x01001776):
    folder = ROOT+family+'/'
    from art_preview_session import TAG
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE before checking saved routing')
    owners = []
    pieces = []
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('An audition is still active')
        for source in actor.get_components_by_class(unreal.MeshComponent):
            tags = [str(tag) for tag in source.component_tags]
            identity = next((int(tag[9:],0) for tag in tags if tag.startswith('AcSource_')),None)
            if identity == native_identity:
                if 'CragstoneAuthoredBound' not in tags or source.is_visible() != classic:
                    raise RuntimeError('Native tower has not handed off to its saved bundle')
                if source.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION:
                    raise RuntimeError('Native collision was lost')
                owners.append(source)
            if isinstance(source,unreal.StaticMeshComponent) and source.static_mesh and source.static_mesh.get_path_name().startswith(folder):
                if source.is_visible() == classic or source.get_editor_property('forced_lod_model') != 0:
                    raise RuntimeError('Saved visual hidden or forced to a level')
                if source.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN) != unreal.CollisionResponseType.ECR_IGNORE:
                    raise RuntimeError('Visual blocks native traversal')
                pieces.append(source)
    if not owners:
        raise RuntimeError('No permanent tower is resident')
    for owner in owners:
        children = [piece for piece in pieces if piece.get_attach_parent() == owner]
        if len(children) != 6 or any(not piece.get_world_transform().is_near_equal(owner.get_world_transform()) for piece in children):
            raise RuntimeError('Incomplete or misaligned saved bundle')
    print('FLOATING_TOWER_LIVE_PASS','Classic' if classic else 'Remastered',len(owners),'native towers;',len(pieces),'saved pieces; no audition')


if __name__ == '__main__':
    live('classic' in sys.argv) if len(sys.argv)>1 else saved()
