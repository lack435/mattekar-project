"""Verify the saved tablet and fresh saved-only native identity routing."""
import json
from pathlib import Path
import sys

import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
sys.path.insert(0,str(HERE.parents[1]))
from tools.world_art import sanctuary_tablet_catalog as tablet
from art_preview_session import TAG,source_tag
from material_graph_edit import require_no_play_session
import dungeon_lod
import surface_shader_variants as tiers


def saved():
    require_no_play_session('Verifying saved Sanctuary tablet assets')
    data=tablet.validate_source()
    mesh=unreal.load_asset(tablet.MESH_PATH)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if not mesh or mesh.get_num_lods()!=4:
        raise RuntimeError('Missing saved tablet LOD chain')
    counts=[mesh.get_num_triangles(i) for i in range(4)]
    if counts!=[len(level['triangles'])//3 for level in data['lods']]:
        raise RuntimeError('Saved tablet topology changed')
    if any(mesh.get_num_sections(i)!=1 for i in range(4)) or mesh.get_editor_property('nanite_settings').enabled:
        raise RuntimeError('Tablet needs one section per LOD without Nanite')
    if editor.get_simple_collision_count(mesh) or editor.get_convex_collision_count(mesh):
        raise RuntimeError('Tablet must retain native gameplay collision')
    if mesh.get_editor_property('lod_for_collision')!=unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh):
        raise RuntimeError('Tablet presentation queries use the wrong level')
    master=unreal.load_asset(tablet.MATERIAL_PATH)
    if mesh.get_material(0)!=master:
        raise RuntimeError('Tablet material binding changed')
    expected=(tablet.SOURCE/'stone.hlsl').read_text(encoding='ascii')
    nodes=unreal.MaterialEditingLibrary.get_material_expressions(master)
    if not any(isinstance(n,unreal.MaterialExpressionCustom) and
               n.get_editor_property('code').startswith(expected) for n in nodes):
        raise RuntimeError('Saved tablet shader differs from its accepted source')
    costs={}
    for name,path in [('Master',tablet.MATERIAL_PATH)]+[
            (tier,tiers.authored_variant_path(tablet.MATERIAL_PATH,tier)) for tier in tiers.TIERS]:
        material=unreal.load_asset(path)
        if not material or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material):
            raise RuntimeError('Invalid saved tablet shader: '+path)
        stats=unreal.MaterialEditingLibrary.get_statistics(material)
        costs[name]=dict(pixel=stats.num_pixel_shader_instructions,
                         vertex=stats.num_vertex_shader_instructions,samplers=stats.num_samplers)
    print('SANCTUARY_TABLET_SAVED_PASS',json.dumps(dict(triangles=counts,
          screens=list(editor.get_lod_screen_sizes(mesh)),lod_budget=dungeon_lod.check(mesh),
          collision_lod=mesh.get_editor_property('lod_for_collision'),surface_costs=costs)))


def live():
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start fresh PIE at the tablet before checking saved routing')
    seen=[]
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        if TAG in {str(tag) for tag in actor.tags}:
            raise RuntimeError('Temporary art preview remains active')
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if source_tag(tablet.IDENTITY) not in {str(tag) for tag in component.component_tags}:
                continue
            if not component.static_mesh or component.static_mesh.get_path_name()!=tablet.MESH_PATH:
                raise RuntimeError('Tablet did not select its saved replacement')
            if component.get_editor_property('forced_lod_model')!=0:
                raise RuntimeError('Saved tablet retains a forced preview LOD')
            seen.append(component.get_path_name())
    if not seen:
        raise RuntimeError('Native tablet placement is not resident')
    print('SANCTUARY_TABLET_LIVE_PASS',json.dumps(seen),'saved route; automatic LODs; no preview')


if __name__=='__main__':
    live() if len(sys.argv)>1 and sys.argv[1]=='live' else saved()
