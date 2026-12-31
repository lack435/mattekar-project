"""Saved LOD/material delivery and native short/slender palm routing checks."""
from pathlib import Path
import sys
import unreal

HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE));sys.path.insert(0,str(HERE.parents[1]))
from tools.world_art import short_palm_catalog as palms
from art_preview_session import TAG,source_tag


def saved():
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    import surface_shader_variants as tiers
    for family in palms.FAMILIES:
        data=palms.validate_source(family);mesh=unreal.load_asset(palms.mesh_path(family))
        if not mesh or mesh.get_num_lods()!=5:raise RuntimeError('Missing short palm LOD chain')
        counts=[mesh.get_num_triangles(level) for level in range(5)]
        if counts!=[len(g['triangles'])//3 for g in data['lods']]:raise RuntimeError('Short palm topology changed')
        screens=editor.get_lod_screen_sizes(mesh)
        if len(screens)!=5 or any(abs(a-b)>.0001 for a,b in zip(screens,data['screen_sizes'])):
            raise RuntimeError('Short palm LOD thresholds changed')
        if mesh.get_editor_property('nanite_settings').enabled:raise RuntimeError('Unexpected Nanite')
        # AcFoliageCameraCore saves convex trunk hulls for camera traces.
        # Gameplay collision still comes from the native cylinder.
        body=mesh.get_editor_property('body_setup')
        if (editor.get_simple_collision_count(mesh) or not editor.get_convex_collision_count(mesh) or not body
                or body.get_editor_property('collision_trace_flag')!=unreal.CollisionTraceFlag.CTF_USE_SIMPLE_AS_COMPLEX
                or mesh.get_editor_property('has_navigation_data')):
            raise RuntimeError('Expected short palm camera core without primitives or navigation data')
        if any(mesh.get_num_sections(i)!=1 for i in range(5)):raise RuntimeError('Short palm draw sections')
        master=palms.material_path(family)
        if not unreal.load_asset(master).get_editor_property('dithered_lod_transition'):
            raise RuntimeError('Short palm LOD transitions must dither')
        if mesh.get_material(0).get_path_name()!=master+'.'+master.rsplit('/',1)[1]:
            raise RuntimeError('Short palm material binding changed')
        for path in [master]+[tiers.authored_variant_path(master,tier) for tier in tiers.TIERS]:
            material=unreal.load_asset(path)
            if not material:raise RuntimeError('Missing short palm surface tier '+path)
            errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
            if errors:raise RuntimeError('Short palm shader error '+str(errors))
        print('SHORT_PALM_SAVED',family['name'],counts,list(screens))
    print('SHORT_PALM_SAVED_PASS: automatic LODs, one material, native collision, surface tiers')


def live():
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start PIE before checking permanent palms')
    routes={source_tag(int(identity,16)):palms.mesh_path(family) for family in palms.FAMILIES for identity in family['identities']}
    seen={}
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:raise RuntimeError('Temporary art preview still active')
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            tags=set(str(tag) for tag in component.component_tags);matches=tags.intersection(routes)
            if not matches:continue
            paths={routes[tag] for tag in matches}
            if len(paths)!=1 or not component.static_mesh or component.static_mesh.get_path_name() not in paths:
                raise RuntimeError('Native short palm binding '+component.get_path_name()+': '+str(component.static_mesh)+' expected '+str(paths))
            if component.get_editor_property('forced_lod_model')!=0:raise RuntimeError('Forced short palm LOD')
            count=component.get_instance_count() if isinstance(component,unreal.InstancedStaticMeshComponent) else 1
            for tag in matches:seen[tag]=seen.get(tag,0)+count
    if len(seen)<3:raise RuntimeError('Review scene must contain all three short/slender palm identities')
    print('SHORT_PALM_LIVE_PASS',seen,'automatic LODs; no preview')


if __name__=='__main__':live() if len(sys.argv)>1 and sys.argv[1]=='live' else saved()
