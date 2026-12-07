"""Compile the accepted Olthoi dripstone finishes from public original shaders (#4275)."""
from pathlib import Path
import sys
import unreal
SOURCE=Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHiveDripstone'
ASSET_ROOT='/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHiveDripstone/'
sys.path.insert(0,str(Path(unreal.Paths.project_dir())/'Tools'))
from material_graph_edit import batch,quiet,surface_node,mesh_position,require_no_play_session
from material_weather_intent import exempt

# The glow is one scalar so the room can be tuned without recompiling the shader.
GLOW_DEFAULT=.6


def create(role):
    require_no_play_session('Saving the accepted dripstone finishes')
    if role not in ('body','glow'):raise ValueError('No dripstone material role '+role)
    material=unreal.new_object(unreal.Material);editing=unreal.MaterialEditingLibrary
    with batch(material) as build:
        quiet(material,'tangent_space_normal',False)
        def node(kind):return editing.create_material_expression(material,kind)
        position=node(unreal.MaterialExpressionWorldPosition)
        quiet(position,'world_position_shader_offset',unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
        world=node(unreal.MaterialExpressionWorldPosition)
        quiet(world,'world_position_shader_offset',unreal.WorldPositionIncludedOffsets.WPT_CAMERA_RELATIVE)
        fields=node(unreal.MaterialExpressionVertexColor)
        bindings=dict(P=mesh_position(material,position),N=node(unreal.MaterialExpressionVertexNormalWS),Fields=fields)
        outputs=(('Colour',3),('Normal',3),('Roughness',1),('Specular',1))
        if role=='body':
            bindings['UV']=node(unreal.MaterialExpressionTextureCoordinate);bindings['WorldP']=world
            for name,path in (('ChitinColour','chitin_colour'),('ChitinPacked','chitin_packed'),('EarthColour','infill_colour')):
                texture=unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnel/Textures/T_'+path)
                if not texture:raise RuntimeError('Missing original cuticle texture '+path)
                expression=node(unreal.MaterialExpressionTextureObject);quiet(expression,'texture',texture)
                quiet(expression,'sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_MASKS if name=='ChitinPacked' else unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
                bindings[name]=expression
            outputs+=(('AO',1),);code=(SOURCE/'dripstone.hlsl').read_text(encoding='ascii')
        else:
            bindings['Time']=node(unreal.MaterialExpressionTime)
            glow=node(unreal.MaterialExpressionScalarParameter)
            quiet(glow,'parameter_name','DripstoneGlow');quiet(glow,'default_value',GLOW_DEFAULT)
            bindings['Glow']=glow
            outputs+=(('Emissive',3),);code=(SOURCE/'glow.hlsl').read_text(encoding='ascii')
        channels=surface_node(material,code,bindings,outputs)
        properties={'Colour':'MP_BASE_COLOR','Normal':'MP_NORMAL','Roughness':'MP_ROUGHNESS','Specular':'MP_SPECULAR',
                    'AO':'MP_AMBIENT_OCCLUSION','Emissive':'MP_EMISSIVE_COLOR'}
        for name,expression in channels.items():
            if not editing.connect_material_property(expression,'',getattr(unreal.MaterialProperty,properties[name])):
                raise RuntimeError('Cannot connect dripstone '+role+'/'+name)
    if build.errors:raise RuntimeError('Dripstone shader: '+str(build.errors))
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:raise RuntimeError('Dripstone shader maps: '+str(errors))
    return exempt(material,'interior')
