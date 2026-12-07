"""Run in volcanic High/Ultra PIE to catch invisible local-fog steam setup."""

import unreal

world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
assert world, 'Run in PIE near volcanic lava contacts'
steam = []
for actor in unreal.GameplayStatics.get_all_actors_with_tag(world, 'AcWeatherEffects'):
    steam.extend(actor.get_components_by_class(unreal.LocalFogVolumeComponent))
assert steam, 'No steam vents: use High/Ultra weather near resident lava contacts'
for fog in steam:
    # UE multiplies radial and height coverage; zero height made all steam invisible.
    assert fog.get_editor_property('height_fog_extinction') > 0, 'Height profile suppresses steam'
    assert fog.get_editor_property('height_fog_falloff') > 0, 'Invalid height falloff'
    emissive = fog.get_editor_property('fog_emissive')
    assert emissive.r == emissive.g == emissive.b == 0, 'Diagnostic emission was retained'
assert any(fog.is_visible() and fog.get_editor_property('radial_fog_extinction') > 0
           for fog in steam), 'All vents are hidden or at zero density'
unreal.log('VOLCANIC_STEAM_CHECK_PASS: '+str(len(steam))+' non-emissive steam volumes with nonzero height coverage')
