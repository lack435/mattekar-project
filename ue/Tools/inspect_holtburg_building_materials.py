"""Inventory loaded Holtburg mesh slots for material auditions, without edits."""
from pathlib import Path
import sys
import unreal
sys.path.insert(0,str(Path(__file__).resolve().parent))
from manifest_io import write_json_atomic


def inspect():
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world: raise RuntimeError('Start PIE first')
    origin=unreal.GameplayStatics.get_world_origin_location(world)
    rows=[]
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if not component.static_mesh: continue
            center,extent,radius=unreal.SystemLibrary.get_component_bounds(component)
            position=[center.x+origin.x,center.y+origin.y,center.z+origin.z]
            # Bounded survey of the common and adjacent hillside, including
            # loaded interiors. This is a survey extent, not a runtime policy.
            if abs(position[0]-3255200)>20000 or abs(position[1]+3470000)>20000: continue
            slots=[]
            for slot in range(component.get_num_materials()):
                material=component.get_material(slot)
                if not material: continue
                names=component.get_material_slot_names()
                entry=dict(slot=slot,slot_name=str(names[slot]),material=material.get_path_name())
                if isinstance(material,unreal.MaterialInstance):
                    for parameter in ('BaseColor','DiffuseTexture','Diffuse'):
                        texture=material.get_texture_parameter_value(parameter)
                        if texture: entry[parameter]=texture.get_path_name()
                slots.append(entry)
            location=component.get_world_location()
            rows.append(dict(component=component.get_path_name(),mesh=component.static_mesh.get_path_name(),
                             location=[location.x+origin.x,location.y+origin.y,location.z+origin.z],
                             tags=[str(t) for t in component.component_tags],position=position,
                             extent=[extent.x,extent.y,extent.z],slots=slots))
    path=Path(unreal.Paths.project_saved_dir())/'holtburg-building-material-inventory.json'
    write_json_atomic(str(path),rows,indent=2,encoding='ascii')
    print('HOLTBURG_MATERIAL_INVENTORY',len(rows),str(path))


if __name__=='__main__': inspect()
