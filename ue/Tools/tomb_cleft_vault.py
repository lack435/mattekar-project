"""Import the Tomb's cleft stone and hewn timber vault finish."""
import unreal as u

from import_cottage_props import promote
from material_graph_edit import batch, quiet, surface_node
from material_weather_intent import exempt
from tomb_room_materials import DUNGEONS, ROOT, SOURCE, SOURCES


def build(story_arch=False):
    folder = ROOT + 'Fitted/Finishes'
    stone_path = folder + '/T_CleftFieldstone'
    if story_arch and u.EditorAssetLibrary.does_asset_exist(stone_path):
        stone = u.load_asset(stone_path)
    else:
        stone = import_stone(folder)
    wood = u.load_asset(DUNGEONS + SOURCES['Wood'])
    if not stone or not wood:
        raise ValueError('Missing Tomb vault texture')
    material = u.new_object(u.Material)
    edit = u.MaterialEditingLibrary
    with batch(material) as graph:
        quiet(material, 'used_with_instanced_static_meshes', True)
        inputs = {}
        for key, texture in [('Stone', stone), ('Wood', wood)]:
            node = edit.create_material_expression(material, u.MaterialExpressionTextureObject)
            node.set_editor_property('texture', texture)
            inputs[key] = node
        uv = edit.create_material_expression(material, u.MaterialExpressionTextureCoordinate)
        tint = edit.create_material_expression(material, u.MaterialExpressionVertexColor)
        shader = (SOURCE / 'Fitted' / 'cleft-vault.hlsl').read_text(encoding='ascii')
        if story_arch:
            # The original arch meshes have measured block charts and a red joint mask.
            # Convert to the fitted arcade's chart; these stones have no timber selectors.
            inputs.update(Chart=uv, JointMask=(tint, 'R'))
            shader = ('float2 cm = Chart * 25.;\n'
                      'float2 UV = float2(cm.x/260.+cm.y*.00033+.32, cm.y/242.+cm.x*.00017+.61);\n'
                      'float4 Tint = float4(JointMask,1.,1.,1.);\n') + shader
        else:
            inputs.update(UV=uv, Tint=tint)
        outputs = [('Colour', 3, 'BASE_COLOR'), ('Roughness', 1, 'ROUGHNESS'),
                   ('Specular', 1, 'SPECULAR'), ('Normal', 3, 'NORMAL')]
        result = surface_node(material, shader, inputs, [(key, size) for key, size, _ in outputs])
        for key, _, prop in outputs:
            if not edit.connect_material_property(result[key], '', getattr(u.MaterialProperty, 'MP_' + prop)):
                raise RuntimeError('Cannot connect Tomb vault ' + key)
    if graph.errors:
        raise RuntimeError(str(graph.errors))
    path = ROOT + 'M_Arch' if story_arch else folder + '/M_CleftVault'
    return promote(exempt(material, 'interior'), path)


def import_stone(folder):
    task = u.AssetImportTask()
    task.filename = str(SOURCE / 'Fitted' / 'cleft-fieldstone.png')
    task.destination_path = folder
    task.destination_name = 'T_CleftFieldstone'
    task.factory = u.TextureFactory()
    task.automated = True
    task.replace_existing = True
    task.save = True
    u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    return u.load_asset(folder + '/T_CleftFieldstone')
