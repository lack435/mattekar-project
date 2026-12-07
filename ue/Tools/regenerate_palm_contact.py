"""Refresh shared contact springs and the saved white-barked palm material only."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from biome_motion_material import build_biome_motion_mf
from material_graph_edit import batch,require_no_play_session
from regenerate_biome_motion import links_preserved,set_constant_pin,verify_caller


def build():
    require_no_play_session('Refreshing palm contact springs')
    editing=unreal.MaterialEditingLibrary
    grass=unreal.load_asset('/Game/Mattekar/Rendition/Biome/P2/M_BiomeFoliage')
    before=verify_caller(grass)
    build_biome_motion_mf(unreal.AssetToolsHelpers.get_asset_tools(),
        '/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather')
    if not links_preserved(before,verify_caller(grass)):
        raise RuntimeError('Contact migration changed existing grass connections')
    palm=unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/BeachPalm/M_BeachPalm')
    if not palm:raise RuntimeError('Missing permanent white-barked palm material')
    calls=[]
    for node in editing.get_material_expressions(palm):
        if not isinstance(node,unreal.MaterialExpressionMaterialFunctionCall):continue
        function=node.get_editor_property('material_function')
        if not function or function.get_name()!='MF_AcBiomeMotion':continue
        names=list(editing.get_material_expression_input_names(node))
        inputs=list(editing.get_inputs_for_material_expression(palm,node))
        if 'ContactResponse' not in names:raise RuntimeError('Shared motion contact pin is missing')
        frequency=inputs[names.index('SpringHz')]
        if not isinstance(frequency,unreal.MaterialExpressionConstant):
            raise RuntimeError('Palm spring frequency is not an authored constant')
        hz=frequency.get_editor_property('r')
        if min(abs(hz-.6),abs(hz-.18))>.001:raise RuntimeError('Unexpected palm spring frequency')
        calls.append((node,names,inputs,1 if hz>.3 else -1))
    if len(calls)!=2 or {entry[3] for entry in calls}!={-1,1}:
        raise RuntimeError('Expected separate palm crown and trunk springs')
    with batch(palm):
        for node,names,inputs,response in calls:
            set_constant_pin(palm,node,names,inputs,'ContactResponse',response)
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(palm)
    if errors:raise RuntimeError('Palm contact shader failed: '+str(errors))
    if not unreal.EditorAssetLibrary.save_loaded_asset(palm,only_if_is_dirty=False):
        raise RuntimeError('Cannot save palm contact correction')
    print('PALM_CONTACT_PASS: grass links retained; crown springs; trunk wind only')


if __name__=='__main__':build()
