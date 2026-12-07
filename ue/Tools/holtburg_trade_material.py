"""One opaque material for the original trade kit; UV bands select a finish."""
import unreal
from material_graph_edit import surface_node


def build(source,tavern,finish_code='',exterior_weather=None):
    """exterior_weather: authored_roof_weather.compose_exterior() settings for a finish its
    owner binds to the source object's weather (#2770); None leaves the finish dry."""
    mat=unreal.new_object(unreal.Material)
    mat.set_editor_property('two_sided',True)
    mat.set_editor_property('tangent_space_normal',False)
    mat.set_editor_property('used_with_instanced_static_meshes',True)
    mel=unreal.MaterialEditingLibrary
    def node(cls):return mel.create_material_expression(mat,cls)
    def link(a,b,pin,out=''):
        if not mel.connect_material_expressions(a,out,b,pin):raise RuntimeError(pin)
    bindings={
        'UV':(node(unreal.MaterialExpressionTextureCoordinate),''),
        'P':(node(unreal.MaterialExpressionWorldPosition),''),
        'Camera':(node(unreal.MaterialExpressionCameraVectorWS),''),
    }
    center=node(unreal.MaterialExpressionObjectPositionWS)
    local=node(unreal.MaterialExpressionSubtract)
    link(bindings['P'][0],local,'A');link(center,local,'B');bindings['Local']=(local,'')
    for channel in ('Base','Normal'):
        obj=node(unreal.MaterialExpressionTextureObject)
        texture=unreal.load_asset(tavern+'/T_Board_floor_'+channel.lower())
        if not texture:raise RuntimeError('Missing shared oak '+channel)
        obj.set_editor_property('texture',texture);bindings['Floor'+channel]=(obj,'')
        stone=node(unreal.MaterialExpressionTextureObject)
        texture=unreal.load_asset(tavern+'/T_Plaster_'+channel.lower())
        if not texture:raise RuntimeError('Missing shared mineral '+channel)
        stone.set_editor_property('texture',texture);bindings['Stone'+channel]=(stone,'')
        furniture=node(unreal.MaterialExpressionTextureObject)
        texture=unreal.load_asset(tavern+'/T_Board_wall_'+channel.lower())
        if not texture:raise RuntimeError('Missing shared furniture oak '+channel)
        furniture.set_editor_property('texture',texture);bindings['Furniture'+channel]=(furniture,'')
    painting=node(unreal.MaterialExpressionTextureObject)
    painting.set_editor_property('texture',unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Town/Remaster/T_MerchantPainting'))
    bindings['PaintingBase']=(painting,'')
    code=(source/'prop.hlsl').read_text(encoding='ascii')+'\n'+finish_code
    channels=surface_node(mat,code,bindings,(('Colour',3),('Normal',3),('Roughness',1),('Metallic',1)))
    for output,prop in (('Colour',unreal.MaterialProperty.MP_BASE_COLOR),('Normal',unreal.MaterialProperty.MP_NORMAL),
                        ('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),('Metallic',unreal.MaterialProperty.MP_METALLIC)):
        mel.connect_material_property(channels[output],'',prop)
    if exterior_weather is not None:
        from authored_roof_weather import compose_exterior
        compose_exterior(mat,exterior_weather)
    mel.recompile_material(mat)
    return mat
