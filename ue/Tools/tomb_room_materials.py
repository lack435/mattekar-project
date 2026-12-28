"""Build the Tomb surface graphs from saved textures and the public kit payload."""
from pathlib import Path
import unreal as u

from import_cottage_props import promote
from material_graph_edit import batch, interpolated, mesh_position, quiet, surface_node
from material_weather_intent import exempt

ROOT='/Game/Mattekar/Rendition/WorldArt/Dungeons/TombOfTheDead/'
SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/TombOfTheDead'
DUNGEONS=ROOT.rsplit('TombOfTheDead/',1)[0]
TEXTURES={'PavingColour':'story-floor-colour','PavingRelief':'story-floor-relief','Greenstone':'river-greenstone-v1',
          'Cuts':'ceiling-gouges','Bark':'ceiling-short-grain'}
SOURCES={'Rock':'DrudgeCitadel/Textures/T_rockface_r29_albedo','RockN':'DrudgeCitadel/Textures/T_rockface_r29_normal',
         'Wood':'DrudgeCitadel/Textures/T_timber_r12_albedo','WoodN':'DrudgeCitadel/Textures/T_timber_r12_normal',
         'Flag':'DrudgeCitadel/Textures/T_flag_r27_albedo','FlagNormal':'DrudgeCitadel/Textures/T_flag_r27_normal',
         'Soil':'TombOfTheDead/Passage/Finishes/T_CutEarth','Growth':'MossGarden/T_moss_base','GrowthN':'MossGarden/T_moss_normal'}
SHADERS={
    'Stone':('corner-stone',('Rock','RockN','Wood','Growth','GrowthN','Greenstone')),
    'PartitionBacking':('vault-stone',('Rock','RockN','Mineral')),
    'Ceiling':('ceiling-wood',('Wood','WoodN','Cuts','Bark')),
    'Seep':('corner-water',()),
    'Paving':('story-flagstone',('Flag','FlagNormal','Rock','Soil')),
    'Lining':('surface',('Rock','RockN','Flag','Wood','PavingColour','PavingRelief'))}


def textures():
    maps={k:u.load_asset(DUNGEONS+v) for k,v in SOURCES.items()}
    for key,name in TEXTURES.items():
        task=u.AssetImportTask()
        task.filename=str(SOURCE/(name+'.png'))
        task.destination_path=ROOT+'Textures'
        task.destination_name='T_'+name.replace('-','_')
        task.automated=True
        task.replace_existing=True
        task.factory=u.TextureFactory()
        u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        texture=u.load_asset(task.destination_path+'/'+task.destination_name)
        colour=key in ('Greenstone','PavingColour')
        texture.set_editor_property('srgb',colour)
        texture.set_editor_property('compression_settings',u.TextureCompressionSettings.TC_BC7)
        if key == 'Greenstone':
            texture.set_editor_property('power_of_two_mode',u.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)
            texture.set_editor_property('mip_gen_settings',u.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
            texture.set_editor_property('never_stream',False)
        texture.set_editor_property('address_x',u.TextureAddress.TA_WRAP)
        texture.set_editor_property('address_y',u.TextureAddress.TA_WRAP)
        if not u.EditorAssetLibrary.save_loaded_asset(texture):
            raise RuntimeError('Could not save '+name)
        maps[key]=texture
    if not all(maps.values()):
        raise ValueError('Missing shared Tomb texture')
    maps['Mineral']=maps['Greenstone']
    return maps


def transform_vector(mat, value, source, target):
    edit=u.MaterialEditingLibrary
    expr=edit.create_material_expression(mat,u.MaterialExpressionTransform)
    quiet(expr,'transform_source_type',source)
    quiet(expr,'transform_type',target)
    if not edit.connect_material_expressions(value,'',expr,''):
        raise RuntimeError('Cannot transform Tomb material vector')
    return expr


def world_vector(mat, value, axes=None):
    # Lining and paving shaders work in the donor room. Undo its yaw before
    # applying the actual mesh transform to normals or displacement.
    if axes is not None:
        code='float3 LocalVector=float3(dot(V.xy,Axes.xy),dot(V.xy,float2(-Axes.y,Axes.x)),V.z);'
        value=surface_node(mat,code,{'V':value,'Axes':axes},[('LocalVector',3)])['LocalVector']
    return transform_vector(mat,value,u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL,
                            u.MaterialVectorCoordTransform.TRANSFORM_WORLD)


def shader_view(mat, camera, axes=None):
    view=transform_vector(mat,camera,u.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD,
                          u.MaterialVectorCoordTransform.TRANSFORM_LOCAL)
    if axes is None:
        return view
    code='float3 RoomView=float3(Axes.x*V.x-Axes.y*V.y,Axes.y*V.x+Axes.x*V.y,V.z);'
    return surface_node(mat,code,{'V':view,'Axes':axes},[('RoomView',3)])['RoomView']


def master(name,maps,room):
    shader,texture_keys=SHADERS[name]
    mat=u.new_object(u.Material)
    edit=u.MaterialEditingLibrary
    def node(cls):
        return edit.create_material_expression(mat,cls)
    def parameter(key,scalar=False):
        expr=node(u.MaterialExpressionScalarParameter if scalar else u.MaterialExpressionVectorParameter)
        expr.set_editor_property('parameter_name',key)
        return expr
    def constant(point):
        expr=node(u.MaterialExpressionConstant3Vector)
        quiet(expr,'constant',u.LinearColor(*point,1))
        return expr
    def position_parameter(key,point):
        expr=parameter(key)
        quiet(expr,'default_value',u.LinearColor(*point,1))
        return expr
    with batch(mat) as built:
        quiet(mat,'tangent_space_normal',False)
        quiet(mat,'used_with_instanced_static_meshes',True)
        local=node(u.MaterialExpressionPreSkinnedPosition)
        face=node(u.MaterialExpressionPreSkinnedNormal)
        inputs={'Local':interpolated(mat,local),'Face':interpolated(mat,face)}
        if name!='Lining':
            inputs.update(UV=node(u.MaterialExpressionTextureCoordinate),Tint=node(u.MaterialExpressionVertexColor))
        if name=='Paving':
            inputs.update(Anchor=parameter('Anchor'),Axes=parameter('Axes'),WearMask=(inputs['Tint'],'A'),
                          Landing=position_parameter('Landing',room['landing']),Clock=node(u.MaterialExpressionTime))
        if name=='Lining':
            quiet(mat,'max_world_position_offset_displacement',64.)
            inputs.update(Kind=parameter('Kind',True),Axes=parameter('Axes'),Anchor=parameter('Anchor'),
                          Landing=position_parameter('Landing',room['landing']),DisplacedLocal=mesh_position(mat,node(u.MaterialExpressionWorldPosition)),
                          Clock=node(u.MaterialExpressionTime))
            inputs['ViewDir']=shader_view(mat,node(u.MaterialExpressionCameraVectorWS),inputs['Axes'])
        if name=='Stone':
            inputs['Hit']=constant(room['hit'])
            inputs.update(UpperCourse=parameter('UpperCourse',True),RiverStone=parameter('RiverStone',True),
                          Olive=(inputs['Tint'],'A'))
        if name=='Ceiling':
            inputs['Bay']=parameter('Bay')
        if name=='Seep':
            inputs['Hit']=position_parameter('Hit',room['hit'])
            quiet(mat,'blend_mode',u.BlendMode.BLEND_TRANSLUCENT)
            quiet(mat,'two_sided',True)
            quiet(mat,'translucency_lighting_mode',u.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
            inputs.update(Time=node(u.MaterialExpressionTime),View=shader_view(mat,node(u.MaterialExpressionCameraVectorWS)),
                          LampPosition=parameter('LampPosition'),IncidentLight=parameter('IncidentLight'))
        for key in texture_keys:
            expr=node(u.MaterialExpressionTextureObject)
            expr.set_editor_property('texture',maps[key])
            if key in ('Cuts','Bark','PavingRelief'):
                quiet(expr,'sampler_type',u.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
            if key=='Soil':
                quiet(expr,'sampler_type',u.MaterialSamplerType.SAMPLERTYPE_MASKS)
            inputs[key]=expr
        outputs={'Colour':(3,'BASE_COLOR'),'Normal':(3,'NORMAL'),'Roughness':(1,'ROUGHNESS'),'Specular':(1,'SPECULAR')}
        if name=='Seep':
            outputs.update(Opacity=(1,'OPACITY'),Glint=(3,'EMISSIVE_COLOR'))
        else:
            outputs['AO']=(1,'AMBIENT_OCCLUSION')
            if name not in ('PartitionBacking','Paving'):
                outputs['Metallic']=(1,'METALLIC')
        code=(SOURCE/(shader+'.hlsl')).read_text(encoding='ascii')
        result=surface_node(mat,code,inputs,[(k,w) for k,(w,_) in outputs.items()])
        result['Normal']=world_vector(mat,result['Normal'],inputs.get('Axes'))
        for key,(_,prop) in outputs.items():
            if not edit.connect_material_property(result[key],'',getattr(u.MaterialProperty,'MP_'+prop)):
                raise RuntimeError('Cannot connect '+key)
        if name=='Lining':
            args={k:inputs[k] for k in ('Anchor','Axes','Kind','PavingRelief','Landing')}
            args.update(Local=local,Face=face,Raised=parameter('Raised',True),Edge=(node(u.MaterialExpressionVertexColor),'R'))
            offset=surface_node(mat,code.split('TombStone s;')[0]+(SOURCE/'relief.hlsl').read_text(),args,[('Offset',3)])
            world_offset=world_vector(mat,offset['Offset'],inputs['Axes'])
            if not edit.connect_material_property(world_offset,'',u.MaterialProperty.MP_WORLD_POSITION_OFFSET):
                raise RuntimeError('Cannot connect Tomb backing displacement')
    if built.errors:
        raise RuntimeError(str(built.errors))
    return promote(exempt(mat,'water' if name=='Seep' else 'interior'),ROOT+'M_'+name)
