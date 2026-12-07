"""Import promoted deadwood from public SourceArt, outside PIE or in a commandlet."""
from pathlib import Path
import sys
import unreal
sys.path.insert(0,str(Path(__file__).resolve().parent))
from material_graph_edit import clear_expressions
sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
from tools.world_art.volcanic_deadwood_catalog import SOURCE, ASSET_ROOT, validate_source
validate_source()
import surface_weather_graph as weather

ROOT=SOURCE
DEST=ASSET_ROOT
assets=unreal.AssetToolsHelpers.get_asset_tools()
mel=unreal.MaterialEditingLibrary
names=('volcanic-weathered-snag','volcanic-burnt-sapling')
for name in names:
    task=unreal.AssetImportTask()
    task.filename=str(ROOT/(name+'.fbx'))
    task.destination_path=DEST;task.destination_name=name.replace('-','_')
    task.automated=True;task.replace_existing=True;task.replace_existing_settings=True;task.save=True
    task.factory=unreal.FbxFactory()
    options=unreal.FbxImportUI()
    options.import_mesh=True;options.import_as_skeletal=False
    options.import_materials=False;options.import_textures=False
    options.automated_import_should_detect_type=False
    options.mesh_type_to_import=unreal.FBXImportType.FBXIT_STATIC_MESH
    options.static_mesh_import_data.combine_meshes=True
    options.static_mesh_import_data.auto_generate_collision=False
    options.static_mesh_import_data.vertex_color_import_option=unreal.VertexColorImportOption.REPLACE
    options.static_mesh_import_data.normal_import_method=unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS_AND_TANGENTS
    options.static_mesh_import_data.generate_lightmap_u_vs=False
    task.options=options;assets.import_asset_tasks([task])
maps={}
for role in ('basecolor','normal','surface','ember'):
    task=unreal.AssetImportTask()
    task.filename=str(ROOT/('deadwood-'+role+'.png'))
    task.destination_path=DEST;task.destination_name='deadwood_'+role
    task.automated=True;task.replace_existing=True;task.save=True
    assets.import_asset_tasks([task])
    tex=unreal.load_asset(DEST+'/deadwood_'+role)
    tex.set_editor_property('srgb',role=='basecolor')
    tex.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_NORMALMAP if role=='normal' else
        unreal.TextureCompressionSettings.TC_DEFAULT if role=='basecolor' else unreal.TextureCompressionSettings.TC_MASKS)
    if role=='normal': tex.set_editor_property('flip_green_channel',True)
    unreal.EditorAssetLibrary.save_loaded_asset(tex);maps[role]=tex
mat=unreal.load_asset(DEST+'/M_Deadwood')
if mat is None: mat=assets.create_asset('M_Deadwood',DEST,unreal.Material,unreal.MaterialFactoryNew())
clear_expressions(mat)
samples={}
for role,tex in maps.items():
    node=mel.create_material_expression(mat,unreal.MaterialExpressionTextureSample)
    node.set_editor_property('texture',tex)
    node.set_editor_property('sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL if role=='normal' else
        unreal.MaterialSamplerType.SAMPLERTYPE_COLOR if role=='basecolor' else unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
    samples[role]=node
color=mel.create_material_expression(mat,unreal.MaterialExpressionVertexColor)
body=mel.create_material_expression(mat,unreal.MaterialExpressionMultiply)
assert mel.connect_material_expressions(samples['basecolor'],'',body,'A')
assert mel.connect_material_expressions(color,'',body,'B')
mel.connect_material_property(body,'',unreal.MaterialProperty.MP_BASE_COLOR)
assert mel.connect_material_property(samples['normal'],'',unreal.MaterialProperty.MP_NORMAL)
mel.connect_material_property(samples['surface'],'R',unreal.MaterialProperty.MP_ROUGHNESS)
spec=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
spec.set_editor_property('r',.25)
mel.connect_material_property(spec,'',unreal.MaterialProperty.MP_SPECULAR)
mat.set_editor_property('used_with_instanced_static_meshes',True)
mel.recompile_material(mat);unreal.EditorAssetLibrary.save_loaded_asset(mat)
snag=unreal.load_asset(DEST+'/M_DeadwoodEmber')
if snag:
    unreal.EditorAssetLibrary.delete_asset(DEST+'/M_DeadwoodEmber')
snag=assets.duplicate_asset('M_DeadwoodEmber',DEST,mat)
base=mel.get_material_property_input_node(snag,unreal.MaterialProperty.MP_BASE_COLOR)
mask=mel.create_material_expression(snag,unreal.MaterialExpressionTextureSample)
mask.set_editor_property('texture',maps['ember'])
mask.set_editor_property('sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
vertex=mel.create_material_expression(snag,unreal.MaterialExpressionVertexColor)
char=mel.create_material_expression(snag,unreal.MaterialExpressionMultiply)
assert mel.connect_material_expressions(mask,'R',char,'A')
assert mel.connect_material_expressions(vertex,'A',char,'B')
dark=mel.create_material_expression(snag,unreal.MaterialExpressionConstant3Vector)
dark.set_editor_property('constant',unreal.LinearColor(.008,.003,.001,1))
mix=mel.create_material_expression(snag,unreal.MaterialExpressionLinearInterpolate)
mel.connect_material_expressions(base,'',mix,'A');mel.connect_material_expressions(dark,'',mix,'B')
mel.connect_material_expressions(char,'',mix,'Alpha')
mel.connect_material_property(mix,'',unreal.MaterialProperty.MP_BASE_COLOR)
hot=mel.create_material_expression(snag,unreal.MaterialExpressionMultiply)
assert mel.connect_material_expressions(mask,'G',hot,'A')
assert mel.connect_material_expressions(vertex,'A',hot,'B')
ember_color=mel.create_material_expression(snag,unreal.MaterialExpressionConstant3Vector)
ember_color.set_editor_property('constant',unreal.LinearColor(45,2.025,.18,1))
emission=mel.create_material_expression(snag,unreal.MaterialExpressionMultiply)
mel.connect_material_expressions(hot,'',emission,'A');mel.connect_material_expressions(ember_color,'',emission,'B')
mel.connect_material_property(emission,'',unreal.MaterialProperty.MP_EMISSIVE_COLOR)
mel.recompile_material(snag);unreal.EditorAssetLibrary.save_loaded_asset(snag)
instances={}
for parent,label in ((mat,'Deadwood'),(snag,'DeadwoodEmber')):
    base=mel.get_material_property_input_node(parent,unreal.MaterialProperty.MP_BASE_COLOR)
    detail=mel.get_material_property_input_node(parent,unreal.MaterialProperty.MP_NORMAL)
    surface=mel.get_material_property_input_node(parent,unreal.MaterialProperty.MP_ROUGHNESS)
    dry_spec=mel.get_material_property_input_node(parent,unreal.MaterialProperty.MP_SPECULAR)
    rough=mel.create_material_expression(parent,unreal.MaterialExpressionComponentMask)
    for key,val in (('r',True),('g',False),('b',False),('a',False)): rough.set_editor_property(key,val)
    assert mel.connect_material_expressions(surface,'R',rough,'')
    response=weather.compose_wet_only(parent,base,'',
        '/Game/Mattekar/RuntimeContent/MF_AcSurfaceWeather',
        '/Game/Mattekar/RuntimeContent/MPC_AcWorld',
        '/Game/Mattekar/RuntimeContent/T_AcCoverageDefault',
        dry_roughness_source=rough,dry_specular_source=dry_spec)
    wet_normal=mel.get_material_property_input_node(parent,unreal.MaterialProperty.MP_NORMAL)
    combined=mel.create_material_expression(parent,unreal.MaterialExpressionCustom)
    inputs=[]
    for key in ('Detail','Weather'):
        item=unreal.CustomInput();item.set_editor_property('input_name',key);inputs.append(item)
    combined.set_editor_property('inputs',inputs)
    combined.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    combined.set_editor_property('code','return normalize(float3(Detail.xy+Weather.xy,Detail.z*Weather.z));')
    assert mel.connect_material_expressions(detail,'',combined,'Detail')
    assert mel.connect_material_expressions(wet_normal,'',combined,'Weather')
    assert mel.connect_material_property(combined,'',unreal.MaterialProperty.MP_NORMAL)
    if parent==snag:
        glow=mel.get_material_property_input_node(parent,unreal.MaterialProperty.MP_EMISSIVE_COLOR)
        damp=mel.create_material_expression(parent,unreal.MaterialExpressionCustom)
        inputs=[]
        for key in ('Glow','Wet'):
            item=unreal.CustomInput();item.set_editor_property('input_name',key);inputs.append(item)
        damp.set_editor_property('inputs',inputs)
        damp.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        damp.set_editor_property('code','return Glow*(1.0-0.65*saturate(Wet));')
        assert mel.connect_material_expressions(glow,'',damp,'Glow')
        assert mel.connect_material_expressions(response,'',damp,'Wet')
        # The Off tier is dry: the rain-damped glow sits behind the stage's own gate (#2770).
        tier=mel.create_material_expression(parent,unreal.MaterialExpressionStaticSwitchParameter)
        tier.set_editor_property('parameter_name','SurfaceTierEnabled');tier.set_editor_property('default_value',True)
        assert mel.connect_material_expressions(damp,'',tier,'True')
        assert mel.connect_material_expressions(glow,'',tier,'False')
        assert mel.connect_material_property(tier,'',unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    mel.recompile_material(parent);unreal.EditorAssetLibrary.save_loaded_asset(parent)
    mi=unreal.load_asset(DEST+'/MI_'+label)
    if not mi: mi=assets.create_asset('MI_'+label,DEST,unreal.MaterialInstanceConstant,unreal.MaterialInstanceConstantFactoryNew())
    mi.set_editor_property('parent',parent)
    for key,val in (('SurfacePorosity',.8),('SurfaceSnowRetention',.22 if parent==snag else .5),
                    ('SurfaceWetRoughnessTarget',.6),('SurfaceWetSpecularTarget',.28),('SurfaceWetDarkeningTarget',.75)):
        mel.set_material_instance_scalar_parameter_value(mi,key,val)
    mel.update_material_instance(mi);unreal.EditorAssetLibrary.save_loaded_asset(mi)
    instances[label]=mi
for name in names:
    mesh=unreal.load_asset(DEST+'/'+name.replace('-','_'))
    mesh.set_material(0,instances['DeadwoodEmber' if name=='volcanic-weathered-snag' else 'Deadwood']);unreal.EditorAssetLibrary.save_loaded_asset(mesh)
    unreal.log('[deadwood] '+name+' bounds '+str(mesh.get_bounds()))
import deadwood_ember_motion
deadwood_ember_motion.apply(snag)
unreal.log('DEADWOOD_IMPORT PASS')
