"""Check saved leaning-tower assets and its native-cell paving handoff."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import verify_floating_sanctuary_tower as tower


def live(classic=False):
    tower.live(classic,'LeaningTower',0x01001777)
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    components=[component for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor)
                for component in actor.get_components_by_class(unreal.StaticMeshComponent)]
    owners=[component for component in components if component.component_has_tag('AcSource_0x01001777')]
    paving=unreal.load_asset(tower.ROOT+'Hilltop/M_2')
    total=0
    for owner in owners:
        cells=[component for component in components if component.static_mesh
               and component.component_has_tag('CragstoneAuthoredBound')
               and not any(str(tag).startswith('AcSource_') for tag in component.component_tags)
               and (component.get_world_location()-owner.get_world_location()).length()<1]
        if len(cells)!=7:
            raise RuntimeError('Expected seven native floor/cell owners; found '+str(len(cells)))
        for cell in cells:
            if not cell.is_visible() or cell.get_editor_property('hidden_in_game'):
                raise RuntimeError('Floor/cell hidden from camera containment')
            if cell.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION:
                raise RuntimeError('Native floor collision lost')
            for slot in range(cell.get_num_materials()):
                material=cell.get_material(slot)
                if not material or (material.get_base_material()==paving.get_base_material())==classic:
                    raise RuntimeError('Floor/cell finish differs from the selected presentation')
        total+=len(cells)
    print('LEANING_TOWER_LIVE_PASS','Classic' if classic else 'Remastered',total,'visible native floor/cell owners; no audition')


if __name__=='__main__':
    if len(sys.argv)>1:
        live('classic' in sys.argv)
    else:
        tower.saved('LeaningTower')
        print('LEANING_TOWER_SAVED_PASS')
