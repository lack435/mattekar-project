"""Import the orchard trial through the existing authored-tree pipeline.

Run outside PIE. Source, atlas, wind and authored LODs use TemperateCorner;
the fruit flag keeps apple surfaces out of the shared procedural bark shader.
Set TREE_MATERIAL_ONLY in the execution globals to refresh just the saved material.
The editor's save hook authors the master's surface tier set (#4591), so run it in a running editor.
"""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))

MATERIAL = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner/M_YaraqAppleTree'


def apply_orchard_surface(material):
    mel = unreal.MaterialEditingLibrary
    flags = mel.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate, 2000, 1300)
    flags.set_editor_property('coordinate_index', 3)
    color = mel.create_material_expression(material, unreal.MaterialExpressionVertexColor, 2000, 1400)
    normal = mel.create_material_expression(material, unreal.MaterialExpressionVertexNormalWS, 2000, 1500)
    properties = (
        # Match the deeper retail foliage and warm dark bark without changing fruit.
        (unreal.MaterialProperty.MP_BASE_COLOR,
         'Surface*lerp(float3(0.50,0.44,0.42),float3(0.64,0.64,0.64),step(Color.r+0.001,Color.g))',
         'Color.rgb', unreal.CustomMaterialOutputType.CMOT_FLOAT3),
        (unreal.MaterialProperty.MP_SUBSURFACE_COLOR, 'Surface*0.64',
         'float3(0,0,0)', unreal.CustomMaterialOutputType.CMOT_FLOAT3),
        (unreal.MaterialProperty.MP_NORMAL, 'Surface',
         'normalize(Normal)', unreal.CustomMaterialOutputType.CMOT_FLOAT3),
        (unreal.MaterialProperty.MP_ROUGHNESS, 'Surface', '0.38', unreal.CustomMaterialOutputType.CMOT_FLOAT1),
        (unreal.MaterialProperty.MP_SPECULAR, 'Surface', '0.28', unreal.CustomMaterialOutputType.CMOT_FLOAT1),
    )
    for index, (property_type, surface_value, fruit_value, output_type) in enumerate(properties):
        surface = mel.get_material_property_input_node(material, property_type)
        node = mel.create_material_expression(material, unreal.MaterialExpressionCustom, 2400, 1300+index*140)
        node.set_editor_property('description', 'Orchard surface '+str(property_type))
        node.set_editor_property('output_type', output_type)
        pins = []
        sources = [('Surface', surface), ('Flags', flags), ('Color', color), ('Normal', normal)]
        for name, source in sources:
            pin = unreal.CustomInput()
            pin.set_editor_property('input_name', name)
            pins.append(pin)
        node.set_editor_property('inputs', pins)
        node.set_editor_property('code', 'return lerp('+surface_value+','+fruit_value+',step(0.5,Flags.y));')
        for name, source in sources:
            if source is None:
                raise RuntimeError('Orchard material lost input '+name)
            assert mel.connect_material_expressions(source, '', node, name)
        assert mel.connect_material_property(node, '', property_type)
    mel.recompile_material(material)
    assert unreal.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False)


def main():
    material_only = globals().get('TREE_MATERIAL_ONLY', False)
    if unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem) is None:
        unreal.load_module('StaticMeshEditor')
    importer = Path(__file__).with_name('import_temperate_wind_tree.py')
    scope = {'__file__': str(importer), 'TREE_ASSET': 'yaraq-apple-tree',
             'TREE_FOLDER': 'TemperateCorner', 'TREE_MATERIAL': 'M_YaraqAppleTree',
             'TREE_MATERIAL_ONLY': material_only}
    exec(compile(importer.read_text(), str(importer), 'exec'), scope)
    apply_orchard_surface(scope['material'])
    mesh = unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/TemperateCorner/'
                             'yaraq-apple-tree/StaticMeshes/yaraq-apple-tree') if material_only else scope['mesh']
    if mesh.get_num_lods() != 4:
        raise RuntimeError('Orchard tree lost its authored LOD chain')
    unreal.log('YARAQ_APPLE_IMPORT PASS '+mesh.get_path_name()+' triangles='+
               str([mesh.get_num_triangles(level) for level in range(4)]))


main()
