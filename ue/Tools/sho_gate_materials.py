"""Saved Sho gate cloth and bronze motion, rebuilt from public shader sources."""
from pathlib import Path
import unreal
from material_graph_edit import batch, quiet, surface_node
from fortification_banner_material import build as fortification_banner
from import_cottage_props import promote, save
import json
import authored_roof_weather as weather

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Sho/Gates'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Sho/Gates/'


def build():
    result={role:unreal.load_asset(path) for role,path in json.loads((SOURCE/'reuse.json').read_text()).items()}
    if not all(result.values()):
        raise RuntimeError('Missing shared Sho finish')
    for role,candidate,response in (('ornament',ornament(),weather.IRON),
            ('banner_cloth',cloth(),dict(weather.OAK,SurfaceWetRoughnessTarget=.7,SurfacePorosity=.85))):
        with batch(candidate) as compiled:
            weather.compose_exterior(candidate,{'response':response})
        if compiled.errors:
            raise RuntimeError(str(compiled.errors))
        result[role]=promote(candidate,ROOT+'M_'+role)
    tools=unreal.AssetToolsHelpers.get_asset_tools()
    editing=unreal.MaterialEditingLibrary
    for role,metadata in json.loads((SOURCE/'bells.json').read_text()).items():
        material=unreal.load_asset(ROOT+'M_'+role)
        if not material:
            material=tools.create_asset('M_'+role,ROOT.rstrip('/'),unreal.MaterialInstanceConstant,
                unreal.MaterialInstanceConstantFactoryNew())
        if not isinstance(material,unreal.MaterialInstanceConstant):
            raise RuntimeError('Invalid saved bell instance: '+role)
        editing.set_material_instance_parent(material,result['ornament'])
        editing.set_material_instance_scalar_parameter_value(material,'BellMotion',1.)
        for name,key in (('BellPivot','bell_pivot'),('ClapperPivot','clapper_pivot')):
            editing.set_material_instance_vector_parameter_value(material,name,unreal.LinearColor(*metadata[key],1.))
        editing.update_material_instance(material)
        result[role]=save(material)
    return result


def ornament():
    editing = unreal.MaterialEditingLibrary
    material = unreal.new_object(unreal.Material)
    with batch(material) as compiled:
        quiet(material,'used_with_instanced_static_meshes',True)
        quiet(material,'tangent_space_normal',False)
        color = editing.create_material_expression(material,unreal.MaterialExpressionVertexColor)
        tint = editing.create_material_expression(material,unreal.MaterialExpressionAppendVector)
        editing.connect_material_expressions(color,'',tint,'A')
        editing.connect_material_expressions(color,'A',tint,'B')
        bindings = dict(Tint=tint,UV=editing.create_material_expression(material,unreal.MaterialExpressionTextureCoordinate),
            P=editing.create_material_expression(material,unreal.MaterialExpressionWorldPosition),
            NormalWS=editing.create_material_expression(material,unreal.MaterialExpressionVertexNormalWS),
            Camera=editing.create_material_expression(material,unreal.MaterialExpressionCameraVectorWS))
        outputs = surface_node(material,(SOURCE/'ornament.hlsl').read_text(encoding='ascii'),bindings,
            [('Base',3),('Roughness',1),('Metallic',1),('Normal',3)])
        for key,channel in [('Base',unreal.MaterialProperty.MP_BASE_COLOR),('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),
                ('Metallic',unreal.MaterialProperty.MP_METALLIC),('Normal',unreal.MaterialProperty.MP_NORMAL)]:
            editing.connect_material_property(outputs[key],'',channel)
        add_bell_motion(material,bindings,color)
    if compiled.errors:
        raise RuntimeError(str(compiled.errors))
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError(str(errors))
    return material


def add_bell_motion(material,surface,color):
    editing = unreal.MaterialEditingLibrary
    def node(kind):
        return editing.create_material_expression(material,kind)
    def link(source,destination,pin,output=''):
        if not editing.connect_material_expressions(source,output,destination,pin):
            raise RuntimeError('Bell motion connection failed: '+pin)
    def parameter(name,kind,value):
        result = node(kind)
        quiet(result,'parameter_name',name)
        quiet(result,'default_value',value)
        return result
    pivot = parameter('BellPivot',unreal.MaterialExpressionVectorParameter,unreal.LinearColor(0,0,0,0))
    clapper = parameter('ClapperPivot',unreal.MaterialExpressionVectorParameter,unreal.LinearColor(0,0,0,0))
    enabled = parameter('BellMotion',unreal.MaterialExpressionScalarParameter,0.)
    local = node(unreal.MaterialExpressionTransformPosition)
    quiet(local,'transform_source_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
    quiet(local,'transform_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
    link(surface['P'],local,'')
    pivot_world = node(unreal.MaterialExpressionTransformPosition)
    quiet(pivot_world,'transform_source_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
    quiet(pivot_world,'transform_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
    link(pivot,pivot_world,'')
    bindings = dict(Pivot=pivot,ClapperPivot=clapper,Enabled=enabled,
        LocalPosition=local,PivotWorld=pivot_world,Role=(color,'A'),
        Time=node(unreal.MaterialExpressionTime))
    for family,parameters in (
            ('Weather',{'Wind':'BiomeWind','Reduced':'BiomeReducedMotion','PhaseOffset':'WindPhaseOffset','SnowWind':'SnowWindBlend'}),
            ('World',{'WorldOrigin':'WorldOriginCm'})):
        collection = unreal.load_asset('/Game/Mattekar/RuntimeContent/MPC_Ac'+family)
        if not collection:
            raise RuntimeError('Missing shared wind collection: '+family)
        for pin,name in parameters.items():
            value = node(unreal.MaterialExpressionCollectionParameter)
            value.set_editor_property('collection',collection)
            value.set_editor_property('parameter_name',name)
            bindings[pin] = value
    local_wind = node(unreal.MaterialExpressionTransform)
    quiet(local_wind,'transform_source_type',unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
    quiet(local_wind,'transform_type',unreal.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
    link(bindings['Wind'],local_wind,'')
    bindings['LocalWind'] = local_wind
    motion = node(unreal.MaterialExpressionCustom)
    quiet(motion,'description','Rigid bells with gravity-period sway and clapper lag')
    quiet(motion,'output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    quiet(motion,'include_file_paths',['/Plugin/AcBridge/Private/AcWindField.ush'])
    inputs = []
    for name in bindings:
        item = unreal.CustomInput()
        item.set_editor_property('input_name',name)
        inputs.append(item)
    quiet(motion,'inputs',inputs)
    quiet(motion,'code',(SOURCE/'bell-wind.hlsl').read_text(encoding='ascii'))
    for name,source in bindings.items():
        value,output = source if isinstance(source,tuple) else (source,'')
        link(value,motion,name,output)
    offset = node(unreal.MaterialExpressionTransform)
    quiet(offset,'transform_source_type',unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
    quiet(offset,'transform_type',unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    link(motion,offset,'')
    editing.connect_material_property(offset,'',unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    quiet(material,'max_world_position_offset_displacement',36.)


def cloth():
    """Reuse the actual fortification shader/wind, retaining the accepted Sho mark."""
    source = SOURCE.parents[1]/'SharedFortifications'
    material = fortification_banner(source)
    editing = unreal.MaterialEditingLibrary
    with batch(material) as compiled:
        # Preserve the shared fortification field, amplify only this gate's
        # upper wind range. Attachment weights still multiply the result.
        original_motion = editing.get_material_property_input_node(material,unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        collection = unreal.load_asset('/Game/Mattekar/RuntimeContent/MPC_AcWeather')
        wind = editing.create_material_expression(material,unreal.MaterialExpressionCollectionParameter)
        wind.set_editor_property('collection',collection)
        wind.set_editor_property('parameter_name','BiomeWind')
        gain = surface_node(material,
            'float Gain=1+2.5*smoothstep(.65,1,saturate(length(Wind.xy)));',
            {'Wind':wind},[('Gain',1)])['Gain']
        storm_motion = editing.create_material_expression(material,unreal.MaterialExpressionMultiply)
        editing.connect_material_expressions(original_motion,'',storm_motion,'A')
        editing.connect_material_expressions(gain,'',storm_motion,'B')
        editing.connect_material_property(storm_motion,'',unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        quiet(material,'max_world_position_offset_displacement',52.)
        coordinates = editing.create_material_expression(material,unreal.MaterialExpressionTextureCoordinate)
        wrapped = editing.create_material_expression(material,unreal.MaterialExpressionCustom)
        item = unreal.CustomInput()
        item.set_editor_property('input_name','UV')
        quiet(wrapped,'inputs',[item])
        quiet(wrapped,'output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT2)
        quiet(wrapped,'code','return float2(frac(UV.x),UV.y);')
        editing.connect_material_expressions(coordinates,'',wrapped,'UV')
        for expression in editing.get_material_expressions(material):
            if isinstance(expression,unreal.MaterialExpressionCustom):
                names = [str(value.get_editor_property('input_name')) for value in expression.get_editor_property('inputs')]
                if 'LinenBase' in names:
                    editing.connect_material_expressions(wrapped,'',expression,'UV')
        mask = surface_node(material,
            'float2 D=max(fwidth(UV),.00001); float Q=abs((UV.x-.5)*300/22)+abs((UV.y-.5)*54/15);\n'
            'float Mark=UV.x<1.5 ? 1-smoothstep(.13,.18+max(D.x*14,D.y*4),abs(Q-1)) : 0;',
            {'UV':coordinates},[('Mark',1)])['Mark']
        original = editing.get_material_property_input_node(material,unreal.MaterialProperty.MP_BASE_COLOR)
        cream = editing.create_material_expression(material,unreal.MaterialExpressionConstant3Vector)
        quiet(cream,'constant',unreal.LinearColor(.49,.38,.21,1))
        mix = editing.create_material_expression(material,unreal.MaterialExpressionLinearInterpolate)
        editing.connect_material_expressions(original,'',mix,'A')
        editing.connect_material_expressions(cream,'',mix,'B')
        editing.connect_material_expressions(mask,'',mix,'Alpha')
        editing.connect_material_property(mix,'',unreal.MaterialProperty.MP_BASE_COLOR)
    if compiled.errors:
        raise RuntimeError(str(compiled.errors))
    return material
