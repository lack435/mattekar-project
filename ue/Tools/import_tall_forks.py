"""Import the three TallForks from public authored exports, outside PIE."""
import json
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[1]))
import material_weather_intent
import swamp_yellow_tree_material
import temperate_conifer_authored_lods
import tree_mesh_import
import seasonal_vegetation_material as seasons
from material_graph_edit import batch, quiet, require_no_play_session
from tools.world_art import temperate_tree_catalog as trees

ROOT = '/Game/Mattekar/Rendition/WorldArt/TallForks'
WETLAND = '/Game/Mattekar/Rendition/WorldArt/TemperateCorner/'
SOURCE = trees.SOURCE.with_name('TallForks')


MARGIN = """
float t = saturate(1-UV.y);
float x = 2*UV.x-1;
float seed = frac(Color.g*127.1);
float envelope = saturate(4*t*(1-t));
float side = pow(envelope,.64+.21*t)*(.98-.22*t+.04*seed);
float fine = 1-smoothstep(.011,.054,fwidth(t));
side *= .964+fine*(.024*sin(91*t+seed*5+x)+.012*sin(148*t+x*4));
x += .067*sin(5*t+seed*6)*envelope;
return saturate(.333+(side-abs(x))/clamp(fwidth(x),.02,.35));
"""

RELIEF = """
float3 N=normalize(Normal);
float3 X=ddx(P), Y=ddy(P);
float3 S=cross(Y,N), T=cross(N,X);
float D=dot(X,S);
float x=2*UV.x-1, v=1-UV.y;
float filterWidth=max(length(ddx(UV)),length(ddy(UV)));
float detail=1-smoothstep(.015,.09,filterWidth);
float rib=(1-smoothstep(.0,.12,abs(x)))*(.96-.58*v);
float grain=dot(Pigment.rgb,float3(.22,.71,.07));
float H=detail*(.26*rib+5.5*grain);
float3 G=(S*ddx(H)+T*ddy(H))*sign(D)/max(abs(D),.0001);
float3 across=(S*ddx(x)+T*ddy(x))*sign(D);
across*=rsqrt(max(dot(across,across),1e-12));
float roll=.65*x+.14*sin(7*v+x*4)+.13*sin(17*v-x*4);
return normalize(N+1.05*roll*across-G);
"""


def shape_leaves(material):
    editing = unreal.MaterialEditingLibrary
    for description, code in (
            ('Wetland Leaves saved surface', (SOURCE/'fork_leaf.hlsl').read_text(encoding='ascii')),
            ('Wetland Leaves normal', RELIEF),
            ('Only leaves transmit light', 'return Color*(.44+.17*abs(2*UV.x-1));')):
        quiet(seasons.find_custom(material, description), 'code', code)
    uv = editing.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate)
    # Retain the family's spring shift but restore small variations on the
    # newly flushed blades, where the seasonal palette compresses contrast.
    for prop, suffix in ((unreal.MaterialProperty.MP_BASE_COLOR, ''),
                         (unreal.MaterialProperty.MP_SUBSURFACE_COLOR, ' transmission')):
        season = seasons.find_custom(material, seasons.WETLAND_DUSTING + suffix)
        growth = seasons.pins(material, season)['Growth']
        pigment = seasons.find_custom(material, 'Wetland Leaves saved surface')
        node = seasons.custom_node(
            material, 'Spring lamina' + suffix,
            'float x=2*UV.x-1; float t=UV.y; '
            'float3 flesh=saturate(15*Pigment); '
            'float curl=.11*sin(6*t+5*x+.53*sin(15*t)); '
            'float3 tint=.59+1.12*flesh+.22*x*x+curl; '
            'float width=max(length(ddx(UV)),length(ddy(UV))); '
            'return Surface*lerp(1,tint,Growth.x*(1-smoothstep(.015,.10,width)));',
            [('Surface', season, ''), ('Growth', growth, ''), ('UV', uv, ''), ('Pigment', pigment, '')],
            unreal.CustomMaterialOutputType.CMOT_FLOAT3, 3680, 1600 if suffix else 1500)
        if not editing.connect_material_property(node, '', prop):
            raise RuntimeError('Cannot wire spring lamina' + suffix)
    vertex = next(n for n in editing.get_material_expressions(material)
                  if isinstance(n, unreal.MaterialExpressionVertexColor))
    outline = seasons.custom_node(material, 'Fork blade margin', MARGIN,
                                  [('UV', uv, ''), ('Color', vertex, '')],
                                  unreal.CustomMaterialOutputType.CMOT_FLOAT1, 2450, 2500)
    # Cut the blade before the shared bough-by-bough seasonal shedding gate.
    mask = seasons.find_custom(material, seasons.CROWN_MASK)
    if not editing.connect_material_expressions(outline, '', mask, 'Surface'):
        raise RuntimeError('Cannot wire blade shape into wetland shedding')


def shape_bark(material, shader):
    editing = unreal.MaterialEditingLibrary
    pigment = seasons.find_custom(material, 'Wetland Bark saved surface')
    if shader in ('river_bark.hlsl', 'high_fan_bark.hlsl'):
        return

    # Strictly matte rough fibrous bark (0.88-0.97 dry roughness + low specular -> ZERO varnished timber sheen!)
    film = seasons.find_custom(material, 'Vegetation moving water film')
    dry = seasons.pins(material, film)['DryRoughness']
    roughness = seasons.custom_node(
        material, 'Broken red bark sheen',
        'return lerp(.97,.88,smoothstep(.18,.82,Plate.a));',
        [('Plate', pigment, '')], unreal.CustomMaterialOutputType.CMOT_FLOAT1, 2000, 1610)
    switch = editing.get_material_property_input_node(material, unreal.MaterialProperty.MP_ROUGHNESS)
    if (seasons.pins(material, switch).get('False') != dry
            or not editing.connect_material_expressions(roughness, '', film, 'DryRoughness')
            or not editing.connect_material_expressions(roughness, '', switch, 'False')):
        raise RuntimeError('Cannot connect wetland roughness')
    spec = editing.create_material_expression(material, unreal.MaterialExpressionConstant)
    quiet(spec, 'r', 0.12)
    if not editing.connect_material_property(spec, '', unreal.MaterialProperty.MP_SPECULAR):
        raise RuntimeError('Cannot connect matte red bark specular')


def finish(name, shader=None):
    path = ROOT+'/'+name
    library = unreal.EditorAssetLibrary
    material = unreal.load_asset(path) if library.does_asset_exist(path) else (
        unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, ROOT, unreal.Material, unreal.MaterialFactoryNew()))
    textures = WETLAND+'temperate-swamp-yellow-tree/Textures/'
    detail = unreal.load_asset(textures+('T_SwampYellowBark' if shader else 'T_SwampYellowLeafDetail'))
    if not detail:
        raise RuntimeError('Missing wetland detail for '+name)
    with batch(material) as graph:
        if shader:
            swamp_yellow_tree_material.build(
                material, 'Bark', detail, None, (SOURCE/shader).read_text(encoding='ascii'))
            shape_bark(material, shader)
        else:
            swamp_yellow_tree_material.build(material, 'Leaves', None, detail, None)
            shape_leaves(material)
    if graph.errors:
        raise RuntimeError(f'Cannot compile {path}: {graph.errors}')
    material_weather_intent.require(material, path)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors or not library.save_loaded_asset(material, only_if_is_dirty=False):
        raise RuntimeError(f'Cannot save {path}: {errors}')
    return material


def install(asset, bark, leaves):
    mesh = tree_mesh_import.import_mesh(ROOT, asset, SOURCE/(asset+'.glb'))
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for index, material in enumerate((bark, leaves)):
        mesh.set_material(index, material)
        editor.set_lod_material_slot(mesh, 0, index, index)
    mesh.set_editor_property('static_materials', mesh.get_editor_property('static_materials')[:2])
    temperate_conifer_authored_lods.install(mesh)
    editor.remove_collisions(mesh)
    editor_count = mesh.get_num_lods()
    mesh.set_editor_property('lod_for_collision', editor_count-1)
    for name in ('positive_bounds_extension', 'negative_bounds_extension'):
        mesh.set_editor_property(name, unreal.Vector(100, 100, 100))
    levels = json.loads((SOURCE/(asset+'.provenance.json')).read_bytes())['lod']['screen_sizes']
    if len(levels) != editor_count:
        raise RuntimeError('Unexpected LOD count for '+asset)
    for level in range(editor_count):
        name = asset+(f'-lod{level}' if level else '')
        expected = json.loads((SOURCE/(name+'.provenance.json')).read_bytes())
        if (mesh.get_num_triangles(level) != expected['geometry']['triangles']
                or editor.get_num_uv_channels(mesh, level) != 3
                or [editor.get_lod_material_slot(mesh, level, i)
                    for i in range(mesh.get_num_sections(level))] != [0, 1]):
            raise RuntimeError('Incorrect triangle count, wind coordinates or slots on '+name)
    library = unreal.EditorAssetLibrary
    if not library.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError('Cannot save '+asset)
    stubs = ROOT+'/'+asset+'/Materials'
    if library.does_directory_exist(stubs) and not library.delete_directory(stubs):
        raise RuntimeError('Cannot remove generated GLB material stubs for '+asset)
    print('TALL_FORKS', asset, [mesh.get_num_triangles(i) for i in range(editor_count)])


def build():
    require_no_play_session('Importing TallForks')
    trees.build_specs()
    river_bark = finish('M_RiverForkBark', 'river_bark.hlsl')
    high_fan_bark = finish('M_HighFanBark', 'high_fan_bark.hlsl')
    red = finish('M_RedBole', 'red_bole.hlsl')
    legacy_leaves = None
    for model, asset in trees.TALL_FORKS.items():
        provenance = json.loads((SOURCE / (asset + '.provenance.json')).read_bytes())
        shared_leaf = provenance.get('surface', {}).get('shared_leaf_master')
        if shared_leaf:
            leaves = unreal.load_asset(shared_leaf)
            if not leaves:
                raise RuntimeError('Missing shared leaf master for ' + asset + ': ' + shared_leaf)
        else:
            if legacy_leaves is None:
                legacy_leaves = finish('M_ForkLeaves')
            leaves = legacy_leaves
        bark = (red if model == 0x02000A67 else
                high_fan_bark if model == 0x010021BC else river_bark)
        install(asset, bark, leaves)


if __name__ == '__main__':
    build()
