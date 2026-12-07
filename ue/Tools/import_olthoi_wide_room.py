"""Save the accepted wide-room finishes; fitted native meshes stay in Local."""
import json
from pathlib import Path
import runpy
import unreal

import olthoi_hive_materials as finishes
import olthoi_ramp_materials as ramp
import olthoi_floor_materials as growth
import import_olthoi_sanctuary_finishes as sanctuary
from import_cottage_props import promote
from material_graph_edit import batch, quiet, require_no_play_session

ROOT='/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiWideRoomSpines/'
SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiWideRoomSpines'


def generated_surface(role):
    if role == 'wall':
        contact_wall = finishes.recipe('olthoi-mucus-wet-finish-v3')['wall']
        return runpy.run_path(str(SOURCE/'wall_finish.py'))['create'](finishes.RECIPES, contact_wall)
    builder=finishes.recipe('olthoi-academy-v1')
    def existing(name,*_args):
        suffix='Height' if name in ('substrate','cuticle') else 'Colour'
        result=unreal.load_asset(finishes.ROOT+'Textures/T_'+name.title()+suffix)
        if not result:raise RuntimeError('Missing accepted Olthoi map: '+name)
        return result
    builder['create'].__globals__['import_texture']=existing
    keys={'floor':('floorcolour','floorsurface'),
          'crown':('crowncolour','crownsurface')}[role]
    material=builder['create'](finishes.RECIPES/'olthoi-surface-hierarchy-v1'/(role+'.hlsl'),
                               {key:(None,False) for key in keys})
    return material


def save_flat_crown():
    """Use the generated crown's landblock XY mapping on a retained shell."""
    material = generated_surface('crown')
    edit = unreal.MaterialEditingLibrary
    surface = edit.get_material_property_input_node(material, unreal.MaterialProperty.MP_BASE_COLOR)
    with batch(material) as compiled:
        def node(kind):
            return edit.create_material_expression(material, kind)

        offset = node(unreal.MaterialExpressionSubtract)
        finishes.node_link(edit, node(unreal.MaterialExpressionWorldPosition), offset, 'A')
        finishes.node_link(edit, node(unreal.MaterialExpressionActorPositionWS), offset, 'B')
        origin = node(unreal.MaterialExpressionVectorParameter)
        quiet(origin, 'parameter_name', 'CrownCellOriginCm')
        position = node(unreal.MaterialExpressionAdd)
        finishes.node_link(edit, offset, position, 'A')
        finishes.node_link(edit, origin, position, 'B')
        xy = node(unreal.MaterialExpressionComponentMask)
        quiet(xy, 'r', True)
        quiet(xy, 'g', True)
        finishes.node_link(edit, position, xy, '')
        uv = node(unreal.MaterialExpressionDivide)
        quiet(uv, 'const_b', 450.)  # olthoi_patch_fit.build maps one crown repeat per 450 cm.
        finishes.node_link(edit, xy, uv, 'A')
        finishes.node_link(edit, uv, surface, 'UV')
    if compiled.errors:
        raise RuntimeError('Flat crown projection: ' + str(compiled.errors))
    return promote(material, ROOT + 'M_flat_crown')


def build():
    require_no_play_session('Saving the accepted wide-room finishes')
    for role in ('floor','wall','crown'):
        promote(generated_surface(role),ROOT+'M_'+role)
    save_flat_crown()
    promote(ramp.chitin(),ROOT+'M_chitin')
    promote(ramp.mucus(),ROOT+'M_mucus')
    growth.build()
    sanctuary.build()
    groups=json.loads((finishes.SOURCE/'modules.json').read_text(encoding='ascii'))['groups']
    textures={key:(finishes.SOURCE/'Recipe/exports'/folder/file,False)
              for folder,keys in (('olthoi-worked-floor-v2',('floorcolour','floorsurface')),
                                  ('olthoi-pincer-crown-v1',('crowncolour','crownsurface')),
                                  ('olthoi-wall-relief-v8',('palettev8','surfacev8')))
              for key,file in zip(keys,('colour.png','surface.png'))}
    for name,group in groups.items():
        roles={piece['finish'] for piece in group['pieces']} & {'wall','join','lower'}
        for role in sorted(roles):
            promote(finishes.candidate(name,role,group['frame'],textures),ROOT+'M_'+name+'_'+role)
    print('OLTHOI_WIDE_ROOM_FINISHES_SAVED')


if __name__=='__main__':build()
