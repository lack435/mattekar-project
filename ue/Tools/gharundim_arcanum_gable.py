"""Matching gable openings with bounded native timber cutouts."""
import uuid
from pathlib import Path
import gharundim_arcanum_timber as grain

# Local centimetres. Keep the outside roof line; free space inward of the rakes.
OPENING=((397,938),(903,938),(690,1183),(610,1183))


def timber(source):
    """Copy the accepted finish locally; never edit its saved shared graph."""
    import unreal
    from material_graph_edit import batch,mesh_position,quiet
    editing=unreal.MaterialEditingLibrary
    material=unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset(
        'M_gable_timber','/Game/_LocalArtAuditions/Arcanum_'+uuid.uuid4().hex[:8],source)
    with batch(material) as compiled:
        quiet(material,'blend_mode',unreal.BlendMode.BLEND_MASKED)
        mask=editing.create_material_expression(material,unreal.MaterialExpressionCustom)
        quiet(mask,'description','Arcanum east and west gable openings only')
        quiet(mask,'output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        pin=unreal.CustomInput();quiet(pin,'input_name','Model');quiet(mask,'inputs',[pin])
        (left,bottom),(right,_),(top_right,top),(top_left,_)=OPENING
        quiet(mask,'code',f'''
float t=(Model.z-{bottom})/({top}-{bottom});
float left=lerp({left}.0,{top_left}.0,t);
float right=lerp({right}.0,{top_right}.0,t);
bool gable=(Model.y>783.0 && Model.y<824.0)
    || (Model.y>-174.0 && Model.y<-133.0);
return (gable && t>0.0 && t<1.0
    && Model.x>left && Model.x<right)?0.0:1.0;
''')
        world=editing.create_material_expression(material,unreal.MaterialExpressionWorldPosition)
        position=mesh_position(material,world)
        grain.configure(material,position)
        assert editing.connect_material_expressions(position,'',mask,'Model')
        old=editing.get_material_property_input_node(material,unreal.MaterialProperty.MP_OPACITY_MASK)
        output=mask
        if old:
            output=editing.create_material_expression(material,unreal.MaterialExpressionMultiply)
            assert editing.connect_material_expressions(old,'',output,'A')
            assert editing.connect_material_expressions(mask,'',output,'B')
        assert editing.connect_material_property(output,'',unreal.MaterialProperty.MP_OPACITY_MASK)
    errors=list(compiled.errors)+list(unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material))
    if errors:raise RuntimeError('; '.join(errors))
    return material
