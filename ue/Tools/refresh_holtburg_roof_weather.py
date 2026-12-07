"""Rebuild only saved roof materials, with a reversible live rain comparison."""
import importlib
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_tavern_source import validate as tavern_source
from holtburg_grocer_source import validate as grocer_source
import preview_holtburg_tavern_patch

ROOT = '/Game/Mattekar/Rendition/Holtburg'
STATE = '_authored_roof_weather'


def candidates():
    import surface_weather_graph
    import authored_roof_weather
    importlib.reload(surface_weather_graph)
    importlib.reload(authored_roof_weather)
    builder = importlib.reload(preview_holtburg_tavern_patch).material
    result = {}
    for folder,name,family,texture,shader in (
            ('Tavern','M_Roof','floor','T_Roof_',tavern_source()/'roof/roof.hlsl'),
            ('Grocer','M_Thatch','thatch','T_Thatch_',grocer_source()/'bundles.hlsl')):
        maps = {channel:unreal.load_asset(f'{ROOT}/{folder}/{texture}{channel}')
                for channel in ('base','normal')}
        if not all(maps.values()):
            raise RuntimeError('Missing roof textures: '+folder)
        mat = builder({family:maps},shader,0,roof_weather=True)
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
        if errors:
            raise RuntimeError('Roof shader failed: '+str(errors))
        result[f'{ROOT}/{folder}/{name}'] = mat
    return result


def restore():
    state = getattr(unreal,STATE,None)
    if not state:
        return
    for component,slot,original,replacement in state['bindings']:
        if unreal.SystemLibrary.is_valid(component) and component.get_material(slot) == replacement:
            component.set_material(slot,original)
    delattr(unreal,STATE)
    print('ROOF_WEATHER_RESTORED')


def preview():
    restore()
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE for the roof comparison')
    materials = candidates()
    mids = {path:unreal.MaterialLibrary.create_dynamic_material_instance(world,mat)
            for path,mat in materials.items()}
    bindings = []
    setattr(unreal,STATE,dict(materials=materials,mids=mids,bindings=bindings))
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            for slot in range(component.get_num_materials()):
                original = component.get_material(slot)
                path = original.get_path_name().split('.')[0] if original else ''
                if path in mids:
                    replacement = mids[path]
                    bindings.append((component,slot,original,replacement))
                    component.set_material(slot,replacement)
    if not bindings:
        restore()
        raise RuntimeError('No saved authored roofs are loaded')
    print('ROOF_WEATHER_PREVIEW',len(bindings),'roof components')


def compare(wet):
    from authored_roof_weather import ACCEPTED_RESPONSE
    state = getattr(unreal,STATE,None)
    if not state:
        raise RuntimeError('Start the roof preview first')
    for mid in state['mids'].values():
        mid.set_scalar_parameter_value('SurfaceResponseStrength',
            ACCEPTED_RESPONSE['SurfaceResponseStrength'] if wet else 0)
    print('ROOF_WEATHER_COMPARE','rain' if wet else 'dry')


def save():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before saving roof materials')
    state = getattr(unreal,STATE,None)
    materials = state['materials'] if state else candidates()
    for path,mat in materials.items():
        saved = unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(mat,path)
        if not saved:
            raise RuntimeError('Cannot promote roof material: '+path)
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(saved)
        if errors or not unreal.EditorAssetLibrary.save_loaded_asset(saved):
            raise RuntimeError('Cannot save roof material: '+path+' '+str(errors))
        print('ROOF_WEATHER_SAVED',path)


if __name__ == '__main__':
    action = sys.argv[1] if len(sys.argv)>1 else 'save'
    if action == 'preview':
        preview()
    elif action == 'restore':
        restore()
    elif action in ('dry','wet'):
        compare(action == 'wet')
    elif action == 'save':
        save()
    else:
        raise ValueError('Unknown roof weather action: '+action)
