"""Import flowstone and slate outside PIE."""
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
import measured_lod_switches
import section_preserving_lods
import lod_budget
from tree_mesh_import import import_mesh


ROOT = '/Game/Mattekar/Rendition/WorldArt/DungeonSpikes'
SOURCE = Path(unreal.Paths.project_dir())/'SourceArt'/ROOT.removeprefix('/Game/')
ASSETS = [base+suffix for base in ('flowstone-tooth','slate-wedge') for suffix in ('','-v1','-v2')]


def check(record, path):
    if hashlib.sha256(path.read_bytes()).hexdigest() != record['sha256']:
        raise ValueError('Stone source mismatch ' + str(path))
    return path


def import_plate(tools, role, normal):
    name = 'T_FoldedStone_'+role
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE/(name+'.png'))
    task.destination_path = ROOT
    task.automated = True
    task.replace_existing = True
    tools.import_asset_tasks([task])
    texture = unreal.load_asset(ROOT+'/'+name)
    settings = unreal.TextureCompressionSettings
    texture.set_editor_property('compression_settings', settings.TC_NORMALMAP if normal else settings.TC_BC7)
    texture.set_editor_property('srgb', not normal)
    assert unreal.EditorAssetLibrary.save_loaded_asset(texture, only_if_is_dirty=False)
    return texture


def surface(tools):
    library = unreal.EditorAssetLibrary
    rock = import_plate(tools, 'Color', False)
    relief = import_plate(tools, 'Normal', True)
    name = 'M_FoldedStone'
    mat = (unreal.load_asset(ROOT+'/'+name) if library.does_asset_exist(ROOT+'/'+name)
           else tools.create_asset(name, ROOT, unreal.Material, unreal.MaterialFactoryNew()))
    clear_expressions(mat)
    mat.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mat.set_editor_property('dithered_lod_transition', True)
    mel = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty

    def expr(cls):
        return mel.create_material_expression(mat, cls)

    color = expr(unreal.MaterialExpressionVertexColor)
    xy = expr(unreal.MaterialExpressionTextureCoordinate)
    height = expr(unreal.MaterialExpressionTextureCoordinate)
    height.set_editor_property('coordinate_index', 1)

    # A separate pair of two-metre windows for each stone, at 1024
    # texels per metre. No projection crosses the atlas boundaries.
    inputs = [('Mask', color, ''), ('Kind', color, 'A'), ('Height', height, ''), ('Plan', xy, '')]
    modes = unreal.MaterialSamplerType
    mapping = """
float3 P = float3(Plan.x,1-Plan.y,Height.x);
// Undo the oblique UV projection used to avoid collapsing vertical lips.
P.xy -= Kind*Height.x*float2(.091,.428);
float Offset = .20*(Mask.b-.5);
float T = Kind>.5 ? (2.214-P.z)*.25 : .5+(1.52-P.z)*.25;
"""
    # Orthogonal stone axes from the sculpt's single family of beds.
    # Z cuts through leaves, X follows the strike. Keep both vertical
    # projections on the edge tile, the end grain on the broad tile.
    axes = """
float3 DipNormal = normalize(float3(.12,.96,1));
float3 Strike = normalize(float3(DipNormal.y,-DipNormal.x,0));
float3x3 Basis = float3x3(Strike,cross(DipNormal,Strike),DipNormal);
"""
    mapping += axes+"""
if (Kind<.5) {
    if (Mask.b<.25) P.y=(-P.y-.098405*(P.z-.04))/.986;
    P = mul(Basis,P);
    T = .5+(.86-P.z)*.378;
}
"""
    side = 'float2(Kind>.5 ? .25+(P.y+Offset)*.25 : .75+(P.y+.215)*.378,T)'
    face = 'float2(.75+(Kind>.5 ? (P.x-Offset)*.25 : (P.x+.055)*.378),T)'
    end = 'Kind>.5 ? float2(.25+.25*P.x,.25+.25*P.y) : float2(.25+.378*(P.x+.055),.75+.378*(P.y+.215))'
    for label, projection in (
            ('Side',side),
            ('Face',face),
            ('End',end)):
        coords = custom(mat, label, mapping+'return '+projection+';', inputs[:4],
                        unreal.CustomMaterialOutputType.CMOT_FLOAT2)
        for material, mode, prefix in ((rock,modes.SAMPLERTYPE_COLOR,'Rock'),
                                      (relief,modes.SAMPLERTYPE_NORMAL,'Slope')):
            node = expr(unreal.MaterialExpressionTextureSample)
            node.set_editor_property('texture', material)
            node.set_editor_property('sampler_type', mode)
            assert mel.connect_material_expressions(coords, '', node, 'UVs')
            inputs.append((prefix+label, node, ''))
            if prefix=='Rock':
                inputs.append(('Dry'+label, node, 'A'))

    # Blend projections on the smooth shading normal. A triangle normal
    # here draws an abrupt texture boundary across each curved curtain.
    axis = expr(unreal.MaterialExpressionConstant3Vector)
    axis.set_editor_property('constant', unreal.LinearColor(0.,0.,1.,1.))
    facing = expr(unreal.MaterialExpressionTransform)
    facing.set_editor_property('transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT)
    facing.set_editor_property('transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
    assert mel.connect_material_expressions(axis, '', facing, '')
    inputs.append(('Facing', facing, ''))

    layers = axes
    layers += """
float3 Local = float3(Plan.x,1-Plan.y,Height.x);
Local.xy -= Kind*Height.x*float2(.091,.428);
float3 Wall = Facing;
"""
    layers += """
if (Kind<.5) Wall=mul(Basis,Wall*float3(1,Mask.b<.25?1:-1,1));
"""
    layers += """
Wall = abs(Wall);
Wall *= rsqrt(max(dot(Wall,Wall),1e-20));
float3 W = Wall*Wall*smoothstep(.23,.66,Wall);
W /= max(.001,W.x+W.y+W.z);
float3 Rock = RockSide*W.x+RockFace*W.y+RockEnd*W.z;
float Pendant = step(.5,Kind);
float Taper = saturate((Local.z-.235)/1.64);
float2 Radial = float2(Local.x,Local.y+.055*(1-Taper));
float Core = length(Radial)/max(.06,Taper);
float Inside = (1-smoothstep(.22,.412,Core))*Pendant;
float Luma = dot(Rock,float3(.2126,.7152,.0722));
float Wet = Pendant*(1-smoothstep(.36,.74,Height.x+Luma-.06));
float3 Slope = float3(SlopeFace.x,0,-SlopeFace.y)*W.y
             +float3(0,SlopeSide.x,-SlopeSide.y)*W.x+float3(SlopeEnd.xy,0)*W.z;
float Dry = 1.;
float Film = 0.;
"""
    layers += """
Dry = dot(float3(DrySide,DryFace,DryEnd),W);
if (Pendant<.5) {
    Slope=mul(Slope,Basis);
    if (Mask.b<.25) Slope.y=-Slope.y;
    Film=.32;
} else {
    Slope *= .72+.21*Mask.g;
    Film=.31;
}
"""
    tint = custom(mat, 'Cleavage and wet flowstone', layers+"""
if (Pendant<.5) {
    // Preserve the broken-edge plate's iron traces. The neighbouring
    // face is bare slate, darkening only where another leaf occludes it.
    float Oxide = smoothstep(.008,.061,Rock.r-Rock.g)*(1-W.z);
    float3 Slate = lerp(Rock,Luma.xxx,.58)*float3(.937,1.,.969);
    Slate = lerp(Slate,Rock,Oxide);
    float Edge = smoothstep(.86,1.,Mask.r)*smoothstep(.092,.19,Luma);
    float Trace = smoothstep(.41,.78,Mask.r)*(1-W.z)*smoothstep(.115,.23,Luma);
    Slate = lerp(Slate,float3(.23,.138,.063),.61*Trace);
    float Contact = 1-smoothstep(.003,.053,Local.z+.093*(Luma-.095));
    return lerp(Slate*(1+.25*Edge),Slate*float3(.61,.55,.46),Contact)*(1-.46*Mask.g);
}
// Mineral colour belongs to short actual deposits in the plate.
// It appears most clearly on a water-polished crest.
float Crest = Mask.r;
float Hollow = Mask.g;
float3 Body = lerp(Rock,Luma.xxx,.53)*float3(.804,.982,.942);
float Mineral = smoothstep(.17,.36,Luma)*smoothstep(.004,.055,Rock.r-Rock.b)*Crest;
float3 Skin = lerp(Body,Rock*float3(1.08,1.02,.94),Mineral);
// The bead has a thin, continuous film. Fade the high-contrast lip
// of the scan out before it can read as a joint on the narrow tip.
float Bead = smoothstep(.578,.652,Local.z+.14*Local.x-.11*Local.y);
Skin = lerp(float3(.082,.095,.086)+.22*Body,Skin,Bead);
float Grade = .34+.66*smoothstep(.03,.72,Taper);
return Skin*Grade*(1-.58*Hollow)*(1-.39*Inside);
""", inputs)
    rough = custom(mat, 'Dry cleavage and wet drips', layers+"""
return lerp(Dry,.305,Wet);
""", inputs, unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    spec = custom(mat, 'Mineral film', layers+"""
return Film+Wet*.25;
""", inputs, unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    relief_code = 'return Slope*float3(1,-1,1);'
    slope = custom(mat, 'Stone relief and split beds', layers+relief_code, inputs)
    transform = expr(unreal.MaterialExpressionTransform)
    transform.set_editor_property('transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
    transform.set_editor_property('transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_TANGENT)
    assert mel.connect_material_expressions(slope, '', transform, '')
    normal = custom(mat, 'Fracture relief', 'return normalize(float3(Gradient.xy*1.04,1));',
                    [('Gradient', transform, '')])
    for node, channel in ((tint, prop.MP_BASE_COLOR), (normal, prop.MP_NORMAL),
                          (spec, prop.MP_SPECULAR), (rough, prop.MP_ROUGHNESS)):
        assert mel.connect_material_property(node, '', channel)
    material_weather_intent.exterior(mat, dict(authored_roof_weather.STONE, SurfacePorosity=.49,
                                               SurfaceWetDarkeningTarget=.72, SurfaceWetRoughnessTarget=.35))
    assert library.save_loaded_asset(mat, only_if_is_dirty=False)
    return mat


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing')
    material = None
    for asset in ASSETS:
        record = json.loads((SOURCE/(asset+'.provenance.json')).read_bytes())
        glb = check(record['export'], SOURCE/(asset+'.glb'))
        check(record['promotion'], SOURCE/(asset+'.mesh.json'))
        data = record['surface']
        for key in ('color','normal'):
            check({'sha256': data[key+'_sha256']}, SOURCE/data[key])
        if material is None:
            material = surface(unreal.AssetToolsHelpers.get_asset_tools())
        mesh = import_mesh(ROOT, asset, glb)
        editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
        # Discard only the importer's simple hulls, which bridge the gaps.
        # AcUtil::EnableCameraCollision uses complex triangles for queries.
        # AcCore resolves gameplay collision from native setup and BSP data.
        editor.remove_collisions(mesh)
        mesh.set_editor_property('static_materials', [unreal.StaticMaterial(
            material_interface=material, material_slot_name='DungeonStone')])
        if mesh.get_num_triangles(0) != record['geometry']['triangles']:
            raise RuntimeError('Unexpected triangle count for '+asset)
        # Keep the crests and fracture lips close up. Reject reductions
        # that lose the outer surface, then fit switches per saved shape.
        section_preserving_lods.build(mesh, [(1.,1.),(.44,.34),(.16,.16),(.052,.074)],
                                      weighted=True, preserve_surfaces=True)
        sizes = measured_lod_switches.fit(mesh)
        # Generated levels have render buffers but no source mesh description.
        if len(sizes) < 2 or any(mesh.get_num_tex_coords(level) != 2 for level in range(len(sizes))):
            raise RuntimeError('Missing levels or stone coordinates for '+asset)
        distances = [lod_budget.distance_for_size(mesh.get_bounds().sphere_radius,size)/100
                     for size in sizes[1:]]
        print('STONE_LEVELS',asset,[mesh.get_num_triangles(i) for i in range(len(sizes))],sizes,distances)
        # Streaming sees the raw plan and height channels, before the
        # material projects a full atlas over four metres on each axis.
        # Reserve one finer mip for the grain at grazing angles at arm's reach.
        assert unreal.AcHoltburgPreviewLibrary.override_mesh_texture_density(mesh, 800.) == 800.
        assert unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False)
        unreal.log('DUNGEON_SPIKE_SAVED '+mesh.get_path_name())


build()
