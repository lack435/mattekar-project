"""Two saved castle finishes, sharing the existing fort weather and palette."""
import unreal
from import_cottage_props import require, promote
from preview_holtburg_tavern_patch import material
from material_graph_edit import quiet, require_no_play_session
from fortification_weather import compose
from fortification_materials import ROOT as SHARED

ROOT = '/Game/Mattekar/Rendition/WorldArt/CastleFortifications/'


def build(source):
    require_no_play_session('Castle finishes')
    editing = unreal.MaterialEditingLibrary
    result = {'fort_' + str(role): require(SHARED + 'M_fort_' + str(role))
              for role in (0, 1, 2, 4, 5, 7)}
    result['banner_cloth'] = require(SHARED + 'M_banner_cloth')
    result['banner_iron'] = result['fort_5']
    for role in (0, 2, 4):
        result['sheltered_' + str(role)] = require(SHARED + 'M_sheltered_' + str(role))
    for role in (8, 9):
        def extend(surface, role=role):
            quiet(surface, 'two_sided', False)
            normal = editing.create_material_expression(surface, unreal.MaterialExpressionVertexNormalWS)
            for node in editing.get_material_expressions(surface):
                if isinstance(node, unreal.MaterialExpressionCustom):
                    pin = unreal.CustomInput()
                    pin.set_editor_property('input_name', 'MeshNormal')
                    quiet(node, 'inputs', [*node.get_editor_property('inputs'), pin])
                    editing.connect_material_expressions(normal, '', node, 'MeshNormal')
            specular = editing.get_material_property_input_node(surface, unreal.MaterialProperty.MP_SPECULAR)
            quiet(specular, 'r', .16 if role == 8 else .5)
            compose(surface, source.parent / 'SharedFortifications')
            for node in editing.get_material_expressions(surface):
                if isinstance(node, unreal.MaterialExpressionCustom) and str(node.get_editor_property('description')).startswith('Porous fort'):
                    code = node.get_editor_property('code')
                    code = code.replace('float floorValue=role<1.5 || role>6.5 ? .42 : (role<2.5 ? .34 : (role<4.5 ? .85 : .30));',
                                        'float floorValue=' + ('.42;' if role == 8 else '.27;'))
                    quiet(node, 'code', code.replace('floor(UV.x+.0001)', str(float(role))))
        # Kind is a compile-time constant, so stone noise is absent from iron.
        surface = material({}, source / 'castle-surface.hlsl', role, model_space=True, extend=extend)
        result['fort_' + str(role)] = promote(surface, ROOT + 'M_fort_' + str(role))
    return result
