"""Build the accepted root and plate finish from the public authored payload."""
from pathlib import Path
import json
import sys
import unreal

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnelFloor'
ROOT='/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnel/'
sys.path.insert(0,str(Path(__file__).resolve().parent))
from material_graph_edit import batch,quiet,surface_node,mesh_position,require_no_play_session
from material_weather_intent import exempt
from precision_field import add_tile_anchored_position_cm


def _create(native_ground):
    require_no_play_session('Prepare the saved root-fan floor finish')
    material=unreal.new_object(unreal.Material);edit=unreal.MaterialEditingLibrary
    with batch(material) as compiled:
        quiet(material,'used_with_instanced_static_meshes',True)
        quiet(material,'tangent_space_normal',False)
        def node(kind):return edit.create_material_expression(material,kind)
        position=add_tile_anchored_position_cm(lambda kind,x,y:node(kind),'/Game/Mattekar/RuntimeContent/MPC_AcWorld',25600.,0,0)
        fields=node(unreal.MaterialExpressionVertexColor)
        bindings=dict(P=position,ShellNormal=node(unreal.MaterialExpressionVertexNormalWS),Grown=(fields,'A'),
                      Scores=(fields,'R'),Disturbed=(fields,'G'),Fibrous=(fields,'B'),
                      RootUV=node(unreal.MaterialExpressionTextureCoordinate))
        if native_ground:
            zero=node(unreal.MaterialExpressionConstant);zero.r=0.
            one=node(unreal.MaterialExpressionConstant);one.r=1.
            grain=node(unreal.MaterialExpressionConstant2Vector);grain.r=10.;grain.g=10.
            bindings.update(Grown=zero,Scores=zero,Disturbed=zero,Fibrous=one,RootUV=grain)
        record=json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))
        for name,value in record['parameters'].items():
            parameter=node(unreal.MaterialExpressionScalarParameter)
            quiet(parameter,'parameter_name',name);quiet(parameter,'default_value',value);bindings[name]=parameter
        bindings['LocalP']=mesh_position(material,node(unreal.MaterialExpressionWorldPosition))
        for name,file in (('CombedColour','plate_colour.png'),('CombedRelief','plate_relief.png')):
            destination=ROOT+'Textures/T_floor_'+('colour' if name.endswith('Colour') else 'relief')
            if native_ground:
                texture=unreal.load_asset(destination)
                if not texture:raise RuntimeError('Import the shared floor maps first')
                expression=node(unreal.MaterialExpressionTextureObject);quiet(expression,'texture',texture);bindings[name]=expression
                continue
            task=unreal.AssetImportTask();task.filename=str(SOURCE/file)
            task.destination_path=ROOT+'Textures';task.destination_name='T_floor_'+('colour' if name.endswith('Colour') else 'relief')
            task.automated=True;task.replace_existing=True;task.save=False
            unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
            if not task.imported_object_paths:raise RuntimeError('Cannot import authored floor map '+file)
            texture=unreal.load_asset(task.imported_object_paths[0])
            texture.set_editor_property('srgb',name.endswith('Colour'))
            texture.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_DEFAULT if name.endswith('Colour') else unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
            texture.set_editor_property('address_x',unreal.TextureAddress.TA_WRAP)
            texture.set_editor_property('address_y',unreal.TextureAddress.TA_WRAP)
            unreal.EditorAssetLibrary.save_loaded_asset(texture)
            expression=node(unreal.MaterialExpressionTextureObject);quiet(expression,'texture',texture);bindings[name]=expression
        for name,file in (('RootColour','T_chitin_colour'),('RootPacked','T_chitin_packed')):
            texture=unreal.load_asset(ROOT+'Textures/'+file)
            if not texture:raise RuntimeError('Missing shared tunnel cuticle '+file)
            expression=node(unreal.MaterialExpressionTextureObject);quiet(expression,'texture',texture)
            quiet(expression,'sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_COLOR if name=='RootColour' else unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
            bindings[name]=expression
        nodes=surface_node(material,(SOURCE/'surface.hlsl').read_text(encoding='ascii'),bindings,
                           (('Colour',3),('Normal',3),('Roughness',1),('Specular',1),('AO',1)))
        for name,prop in (('Colour','MP_BASE_COLOR'),('Normal','MP_NORMAL'),('Roughness','MP_ROUGHNESS'),('Specular','MP_SPECULAR'),('AO','MP_AMBIENT_OCCLUSION')):
            if not edit.connect_material_property(nodes[name],'',getattr(unreal.MaterialProperty,prop)):raise RuntimeError('Cannot bind '+name)
    if compiled.errors:raise RuntimeError(str(compiled.errors))
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:raise RuntimeError(str(errors))
    return exempt(material,'interior')


def create():
    return _create(False)


def create_native_ground():
    """The accepted ground without authored root fields or a dependency on retail UVs."""
    return _create(True)


def create_native_ceiling():
    """The accepted excavated canopy bed without authored growth fields."""
    require_no_play_session('Prepare the native ceiling finish')
    material=unreal.new_object(unreal.Material);edit=unreal.MaterialEditingLibrary
    with batch(material) as compiled:
        quiet(material,'tangent_space_normal',False)
        quiet(material,'used_with_instanced_static_meshes',True)
        def node(kind):return edit.create_material_expression(material,kind)
        position=add_tile_anchored_position_cm(lambda kind,x,y:node(kind),'/Game/Mattekar/RuntimeContent/MPC_AcWorld',15840.,0,0)
        growth=node(unreal.MaterialExpressionConstant4Vector)
        quiet(growth,'constant',unreal.LinearColor(0,0,0,0))
        metric=node(unreal.MaterialExpressionConstant2Vector);metric.r=0.;metric.g=0.
        bindings=dict(P=position,ShellNormal=node(unreal.MaterialExpressionVertexNormalWS),Growth=growth,RootMetric=metric)
        for name,file,kind in (('ColourMap','T_canopy_soil_colour','colour'),('PackedMap','T_canopy_soil_packed','packed'),
                               ('NormalMap','T_canopy_soil_normal','normal'),('ChitinColour','T_chitin_colour','colour')):
            texture=unreal.load_asset(ROOT+'Textures/'+file)
            if not texture:raise RuntimeError('Missing shared canopy map '+file)
            expression=node(unreal.MaterialExpressionTextureObject);quiet(expression,'texture',texture)
            quiet(expression,'sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL if kind=='normal' else unreal.MaterialSamplerType.SAMPLERTYPE_MASKS if kind=='packed' else unreal.MaterialSamplerType.SAMPLERTYPE_COLOR)
            bindings[name]=expression
        shader=SOURCE.parent/'OlthoiTunnel/Recipe/olthoi-tunnel-canopy-v1/span_bed.hlsl'
        nodes=surface_node(material,shader.read_text(encoding='ascii'),bindings,
                           (('Colour',3),('Normal',3),('Roughness',1),('Specular',1),('AO',1)))
        for name,prop in (('Colour','MP_BASE_COLOR'),('Normal','MP_NORMAL'),('Roughness','MP_ROUGHNESS'),('Specular','MP_SPECULAR'),('AO','MP_AMBIENT_OCCLUSION')):
            if not edit.connect_material_property(nodes[name],'',getattr(unreal.MaterialProperty,prop)):raise RuntimeError('Cannot bind native canopy '+name)
    if compiled.errors:raise RuntimeError(str(compiled.errors))
    return exempt(material,'interior')
