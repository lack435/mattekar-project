"""Import permanently snowcapped schist boulders outside PIE."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from autumn_birch_material import custom
import authored_roof_weather
from material_graph_edit import clear_expressions
import material_weather_intent
from temperate_conifer_authored_lods import install
from tree_mesh_import import import_mesh


ROOT = '/Game/Mattekar/Rendition/WorldArt/SnowRocks'
SOURCE = Path(unreal.Paths.project_dir())/'SourceArt'/ROOT.removeprefix('/Game/')
ASSETS = ('snow-crag-pair', 'snow-crag', 'floe-crag-pair', 'floe-bluff-pair', 'floe-crag')


def check(record, path):
    if hashlib.sha256(path.read_bytes()).hexdigest() != record['sha256']:
        raise ValueError('Stone source mismatch ' + str(path))
    return path


def windward(mat, sample, color, xy, height):
    mel = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    nodes = []
    for name, projection in (('Side', 'float2(1-XY.y,-Z.x)'), ('Front', 'float2(XY.x,-Z.x)'),
                             ('Crown', 'float2(XY.x,XY.y)')):
        nodes.append(sample(name+' breaks', 'return '+projection+'*.86;'))
        nodes.append(sample(name+' grain', 'return '+projection+'*.46;'))
    x, a, y, b, z, c = nodes
    inputs = [('X', x, ''), ('Y', y, ''), ('Z', z, ''), ('A', a, ''), ('B', b, ''), ('C', c, ''),
              ('Ax', a, 'A'), ('Ay', b, 'A'), ('Az', c, 'A'), ('Mask', color, ''),
              ('WX', color, 'A'), ('Ht', height, ''), ('Plan', xy, '')]
    layers = """
float3 P = float3(Plan,Ht.x);
float3 W = saturate(float3(WX, 1-WX-Ht.y, Ht.y));
W *= W;
W /= max(.001, W.x+W.y+W.z);
float3 Face = W.x*X + W.y*Y + W.z*Z;
float3 Wide = W.x*A + W.y*B + W.z*C;
float Mica = dot(W,float3(Ax,Ay,Az));
float Flake = lerp(Face.r,Mica,.31);
float Edge = Mask.r*13+3.8*(Wide.b-.29);
float Rock = saturate(Edge-7.8);
float Contact = saturate(1-abs(Edge-8.1));
float Firn = saturate(1.55*Face.b-.66);
float Snow = saturate(4.3*(Mask.b+1.53*(.48*Face.b*Face.b+.25)-1.41)+.48);
float Air = saturate(4.9*Face.g*Face.g-.79);
"""
    tint = custom(mat, 'Gneiss, fracture ice and wind crust', layers+"""
float3 Mineral = min(.55,float3(1.17,1.08,.99)*pow(max(.01,Flake),2.2)+float3(.030,.029,.029));
float3 Blue = lerp(float3(.014,.051,.095),float3(.139,.39,.56),saturate(2.55*Face.g-.51));
float3 Cloud = Blue + (.025+.09*Wide.g)*Firn;
float3 Ice = lerp(Cloud,float3(.83,.92,1),Air);
float3 Join = lerp(Ice,Mineral,Rock)*(1-.52*Contact);
float3 Powder = lerp(float3(.39,.46,.54),float3(.92,.956,.995),.68*Firn+.32*Wide.b);
return lerp(Join,Powder,Snow);
""", inputs)
    # Derive a metric slope from the same mineral scars and crust. Keep
    # gradients off the material boundary and fade when a pixel covers a chip.
    slope = custom(mat, 'Fractures and small frost ridges', layers+"""
float3 DX = ddx(P), DY = ddy(P);
float3 N = cross(DX,DY);
float Area = max(dot(N,N),1e-18);
float3 Relief = float3(.003*Face.g, .0031*Flake, .0038*Face.b);
float3 Weights = float3((1-Snow)*(1-Rock), (1-Snow)*Rock, Snow);
float3 G = (cross(DY,N)*dot(Weights,ddx(Relief)) + cross(N,DX)*dot(Weights,ddy(Relief)))/Area;
return clamp(-G,-.52,.52);
""", inputs)
    transform = mel.create_material_expression(mat, unreal.MaterialExpressionTransform)
    transform.set_editor_property('transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
    transform.set_editor_property('transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_TANGENT)
    assert mel.connect_material_expressions(slope, '', transform, '')
    normal = custom(mat, 'Windward relief', 'return normalize(float3(Gradient.xy,1));',
                    [('Gradient', transform, '')])
    rough = custom(mat, 'Frost and exposed ice', layers+"""
return lerp(lerp(.40+.13*Firn,.79-.14*Flake,Rock),.84,Snow);
""", inputs, unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    for node, channel in ((tint, prop.MP_BASE_COLOR), (normal, prop.MP_NORMAL), (rough, prop.MP_ROUGHNESS)):
        assert mel.connect_material_property(node, '', channel)


def surface(tools, path):
    task = unreal.AssetImportTask()
    task.filename = str(path)
    task.destination_path = ROOT
    task.automated = True
    task.replace_existing = True
    tools.import_asset_tasks([task])
    library = unreal.EditorAssetLibrary
    texture = unreal.load_asset(ROOT+'/'+path.stem)
    texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
    texture.set_editor_property('srgb', False)
    assert library.save_loaded_asset(texture, only_if_is_dirty=False)
    name = 'M_WindwardCrag'
    mat = (unreal.load_asset(ROOT+'/'+name) if library.does_asset_exist(ROOT+'/'+name)
           else tools.create_asset(name, ROOT, unreal.Material, unreal.MaterialFactoryNew()))
    clear_expressions(mat)
    mat.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mat.set_editor_property('dithered_lod_transition', True)
    mel = unreal.MaterialEditingLibrary

    def expr(cls):
        return mel.create_material_expression(mat, cls)

    color = expr(unreal.MaterialExpressionVertexColor)
    xy = expr(unreal.MaterialExpressionTextureCoordinate)
    height = expr(unreal.MaterialExpressionTextureCoordinate)
    height.set_editor_property('coordinate_index', 1)

    def sample(label, code):
        coords = custom(mat, label, code, [('XY', xy, ''), ('Z', height, '')],
                        unreal.CustomMaterialOutputType.CMOT_FLOAT2)
        node = expr(unreal.MaterialExpressionTextureSample)
        node.set_editor_property('texture', texture)
        node.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        assert mel.connect_material_expressions(coords, '', node, 'UVs')
        return node

    windward(mat, sample, color, xy, height)
    material_weather_intent.exterior(mat, dict(authored_roof_weather.STONE, SurfacePorosity=.49,
                                               SurfaceWetDarkeningTarget=.72, SurfaceWetRoughnessTarget=.35))
    assert library.save_loaded_asset(mat, only_if_is_dirty=False)
    return mat


def build(assets):
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing')
    from import_cottage_props import save
    material = None
    for asset in assets:
        record = json.loads((SOURCE/(asset+'.provenance.json')).read_bytes())
        glb = check(record['export'], SOURCE/(asset+'.glb'))
        check(record['promotion'], SOURCE/(asset+'.mesh.json'))
        tile = check(record['surface'], SOURCE/record['surface']['atlas'])
        if tile.name != 'T_Windward.png':
            raise ValueError('Unexpected snow rock tile ' + str(tile))
        if material is None:
            material = surface(unreal.AssetToolsHelpers.get_asset_tools(), tile)
        mesh = import_mesh(ROOT, asset, glb)
        editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
        # Discard only the importer's simple hulls, which bridge the gaps.
        # AcUtil::EnableCameraCollision uses complex triangles for queries.
        # AcCore resolves gameplay collision from native setup and BSP data.
        editor.remove_collisions(mesh)
        mesh.set_editor_property('static_materials', [unreal.StaticMaterial(
            material_interface=material, material_slot_name='SnowRock')])
        install(mesh)
        for level in range(len(record['lod']['screen_sizes'])):
            # Projection in metres, without the wind pivots that need full precision.
            settings = editor.get_lod_build_settings(mesh, level)
            settings.use_full_precision_u_vs = False
            editor.set_lod_build_settings(mesh, level, settings)
            name = asset+(f'-lod{level}' if level else '')
            spec = json.loads((SOURCE/(name+'.provenance.json')).read_bytes())
            if editor.get_num_uv_channels(mesh, level) != 2 or mesh.get_num_triangles(level) != spec['geometry']['triangles']:
                raise RuntimeError('Lost topology or projection in '+name)
        save(mesh)
        unreal.log('SNOW_ROCK_SAVED '+mesh.get_path_name())


if '--asset' in sys.argv:
    selected = sys.argv[sys.argv.index('--asset')+1]
    if selected not in ASSETS:
        raise ValueError('Unknown snow rock ' + selected)
    build((selected,))
else:
    build(('snow-crag',) if '--trial-only' in sys.argv else ASSETS)
