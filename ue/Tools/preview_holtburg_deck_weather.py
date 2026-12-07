"""Compare and save exterior deck puddles without replacing native bindings."""
import importlib
from pathlib import Path
import sys

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import tavern_deck_weather

ROOT = '/Game/Mattekar/Rendition/Holtburg/Tavern'
STATE = '_tavern_deck_weather'


def restore():
    state = getattr(unreal,STATE,None)
    if not state:
        return
    mat = state['material']
    mel = unreal.MaterialEditingLibrary
    for prop,source in state['roots'].items():
        if not mel.connect_material_property(source,'',prop):
            raise RuntimeError('Cannot restore original deck shading')
    for node in list(mel.get_material_expressions(mat)):
        if node not in state['original_nodes']:
            mel.delete_material_expression(mat,node)
    mel.recompile_material(mat)
    delattr(unreal,STATE)
    print('DECK_WEATHER_RESTORED')


def preview():
    restore()
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE before previewing the deck')
    mat = unreal.load_asset(ROOT+'/M_Exterior_0')
    mel = unreal.MaterialEditingLibrary
    if any(isinstance(n,unreal.MaterialExpressionScalarParameter) and
           str(n.get_editor_property('parameter_name'))=='DeckWeatherEnabled'
           for n in mel.get_material_expressions(mat)):
        raise RuntimeError('Deck weather is already composed')
    mp = unreal.MaterialProperty
    roots = {p:mel.get_material_property_input_node(mat,p) for p in
             (mp.MP_BASE_COLOR,mp.MP_ROUGHNESS,mp.MP_SPECULAR,mp.MP_NORMAL)}
    state = dict(material=mat,roots=roots,original_nodes=list(mel.get_material_expressions(mat)))
    setattr(unreal,STATE,state)
    try:
        # Keep the existing material identity so native presentation ownership
        # and World Art restoration keep working throughout the comparison.
        importlib.reload(tavern_deck_weather).compose(mat)
        mel.recompile_material(mat)
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
        if errors:
            raise RuntimeError('Deck shader failed: '+str(errors))
    except Exception:
        restore()
        raise
    count = 0
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            count += sum(component.get_material(i)==mat for i in range(component.get_num_materials()))
    if not count:
        restore()
        raise RuntimeError('No exterior deck material is loaded')
    print('DECK_WEATHER_READY',count,'native slots')


def compare(wet):
    mat = getattr(unreal,STATE)['material']
    mel = unreal.MaterialEditingLibrary
    for node in mel.get_material_expressions(mat):
        if isinstance(node,unreal.MaterialExpressionScalarParameter) and str(
                node.get_editor_property('parameter_name'))=='DeckWeatherEnabled':
            node.set_editor_property('default_value',1 if wet else 0)
    mel.recompile_material(mat)
    print('DECK_WEATHER_COMPARE','wet' if wet else 'dry')


def save():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before saving deck weather')
    mat = unreal.load_asset(ROOT+'/M_Exterior_0')
    mel = unreal.MaterialEditingLibrary
    if mel.get_material_default_scalar_parameter_value(mat,'DeckWeatherEnabled') != 1:
        raise RuntimeError('Enable and verify deck weather before saving')
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
    if errors or not unreal.EditorAssetLibrary.save_loaded_asset(mat):
        raise RuntimeError('Cannot save deck weather: '+str(errors))
    print('DECK_WEATHER_SAVED',mat.get_path_name())


def refresh():
    mat = unreal.load_asset(ROOT+'/M_Exterior_0')
    importlib.reload(tavern_deck_weather).refresh_mask(mat)
    unreal.MaterialEditingLibrary.recompile_material(mat)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
    if errors:
        raise RuntimeError('Deck shader failed: '+str(errors))
    print('DECK_WEATHER_REFRESHED')


if __name__ == '__main__':
    action = sys.argv[1] if len(sys.argv)>1 else 'preview'
    if action == 'restore':
        restore()
    elif action in ('wet','dry'):
        compare(action=='wet')
    elif action == 'preview':
        preview()
    elif action == 'save':
        save()
    elif action == 'refresh':
        refresh()
    else:
        raise ValueError('Unknown action: '+action)
