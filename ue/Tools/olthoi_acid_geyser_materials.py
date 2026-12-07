"""Compile the accepted geyser finishes from public original shaders."""
from pathlib import Path
import sys
import unreal
SOURCE=Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiAcidGeyser'
ROOT=SOURCE
ASSET_ROOT='/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiAcidGeyser/'
sys.path.insert(0,str(Path(unreal.Paths.project_dir())/'Tools'))
from material_graph_edit import batch,quiet,surface_node,mesh_position,require_no_play_session
from material_weather_intent import exempt
from olthoi_acid_basin_materials import TRIMS


def create(role):
    require_no_play_session('Saving the accepted geyser finishes')
    if role not in ('chitin','liquid'):raise ValueError('No active geyser material role '+role)
    material=unreal.new_object(unreal.Material);editing=unreal.MaterialEditingLibrary
    with batch(material) as build:
        quiet(material,'used_with_instanced_static_meshes',True)
        quiet(material,'tangent_space_normal',False)
        def node(kind):return editing.create_material_expression(material,kind)
        position=node(unreal.MaterialExpressionWorldPosition)
        quiet(position,'world_position_shader_offset',unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
        world=node(unreal.MaterialExpressionWorldPosition)
        quiet(world,'world_position_shader_offset',unreal.WorldPositionIncludedOffsets.WPT_CAMERA_RELATIVE)
        bindings=dict(P=mesh_position(material,position),N=node(unreal.MaterialExpressionVertexNormalWS),W=world)
        fields=node(unreal.MaterialExpressionVertexColor)
        bindings['Fields']=fields
        bindings['FieldAlpha']=(fields,'A')
        outputs=(('Colour',3),('Normal',3),('Roughness',1),('Specular',1))
        if role=='chitin':
            bindings['UV']=node(unreal.MaterialExpressionTextureCoordinate);bindings['WorldP']=world
            for name,path in (('ChitinColour','chitin_colour'),('ChitinPacked','chitin_packed'),('EarthColour','infill_colour')):
                texture=unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnel/Textures/T_'+path)
                if not texture:raise RuntimeError('Missing original cuticle texture '+path)
                expression=node(unreal.MaterialExpressionTextureObject);quiet(expression,'texture',texture)
                quiet(expression,'sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_MASKS if name=='ChitinPacked' else unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
                bindings[name]=expression
            outputs+=(('AO',1),);code=(ROOT/'chitin.hlsl').read_text(encoding='ascii')
        else:
            # Match the accepted saved well, including its low specular glare.
            for name,value in TRIMS['pool'].items():
                constant=node(unreal.MaterialExpressionConstant)
                quiet(constant,'r',value);bindings[name]=constant
            for name,default in (('Time',0.),('Glow',1.)):
                parameter=node(unreal.MaterialExpressionScalarParameter)
                quiet(parameter,'parameter_name','Geyser'+name);quiet(parameter,'default_value',default)
                bindings[name]=parameter
            for index in range(4):
                impact=node(unreal.MaterialExpressionVectorParameter)
                quiet(impact,'parameter_name','GeyserImpact'+str(index))
                quiet(impact,'default_value',unreal.LinearColor(0,0,-1,0))
                bindings['Impact'+str(index)]=(impact,'RGBA')
            code=(ROOT/'acid.hlsl').read_text(encoding='ascii')
            outputs+=(('Emissive',3),('Offset',3))
        channels=surface_node(material,code,bindings,outputs)
        if role=='liquid':quiet(channels['Colour'],'include_file_paths',['/Plugin/AcBridge/Private/AcContainedWater.ush'])
        properties={'Colour':'MP_BASE_COLOR','Normal':'MP_NORMAL','Roughness':'MP_ROUGHNESS','Specular':'MP_SPECULAR',
                    'AO':'MP_AMBIENT_OCCLUSION','Emissive':'MP_EMISSIVE_COLOR','Offset':'MP_WORLD_POSITION_OFFSET','Opacity':'MP_OPACITY'}
        for name,expression in channels.items():
            if name=='Offset':
                transform=node(unreal.MaterialExpressionTransform)
                quiet(transform,'transform_source_type',unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
                quiet(transform,'transform_type',unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
                editing.connect_material_expressions(expression,'',transform,'');expression=transform
            if not editing.connect_material_property(expression,'',getattr(unreal.MaterialProperty,properties[name])):
                raise RuntimeError('Cannot connect geyser '+role+'/'+name)
    if build.errors:raise RuntimeError('Geyser shader: '+str(build.errors))
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:raise RuntimeError('Geyser shader maps: '+str(errors))
    return exempt(material,'interior')
