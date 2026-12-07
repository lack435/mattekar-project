"""Save the accepted bounded mage soffit and single-placement brace finishes."""
import unreal
from aluvian_stone_trim_source import load,MAGE_ROOT
from import_cottage_props import require,save
from material_graph_edit import batch,quiet,mesh_position,require_no_play_session

ROOT='/Game/Mattekar/Rendition/Holtburg'
HEAD=ROOT+'/Town/Remaster/M_MageDoorStone'
BRACE=ROOT+'/Town/Remaster/M_MageDoorBrace'


def duplicate(source,path):
    if unreal.EditorAssetLibrary.does_asset_exist(path):require(path)
    material=unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(require(source),path)
    if not material:raise RuntimeError('Cannot copy the accepted finish: '+source)
    return material


def head():
    material=duplicate(ROOT+'/Tavern/M_Surface_1',HEAD)
    editing=unreal.MaterialEditingLibrary
    needle='q=float2(dot(Local,wallAlong)/240,Local.z/180);'
    nodes=[n for n in editing.get_material_expressions(material)
           if isinstance(n,unreal.MaterialExpressionCustom) and needle in n.get_editor_property('code')]
    if len(nodes)!=1:raise RuntimeError('Expected one accepted stone projection')
    node=nodes[0]
    with batch(material) as compiled:
        code=node.get_editor_property('code')
        if code.count(needle)!=1:raise RuntimeError('Ambiguous stone projection')
        quiet(node,'code',code.replace(needle,needle+'\n'+(MAGE_ROOT/'head.hlsl').read_text(encoding='ascii')))
        world=editing.create_material_expression(material,unreal.MaterialExpressionWorldPosition)
        model=mesh_position(material,world)
        pin=unreal.CustomInput();quiet(pin,'input_name','Model')
        quiet(node,'inputs',[*node.get_editor_property('inputs'),pin])
        if not editing.connect_material_expressions(model,'',node,'Model'):
            raise RuntimeError('Cannot bind the placed cell coordinates')
    if compiled.errors:raise RuntimeError('Mage head shader: '+str(compiled.errors))
    return save(material)


def brace():
    material=duplicate(ROOT+'/Town/Remaster/M_KneeBrace',BRACE)
    editing=unreal.MaterialEditingLibrary
    if editing.get_material_property_input_node(material,unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET):
        raise RuntimeError('The accepted brace already has a vertex deformation')
    with batch(material) as compiled:
        position=editing.create_material_expression(material,unreal.MaterialExpressionPreSkinnedPosition)
        displacement=editing.create_material_expression(material,unreal.MaterialExpressionCustom)
        pin=unreal.CustomInput();quiet(pin,'input_name','Position')
        quiet(displacement,'inputs',[pin])
        quiet(displacement,'output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        quiet(displacement,'code',(MAGE_ROOT/'brace.hlsl').read_text(encoding='ascii'))
        transform=editing.create_material_expression(material,unreal.MaterialExpressionTransform)
        quiet(transform,'transform_source_type',unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
        quiet(transform,'transform_type',unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        if not (editing.connect_material_expressions(position,'',displacement,'Position') and
                editing.connect_material_expressions(displacement,'',transform,'') and
                editing.connect_material_property(transform,'',unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)):
            raise RuntimeError('Cannot connect the brace fit')
    if compiled.errors:raise RuntimeError('Mage brace shader: '+str(compiled.errors))
    return save(material)


def build():
    require_no_play_session('Importing mage door finishes')
    load(MAGE_ROOT,source_model='0x0100082E')
    finishes=(head(),brace())
    for material in finishes:
        errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors:raise RuntimeError('Mage doorway shader: '+str(errors))
    return finishes
