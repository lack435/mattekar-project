"""Import accepted pillars from public SourceArt; run outside PIE or as PythonScript commandlet."""
import sys
from pathlib import Path
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import clear_expressions
sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from tools.world_art.volcanic_pillar_catalog import SOURCE, ASSET_ROOT, mesh_path, validate_source
import surface_weather_graph as weather

ROOT=SOURCE
DEST=ASSET_ROOT
tools=unreal.AssetToolsHelpers.get_asset_tools()
mel=unreal.MaterialEditingLibrary
records = validate_source()


def import_mesh(size):
    name = records[size]['asset_id']
    task=unreal.AssetImportTask()
    task.filename=str(ROOT/(name+'.fbx'))
    task.destination_path=DEST;task.destination_name=name.replace('-','_')
    task.automated=True;task.replace_existing=True;task.save=True
    task.factory=unreal.FbxFactory()
    options=unreal.FbxImportUI()
    options.import_mesh=True;options.import_as_skeletal=False
    options.import_materials=False;options.import_textures=False
    options.automated_import_should_detect_type=False
    options.mesh_type_to_import=unreal.FBXImportType.FBXIT_STATIC_MESH
    options.static_mesh_import_data.combine_meshes=True
    options.static_mesh_import_data.auto_generate_collision=False
    options.static_mesh_import_data.normal_import_method=unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS_AND_TANGENTS
    options.static_mesh_import_data.generate_lightmap_u_vs=False
    task.options=options
    tools.import_asset_tasks([task])
    if not task.imported_object_paths:
        raise RuntimeError('Mesh import failed: ' + name)
    return unreal.load_asset(mesh_path(size))


def import_texture(name, role):
    task=unreal.AssetImportTask()
    task.filename=str(ROOT/(name+'.png'))
    task.destination_path=DEST;task.destination_name=name.replace('-', '_')
    task.automated=True;task.replace_existing=True;task.save=True
    tools.import_asset_tasks([task])
    if not task.imported_object_paths:
        raise RuntimeError('Texture import failed: ' + name)
    tex=unreal.load_asset(DEST+'/'+task.destination_name)
    tex.set_editor_property('srgb',role=='basecolor')
    tex.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_NORMALMAP if role=='normal' else
        unreal.TextureCompressionSettings.TC_DEFAULT if role=='basecolor' else unreal.TextureCompressionSettings.TC_MASKS)
    if role=='normal': tex.set_editor_property('flip_green_channel',True)
    unreal.EditorAssetLibrary.save_loaded_asset(tex)
    return tex


def save_mesh(size, material):
    mesh = import_mesh(size)
    mesh.set_material(0, material)
    bounds = mesh.get_bounds()
    if size.startswith('obelisk'):
        # The FBX path converts right-handed authored metres to UE centimetres.
        brief = records[size]['fit_brief']
        low, high = brief['min_m'], brief['max_m']
        minimum = (100 * low[0], -100 * high[1], 100 * low[2])
        maximum = (100 * high[0], -100 * low[1], 100 * high[2])
        for axis, start, end in zip('xyz', minimum, maximum):
            center = getattr(bounds.origin, axis)
            extent = getattr(bounds.box_extent, axis)
            if abs(center - extent - start) > .2 or abs(center + extent - end) > .2:
                raise ValueError(f'{size}: unexpected UE bounds {bounds} for {brief}')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
        raise RuntimeError('Could not save mesh: ' + size)
    unreal.log('[crystalline-pillars] ' + size + ' bounds ' + str(bounds))


def import_obelisks(parent):
    name = 'MI_CrystallinePillar_DarkStone'
    instance = unreal.load_asset(DEST + '/' + name)
    if instance is None:
        instance = tools.create_asset(name, DEST, unreal.MaterialInstanceConstant,
                                      unreal.MaterialInstanceConstantFactoryNew())
    instance.set_editor_property('parent', parent)
    for role in ('basecolor', 'normal', 'surface'):
        texture = import_texture('obelisk-' + role, role)
        mel.set_material_instance_texture_parameter_value(instance, 'Crystalline_' + role, texture)
    for key, value in [('SurfacePorosity', .018), ('SurfaceWetRoughnessTarget', .18),
                       ('SurfaceWetSpecularTarget', .48), ('SurfaceWetDarkeningTarget', .86),
                       ('SurfaceSnowRetention', .09)]:
        mel.set_material_instance_scalar_parameter_value(instance, key, value)
    mel.update_material_instance(instance)
    if not unreal.EditorAssetLibrary.save_loaded_asset(instance):
        raise RuntimeError('Could not save the obelisk material')
    for size in records:
        if size.startswith('obelisk'):
            save_mesh(size, instance)


def import_glass():
    maps = {role: import_texture('pillar-' + role, role) for role in ('basecolor', 'normal', 'surface')}
    mat=unreal.load_asset(DEST+'/M_CrystallinePillar')
    if mat is None: mat=tools.create_asset('M_CrystallinePillar',DEST,unreal.Material,unreal.MaterialFactoryNew())
    for prop in (unreal.MaterialProperty.MP_BASE_COLOR,unreal.MaterialProperty.MP_NORMAL,
                 unreal.MaterialProperty.MP_ROUGHNESS,unreal.MaterialProperty.MP_SPECULAR):
        mel.disconnect_material_property(mat,prop)
    clear_expressions(mat)
    samples={}
    for role,tex in maps.items():
        node=mel.create_material_expression(mat,unreal.MaterialExpressionTextureSampleParameter2D)
        node.set_editor_property('parameter_name','Crystalline_'+role)
        node.set_editor_property('texture',tex)
        node.set_editor_property('sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL if role=='normal' else
            unreal.MaterialSamplerType.SAMPLERTYPE_COLOR if role=='basecolor' else unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
        samples[role]=node
    rough=mel.create_material_expression(mat,unreal.MaterialExpressionComponentMask)
    for key,value in [('r',True),('g',False),('b',False),('a',False)]: rough.set_editor_property(key,value)
    mel.connect_material_expressions(samples['surface'],'RGB',rough,'')
    spec=mel.create_material_expression(mat,unreal.MaterialExpressionConstant);spec.set_editor_property('r',.48)
    body=mel.create_material_expression(mat,unreal.MaterialExpressionMultiply)
    body.set_editor_property('const_b',8.0)
    mel.connect_material_expressions(samples['basecolor'],'RGB',body,'A')
    weather.compose_wet_only(mat,body,'',
        '/Game/Mattekar/RuntimeContent/MF_AcSurfaceWeather','/Game/Mattekar/RuntimeContent/MPC_AcWorld',
        '/Game/Mattekar/RuntimeContent/T_AcCoverageDefault',dry_roughness_source=rough,dry_specular_source=spec)
    wet=mel.get_material_property_input_node(mat,unreal.MaterialProperty.MP_NORMAL)
    combined=mel.create_material_expression(mat,unreal.MaterialExpressionCustom)
    inputs=[]
    for key in ['Detail','Weather']:
        item=unreal.CustomInput();item.set_editor_property('input_name',key);inputs.append(item)
    combined.set_editor_property('inputs',inputs)
    combined.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    combined.set_editor_property('code','return normalize(float3(Detail.xy+Weather.xy,Detail.z*Weather.z));')
    mel.connect_material_expressions(samples['normal'],'RGB',combined,'Detail')
    mel.connect_material_expressions(wet,'',combined,'Weather')
    mel.connect_material_property(combined,'',unreal.MaterialProperty.MP_NORMAL)
    mat.set_editor_property('used_with_instanced_static_meshes',True)
    mat.set_editor_property('used_with_static_mesh',True)
    mel.recompile_material(mat);unreal.EditorAssetLibrary.save_loaded_asset(mat)
    mi=unreal.load_asset(DEST+'/MI_CrystallinePillar')
    if mi is None: mi=tools.create_asset('MI_CrystallinePillar',DEST,unreal.MaterialInstanceConstant,unreal.MaterialInstanceConstantFactoryNew())
    mi.set_editor_property('parent',mat)
    for key,value in [('SurfacePorosity',.01),('SurfaceWetRoughnessTarget',.10),('SurfaceWetSpecularTarget',.48),
                      ('SurfaceWetDarkeningTarget',.8),('SurfaceSnowRetention',.12)]:
        mel.set_material_instance_scalar_parameter_value(mi,key,value)
    mel.update_material_instance(mi);unreal.EditorAssetLibrary.save_loaded_asset(mi)
    for size in ('short', 'medium', 'tall'):
        save_mesh(size, mi)
    return mat


def main():
    if '--obelisk-only' in sys.argv:
        parent = unreal.load_asset(DEST + '/M_CrystallinePillar')
        if parent is None:
            raise RuntimeError('Import the shared crystalline pillar material first')
    else:
        parent = import_glass()
    import_obelisks(parent)
    unreal.log('CRYSTALLINE_PILLAR_IMPORT PASS')


if __name__ == '__main__':
    main()
