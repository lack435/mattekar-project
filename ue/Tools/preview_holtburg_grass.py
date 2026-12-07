"""Create the temporary instanced Holtburg grass audition in PIE; no saved level edits."""

import json
from pathlib import Path
import time

import unreal


def admitted(rendition):
    families = rendition.get_status_snapshot().families
    return all(any(f.family == family and f.effective == unreal.MattekarRenditionChoiceV1.REMASTERED
                   for f in families) for family in (unreal.MattekarRenditionFamily.WORLD_ART,
                                                     unreal.MattekarRenditionFamily.ENVIRONMENT))


def preview():
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE before auditioning the town grass')
    rendition = next(x for x in unreal.ObjectIterator(unreal.MattekarRenditionSubsystem)
                     if 'GameInstance_' in x.get_path_name())
    if not admitted(rendition):
        raise RuntimeError('The study requires Remastered World Art and Environment')
    path = Path(unreal.Paths.project_saved_dir())/'HoltburgGrassStudy/placements.json'
    rows = json.loads(path.read_text())['placements']
    mesh_names = {'species/short-grass-spreading': 'SM_ForestSpreadingGrass',
                  'species/short-grass-dense': 'SM_ForestDenseGrass'}
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    transforms = {key: [] for key in mesh_names}
    for row in rows:
        position = row['position']
        tilt = unreal.Rotator(pitch=row.get('pitch', 0)*360/32768,
                              roll=row.get('roll', 0)*360/32768).quaternion()
        yaw = unreal.Rotator(yaw=row['yaw']).quaternion()
        transforms[row['species']].append(unreal.Transform(
            location=unreal.Vector(position[0]-origin.x, position[1]-origin.y, position[2]-origin.z),
            rotation=(tilt*yaw).rotator(),
            scale=unreal.Vector(row['scale'], row['scale'], row['scale'])))
    previous = getattr(unreal, '_holtburg_grass_tick', None)
    if previous is not None:
        unreal.unregister_slate_post_tick_callback(previous)
        unreal._holtburg_grass_tick = None
    tag = 'HoltburgGrassRecipePreview'
    for actor in unreal.GameplayStatics.get_all_actors_with_tag(world, tag):
        actor.destroy_actor()
    components = []
    for key, mesh_name in mesh_names.items():
        mesh = unreal.load_asset('/Game/Mattekar/Rendition/Biome/P2/'+mesh_name)
        if not mesh:
            raise RuntimeError('Promoted short-grass mesh is missing: '+mesh_name)
        component = unreal.AcHoltburgPreviewLibrary.create_grass_preview(world, mesh, transforms[key])
        if not component:
            raise RuntimeError('Town grass preview creation failed')
        component.get_owner().set_editor_property('tags', [tag])
        material = component.create_dynamic_material_instance(0, mesh.get_material(0))
        material.set_vector_parameter_value('BiomeColorTint', unreal.LinearColor(.45, .41, .22, 1))
        material.set_scalar_parameter_value('BiomeShortGrass', 1)
        components.append(component)
    last = [0.0]

    def tick(_delta):
        current = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
        if current != world:
            unreal.unregister_slate_post_tick_callback(unreal._holtburg_grass_tick)
            unreal._holtburg_grass_tick = None
            return
        if time.monotonic()-last[0] >= .5:
            last[0] = time.monotonic()
            for component in components:
                component.set_visibility(admitted(rendition))

    unreal._holtburg_grass_tick = unreal.register_slate_post_tick_callback(tick)
    unreal.log(f'[holtburg-grass] preview: {sum(c.get_instance_count() for c in components)} collisionless instances')


preview()
