"""Build the opaque quartz-in-gold master. Run in UE with PIE stopped."""
import os
import sys

import unreal

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import authored_roof_weather
import build_creature_pilot_material as pbr
import material_weather_intent
from material_graph_edit import batch, clear_expressions, quiet


# The six prism windows occupy a 2 x 3 grid. Cell gutters keep a grazing
# ray from ever sampling the gold, or the window next to its own.
QUARTZ = """
float2 CellSize = float2(.126, 1.0/3.0);
float2 Grid = (UV - float2(.74, 0)) / CellSize;
float2 Dx = ddx(UV), Dy = ddy(UV);
BRANCH if (UV.x < .729) return Base;

float2 Cell = floor(Grid);
float2 P = frac(Grid);
float2 Origin = Cell*CellSize + float2(.74, 0);
float2 Slope = ViewTS.xy * rsqrt(1.37 + ViewTS.z*ViewTS.z);
float2 Offset = Slope * float2(.302, .082);
float2 NearUV = Origin + clamp(P - Offset*.44, .016, .984)*CellSize;
float2 FarUV = Origin + clamp(P - Offset, .016, .984)*CellSize;
float NearVeil = Texture2DSampleGrad(Interior, InteriorSampler, NearUV, Dx, Dy).r;
float Back = Texture2DSampleGrad(Interior, InteriorSampler, FarUV, Dx, Dy).r;
// The amethyst has lavender inclusions. A loot palette changes the
// whole stone, including the back reflections seen through its faces.
float Shift = smoothstep(.004, .065, length(Base - Untinted));
// A very pale violet tip can pick a yellow entry of the red ramp.
// Classify the live palette at a mid-tone inside the prism. Keep the
// brightness variations in the red facets on a ruby-to-clear ramp.
BRANCH if (PaletteOn > 0)
{
    float3 Mid = AcItemRecolorPalette(float3(.29,.053,.645), float2(.803,.16),
                                       Regions, Palette, IndexScale);
    float Red = smoothstep(.60,.79, 1 - max(Mid.g, Mid.b)/max(.001, Mid.r));
    float Pale = dot(Base.gb, float2(.28,.72));
    float Warmth = .013 * max(0, Base.r - Pale);
    Base.gb = lerp(Base.gb, float2(Pale + Warmth, Pale), Red);
}
float3 Hue = Base / max(.001, max(Base.r, max(Base.g, Base.b)));
float3 Veil = lerp(1.0, Hue, .59);
float3 Body = Base * (.50 + 1.02*Back + .58*NearVeil);
float Tip = smoothstep(.61, .92, P.y);
float3 Amethyst = lerp(float3(1.08, 1, 1.08), float3(1.42, 1.13, 1.27), Tip);
Body *= lerp(Amethyst, lerp(.96, 1.22, Tip), Shift);
Body += lerp(float3(.382, .199, .436), .38*Veil, Shift)*saturate(NearVeil*2.55 - 1.24);
Body += lerp(float3(.451, .274, .560), .48*Veil, Shift)*saturate(Back*2.6 - 1.48);

// Polished stone sees a cool broad opening and its narrow broken edge.
// Modulate the lit albedo only. No reflection remains without illumination.
float3 R = reflect(-ViewWS, normalize(Facing));
float Grazing = pow(1.0 - saturate(dot(normalize(Facing), ViewWS)), 3.0);
float Opening = dot(R, normalize(float3(.31, -.53, .79)));
float Window = smoothstep(.32, .39, Opening)*(1.0 - smoothstep(.75, .84, Opening));
float Streak = 1.0 - smoothstep(.007, .033, abs(Opening-.41));
float Shine = .16*Grazing + (.09*Window + .22*Streak)*(.47 + .53*saturate(R.z+.3));
return saturate(Body + Shine*lerp(float3(.93, .55, 1.0), Veil*.80, Shift));
"""


def build():
    edit = unreal.MaterialEditingLibrary
    prop = unreal.MaterialProperty
    name = 'M_ItemQuartz'
    path = pbr.ROOT + '/' + name
    mat = unreal.load_asset(path)
    if not mat:
        mat = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, pbr.ROOT, unreal.Material, unreal.MaterialFactoryNew())
    neutral = pbr.neutral_data_texture()
    with batch(mat) as graph:
        clear_expressions(mat)
        quiet(mat, 'two_sided', True)
        quiet(mat, 'tangent_space_normal', False)
        maps, normal, uv, colour = pbr.authored_pbr_graph(mat, neutral)
        mask = pbr.region_mask(mat, uv)
        tinted = pbr.region_tints(mat, colour, mask, base_output='')
        view = pbr.node(mat, unreal.MaterialExpressionCameraVectorWS, 250, -220)
        tangent = pbr.node(mat, unreal.MaterialExpressionTransform, 470, -220)
        tangent.set_editor_property('transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
        tangent.set_editor_property('transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_TANGENT)
        pbr.wire(view, '', tangent, '')
        # Quartz is a dielectric. Its unused metallic channel stores the
        # internal growth layers, so this needs no extra runtime texture.
        interior = pbr.data_parameter(mat, 'MetallicMap', 470, -440)
        interior.set_editor_property('texture', neutral)
        base = pbr.custom(mat, 'QuartzDepth', QUARTZ, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                          dict(Base=tinted, Untinted=(maps['BaseColor'], 'RGB'),
                               UV=uv, Facing=normal, ViewWS=view,
                               ViewTS=tangent, Interior=interior,
                               Regions=pbr.data_parameter(mat, 'RecolorRegions', 420, -800),
                               Palette=pbr.data_parameter(mat, 'RecolorPalette', 420, -1040),
                               PaletteOn=pbr.scalar(mat, 'RecolorPaletteOn', 0.0, 420, -1230),
                               IndexScale=pbr.scalar(mat, 'RecolorIndexScale', 255.0, 420, -1330)),
                          840, -240, includes=(pbr.RECOLOUR_INCLUDE,))
        scalar = unreal.CustomMaterialOutputType.CMOT_FLOAT1
        metal = pbr.custom(mat, 'QuartzMetal', 'return UV.x < .729 ? Metal : 0;', scalar,
                           dict(UV=uv, Metal=(maps['MetallicMap'], 'R')), 840, 340)
        spec = pbr.custom(mat, 'QuartzSpecular', 'return UV.x < .729 ? 0 : .295;', scalar, dict(UV=uv), 840, 500)
        for channel, source, pin in (
                (prop.MP_BASE_COLOR, base, ''), (prop.MP_NORMAL, normal, ''),
                (prop.MP_METALLIC, metal, ''), (prop.MP_SPECULAR, spec, ''),
                (prop.MP_ROUGHNESS, maps['RoughnessMap'], 'R'),
                (prop.MP_AMBIENT_OCCLUSION, pbr.ambient_occlusion(mat, maps['Occlusion']), ''),
                (prop.MP_EMISSIVE_COLOR, pbr.occupant_ambient(mat, tinted), '')):
            if not edit.connect_material_property(source, pin, channel):
                raise RuntimeError('Quartz connection failed for ' + str(channel))
    if graph.errors:
        raise RuntimeError(str(graph.errors))
    material_weather_intent.exterior(mat, authored_roof_weather.IRON)
    material_weather_intent.require(mat, path)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mat):
        raise RuntimeError('Failed saving ' + path)
    print('QUARTZ_READY ' + path)


if __name__ == '__main__':
    build()
