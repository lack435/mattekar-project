"""Verify saved Beach Palm Form A + Form B LODs, 2-slot SurfaceResponse tiers, and native placement routing."""
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[1]))
from tools.world_art.beach_palm_catalog import ASSET_ROOT, FORMS, IDENTITIES, MESH_PATH, MESH_PATH_B, validate_source
from art_preview_session import TAG, source_tag


def saved():
    data = validate_source()
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    bark_path = ASSET_ROOT + '/M_BeachPalmBark.M_BeachPalmBark'
    frond_path = ASSET_ROOT + '/M_BeachPalmFronds.M_BeachPalmFronds'

    for stem, mesh_path, _ in FORMS:
        form = data['forms'][stem]
        mesh = unreal.load_asset(mesh_path)
        if not mesh or mesh.get_num_lods() != 5:
            raise RuntimeError(f'Missing saved 5-LOD palm mesh: {mesh_path}')
        counts = [mesh.get_num_triangles(lv) for lv in range(5)]
        expected = [lod['triangles'] for lod in form['lods']]
        if counts != expected:
            raise RuntimeError(f'{stem} topology mismatch: {counts} != {expected}')
        screens = editor.get_lod_screen_sizes(mesh)
        if len(screens) != 5 or any(abs(a - b) > 0.0001 for a, b in zip(screens, form['screen_sizes'])):
            raise RuntimeError(f'{stem} screen sizes mismatch: {screens}')
        if mesh.get_editor_property('nanite_settings').enabled:
            raise RuntimeError(f'Unexpected Nanite enabled on {stem}')
        if editor.get_simple_collision_count(mesh):
            raise RuntimeError(f'{stem} must not carry simple gameplay collision primitives')
        if mesh.get_editor_property('has_navigation_data'):
            raise RuntimeError(f'{stem} must not carry navigation data (#4807)')
        if mesh.get_editor_property('lod_for_collision') != unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh):
            raise RuntimeError(f'{stem} collision LOD disagrees with AcAuthoredMeshCollision policy')
        for lv in range(5):
            if mesh.get_num_sections(lv) != 2:
                raise RuntimeError(f'{stem} LOD{lv} expected 2 material sections')
        if mesh.get_material(0).get_path_name() != bark_path or mesh.get_material(1).get_path_name() != frond_path:
            raise RuntimeError(f'{stem} material bindings changed')
        print('PALM_SAVED_FORM_OK', stem, counts, screens)

    import surface_shader_variants as tiers
    for master in (ASSET_ROOT + '/M_BeachPalmBark', ASSET_ROOT + '/M_BeachPalmFronds'):
        for path in [master] + [tiers.authored_variant_path(master, tier) for tier in tiers.TIERS]:
            material = unreal.load_asset(path)
            if not material:
                raise RuntimeError('Missing saved palm surface tier ' + path)
            errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
            if errors:
                raise RuntimeError('Palm shader error ' + str(errors))
    print('PALM_SAVED_PASS Form A + Form B verified; 2 materials; native collision; all SurfaceResponse tiers valid')


def live():
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE before checking permanent palms')
    tags = {source_tag(identity) for identity in IDENTITIES}
    allowed = {MESH_PATH, MESH_PATH_B}
    seen_meshes = set()
    components = instances = 0
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
        if TAG in [str(tag) for tag in actor.tags]:
            raise RuntimeError('Temporary art preview remains active')
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if not tags.intersection(str(tag) for tag in component.component_tags):
                continue
            mpath = component.static_mesh.get_path_name() if component.static_mesh else ''
            if mpath not in allowed:
                raise RuntimeError(f'Native palm selected unexpected mesh: {mpath}')
            seen_meshes.add(mpath)
            if component.get_editor_property('forced_lod_model') != 0:
                raise RuntimeError('Permanent palm has forced preview LOD')
            count = component.get_instance_count() if isinstance(component, unreal.InstancedStaticMeshComponent) else 1
            components += 1
            instances += count
    if not instances:
        raise RuntimeError('No permanent white-barked palms resident')
    print('PALM_LIVE_PASS', components, 'native components;', instances, 'placements; forms=', sorted(seen_meshes))


if __name__ == '__main__':
    live() if len(sys.argv) > 1 and sys.argv[1] == 'live' else saved()
