"""Import an authored temperate World Art tree from public SourceArt.

Run as a PythonScript commandlet with the editor closed, or in a running editor outside PIE.
No art-lab dependency. The editor's save hook authors the master's surface tier set when the
master is saved (issue #4591).
"""
import hashlib
import json
import struct
from pathlib import Path
import sys
import unreal
sys.path.insert(0,str(Path(__file__).resolve().parent))
from material_graph_edit import clear_expressions

if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() is not None:
    raise RuntimeError('Stop PIE before importing authored trees')

asset=globals().get('TREE_ASSET','temperate-wind-conifer')
folder=globals().get('TREE_FOLDER','TemperateWind')
material_name=globals().get('TREE_MATERIAL','M_TemperateWindTree')
source=Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt'/folder
material_only=globals().get('TREE_MATERIAL_ONLY',False)
def source_record(asset):
    record=json.loads((source/(asset+'.provenance.json')).read_text())
    glb=source/(asset+'.glb')
    assert record['provenance']=='ProjectAuthored' and record['spdx_license']=='MIT'
    glb_bytes=glb.read_bytes()
    assert hashlib.sha256(glb_bytes).hexdigest()==record['export']['sha256']
    assert hashlib.sha256((source/(asset+'.mesh.json')).read_bytes()).hexdigest()==record['promotion']['sha256']
    json_size=struct.unpack_from('<I',glb_bytes,12)[0]
    glb_doc=json.loads(glb_bytes[20:20+json_size])
    for primitive in glb_doc['meshes'][0]['primitives']:
        colors=glb_doc['accessors'][primitive['attributes']['COLOR_0']]
        if colors['type']!='VEC4':
            raise RuntimeError('Conifer GLB must preserve vertex alpha for anchored trunk motion')
    if 'crown_atlas' in record and not material_only:
        from painted_broadleaf import COMPACT_TREES, prepare_elder_glb
        if asset in COMPACT_TREES:
            glb=prepare_elder_glb(glb,glb_bytes,glb_doc,28+json_size)
    return record,glb


record,glb=source_record(asset)
root='/Game/Mattekar/Rendition/WorldArt/'+folder
tools=unreal.AssetToolsHelpers.get_asset_tools()


from tree_mesh_import import import_mesh, warn_mesh_budget
mesh=None if material_only else import_mesh(root, asset, glb, nanite_enabled=globals().get('TREE_NANITE', False),
                                            nanite_shape=globals().get('TREE_NANITE_SHAPE', 'preserve_area'))
mel=unreal.MaterialEditingLibrary
name=material_name
material=unreal.load_asset(root+'/'+name)
if material is None:
    material=tools.create_asset(name,root,unreal.Material,unreal.MaterialFactoryNew())
clear_expressions(material)
assert not mel.get_material_expressions(material), 'Tree material graph did not clear'
# Clearing the graph removes the old seasonal mask but keeps its blend mode.
# Rebuild from opaque before adding the cutout or seasonal response below.
material.set_editor_property('blend_mode', unreal.BlendMode.BLEND_OPAQUE)
material.set_editor_property('two_sided',True)
# Foliage masters crossfade between LODs when GPU instance-culling fade is enabled (#9873).
material.set_editor_property('dithered_lod_transition',
    bool(record.get('lod',{}).get('dithered_transition', True)))
mel.set_material_usage(material,unreal.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)
if globals().get('TREE_NANITE',False):
    # A cooked game cannot add usages: without this flag the Nanite audit rejects the
    # material, the mesh silently takes the classic proxy and the measurement compares nothing.
    mel.set_material_usage(material,unreal.MaterialUsage.MATUSAGE_NANITE)
material.set_editor_property('shading_model',unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
def node(cls,x,y):
    return mel.create_material_expression(material,cls,x,y)
def scalar(value,x,y):
    n=node(unreal.MaterialExpressionConstant,x,y)
    n.set_editor_property('r',value)
    return n
color=node(unreal.MaterialExpressionVertexColor,-600,0)
assert mel.connect_material_property(color,'',unreal.MaterialProperty.MP_BASE_COLOR)
assert mel.connect_material_property(color,'',unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
mel.connect_material_property(scalar(.9,-600,120),'',unreal.MaterialProperty.MP_ROUGHNESS)
mel.connect_material_property(scalar(.15,-600,180),'',unreal.MaterialProperty.MP_SPECULAR)
from biome_motion_material import biome_motion_mf_state, build_biome_motion_mf, world_art_pins
# Every tree and foliage master shares this function: importing one tree must not
# re-save it. A generator change is rebuilt deliberately by regenerate_biome_motion.py.
weather_mpc='/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather'
motion_state=biome_motion_mf_state(weather_mpc)
if motion_state=='missing':
    build_biome_motion_mf(tools,weather_mpc)
elif motion_state=='stale':
    unreal.log_warning('WIND_TREE_IMPORT MF_AcBiomeMotion is stale relative to '
                       'biome_motion_material.py; using the saved function. '
                       'Rebuild it with regenerate_biome_motion.py.')
motion=node(unreal.MaterialExpressionMaterialFunctionCall,-100,300)
motion.set_material_function(unreal.load_asset('/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion'))
for index,(pin,value) in enumerate([('Archetype',.25),('CalmBreeze',0),('Rooted',1),('RootHeightCm',1),('MaximumOffsetCm',60)]+list(world_art_pins(name).items())):
    assert mel.connect_material_expressions(scalar(value,-500,300+index*70),'',motion,pin)
# Decode authored per-bough pivots. Every vertex in a bough (wood and needles)
# has the same pivot and rest direction; vertex alpha only selects rigid trunk.
def custom(description,code,connections,x,y):
    n=node(unreal.MaterialExpressionCustom,x,y)
    n.set_editor_property('description',description)
    n.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs=[]
    for key,src,output in connections:
        item=unreal.CustomInput()
        item.set_editor_property('input_name',key)
        inputs.append(item)
    n.set_editor_property('inputs',inputs)
    n.set_editor_property('code',code)
    for key,src,output in connections:
        assert mel.connect_material_expressions(src,output,n,key)
    return n
uv1=node(unreal.MaterialExpressionTextureCoordinate,-1000,800)
uv1.set_editor_property('coordinate_index',1)
uv2=node(unreal.MaterialExpressionTextureCoordinate,-1000,900)
uv2.set_editor_property('coordinate_index',2)
pivot=custom('Branch pivot in centimetres','return float3(XY.xy,ZA.x)*100.0;',
             [('XY',uv1,''),('ZA',uv2,'')],-700,800)
end=custom('Branch rest direction endpoint',
           'float a=ZA.y*6.2831853; return Pivot+float3(cos(a),sin(a),0)*100.0;',
           [('Pivot',pivot,''),('ZA',uv2,'')],-500,900)
def instance_world(src,x,y):
    n=node(unreal.MaterialExpressionTransformPosition,x,y)
    n.set_editor_property('transform_source_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
    n.set_editor_property('transform_type',unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
    assert mel.connect_material_expressions(src,'',n,'')
    return n
pivot_world=instance_world(pivot,-250,800)
end_world=instance_world(end,-250,950)
assert mel.connect_material_expressions(pivot_world,'',motion,'WindSamplePosition')
world=node(unreal.MaterialExpressionWorldPosition,-250,1100)
rotate=custom('Bough rotation about fixed trunk attachment',"""
float3 Rest=normalize(End-Pivot);
// Drag turns the bough around its attachment. A small vertical load gives
// branches parallel to the prevailing wind some lift/release as well.
float3 Load=Force+float3(0,0,-length(Force.xy)*0.30);
float3 Torque=cross(Rest,Load);
float Amount=length(Torque);
float3 Axis=Torque/max(Amount,0.0001);
float Angle=min(Amount/350.0,0.22)*saturate(Mask);
float3 R=Position-Pivot;
float S=sin(Angle), C=cos(Angle);
return R*(C-1)+cross(Axis,R)*S+Axis*dot(Axis,R)*(1-C);
""",[('End',end_world,''),('Pivot',pivot_world,''),('Force',motion,'WorldPositionOffset'),
       ('Mask',color,'A'),('Position',world,'')],200,700)
assert mel.connect_material_property(rotate,'',unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
surface_color=color
young_fir=asset in ('temperate-perky-sapling','temperate-perky-large-sapling')
snowy_young_fir=asset in ('snow-laden-sapling','snow-laden-large-sapling')
if 'needle_atlas' in record:
    atlas_record=record['needle_atlas']
    atlas_file=source/atlas_record['file']
    assert hashlib.sha256(atlas_file.read_bytes()).hexdigest()==atlas_record['sha256']
    from tree_needle_atlas import import_needle_atlas
    texture=import_needle_atlas(tools,root,atlas_file)
    sample=node(unreal.MaterialExpressionTextureSample,-1000,-200)
    sample.set_editor_property('texture',texture)
    palette=atlas_record['palette']
    leaf='Atlas.rgb'
    if palette=='blue':
        leaf='Atlas.rgb*float3(.83,.89,1.32)'
    elif palette=='ochre':
        leaf='float3(Atlas.g*.74,Atlas.g*.79,Atlas.b*.40)'
    elif palette=='weathered':
        # The separate hanging-crown candidate encodes per-spray warmth in R,
        # lightness in B, and a fixed green foliage marker. Alpha remains wind.
        leaf=('Atlas.rgb*lerp(float3(.38,.48,.28),float3(1.05,.29,.10),'
              'saturate(Color.r*2.5))*saturate(Color.b*2.0)')
    elif palette=='healthy':
        leaf=('Atlas.rgb*lerp(float3(.36,.64,.40),float3(.64,.79,.30),'
              'saturate(Color.r*2.5))*saturate(Color.b*2.0)')
    if palette in ('weathered','healthy') and 'tint' in atlas_record:
        # Recipe-authored ramp for this variant, matched to its retail tree's colour.
        low=','.join('%.4g'%float(v) for v in atlas_record['tint']['low'])
        high=','.join('%.4g'%float(v) for v in atlas_record['tint']['high'])
        leaf=('Atlas.rgb*lerp(float3('+low+'),float3('+high+'),'
              'saturate(Color.r*2.5))*saturate(Color.b*2.0)')
    cutout='return lerp(1.0,Atlas.a,step(Color.r,Color.g));'
    if snowy_young_fir:
        # Round off the squared base of each woody shoot on the shared
        # five-strip atlas. Keep the opacity and length of the needles.
        cutout='''
float2 Texel = Parameters.TexCoords[0].xy * 1024.0;
float Stem = Texel.x < 392 ? (Texel.x < 196 ? 98 : 294) :
             (Texel.x < 596 ? 494 : (Texel.x < 740 ? 668 : 882));
float Edge = abs(Texel.x - Stem);
float Tip = saturate((999.0 - Texel.y) - 0.42 * Edge * Edge);
return lerp(1.0, Atlas.a * lerp(1.0, Tip, smoothstep(984,993,Texel.y)), step(Color.r,Color.g));
'''
    if asset=='temperate-fine-sapling':
        leaf='lerp('+leaf+',float3(.025,.065,.018),step(.75,Color.g))'
        cutout='return lerp(lerp(1.0,Atlas.a,step(Color.r,Color.g)),1.0,step(.75,Color.g));'
    age=atlas_record.get('age_by_scale')
    if age and palette in ('weathered','healthy') and 'tint' in atlas_record:
        # Older, larger placements: each instance's placed scale shifts the recipe ramp
        # toward yellow/brown; warmer sprays age first so the crown stays mottled.
        def vec(v):
            return ','.join('%.4g'%float(x) for x in v)
        origin=node(unreal.MaterialExpressionConstant3Vector,-1500,-420)
        up=node(unreal.MaterialExpressionConstant3Vector,-1500,-340)
        up.set_editor_property('constant',unreal.LinearColor(0,0,100,0))
        scale=custom('Instance placement scale','return length(Up-Origin)/100.0;',
            [('Up',instance_world(up,-1300,-340),''),('Origin',instance_world(origin,-1300,-420),'')],
            -1100,-380)
        lo,hi=age['scale_range']
        code=('float3 T=lerp(float3('+low+'),float3('+high+'),saturate(Color.r*2.5));'
              'float Age=smoothstep(%.4g,%.4g,Scale.x)*%.4g;'%(lo,hi,age['amount'])+
              'float3 Aged=lerp(float3('+vec(age['yellow'])+'),float3('+vec(age['brown'])+'),'
              'saturate(Color.r*2.5));'
              'T=lerp(T,Aged,Age*saturate(0.35+Color.r*1.6));'
              'return lerp(Color.rgb,Atlas.rgb*T*saturate(Color.b*2.0),step(Color.r,Color.g));')
        surface_color=custom('Baked original needle color',code,
            [('Color',color,''),('Atlas',sample,'RGBA'),('Scale',scale,'')],-600,-200)
    else:
        surface_color=custom('Baked original needle color',
            'return lerp(Color.rgb,'+leaf+',step(Color.r,Color.g));',
            [('Color',color,''),('Atlas',sample,'RGBA')],-600,-200)
    opacity=custom('Needle cutout; woody geometry remains opaque',
        cutout,
        [('Color',color,''),('Atlas',sample,'RGBA')],-400,-100)
    material.set_editor_property('blend_mode',unreal.BlendMode.BLEND_MASKED)
    material.set_editor_property('opacity_mask_clip_value',.333)
    assert mel.connect_material_property(opacity,'',unreal.MaterialProperty.MP_OPACITY_MASK)
    assert mel.connect_material_property(surface_color,'',unreal.MaterialProperty.MP_BASE_COLOR)
    assert mel.connect_material_property(surface_color,'',unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
if 'crown_atlas' in record:
    from painted_broadleaf import surface
    surface(material, color, record['crown_atlas'], source, root, asset)
elif young_fir or snowy_young_fir:
    from young_fir_bark import add_bark
    add_bark(tools,root,source,record,material,surface_color,color)
elif globals().get('TREE_BARK',True):
    if 'bark_textures' in record:
        from tiered_fir_bark_material import add_textured_bark
        add_textured_bark(tools,root,source,record,material,surface_color,mask_color=color)
    else:
        from conifer_cylindrical_bark import CYLINDRICAL_BARK_CONIFERS, add_cylindrical_fir_bark
        if asset in CYLINDRICAL_BARK_CONIFERS:
            wraps, v_cm = CYLINDRICAL_BARK_CONIFERS[asset]
            add_cylindrical_fir_bark(tools,root,material,surface_color,mask_color=color,
                                     trunk_wraps=wraps,trunk_v_cm=v_cm)
        else:
            from temperate_tree_bark_material import add_bark
            add_bark(material,surface_color,mask_color=color)
if asset=='temperate-wind-broadleaf':
    from temperate_broadleaf_material import apply
    apply(material)
assert unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(material, True)
if asset=='temperate-world-fern':
    from world_fern_surface import apply as apply_fern_surface
    apply_fern_surface(material, source, root, record)
if record.get('needle_atlas',{}).get('palette') in ('weathered','healthy'):
    from weathered_fir_material import apply as apply_weathered_fir
    apply_weathered_fir(material, sky='sky_visibility' in record)
if record.get('needle_atlas',{}).get('snow'):
    from conifer_snow_material import FOOT_DRIFT_CONIFERS, apply as apply_snow
    apply_snow(material, record['needle_atlas']['snow'], foot_drift=asset in FOOT_DRIFT_CONIFERS)
if asset=='temperate-weathered-great-fir':
    from temperate_tree_bark_material import darken_great_fir_bark
    darken_great_fir_bark(material)
from temperate_conifer_coverage import COVERAGE_CONIFERS, apply as preserve_crown_coverage
if asset in COVERAGE_CONIFERS:
    preserve_crown_coverage(material,mel.get_material_property_input_node(material,unreal.MaterialProperty.MP_OPACITY_MASK))
if asset in ('temperate-low-bush', 'temperate-violet-bush'):
    from temperate_bush_motion import compose as compose_bush_motion
    compose_bush_motion(material)
# Last, over the finished colour and motion: the winter response (ADR 0062, #7915).
from seasonal_vegetation_material import apply as apply_winter
apply_winter(material, asset)
mel.recompile_material(material)
import material_weather_intent
material_weather_intent.clear(material)
if material_only:
    if not unreal.EditorAssetLibrary.save_loaded_asset(material,only_if_is_dirty=False):
        raise RuntimeError('Tree material save failed')
    unreal.log('WIND_TREE_MATERIAL PASS '+material.get_path_name())


def finish_mesh(mesh, asset, record):
    """Bind the material, build the LOD chain and save both assets."""
    if asset == 'temperate-woodland-broadleaf-tree' and 'crown_atlas' in record:
        # Interchange retains the former separate leaf slot on reimport.
        # Each new level uses a single masked bark-and-shoots section.
        slots = mesh.get_editor_property('static_materials')
        if len(slots) > 1:
            assert mesh.get_num_sections(0) == 1
            mesh.set_editor_property('static_materials', [slots[0]])
    mesh.set_material(0,material)
    if 'needle_atlas' in record:
        for index in range(len(mesh.get_editor_property('static_materials'))):
            mesh.set_material(index,material)
    motion_bound=max(140,record.get('geometry',{}).get('maximum_wind_offset_cm',140))
    mesh.set_editor_property('positive_bounds_extension',unreal.Vector(motion_bound,motion_bound,motion_bound))
    mesh.set_editor_property('negative_bounds_extension',unreal.Vector(motion_bound,motion_bound,motion_bound))
    import creature_tree_picking
    creature_tree_picking.apply(mesh, asset)
    from temperate_tree_lods import build_lods
    build_lods(mesh, needle_cards='needle_atlas' in record)
    if 'camera_query_lod' in record.get('lod',{}):
        mesh.set_editor_property('lod_for_collision',record['lod']['camera_query_lod'])
    # Rebuilding the chain drops the impostor card; put a previous bake back and say
    # when the bake predates this LOD0 (bake_tree_impostors.py refreshes it).
    from tree_impostor import reattach as reattach_impostor
    reattach_impostor(mesh, record)
    if 'crown_atlas' in record:
        from painted_broadleaf import compact_near_uvs
        compact_near_uvs(mesh)
    warn_mesh_budget(mesh)
    for saved_asset in (material,mesh):
        if not unreal.EditorAssetLibrary.save_loaded_asset(saved_asset,only_if_is_dirty=False):
            raise RuntimeError('Tree asset save failed')
    unreal.log('WIND_TREE_IMPORT PASS '+mesh.get_path_name()+' bounds='+str(mesh.get_bounding_box())+
               (' STALE_SHARED=MF_AcBiomeMotion' if motion_state=='stale' else ''))


if not material_only:
    finish_mesh(mesh, asset, record)
    if 'crown_atlas' in record:
        from painted_broadleaf import FORMS
        variant = FORMS[asset]
        variant_record, variant_glb = source_record(variant)
        variant_mesh = import_mesh(root, variant, variant_glb, nanite_enabled=False)
        finish_mesh(variant_mesh, variant, variant_record)
    elif young_fir:
        variant = asset + '-v1'
        variant_record, variant_glb = source_record(variant)
        variant_mesh = import_mesh(root, variant, variant_glb, nanite_enabled=False)
        finish_mesh(variant_mesh, variant, variant_record)
    elif asset == 'temperate-wind-broadleaf':
        # Both forms share their seasonal response, atlas and wind graph.
        variant = asset + '-west'
        variant_record, variant_glb = source_record(variant)
        variant_mesh = import_mesh(root, variant, variant_glb, nanite_enabled=False)
        finish_mesh(variant_mesh, variant, variant_record)
    elif asset in ('temperate-perky-tiered-fir', 'snow-laden-tiered-fir'):
        # Both placement variants share the master, needle atlas and vertical pine bark.
        variant = asset + '-v1'
        variant_record, variant_glb = source_record(variant)
        variant_mesh = import_mesh(root, variant, variant_glb, nanite_enabled=False)
        finish_mesh(variant_mesh, variant, variant_record)
master=root+'/'+name
