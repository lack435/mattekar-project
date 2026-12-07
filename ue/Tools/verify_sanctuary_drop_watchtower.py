"""Check permanent saved bindings and native-owned drop-entry traversal."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_sanctuary_drop_watchtower import ROOT,validate_source
import dungeon_lod


def saved():
    parts=validate_source()
    for name,part in parts.items():
        mesh=unreal.load_asset(ROOT+'SM_'+name)
        if not mesh or mesh.get_num_lods()!=4:
            raise RuntimeError('Missing saved part/levels: '+name)
        levels=[part['geometry'],*part['lods']]
        if [mesh.get_num_triangles(i) for i in range(4)]!=[len(row['triangles'])//3 for row in levels]:
            raise RuntimeError('Saved topology differs: '+name)
        if any(mesh.get_num_sections(i)!=1 for i in range(4)):
            raise RuntimeError('Unexpected saved section: '+name)
        if mesh.get_material(0)!=unreal.load_asset(part['material']):
            raise RuntimeError('Wrong saved finish: '+name)
        if mesh.get_editor_property('lod_for_collision')!=unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh):
            raise RuntimeError('Camera query level differs: '+name)
        dungeon_lod.check(mesh)
    registry=unreal.AssetRegistryHelpers.get_asset_registry()
    options=unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,include_hard_package_references=True)
    pending=[str(row.package_name) for row in registry.get_assets_by_path(ROOT.rstrip('/'),recursive=True)]
    visited=set()
    while pending:
        path=pending.pop()
        if path in visited:
            continue
        if not path.startswith('/Game/Mattekar/') or not unreal.EditorAssetLibrary.does_asset_exist(path):
            raise RuntimeError('Missing or non-public dependency: '+path)
        visited.add(path)
        asset=unreal.load_asset(path)
        if isinstance(asset,unreal.MaterialInterface):
            errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset)
            if errors:
                raise RuntimeError(str(errors))
        pending.extend(str(p) for p in registry.get_dependencies(path,options) or ()
                       if not str(p).startswith(('/Engine/','/Script/')))
    print('DROP_WATCHTOWER_SAVED_PASS',len(parts),'meshes;',len(visited),'public dependencies')


def live(classic=False):
    from art_preview_session import TAG
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE for live verification')
    components=[]
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('An audition is active')
        components.extend(actor.get_components_by_class(unreal.StaticMeshComponent))
    owners=[c for c in components if c.component_has_tag('AcSource_0x01003131')]
    if len(owners)!=1:
        raise RuntimeError('Expected the unique drop-entry tower')
    exterior=owners[0]
    if not exterior.component_has_tag('CragstoneAuthoredBound') or exterior.is_visible()!=classic:
        raise RuntimeError('Exterior did not hand off to saved art')
    cells=[c for c in components if c.static_mesh and c.component_has_tag('CragstoneAuthoredBound')
           and not any(str(t).startswith('AcSource_') for t in c.component_tags)
           and (c.get_world_location()-exterior.get_world_location()).length()<1]
    if len(cells)!=4:
        raise RuntimeError('Expected four native room owners: '+str(len(cells)))
    for cell in cells:
        if not cell.is_visible() or cell.get_editor_property('hidden_in_game') or cell.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION:
            raise RuntimeError('Native cell visibility/collision lost')
        for slot in range(cell.get_num_materials()):
            finish=cell.get_material(slot)
            authored=bool(finish and finish.get_base_material().get_path_name().startswith('/Game/Mattekar/Rendition/'))
            if authored==classic:
                raise RuntimeError('Native cell finish differs from selected presentation')
    pieces=[c for c in components if c.static_mesh and c.static_mesh.get_path_name().startswith(ROOT)]
    if len(pieces)!=8:
        raise RuntimeError('Incomplete saved assembly: '+str(len(pieces)))
    expected={exterior:1}
    expected.update({c:5 if c.get_local_bounds()[0].z < -1500 else 1 if c.get_local_bounds()[0].z<=0 else 0 for c in cells})
    for owner,count in expected.items():
        children=[c for c in pieces if c.get_attach_parent()==owner]
        if len(children)!=count:
            raise RuntimeError('Saved pieces have the wrong native owner')
        for piece in children:
            if piece.is_visible()==classic or piece.get_editor_property('forced_lod_model')!=0:
                raise RuntimeError('Saved visual hidden or forced to a level')
            if not piece.get_world_transform().is_near_equal(owner.get_world_transform()):
                raise RuntimeError('Saved source fit differs')
            if piece.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN)!=unreal.CollisionResponseType.ECR_IGNORE:
                raise RuntimeError('Added art blocks native traversal')
    print('DROP_WATCHTOWER_LIVE_PASS','Classic' if classic else 'Remastered',len(cells),'native rooms;',len(pieces),'saved meshes; no audition')


if __name__=='__main__':
    live('classic' in sys.argv) if len(sys.argv)>1 else saved()
