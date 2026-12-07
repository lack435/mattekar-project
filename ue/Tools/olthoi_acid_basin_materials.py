"""Compile the saved grown basin and quiet liquid from public authored inputs."""
from pathlib import Path
import json
import sys
import unreal

SOURCE=Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiAcidBasin'
HERE=SOURCE
# The accepted liquid finish; the fixture drives its clock and light gain.
TRIMS=dict(pool=dict(AcidBody=2.2,AcidGlow=10.,AcidRoughness=.2,AcidSheen=.06),bubbles=dict(AcidBody=2.2,AcidGlow=10.,AcidRoughness=.2,AcidSheen=.06),
           body=dict(),bowl=dict(),chitin=dict())
ROOT='/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiAcidBasin/'
sys.path.insert(0,str(Path(unreal.Paths.project_dir())/'Tools'))
from material_graph_edit import batch,quiet,surface_node,mesh_position,require_no_play_session
from material_weather_intent import exempt
from precision_field import add_tile_anchored_position_cm


def create(role):
    require_no_play_session('Prepare saved acid basin materials')
    if role=='vapor':
        from olthoi_acid_basin_gas_materials import create as create_gas
        return create_gas()
    if role=='roots':
        material=unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnel/M_floor')
        if not material:raise RuntimeError('Import the accepted tunnel floor finish first')
        return material
    if role not in TRIMS:raise ValueError('Unknown basin finish role')
    editing=unreal.MaterialEditingLibrary;material=unreal.new_object(unreal.Material)
    with batch(material) as build:
        quiet(material,'used_with_instanced_static_meshes',True)
        quiet(material,'tangent_space_normal',False)
        if role=='bubbles':
            quiet(material,'blend_mode',unreal.BlendMode.BLEND_TRANSLUCENT)
            quiet(material,'translucency_lighting_mode',unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
        def node(kind):return editing.create_material_expression(material,kind)
        fields=node(unreal.MaterialExpressionVertexColor)
        position=node(unreal.MaterialExpressionWorldPosition)
        if role in ('pool','bubbles'):
            quiet(position,'world_position_shader_offset',unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
        bindings={'P':mesh_position(material,position),
                  'N':node(unreal.MaterialExpressionVertexNormalWS),'UV':node(unreal.MaterialExpressionTextureCoordinate),
                  'Fields':fields,'Radius':(fields,'A')}
        bindings['WorldP']=add_tile_anchored_position_cm(lambda kind,x,y:node(kind),'/Game/Mattekar/RuntimeContent/MPC_AcWorld',15840.,0,0)
        if role in ('body','bowl','chitin'):
            part=node(unreal.MaterialExpressionConstant);quiet(part,'r',float(role=='bowl'));bindings['Bowl']=part
            for name,path in [('ChitinColour','chitin_colour'),('ChitinPacked','chitin_packed'),('EarthColour','infill_colour')]:
                texture=unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnel/Textures/T_'+path)
                if not texture:raise RuntimeError('Missing shared authored texture '+path)
                expression=node(unreal.MaterialExpressionTextureObject);quiet(expression,'texture',texture)
                quiet(expression,'sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_MASKS if name=='ChitinPacked' else unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
                bindings[name]=expression
            outputs=(('Colour',3),('Normal',3),('Roughness',1),('Specular',1),('AO',1))
            code=(HERE/('surface.hlsl' if role=='chitin' else 'body.hlsl')).read_text(encoding='ascii')
        else:
            clock=node(unreal.MaterialExpressionScalarParameter);quiet(clock,'parameter_name','BasinTime');quiet(clock,'default_value',0.)
            bindings['Time']=clock
            motion=node(unreal.MaterialExpressionScalarParameter)
            quiet(motion,'parameter_name','BasinMotion');quiet(motion,'default_value',1.)
            bindings['Motion']=motion
            for name,default in TRIMS[role].items():
                parameter=node(unreal.MaterialExpressionScalarParameter);quiet(parameter,'parameter_name',name);quiet(parameter,'default_value',default)
                bindings[name]=parameter
            # Geometry and both liquid materials consume one bubble layout.
            layout=json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))['bubbles']
            for index,bubble in enumerate(layout):
                value=node(unreal.MaterialExpressionConstant4Vector)
                x,y,_=bubble['centre']
                quiet(value,'constant',unreal.LinearColor(x,y,bubble['period'],bubble['phase']))
                bindings['Bubble'+str(index)]=value
            selector=node(unreal.MaterialExpressionConstant);quiet(selector,'r',{'pool':0.,'bubbles':1.}[role])
            bindings['Role']=selector
            code=(HERE/'acid.hlsl').read_text(encoding='ascii')
            outputs=(('Colour',3),('Normal',3),('Roughness',1),('Specular',1),('AO',1),('Emissive',3),('Offset',3))
            if role=='bubbles':outputs+=(('Opacity',1),)
        nodes=surface_node(material,code,bindings,outputs)
        if role in ('pool','bubbles'):
            glow=node(unreal.MaterialExpressionScalarParameter)
            quiet(glow,'parameter_name','BasinGlow');quiet(glow,'default_value',1.)
            emission=node(unreal.MaterialExpressionMultiply)
            if not (editing.connect_material_expressions(nodes['Emissive'],'',emission,'A') and
                    editing.connect_material_expressions(glow,'',emission,'B')):
                raise RuntimeError('Cannot bind acid glow')
            nodes['Emissive']=emission
        properties={'Colour':unreal.MaterialProperty.MP_BASE_COLOR,'Normal':unreal.MaterialProperty.MP_NORMAL,
                    'Roughness':unreal.MaterialProperty.MP_ROUGHNESS,'Specular':unreal.MaterialProperty.MP_SPECULAR,
                    'AO':unreal.MaterialProperty.MP_AMBIENT_OCCLUSION,'Emissive':unreal.MaterialProperty.MP_EMISSIVE_COLOR,
                    'Opacity':unreal.MaterialProperty.MP_OPACITY,'Offset':unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET}
        for name,expression in nodes.items():
            if name=='Offset' and role in ('pool','bubbles'):
                transformed=node(unreal.MaterialExpressionTransform)
                quiet(transformed,'transform_source_type',unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
                quiet(transformed,'transform_type',unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
                if not editing.connect_material_expressions(expression,'',transformed,''):
                    raise RuntimeError('Cannot transform acid motion')
                expression=transformed
            elif name=='Opacity' and role=='bubbles':
                # Keep view-dependent opacity out of the vertex-motion node.
                facing=node(unreal.MaterialExpressionFresnel)
                power=node(unreal.MaterialExpressionConstant);quiet(power,'r',2.)
                editing.connect_material_expressions(power,'',facing,'ExponentIn')
                editing.connect_material_expressions(nodes['Normal'],'',facing,'Normal')
                rim=node(unreal.MaterialExpressionLinearInterpolate)
                quiet(rim,'const_a',.64);quiet(rim,'const_b',.86)
                editing.connect_material_expressions(facing,'',rim,'Alpha')
                opacity=node(unreal.MaterialExpressionMultiply)
                editing.connect_material_expressions(expression,'',opacity,'A')
                editing.connect_material_expressions(rim,'',opacity,'B')
                expression=opacity
            if not editing.connect_material_property(expression,'',properties[name]):raise RuntimeError('Cannot bind '+role+'/'+name)
    if build.errors:raise RuntimeError('Basin shader: '+str(build.errors))
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:raise RuntimeError('Basin shader maps: '+str(errors))
    return exempt(material,'interior')
