"""Coverage-aware absorbed rain for the wedding pavilion's outer canvas."""
import unreal
import surface_weather_graph as weather

RUNTIME='/Game/Mattekar/RuntimeContent'


def compose(mat):
    editing=unreal.MaterialEditingLibrary
    prop=unreal.MaterialProperty
    # Keep each dry channel's output pin, not only its node (#3377).
    dry={name:weather.property_source(mat,value) for name,value in (
        ('color',prop.MP_BASE_COLOR),('roughness',prop.MP_ROUGHNESS),
        ('specular',prop.MP_SPECULAR),('normal',prop.MP_NORMAL))}
    normal=editing.create_material_expression(mat,unreal.MaterialExpressionVertexNormalWS)
    normal=weather.visible_side_normal(mat,normal,0,-500)
    weather.compose_wet_only(mat,dry['color'],'',RUNTIME+'/MF_AcSurfaceWeather',
        RUNTIME+'/MPC_AcWorld',RUNTIME+'/T_AcCoverageDefault',allow_snow=False,
        dry_roughness_source=dry['roughness'],dry_specular_source=dry['specular'],
        # The cloth sags 20 cm below its retail coverage proxy. Allow for that,
        # wind and coverage texel interpolation without discarding higher roofs.
        world_normal_source=normal,coverage_height_bias_m=.35)
    settings=dict(SurfaceResponseStrength=1.8,SurfacePorosity=1.0,
        SurfaceWetDarkeningTarget=.48,SurfaceWetRoughnessTarget=.62,
        SurfaceWetSpecularTarget=.3,SurfaceVerticalResponse=.65,
        SurfaceExteriorWallResponse=.65,SurfaceRunoffStrength=0)
    for expression in editing.get_material_expressions(mat):
        if isinstance(expression,unreal.MaterialExpressionScalarParameter):
            name=str(expression.get_editor_property('parameter_name'))
            if name in settings:
                expression.set_editor_property('default_value',settings[name])
    # The native exterior owns both an exposed fly and a sheltered enclosure.
    # Room/entrance owners default dry; runtime enables only the outer owner.
    exterior=editing.create_material_expression(mat,unreal.MaterialExpressionScalarParameter)
    exterior.set_editor_property('parameter_name','CanvasExterior')
    exterior.set_editor_property('default_value',0)
    uv=editing.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate)
    tint=editing.create_material_expression(mat,unreal.MaterialExpressionVertexColor)
    mask=editing.create_material_expression(mat,unreal.MaterialExpressionCustom)
    mask.set_editor_property('description','Only exposed canvas and its hem absorb rain')
    mask.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    mask.set_editor_property('code',
        'float Role=floor(RoleValue*10+.5); '
        'return Exterior*((Role==1 && UV.y>=1) || Role==6 ? 1 : 0);')
    inputs=[]
    for name in ('Exterior','UV','RoleValue'):
        item=unreal.CustomInput()
        item.set_editor_property('input_name',name)
        inputs.append(item)
    mask.set_editor_property('inputs',inputs)
    editing.connect_material_expressions(exterior,'',mask,'Exterior')
    editing.connect_material_expressions(uv,'',mask,'UV')
    editing.connect_material_expressions(tint,'A',mask,'RoleValue')
    for name,value in (('color',prop.MP_BASE_COLOR),('roughness',prop.MP_ROUGHNESS),
                       ('specular',prop.MP_SPECULAR)):
        wet=editing.get_material_property_input_node(mat,value)
        result=editing.create_material_expression(mat,unreal.MaterialExpressionLinearInterpolate)
        editing.connect_material_expressions(dry[name],'',result,'A')
        editing.connect_material_expressions(wet,'',result,'B')
        editing.connect_material_expressions(mask,'',result,'Alpha')
        editing.connect_material_property(result,'',value)
    # Absorb into the existing woven fibres; no smooth water shell or runoff.
    editing.connect_material_property(dry['normal'],'',prop.MP_NORMAL)
