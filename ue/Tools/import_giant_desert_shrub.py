"""Import the giant shrub candidate through the established tree material/LOD path."""
import hashlib
import json
from pathlib import Path
import runpy
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
ROOT = '/Game/Mattekar/Rendition/WorldArt/DesertShrubs'
ASSET = 'giant-desert-shrub'


def apply_camera_core(mesh):
    """Analytic presentation-query core; native AC physics still owns movement."""
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    editor.remove_collisions(mesh)
    body = mesh.get_editor_property('body_setup')
    core = unreal.KSphylElem()
    core.set_editor_property('radius',80.0)
    core.set_editor_property('length',160.0)
    core.set_editor_property('center',unreal.Vector(0,0,160))
    geometry = unreal.KAggregateGeom()
    geometry.set_editor_property('sphyl_elems',[core])
    body.set_editor_property('collision_trace_flag',unreal.CollisionTraceFlag.CTF_USE_SIMPLE_AS_COMPLEX)
    body.set_editor_property('never_needs_cooked_collision_data',False)
    body.set_editor_property('agg_geom',geometry)
    if editor.get_simple_collision_count(mesh)!=1:
        raise RuntimeError('Shrub camera core was not installed')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
        raise RuntimeError('Cannot save shrub camera core')


def apply_shrub_motion(material):
    """The shrub pivot is its root, unlike the generic tree's horizontal bough."""
    editing = unreal.MaterialEditingLibrary
    nodes = list(editing.get_material_expressions(material))
    rotate = next(node for node in nodes if isinstance(node,unreal.MaterialExpressionCustom)
                  and node.get_editor_property('description') in (
                      'Bough rotation about fixed trunk attachment','Rooted giant shrub sway and leaf flutter'))
    color = next(node for node in nodes if isinstance(node,unreal.MaterialExpressionVertexColor))
    motion = next(node for node in nodes if isinstance(node,unreal.MaterialExpressionMaterialFunctionCall)
                  and node.get_editor_property('material_function').get_name()=='MF_AcBiomeMotion')
    pins = list(rotate.get_editor_property('inputs'))
    for name in ('Color','Time'):
        if not any(str(pin.get_editor_property('input_name'))==name for pin in pins):
            pin = unreal.CustomInput()
            pin.set_editor_property('input_name',name)
            pins.append(pin)
    rotate.set_editor_property('inputs',pins)
    time = editing.create_material_expression(material,unreal.MaterialExpressionTime,-200,1300)
    spring = editing.create_material_expression(material,unreal.MaterialExpressionConstant,-500,1350)
    spring.set_editor_property('r',.45)
    assert editing.connect_material_expressions(spring,'',motion,'SpringHz')
    assert editing.connect_material_expressions(color,'',rotate,'Color')
    assert editing.connect_material_expressions(time,'',rotate,'Time')
    rotate.set_editor_property('description','Rooted giant shrub sway and leaf flutter')
    rotate.set_editor_property('code',"""
// Source alpha spans 0..0.42. The root stays fixed; the crown gets the full response.
float Weight=saturate(Mask/0.42);
float Amount=length(Force.xy);
float2 Direction=Force.xy/max(Amount,0.0001);
float3 Axis=float3(-Direction.y,Direction.x,0);
float Angle=0.25*tanh(Amount/50.0)*Weight;
float3 R=Position-Pivot;
float S=sin(Angle), C=cos(Angle);
float3 Offset=R*(C-1)+cross(Axis,R)*S+Axis*dot(Axis,R)*(1-C);
// The shared force already includes reduced motion and distance fading. Keep those
// controls on the flutter too. Woody geometry only receives the rooted sway.
float Leaf=step(Color.r+0.001,Color.g);
float Phase=Time*5.1+dot(R,float3(.021,.017,.009))+Color.r*31.0;
float Flutter=3.5*Leaf*Weight*saturate(Amount/60.0)*sin(Phase);
return Offset+float3(Direction*Flutter,0);
""")
    editing.recompile_material(material)
    if not unreal.EditorAssetLibrary.save_loaded_asset(material,only_if_is_dirty=False):
        raise RuntimeError('Cannot save shrub motion')


def apply_leaf_normal(material,source,*,asset=ASSET,texture_path=None):
    record = json.loads((source/(asset+'.provenance.json')).read_bytes())['leaf_surface']
    normal_file = source/record['normal_file']
    if hashlib.sha256(normal_file.read_bytes()).hexdigest()!=record['normal_sha256']:
        raise RuntimeError('Shrub leaf normal source hash mismatch')
    path = texture_path or ROOT+'/T_GiantDesertShrubLeafNormal'
    from tree_needle_atlas import imported_source_md5
    recorded = unreal.EditorAssetLibrary.find_asset_data(path).get_tag_value('AssetImportData')
    if imported_source_md5(recorded)!=hashlib.md5(normal_file.read_bytes()).hexdigest():
        task = unreal.AssetImportTask()
        task.filename = str(normal_file)
        task.destination_path,task.destination_name = path.rsplit('/',1)
        task.automated,task.replace_existing,task.save = True,True,True
        unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(path)
    if not isinstance(texture,unreal.Texture2D):
        raise RuntimeError('Shrub leaf normal import failed')
    for name,value in [('compression_settings',unreal.TextureCompressionSettings.TC_NORMALMAP),('srgb',False)]:
        if texture.get_editor_property(name)!=value:
            texture.set_editor_property(name,value)
    if not unreal.EditorAssetLibrary.save_loaded_asset(texture,only_if_is_dirty=True):
        raise RuntimeError('Cannot save shrub leaf normal')
    editing = unreal.MaterialEditingLibrary
    nodes = list(editing.get_material_expressions(material))
    # Feed the dry authored normal through the existing bark/weather normal chain.
    # Wood keeps its vertex normal and procedural relief; only leaves use the map.
    relief = next(node for node in nodes if isinstance(node,unreal.MaterialExpressionCustom)
                  and 'float height=Surface.a*.65;' in node.get_editor_property('code'))
    vertex = next(node for node in nodes if isinstance(node,unreal.MaterialExpressionVertexNormalWS))
    color = next(node for node in nodes if isinstance(node,unreal.MaterialExpressionVertexColor))
    sample = editing.create_material_expression(material,unreal.MaterialExpressionTextureSample,-1100,-1200)
    sample.set_editor_property('texture',texture)
    sample.set_editor_property('sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    transform = editing.create_material_expression(material,unreal.MaterialExpressionTransform,-850,-1200)
    transform.set_editor_property('transform_source_type',unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT)
    transform.set_editor_property('transform_type',unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    assert editing.connect_material_expressions(sample,'RGB',transform,'')
    blend = editing.create_material_expression(material,unreal.MaterialExpressionCustom,-600,-1200)
    blend.set_editor_property('description','Giant shrub cupped leaf faces; preserve wood normal')
    blend.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    pins = []
    sources = [('Wood',vertex),('Leaf',transform),('Color',color)]
    for name,_ in sources:
        pin = unreal.CustomInput()
        pin.set_editor_property('input_name',name)
        pins.append(pin)
    blend.set_editor_property('inputs',pins)
    blend.set_editor_property('code','return normalize(lerp(Wood,Leaf,step(Color.r+0.001,Color.g)));')
    for name,node in sources:
        assert editing.connect_material_expressions(node,'',blend,name)
    assert editing.connect_material_expressions(blend,'',relief,'Normal')
    editing.recompile_material(material)
    if not unreal.EditorAssetLibrary.save_loaded_asset(material,only_if_is_dirty=False):
        raise RuntimeError('Cannot save shrub leaf surface')


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the giant shrub')
    runpy.run_path(str(HERE/'import_temperate_wind_tree.py'),run_name='__main__',init_globals={
        'TREE_ASSET':ASSET,'TREE_FOLDER':'DesertShrubs','TREE_MATERIAL':'M_GiantDesertShrub'})
    mesh = unreal.load_asset(ROOT+'/'+ASSET+'/StaticMeshes/'+ASSET)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    apply_camera_core(mesh)
    source = Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt/DesertShrubs'
    expected = [json.loads((source/(ASSET+('-lod'+str(level) if level else '')+'.provenance.json')).read_bytes())['geometry']['triangles'] for level in range(4)]
    actual = [mesh.get_num_triangles(level) for level in range(4)]
    if actual!=expected or any(mesh.get_num_sections(level)!=1 for level in range(4)):
        raise RuntimeError('Shrub authored LOD topology/sections changed during import')
    if any(editor.get_num_uv_channels(mesh,level)!=3 for level in range(4)):
        raise RuntimeError('Shrub branch pivot UVs were lost')
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
        raise RuntimeError('Cannot save shrub mesh')
    # The shared saved finish/atlas replace Interchange's temporary source materials.
    for folder in ('Materials','Textures'):
        path = ROOT+'/'+ASSET+'/'+folder
        if unreal.EditorAssetLibrary.does_directory_exist(path):
            unreal.EditorAssetLibrary.delete_directory(path)
    material = unreal.load_asset(ROOT+'/M_GiantDesertShrub')
    apply_leaf_normal(material,source)
    apply_shrub_motion(material)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError('Shrub material shader maps failed: '+str(errors))
    print('GIANT_SHRUB_IMPORT_PASS',actual,unreal.MaterialEditingLibrary.get_statistics(material))


if __name__=='__main__':
    build()
