"""Run in PIE at the corner with 'active', or after disabling weather with 'quiet'."""

import sys
import unreal

mode = sys.argv[-1].lower()
if mode not in ('active', 'quiet'):
    raise ValueError('Expected active or quiet')
world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
fogs = []
relief_count = 0
for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
    if 'AcWeatherEffects' in [str(tag) for tag in actor.tags]:
        fogs.extend(actor.get_components_by_class(unreal.LocalFogVolumeComponent))
    if mode == 'active':
        for component in actor.get_components_by_class(unreal.InstancedStaticMeshComponent):
            material = component.get_material(0)
            if material and material.get_base_material().get_name() == 'M_AcVolcanicFractureSurface':
                assert component.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION
                relief_count += component.get_instance_count()
if mode == 'active':
    assert 0 < len(fogs) <= 3, len(fogs)
    assert any(fog.is_visible() for fog in fogs)
    assert relief_count > 0, relief_count
else:
    assert not fogs, len(fogs)
unreal.log(f'VOLCANIC_REFINEMENT PASS {mode} steam={len(fogs)} relief={relief_count}')
