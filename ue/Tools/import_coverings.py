"""Import the hanging, floor hide and wall script. Run with PIE stopped."""
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_roof_weather as weather
import material_weather_intent
import hanging_cloth_motion
import rigid_world_art
from material_graph_edit import (batch, clear_expressions, interpolated, mesh_position, quiet,
                                 require_no_play_session, surface_node)
from seasonal_vegetation_material import instance_position
from tools.world_art import temperate_tree_catalog as trees
from tree_mesh_import import import_mesh

ROOT = '/Game/Mattekar/Rendition/WorldArt/Coverings'
SOURCE = trees.SOURCE.with_name('Coverings')

# Same scale-filtered fibre shading as the torn hangings. UV pigment replaces
# their procedural device. The hide uses a combed nap in place of the loom.
TEXTILE = """
struct Fibre
{
    // Four lattice corners of a slice. Integer cells keep neighbouring pits
    // independent even where the shell curves back along each strand.
    float4 corners(int3 cell)
    {
        uint3 key=uint3(cell)*uint3(0x1f1f1f1fu,0x4171b49du,0x8da6b343u);
        uint seed=key.x+key.y+key.z;
        uint4 h=seed+uint4(0u,0x1f1f1f1fu,0x4171b49du,0x6090d3bcu);
        h=(h^(h>>16u))*0x7feb352du;
        h=(h^(h>>15u))*0x846ca68bu;
        return float4(h^(h>>16u))*(1./4294967296.);
    }
    float noise(float3 p, float span)
    {
        int3 i=int3(floor(p));
        float3 f=frac(p);
        f=f*f*(3-2*f);
        float4 samples=lerp(corners(i),corners(i+int3(0,0,1)),f.z);
        float2 row=lerp(samples.xz,samples.yw,f.x);
        return (lerp(row.x,row.y,f.y)-.5)*(1-smoothstep(.36,.82,span));
    }
};
Fibre Grain;
float3 Q=Model*.01;
float F=length(fwidth(Q));
float Blotch=Grain.noise(17*Q,F*17);
float Grit=Grain.noise(85*Q,F*85);
float Pore=Grain.noise(235*Q,F*235);
float Dust=Grain.noise(571*Q,F*571);
float Patch=Grain.noise(34*Q,F*34);
float4 Dye=Texture2DSample(Atlas,AtlasSampler,saturate(UV));
float2 Size=Hide ? float2(3.8,5.4) : float2(2,2);
float2 Pixel=fwidth(UV)*Size;
float2 Loom=UV*Size*float2(171,219)+.12*float2(Pore,Patch);
float2 Band=1-smoothstep(.19,.48,Pixel*float2(171,219));
float2 Thread=sin(6.283185*Loom);
float Interlace=dot(Thread*Band,float2(.48,.52))+.25*Band.x*Band.y*sin(3.141593*(Loom.x+Loom.y));
if (Hide)
{
    float2 Flow=UV*float2(1860,82);
    Flow.x+=75*sin(6*UV.y+2.4*UV.x)+1.65*Patch;
    Interlace=Grain.noise(float3(Flow,1),length(fwidth(Flow)));
}
float3 Colour=Kind>.4 ? Color : Dye.rgb;
float Roughness=Kind>.77&&Kind<.95 ? .41 : .81;
float Specular=Kind>.77&&Kind<.95 ? .31 : .126;
if (Kind<.4 && Hide)
{
    float Wear=1-smoothstep(.07,.32,abs(UV.x-.49+.03*Blotch));
    Colour*=1-.115*Wear;
    Roughness-=.085*Wear;
}
if (Kind<.4 && !Hide)
{
    // Break up dye loss across adjacent hangings with broad patches,
    // leaving the pinheads and fringe untouched.
    float Rub=Grain.noise(.009*P,F*.9);
    float Scuff=smoothstep(.02,.6,Rub+.28*Blotch+.38*Pore);
    Colour=lerp(Colour,float3(.31,.152,.052),.19*Scuff);
    Colour*=1-.21*Scuff*UV.y;
}
Colour*=max(.32,1+.24*Blotch+.16*Patch+.27*Grit+.39*Pore+.38*Dust+.28*Interlace);
Colour+=float3(.045,.032,.018)*smoothstep(.39,.59,Dust+.48*Pore+.57*Grit);
float Height=(Kind<.4 ? (Hide ? .61 : .19)*Dye.a : 0)+
    (Hide ? .092 : .038)*(Interlace+.49*Pore+.36*Dust+.75*Grit)+.024*Patch;
float3 N=normalize(NormalWS);
float3 DX=ddx(P),DY=ddy(P);
float3 X=cross(DY,N),Y=cross(N,DX);
float Denom=dot(DX,X);
float3 Gradient=(X*ddx(Height)+Y*ddy(Height))*(abs(Denom)>1e-8?rcp(Denom):0);
float3 Normal=normalize(N-Gradient);
"""

# Setups have a vertical plane 10 cm behind their origin. Project into
# the mortar without changing room decal reception or drawing a second wall.
SCRIPT = """
float3 Hit=Local+(Local-Eye)*((Background-Front)/max(.01,Front));
float2 St=float2(.5+Hit.x/162.5,.5-Hit.z/147.5);
float2 Coord=float2(.5*(Page+St.x),St.y);
float3 Cross=cross(ddx(Hit),ddy(Hit));
float Facing=abs(Cross.y)*rsqrt(max(1.e-12,dot(Cross,Cross)));
float Edge=1.-smoothstep(.483,.5,max(abs(St.x-.5),abs(St.y-.5)));
float Limit=1.-smoothstep(4.8,8.,abs(Hit.y+11.5));
float2 Dx=clamp(ddx(Coord),-.02,.02);
float2 Dy=clamp(ddy(Coord),-.02,.02);
clip(Edge*Limit-.01);
float4 Ink=Texture2DSampleGrad(Atlas,AtlasSampler,Coord,Dx,Dy);
float Opacity=Ink.r*Edge*Limit*smoothstep(.26,.7,Facing);
clip(Opacity-.012);
float Light=dot(Stone.rgb,float3(.28,.55,.17));
// Pale joints interrupt the dry rim without thinning the red paint.
float Shoulder=Ink.g*(Page>.5 ? .5 : 1.-.35*smoothstep(.056,.146,Light));
float3 Tint=lerp(float3(.97,.012,.017),float3(1.,.27,.4),Shoulder);
float3 Colour=Tint*(1.15*Ink.b+.3*Stone.rgb);
float Roughness=.64-.25*Ink.a;
float Specular=.21;
// Keep red pigment in shadow but let recessed mortar break the shoulders.
float Relief=saturate(abs(dot(Ground.xyz,ViewRay))+.14);
float Value=(.55+.65*saturate(4.2*Light))*(.62+.38*Relief);
float3 Glow=Tint*(2.15*Ink.b+.4*Shoulder)*Value*InverseExposure;
Opacity*=.86+.14*saturate(5.*Light+.22*Relief);
float3 Pos=-ViewRay*(Background/max(.04,dot(-ViewRay,ResolvedView.ViewForward)));
float3 DX=ddx(Pos),DY=ddy(Pos);
float3 N=Ground.xyz;
if (dot(N,N)<.25) N=normalize(cross(DY,DX)+1.e-8);
float3 X=cross(DY,N),Y=cross(N,DX);
float Denom=dot(DX,X);
float3 Gradient=.26*(X*ddx(Ink.a)+Y*ddy(Ink.a))*(abs(Denom)>1e-8?rcp(Denom):0);
float3 Normal=normalize(N-clamp(Gradient,-.34,.34));
"""


def texture(tools, name, linear):
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE/name)
    task.destination_path = ROOT
    task.automated = True
    task.replace_existing = True
    tools.import_asset_tasks([task])
    result = unreal.load_asset(ROOT+'/'+Path(name).stem)
    result.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
    result.set_editor_property('srgb', not linear)
    result.set_editor_property('address_x', unreal.TextureAddress.TA_CLAMP)
    result.set_editor_property('address_y', unreal.TextureAddress.TA_CLAMP)
    assert unreal.EditorAssetLibrary.save_loaded_asset(result, False)
    return result


def master(tools, asset, atlas):
    script = asset.startswith('runic')
    name = 'M_'+asset.replace('-', '_')
    path = ROOT+'/'+name
    mat = (unreal.load_asset(path) if unreal.EditorAssetLibrary.does_asset_exist(path) else
           tools.create_asset(name, ROOT, unreal.Material, unreal.MaterialFactoryNew()))
    edit = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty

    def node(cls, **settings):
        value = edit.create_material_expression(mat, cls)
        for key, item in settings.items():
            value.set_editor_property(key, item)
        return value

    with batch(mat) as graph:
        clear_expressions(mat)
        quiet(mat, 'tangent_space_normal', False)
        quiet(mat, 'used_with_instanced_static_meshes', True)
        quiet(mat, 'dithered_lod_transition', not script)
        position = node(unreal.MaterialExpressionWorldPosition)
        sampler = unreal.MaterialSamplerType
        atlas_node = node(unreal.MaterialExpressionTextureObject, texture=atlas,
                          sampler_type=sampler.SAMPLERTYPE_LINEAR_COLOR if script else sampler.SAMPLERTYPE_COLOR)
        properties = [('Colour', prop.MP_BASE_COLOR, 3), ('Normal', prop.MP_NORMAL, 3),
                      ('Roughness', prop.MP_ROUGHNESS, 1), ('Specular', prop.MP_SPECULAR, 1)]
        if script:
            quiet(mat, 'blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
            quiet(mat, 'translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_SURFACE)
            quiet(mat, 'translucency_pass', unreal.MaterialTranslucencyPass.MTP_BEFORE_DOF)
            scene = unreal.MaterialExpressionSceneTexture
            ids = unreal.SceneTextureId
            inputs = dict(Atlas=atlas_node, InverseExposure=node(unreal.MaterialExpressionEyeAdaptationInverse),
                          Page=node(unreal.MaterialExpressionConstant, r=float(asset=='runic-arc')),
                          Local=instance_position(mat, position, False, -600, 0),
                          Eye=instance_position(mat, node(unreal.MaterialExpressionCameraPositionWS), False, -600, 200),
                          Front=node(unreal.MaterialExpressionPixelDepth),
                          Background=node(unreal.MaterialExpressionSceneDepth),
                          Stone=node(scene, scene_texture_id=ids.PPI_BASE_COLOR),
                          Ground=node(scene, scene_texture_id=ids.PPI_WORLD_NORMAL),
                          ViewRay=node(unreal.MaterialExpressionCameraVectorWS))
            properties.extend([('Opacity', prop.MP_OPACITY, 1), ('Glow', prop.MP_EMISSIVE_COLOR, 3)])
        else:
            pigment = node(unreal.MaterialExpressionVertexColor)
            inputs = dict(Atlas=atlas_node, Color=pigment, Kind=(pigment,'A'), P=position,
                          Hide=node(unreal.MaterialExpressionConstant, r=float(asset=='winter-pelt')),
                          Model=interpolated(mat, mesh_position(mat, position)),
                          UV=node(unreal.MaterialExpressionTextureCoordinate),
                          NormalWS=node(unreal.MaterialExpressionVertexNormalWS))
            if asset == 'scarlet-panel':
                hanging_cloth_motion.hang(mat, inputs, building=True)
        outputs = surface_node(mat, SCRIPT if script else TEXTILE, inputs,
                               [(label,width) for label,_,width in properties])
        for label,channel,_ in properties:
            if not edit.connect_material_property(outputs[label], '', channel):
                raise RuntimeError('Cannot connect '+label)
        weather.compose(mat, weather.STONE if script else weather.OAK, walls=asset!='winter-pelt',
                        allow_snow=True, snow_hides_overlay=script)
    material_weather_intent.require(mat, path)
    errors = graph.errors or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
    if errors or not unreal.EditorAssetLibrary.save_loaded_asset(mat, False):
        raise RuntimeError(f'Cannot save {path}: {errors}')
    return mat


def build():
    require_no_play_session('Importing coverings')
    trees.build_specs()
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    textures = {}
    for asset in trees.COVERINGS.values():
        record = json.loads((SOURCE/(asset+'.provenance.json')).read_bytes())
        name = record['surface']['atlas']
        script = asset.startswith('runic')
        if name not in textures:
            textures[name] = texture(tools, name, script)
        finish = master(tools, asset, textures[name])
        if not script:
            rigid_world_art.install(asset, finish, ROOT, SOURCE)
            continue
        mesh = import_mesh(ROOT, asset, SOURCE/(asset+'.glb'))
        editor.remove_collisions(mesh)
        mesh.set_editor_property('static_materials', [unreal.StaticMaterial(
            material_interface=finish, material_slot_name='Script')])
        mesh.set_editor_property('support_ray_tracing', False)
        editor.enable_section_cast_shadow(mesh, False, 0, 0)
        if mesh.get_num_triangles(0)!=12:
            raise RuntimeError('Invalid script projection')
        assert unreal.EditorAssetLibrary.save_loaded_asset(mesh, False)
        print('SCRIPT_IMPORT', asset)


if __name__=='__main__':
    build()
