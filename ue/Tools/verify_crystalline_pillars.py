"""Live regression for World Art switching on crystalline pillars and obelisks.

With PIE at the volcanic corner, select Classic World Art and run this with
``classic``, then run with ``remastered`` after switching back. At an obelisk
placement, append ``--setup 0x020003C1`` (or the local alias) to either command.
"""
import argparse
import sys
from pathlib import Path

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.world_art.volcanic_pillar_catalog import OBELISK_ALIASES, SETUPS, mesh_path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('rendition', choices=('classic', 'remastered'))
parser.add_argument('--setup', type=lambda value: int(value, 0))
args = parser.parse_args()
expected = args.rendition
obelisks = {setup: size for size, setup in SETUPS.items() if size.startswith('obelisk')}
obelisks.update(dict.fromkeys(OBELISK_ALIASES, 'obelisk'))
if args.setup is not None and args.setup not in obelisks:
    parser.error('--setup must be an obelisk setup')
tag = unreal.Name(f'AcSource_0x{args.setup:08X}') if args.setup is not None else None
volcanic_paths = {mesh_path(size) for size in ('short', 'medium', 'tall')}

world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
game = unreal.GameplayStatics.get_game_instance(world)
owner = next(obj for obj in unreal.ObjectIterator(unreal.MattekarRenditionSubsystem)
             if obj.get_outer() == game)
status = owner.get_status_snapshot()
world_art = next(row for row in status.families
                 if row.family == unreal.MattekarRenditionFamily.WORLD_ART)
choice = (unreal.MattekarRenditionChoiceV1.CLASSIC if expected == 'classic'
          else unreal.MattekarRenditionChoiceV1.REMASTERED)
assert world_art.requested == world_art.effective == choice, world_art
count = 0
paths = set()
for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Actor):
    for component in actor.get_components_by_class(unreal.StaticMeshComponent):
        mesh = component.static_mesh
        if tag is not None:
            if not component.component_has_tag(tag):
                continue
            assert mesh and mesh.get_name() != 'Cube', component
            path = mesh.get_path_name()
            target = mesh_path(obelisks[args.setup])
            assert (path == target) == (expected == 'remastered'), path
        elif not mesh or mesh.get_path_name() not in volcanic_paths:
            continue
        if expected == 'remastered':
            material = component.get_material(0)
            assert material.get_base_material().get_name() == 'M_CrystallinePillar'
            wet_roughness, snow_retention = (.18, .09) if tag is not None else (.10, .12)
            assert abs(material.get_scalar_parameter_value('SurfaceWetRoughnessTarget') - wet_roughness) < .0001
            assert abs(material.get_scalar_parameter_value('SurfaceSnowRetention') - snow_retention) < .0001
        assert component.get_collision_enabled() == unreal.CollisionEnabled.QUERY_ONLY
        assert component.get_collision_response_to_channel(unreal.CollisionChannel.ECC_PAWN) == unreal.CollisionResponseType.ECR_IGNORE
        assert component.get_collision_response_to_channel(unreal.CollisionChannel.ECC_CAMERA) == unreal.CollisionResponseType.ECR_BLOCK
        count += (component.get_instance_count()
                  if isinstance(component, unreal.InstancedStaticMeshComponent) else 1)
        paths.add(mesh.get_path_name())
if tag is not None:
    assert count > 0, f'No streamed components for {tag}'
elif expected == 'classic':
    assert count == 0, count
else:
    assert paths == volcanic_paths, (count, paths)
unreal.log(f'CRYSTALLINE_PILLAR_SWITCH PASS {expected} setup={tag} instances={count}')
