"""Session-only comparison on loaded ochre-fir scenery; run in PIE.

Source placements and transforms stay intact. Restart PIE to restore the catalog
baseline. Existing coverage parameters are copied at swap time; wind and wetness
continue through the shared collection. This is an open-forest visual preview,
not a test of streaming or changes to per-component shelter coverage.
"""
import unreal

world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
if world is None:
    raise RuntimeError('Start PIE before previewing the weathered fir')
root = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner'
name = globals().get('PREVIEW_ASSET', 'temperate-weathered-ochre-fir')
source_name = globals().get('PREVIEW_SOURCE', 'temperate-ochre-fir')
material_name = globals().get('PREVIEW_MATERIAL', 'M_WeatheredOchreFir')
mesh = unreal.load_asset(root+'/'+name+'/StaticMeshes/'+name)
material = unreal.load_asset(root+'/'+material_name)
if not isinstance(mesh, unreal.StaticMesh) or material is None:
    raise RuntimeError('Import the weathered ochre-fir candidate first')
components = instances = 0
for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
    for component in actor.get_components_by_class(unreal.InstancedStaticMeshComponent):
        if component.static_mesh is None or component.static_mesh.get_name() not in (
                source_name, name):
            continue
        previous = component.get_material(0)
        mobility = component.mobility
        component.set_mobility(unreal.ComponentMobility.MOVABLE)
        try:
            component.set_static_mesh(mesh)
            assert component.static_mesh == mesh
        finally:
            component.set_mobility(mobility)
        mid = component.create_dynamic_material_instance(0, material)
        if previous is not None:
            mid.copy_material_instance_parameters(previous)
        for slot in range(component.get_num_materials()):
            component.set_material(slot, mid)
        components += 1
        instances += component.get_instance_count()
if not components:
    raise RuntimeError('No loaded ochre-fir scenery found')
unreal.log('WEATHERED_PREVIEW components='+str(components)+' instances='+str(instances))
