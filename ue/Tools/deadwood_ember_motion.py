"""Material treatment for slow, spatially varied banked embers."""
import unreal

def apply(mat):
    mel=unreal.MaterialEditingLibrary
    glow=mel.get_material_property_input_node(mat,unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    # UMaterialExpression.Desc is the inherited comment; Custom.Description is its title.
    if glow.get_editor_property('desc')=='Deadwood ember motion':
        return
    motion=mel.create_material_expression(mat,unreal.MaterialExpressionCustom)
    motion.set_editor_property('desc','Deadwood ember motion')
    inputs=[]
    for key in ('Glow','UV','Time','Seed'):
        item=unreal.CustomInput();item.set_editor_property('input_name',key);inputs.append(item)
    motion.set_editor_property('inputs',inputs)
    motion.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    motion.set_editor_property('code','float phase=UV.x*19.0+UV.y*7.0+Seed*23.0; float pulse=0.5+0.5*sin(Time*1.3+phase+0.6*sin(Time*0.47+phase*1.7)); float flicker=0.5+0.5*sin(Time*3.1-phase*2.3); return Glow*(0.65+1.25*pulse*pulse+0.12*flicker);')
    uv=mel.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate)
    time=mel.create_material_expression(mat,unreal.MaterialExpressionTime)
    seed=mel.create_material_expression(mat,unreal.MaterialExpressionPerInstanceRandom)
    for source,key in ((glow,'Glow'),(uv,'UV'),(time,'Time'),(seed,'Seed')):
        assert mel.connect_material_expressions(source,'',motion,key)
    assert mel.connect_material_property(motion,'',unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    mel.recompile_material(mat)
    unreal.EditorAssetLibrary.save_loaded_asset(mat)

