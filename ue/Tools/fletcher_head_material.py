"""Save the accepted stone soffit projection without changing the shared master."""
import unreal
from aluvian_stone_trim_source import load,FLETCHER_ROOT
from import_cottage_props import require,save
from material_graph_edit import batch,quiet,mesh_position

PATH='/Game/Mattekar/Rendition/Holtburg/Town/Remaster/M_FletcherDoorStone'


def build():
    load(FLETCHER_ROOT,source_model='0x01000830')
    if unreal.EditorAssetLibrary.does_asset_exist(PATH):require(PATH)
    master=require('/Game/Mattekar/Rendition/Holtburg/Tavern/M_Surface_1')
    material=unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(master,PATH)
    if not material:raise RuntimeError('Cannot duplicate the accepted stone finish')
    editing=unreal.MaterialEditingLibrary
    needle='q=float2(dot(Local,wallAlong)/240,Local.z/180);'
    nodes=[node for node in editing.get_material_expressions(material)
           if isinstance(node,unreal.MaterialExpressionCustom) and needle in node.get_editor_property('code')]
    if len(nodes)!=1:raise RuntimeError('Expected one accepted stone projection')
    node=nodes[0]
    with batch(material) as compiled:
        code=node.get_editor_property('code')
        if code.count(needle)!=1:raise RuntimeError('Ambiguous stone projection')
        quiet(node,'code',code.replace(needle,needle+'\n'+(FLETCHER_ROOT/'head.hlsl').read_text(encoding='ascii')))
        world=editing.create_material_expression(material,unreal.MaterialExpressionWorldPosition)
        model=mesh_position(material,world)
        pin=unreal.CustomInput()
        quiet(pin,'input_name','Model')
        quiet(node,'inputs',[*node.get_editor_property('inputs'),pin])
        if not editing.connect_material_expressions(model,'',node,'Model'):
            raise RuntimeError('Cannot bind the placed cell coordinate frame')
    errors=list(compiled.errors)+list(unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material))
    if errors:raise RuntimeError('Fletcher stone shader: '+str(errors))
    return save(material)
