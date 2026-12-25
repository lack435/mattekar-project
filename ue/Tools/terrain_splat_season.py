"""Seasonal ground on the terrain masters (ADR 0062).

Winter lays a static snow cover over the finished dry ground, on the colour entering Classic water, so it is present
at login in clear weather with no simulation history and shows whatever the Weather Effects / Surface Detail tiers
are. The loose cover comes from AcSeasonCover.ush, the table and mask math the C++ readers (season domain, far terrain,
tests) include: the terrain blend's site cover x road clearance x slope retention x baked sky exposure (only
where that coverage is valid), shaped by world-stable breakup noise so scoured patches and straw show through partial
cover. On cleared roads the same exposure and site weight allow packed snow and wet wheel ruts (#7944).
Spring leaves a wet fringe at the natural snowline. Autumn warms open turf before water and weather.
UAcSeasonDomain writes the weights to MPC_AcWorld. All are 0 in Default, where dry Remastered roads
and worn paths take mineral dust. The snow outputs stay neutral.

The streamed splat (M_AcTerrainSplat) and every regional copy of it (the wetland, tundra, desert coast, barren
mountain and Direlands masters, which duplicate the splat once and then compose over their own copy) take the same
patch, apply_settled_snow, found by anchors every copy carries: the Classic water node's ground input, the DAT puddle
affinity node, the RainIntensity x sky-exposure product and MF_AcSurfaceWeather's inputs. It is idempotent, so each
regional builder runs it last; Mattekar.Seasons.TerrainCover.MastersCarrySettledSnow checks every terrain master.

A small tracks node sits between the settled snow and Classic water (#7941): on the tracks tier it presses the ADR 0016
trail compaction into the cover as darker packed snow.

Live MF_AcSurfaceWeather snow composes later, over this colour, so a storm stacks into the cover's headroom; no
simulated depth is ever forced."""
import unreal

import precision_field
from holtburg_ground_material import DESCRIPTION as TOWN_GROUND_DESCRIPTION
from material_graph_edit import batch, quiet, require_no_play_session
from snow_glint_graph import SNOW_SHADING_INCLUDE, apply_glints
from spell_scour_material import MF_OBJ as SPELL_SCOUR_MF, build_spell_scour_mf
from terrain_splat_water import (
    SHORE_ICE_INCLUDE,
    SHORE_PLANE_PINS,
    WATER_NORMAL_HLSL,
    WATER_NORMAL_INCLUDES,
    shallow_water_code,
)
from winter_road import DRY_ROAD_INCLUDE, SLUSH_HLSL, WEATHER_MPC

SEASON_COVER_INCLUDE = "/Plugin/AcBridge/Private/AcSeasonCover.ush"
SEASON_THAW_INCLUDE = "/Plugin/AcBridge/Private/AcSeasonThaw.ush"
MEADOW_INCLUDE = "/Plugin/AcBridge/Private/AcAutumnMeadow.ush"
WORLD_MPC = "/Game/Mattekar/RuntimeContent/MPC_AcWorld.MPC_AcWorld"
SNOW_DESCRIPTION = "ADR 0062 settled winter snow (AcSeasonCover.ush)"
LIVE_SCOUR_DESCRIPTION = "Spell scour clears live terrain snow (#8503)"
LOW_DETAIL_DESCRIPTION = "Low tier settled snow (#8554)"
WATER_DESCRIPTION_KEY = "wet bank rim"
WATER_NORMAL_DESCRIPTION_KEY = "world-leveled freshwater breeze"
PUDDLE_DESCRIPTION = "DAT-authored terrain puddle affinity"

# The live snow depth at which the town ground's normal goes flat (holtburg_ground_material.normal: 1/4.55 m).
TOWN_NORMAL_FLAT_DEPTH = 0.22

SETTLED_SNOW_HLSL = """
Cover = 0.0;
SnowRoughness = AC_SNOW_ROUGHNESS;
Glint = float3(0.0, 0.0, 0.0);
ShelteredWinter = 0.0;
// The town pass's Strength follows the requested World Art rendition. A zero
// season weight alone would also select Classic, Restored and Original View.
float Dry = Remastered * AcDryRoadWeight(Winter, Spring, Autumn, Rain, Wetness, SkyOpen);
[branch] if (Dry > 0.0 && max(RoadCov, TownWear) > 0.0)
{
    float Patch = AcRoadDustPatch(LWCAbsXY, PixelDepth);
    float Lane = smoothstep(0.015, 0.40 - 0.26 * Patch, RoadCov);
    float Path = smoothstep(0.035, 0.72 - 0.29 * Patch, TownWear);
    float Shoulder = 1.0 - smoothstep(0.25, 0.88, max(RoadCov, TownWear));
    Ground = AcDustRoad(Ground, Dry * max(Lane, Path), Patch, Shoulder, 0.0);
}
// AbsXY is origin-restored UE cm (north is -Y). The streamer only rebases horizontally.
float HeightM = WSDemote(GetWorldPosition(Parameters)).z * 0.01;
// The block's four corners of the aridity (#8111) and the Winter shelter (#8155), read bilinearly in landblock units.
float2 AridUV = saturate(float2(AbsXY.x, -AbsXY.y) * (1.0 / 19200.0) - SpringAridOrigin.xy);
// A sheltered place (a warm region, AcWinterShelter.h) takes less of the season, as the far tiles and every placement do.
float WarmShelter = saturate(lerp(lerp(WinterShelter.x, WinterShelter.y, AridUV.x),
    lerp(WinterShelter.z, WinterShelter.w, AridUV.x), AridUV.y));
float W = saturate(Winter) * (1.0 - WarmShelter);
// Classic water's shallows freeze with the same sheltered weight.
ShelteredWinter = W;
// Grass in an arid neighbourhood can carry light seasonal cover. Leave
// water, worn town ground and the road shoulder on the original climate.
float Arid = lerp(lerp(SpringArid.x, SpringArid.y, AridUV.x), lerp(SpringArid.z, SpringArid.w, AridUV.x), AridUV.y);
float OpenLand = lerp(lerp(AutumnOpen.x, AutumnOpen.y, AridUV.x), lerp(AutumnOpen.z, AutumnOpen.w, AridUV.x), AridUV.y);
float Meadow = lerp(AcSpringMeadowType(BaseType), AcSpringMeadowType(OverType), saturate(OverWeight));
float Unworn = 1.0 - smoothstep(0.025, 0.55, TownWear);
float Oasis = AcOasisGrass(Arid, Meadow) * OpenLand * Unworn * (1.0 - smoothstep(0.02, 0.22, RoadCov));
W = saturate(Winter) * AcOasisWinter(1.0 - WarmShelter, Oasis);
[branch] if (W <= 0.0 && Spring <= 0.0 && Autumn <= 0.0)
{
    return Ground;
}
// W already carries the shelter, so the Winter paths read the raw affinity.
float Affinity = AcSeasonTypeAffinity(BaseType, OverType, OverWeight);
// The town pass has already laid packed earth over the turf. Keep it clear
// of meadow colour and the dry grass under a Winter roof.
[branch] if (Autumn > 0.0)
{
    // #8576: Autumn follows Spring's aridity; warm shelter holds back only Winter.
    float Strength = Autumn * Unworn * OpenLand * AcOasisAutumn(AcAutumnExposure(Arid), Oasis);
    float2 Field = AcMeadowField(Strength, LWCAbsXY, PixelDepth,
        BaseType, OverType, OverWeight, RoadWeight, RoadCov, NormalWS.z);
    [branch] if (Field.x <= 0.0)
    {
        return Ground;
    }
    float Stage = AcAutumnStage(-AbsXY.y * 0.01, HeightM);
    // Match grass roots near the camera, then fade to the distant meadow mean with the patch detail.
    float Woodland = AcAutumnWoodland(AridUV, WoodlandWest.rgb, WoodlandCenter.rgb, WoodlandEast.rgb)
        * (1.0 - smoothstep(18000.0, 42000.0, PixelDepth));
    return lerp(Ground, AcAutumnTurfColor(Ground, Stage, Field.y, Woodland), Field.x);
}
[branch] if (Spring > 0.0)
{
    float Stage = AcSeasonSpringStage(-AbsXY.y * 0.01, HeightM);
    // Arid ground keeps its straw (#8111).
    Unworn *= AcSeasonSpringAridMeadow(Arid * (1.0 - Oasis), 0.0);
    float3 Turf = AcSpringTurf(Ground, Spring * Unworn, Stage, LWCAbsXY, PixelDepth,
        BaseType, OverType, OverWeight, RoadWeight, RoadCov, NormalWS.z);
    // Resolve melt only across a visible snow edge. Fade it out before the
    // distant mesh, which has no splat blend and keeps the authored snow.
    float Fringe = AcSeasonSnowFringe(BaseType, OverType, OverWeight);
    float Detail = 1.0 - smoothstep(14000.0, 36000.0, PixelDepth);
    [branch] if (Fringe * Detail <= 0.0)
    {
        return Turf;
    }
    float Load = AcSeasonSiteCover(Affinity * (1.0 - WarmShelter), -AbsXY.y * 0.01, HeightM);
    float Mean = AcSeasonMeltMean(Load, HeightM, NormalWS.y, NormalWS.z, Fringe);
    float Open = AcSeasonCoverPotential(Spring, Mean, AcSeasonRoadClearance(RoadWeight, RoadCov),
        1.0, SkyOpen, CoverageValid);
    [branch] if (Open <= 0.0)
    {
        return Turf;
    }
    // Old snow persists in folds and on cool, shaded slopes. The terrain collection
    // channel picks out hollows at the foot of a slope. Keep the whole road clear.
    float Incline = smoothstep(0.006, 0.105, 1.0 - NormalWS.z);
    float Shade = saturate(-NormalWS.y * 1.6 + (1.0 - SkyOpen));
    float Shelter = saturate(0.62 * Incline + 0.58 * Shade + 0.47 * Hollow);
    float Close = 1.0 - smoothstep(2200.0, 8500.0, PixelDepth);
    float Drift = AcThawNoise(LWCAbsXY, 1310.0, float2(0.945519, 0.325568), float2(4.3, -7.05));
    float Crust = AcThawNoise(LWCAbsXY, 260.0, float2(0.559193, 0.829038), float2(-5.3, 23.4));
    // Bend the fine granular margin with both broader fields. Rotate between
    // octaves and lose the grit first as it approaches subpixel size.
    FWSVector2 Rim = WSAdd(LWCAbsXY, WSPromote(float2(Crust, Drift) * 64.0));
    float Grain = AcThawNoise(Rim, 34.0, float2(-0.052336, 0.998630), float2(16.8, 8.1));
    float Grit = AcThawNoise(Rim, 12.0, float2(-0.642788, 0.766044), float2(-4.7, 12.9));
    Grain = Close * (0.78 * Grain + 0.38 * Grit * (1.0 - smoothstep(950.0, 3300.0, PixelDepth)));
    float Bank = smoothstep(0.11, 0.39, -Drift - 0.33 * Crust + Grain * 0.23 + 0.17 * Shelter);
    // Thin patches perforate before the interior thaws, leaving wet grit in the margin.
    float Islands = AcSeasonThawRetention(LWCAbsXY, 0.14 + 0.32 * Shelter, PixelDepth);
    float Body = Bank * lerp(Islands, 1.0, Bank * 0.79);
    float Rind = Detail * (1.0 - smoothstep(0.16, 0.95, Body));
    float Dirt = Detail * saturate(0.12 - Grain + 0.28 * Crust);
    Cover = Detail * Open * lerp(0.45, 4.0, Body);
    SnowRoughness = lerp(AC_SNOW_ROUGHNESS, 0.36, Rind);
    float3 Remnant = AcSnowShadeAlbedo(AcSnowAlbedo, NormalWS, 1.0, Parameters.CameraVector);
    Remnant *= lerp(float3(0.83, 0.83, 0.80), float3(0.43, 0.40, 0.36), Rind);
    Remnant = lerp(Remnant, Turf * 0.64, Dirt * (0.27 + 0.54 * Rind));
    return lerp(Turf, Remnant, Cover);
}
float SiteScale = AcSeasonSiteScale(-AbsXY.y * 0.01, HeightM);
float Slope = AcSeasonSlopeRetention(NormalWS.z);
// #8589: a steep face keeps broken snow on its ledges and in its pockets; cliffs stay rock.
[branch] if (Slope < 1.0 && NormalWS.z > 0.34)
{
    Slope = AcSeasonWinterSlope(NormalWS.z, AcSeasonSteepLedges(LWCAbsXY, HeightM, PixelDepth));
}
// #8264: blur and wind-warp terrain-type affinity across ~4-6 m for Winter snow so snowlines
// feather organically across sand/grass, rock/grass, and olthoi/grass seams instead of stopping
// on straight 24 m cell boundaries. Keep raw Affinity for grass straw so bare sand/rock never tints.
float WinterAffinity = AcSeasonBlurredWinterAffinity(Types, RoadMap, RoadUV, LWCAbsXY,
    Affinity, AcSeasonWaterMask(BaseType, OverType, OverWeight));
// #8579: a paved housing plaza is not swept like a road. The surrounding snow runs onto its paving and thins out,
// and the paving keeps a light dusting trodden clear in its core.
float2 PlazaField = AcSeasonPlazaField(Types, RoadUV);
float Plaza = AcSeasonPlazaShare(PlazaField.x);
// The contrast blend can pick out individual dark road texels even where
// the road map is empty. Only let it clear snow or lay slush inside the
// mapped shoulder. Keep the original texture breakup on the lane itself.
float WinterRoadWeight = RoadWeight * smoothstep(0.04, 0.32, RoadCov);
float Road = smoothstep(0.04, 0.88, max(WinterRoadWeight, RoadCov)) * (1.0 - Plaza);
// Packed slush is a fraction on both the splat and the near stone paving. Loose snow
// retains excess load for scour and thaws only after shelter.
float WinterSite = AcSeasonCoverPotential(W, saturate(WinterAffinity * SiteScale), 1.0, Slope, SkyOpen, CoverageValid);
float OpenPotential = AcSeasonCoverPotential(W, WinterAffinity * max(1.0, SiteScale),
    AcSeasonPlazaClearance(AcSeasonRoadClearance(WinterRoadWeight, RoadCov), Plaza), Slope, 1.0, CoverageValid);
float PlazaSite = Plaza * AcSeasonCoverPotential(W, saturate(SiteScale), 1.0, Slope, SkyOpen, CoverageValid);
// Carry straw across the exposed shoulder. The blurred road coverage picks out the verge,
// while the visible road weight keeps the paving clear.
float GroundLum = dot(Ground, float3(0.2126, 0.7152, 0.0722));
float Verge = smoothstep(0.04, 0.30, RoadCov);
float3 Straw = GroundLum * lerp(float3(1.30, 1.08, 0.70), float3(1.55, 1.04, 0.63), Verge);
float StrawStrength = lerp(0.75, 1.0, Verge);
// Roofs stop snow, but the turf still goes dormant. Compress the bright flower
// flecks baked into the grass texture into the same range as the dry fibres.
float Turf = smoothstep(0.24, 0.68, Meadow);
// The released crowns of leafless trees keep 0.75 sky exposure (#7962).
// Limit both the shade tint and the soft margin to stronger shelter.
float Drip = saturate(SkyOpen / 0.75);
float Sheltered = Turf * Unworn * (1.0 - smoothstep(0.0, 1.0, Drip));
float DryLum = GroundLum / (1.0 + 5.0 * GroundLum);
Straw = lerp(Straw, DryLum * float3(1.68, 1.15, 0.66), Sheltered);
StrawStrength = lerp(StrawStrength, 1.0, Sheltered);
// #8575: bare rock and clay take snow but no straw.
float StrawPotential = AcSeasonStrawPotential(W, AcSeasonStrawAffinity(BaseType, OverType, OverWeight), WinterRoadWeight, Slope,
    lerp(SkyOpen, 1.0, Sheltered), CoverageValid);
[branch] if (WinterSite <= 0.0 && PlazaSite <= 0.0)
{
    return lerp(Ground, Straw, AcSeasonStraw(StrawPotential, 0.0) * StrawStrength);
}
// #8554: LowDetail is a literal per surface tier (1 at Low), so the compiler drops the unused path. Low keeps the
// broad breakup, thaw islands and drip margin, and skips the sub-metre grain, the 640 cm tone and the glint.
float N;
float FineGrain = 0.0;
if (LowDetail > 0.5)
{
    N = AcSeasonWindFieldLow(LWCAbsXY);
}
else
{
    N = AcSeasonWindField(LWCAbsXY);
    FineGrain = AcSeasonFineGrain(LWCAbsXY);
}
float Breakup = saturate((N - 0.5) * 2.2 + 0.5);
float Near = 1.0 - saturate(PixelDepth / 6000.0);
// Fade the cover at the lip into the shelter over roughly 45 cm of the
// baked edge. Both ends stay fixed while the wind frays the margin.
Cover = AcSeasonCoverFromBreakup(OpenPotential * max(0.75, SkyOpen), Breakup);
// #8575: partial-cover ground keeps a light dusting between its patches; slope, road and shelter thin it.
float TypePotential = WinterAffinity * max(1.0, SiteScale);
// #8579: across a seam the dusting lies in drifts rather than an even film.
Cover = max(Cover, AcSeasonSeamDusting(AcSeasonPartialDusting(WinterAffinity,
    TypePotential > 0.0 ? OpenPotential * SkyOpen / TypePotential : 0.0),
    abs(WinterAffinity - Affinity) * 3.0, Breakup, FineGrain * 0.6));
// #8579: the plaza's dusting; the wind field frays the edge of its trodden core.
Cover = max(Cover, PlazaSite * AcSeasonPlazaDusting(1.0, PlazaField.y + (N - 0.5) * 0.35, Breakup));
[branch] if (Drip < 1.0)
{
    float Rim = AcThawNoise(LWCAbsXY, 47.0, float2(0.798636, 0.601815), float2(3.2, -5.1));
    float Edge = Drip + (Rim * 0.42 + FineGrain * 0.30) * Near * (4.0 * Drip * (1.0 - Drip));
    Cover *= smoothstep(0.0, 1.0, Edge);
}
Cover *= AcSeasonThawRetention(LWCAbsXY, SiteScale, PixelDepth);
// #8503: powerful spells blast snow outward with a thin raised/brighter rim ahead of the clearing front.
float Scour = saturate(SpellScour);
float ScourRim = saturate(SpellScourRim) * Cover;
Cover = saturate(Cover * (1.0 - Scour) + ScourRim * 0.45);

float3 Exposed = lerp(Ground, Straw, AcSeasonStraw(StrawPotential, Cover) * StrawStrength);
Exposed *= lerp(1.0, 0.78, Scour * 0.65);

// Frozen silt between the snow patches. Follow the actual marsh slice
// through the bank blend, leaving the water and road responses separate.
float Marsh = lerp(BaseType == 4.0 ? 1.0 : 0.0, OverType == 4.0 ? 1.0 : 0.0, saturate(OverWeight));
if (Marsh > 0.0)
{
    float Frost = Marsh * W * saturate(SiteScale) * Slope * SkyOpen * CoverageValid * (1.0 - Road);
    float3 Silt = lerp(Ground, GroundLum * float3(0.69, 0.63, 0.57), 0.68);
    float Rime = smoothstep(0.26, 0.55, FineGrain + (0.54 - N) * 0.7) * Near;
    Exposed = lerp(Exposed, Silt + float3(0.030, 0.032, 0.035) * Rime, Frost);
}

// Clean, cool snow (AcSnowShading.ush, shared with the far terrain, the roof caps and the conifers): a fine grain
// that fades out before it can shimmer, a broad wind-packed tone, a trace of the ground's own relief, and the
// sky's blue where the ground turns from the sun. Dirt mixes into the broken cover on partial (dirt) land. (A
// master patched before #7939 still binds a SnowColor pin; the shared albedo replaces it.)
float Grain = FineGrain * Near;
if (LowDetail <= 0.5)
{
    Grain += (AcWorldValueNoise2(LWCAbsXY, 640.0, 59.0) - 0.5) * 0.9;
}
float3 Snow = AcSnowAlbedo * (1.0 + 0.21 * Grain);
Snow *= lerp(0.90, 1.04, saturate(GroundLum * 4.0));
Snow = AcSnowShadeAlbedo(Snow, NormalWS, 1.0, Parameters.CameraVector);
Snow = lerp(Snow, Ground, 0.35 * saturate(1.0 - max(WinterAffinity, Plaza)));
// The same ridge lifts drift vertices. Shade its packed foot blue-grey and
// catch the light on its loose crest, even over already white, flat terrain.
float Crest = smoothstep(0.40, 0.93, ScourRim);
float Bank = smoothstep(0.02, 0.37, ScourRim) * (1.0 - Crest);
Snow *= 1.0 + Crest * 0.76 - float3(0.49, 0.42, 0.28) * Bank;
SnowRoughness = lerp(SnowRoughness, 0.28, ScourRim * 0.55);
""" + SLUSH_HLSL + """
// Use the town ground's filtered 75 cm wear map. The narrow spurs to doors
// peak near 0.5, while traffic around destinations reaches 1. Break up the
// transition at boot scale without widening the path beyond its footprint.
float Footpath = 0.0;
[branch] if (TownWear > 0.0 && Cover > 0.0 && Road < 1.0)
{
    float Scuff = AcThawNoise(LWCAbsXY, 49.0, float2(0.559193, 0.829038), float2(4.3, -7.05));
    float Grit = AcThawNoise(LWCAbsXY, 13.0, float2(-0.642788, 0.766044), float2(-4.7, 12.9));
    float Churn = (Scuff + Grit * 0.58) * Near;
    float Wear = TownWear * (1.0 + 0.52 * Churn);
    Footpath = smoothstep(0.035, 0.58, Wear) * (1.0 - Road);
    float Slush = smoothstep(0.55, 1.17, Wear + Churn * 0.49);
    float3 Compressed = Snow * float3(0.50, 0.48, 0.46) * (1.0 + 0.28 * Churn);
    float3 DampEarth = lerp(Ground, GroundLum.xxx, 0.52) * 0.62;
    float3 Worn = lerp(Compressed, DampEarth, Slush * 0.78);
    Snow = lerp(Snow, Worn, Footpath);
    SnowRoughness = lerp(SnowRoughness, lerp(0.61, 0.40, Slush), Footpath);
}
// Near, fully covered snow glitters; the facets lie on the ground plane's cells.
float3 Facet = float3(0.0, 0.0, 0.0);
if (LowDetail <= 0.5)
{
    Facet = AcSnowGlint(float3(AcWorldCell2(LWCAbsXY, AC_SNOW_GLINT_CELL_CM), 0.0), PixelDepth);
}
Glint = float3(Facet.x * Cover * saturate(WinterAffinity * 2.0 - 1.0) * (1.0 - Road) * (1.0 - Footpath), Facet.yz);
return lerp(Exposed, Snow, Cover);
"""

TRACKS_DESCRIPTION = "ADR 0016 tracks pressed into settled winter snow (#7941)"

# Trails pressed into the settled cover. The ADR 0016 ground buffer's G channel is the trail compaction the snow
# simulation carves on the tracks tier (feet, knees, moving creatures; it fades over 45 s), kept awake while Winter
# holds. Packed snow reads darker and cooler than the loose cover around it (bright tonemapped snow needs a strong
# step to read at play distance), and holds near full until the compaction is half gone, so a trail stays legible
# for most of its life before it fades. Cover 0 (Default, or bare ground) returns the colour unchanged; below the
# tracks tier the switch feeds 0.
TRACKS_HLSL = """
float Pressed = smoothstep(0.0, 0.5, saturate(Compaction)) * saturate(Cover);
return lerp(Color, Color * float3(0.60, 0.65, 0.74), Pressed);
"""

EDIT = unreal.MaterialEditingLibrary


def _pins(material, node):
    names = [str(name) for name in EDIT.get_material_expression_input_names(node)]
    return dict(zip(names, EDIT.get_inputs_for_material_expression(material, node)))


def _source(material, node, pin):
    """(expression, output name) feeding node's input pin."""
    source = _pins(material, node).get(pin)
    if not source:
        raise RuntimeError(f"settled snow anchor {node.get_name()}.{pin} is unconnected")
    found = EDIT.get_input_node_output_name_for_material_expression(node, source)
    if isinstance(found, tuple):
        ok, output = found if isinstance(found[0], bool) else (found[1], found[0])
        output = output if ok else ""
    else:
        output = found or ""
    return source, str(output)


def _one(nodes, what, predicate):
    found = [node for node in nodes if predicate(node)]
    if len(found) != 1:
        raise RuntimeError(f"settled snow: expected one {what}, found {len(found)}")
    return found[0]


def _custom(description_match):
    return lambda node: isinstance(node, unreal.MaterialExpressionCustom) and \
        description_match(str(node.get_editor_property("description") or ""))


def _snow_node(nodes):
    return next((node for node in nodes if _custom(lambda d: d == SNOW_DESCRIPTION)(node)), None)


def has_settled_snow(material):
    return _snow_node(EDIT.get_material_expressions(material)) is not None


def settled_snow_node(material):
    """The patched master's settled-snow node, for a compose that layers colour after Classic water: such a layer
    must give way where its "Cover" output lies (weight x (1 - Cover)), or it paints over the snow."""
    snow = _snow_node(EDIT.get_material_expressions(material))
    if not snow:
        raise RuntimeError(f"{material.get_name()} has no settled snow; run apply_settled_snow on its master first")
    return snow


def _output(name, kind):
    pin = unreal.CustomOutput()
    pin.set_editor_property("output_name", name)
    pin.set_editor_property("output_type", kind)
    return pin


def _configure(node):
    quiet(node, "description", SNOW_DESCRIPTION)
    quiet(node, "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    quiet(node, "include_file_paths", [precision_field.INCLUDE, SEASON_COVER_INCLUDE, SEASON_THAW_INCLUDE,
                                       SNOW_SHADING_INCLUDE, MEADOW_INCLUDE, DRY_ROAD_INCLUDE])
    quiet(node, "code", SETTLED_SNOW_HLSL)
    outputs = [str(pin.get_editor_property("output_name")) for pin in node.get_editor_property("additional_outputs")]
    if outputs != ["Cover", "Glint", "SnowRoughness", "ShelteredWinter"]:
        # Notified: the node builds its output pins on this change. Earlier outputs keep their indices, so their
        # hookups hold.
        node.set_editor_property("additional_outputs", [
            _output("Cover", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
            _output("Glint", unreal.CustomMaterialOutputType.CMOT_FLOAT3),
            _output("SnowRoughness", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
            _output("ShelteredWinter", unreal.CustomMaterialOutputType.CMOT_FLOAT1)])


def _weather_node(nodes):
    return _one(nodes, "MF_AcSurfaceWeather call", lambda n: isinstance(
        n, unreal.MaterialExpressionMaterialFunctionCall) and n.get_editor_property("material_function") and
        n.get_editor_property("material_function").get_name() == "MF_AcSurfaceWeather")


def _ground_bindings(material, nodes):
    gather = _one(nodes, "terrain gather", _custom(lambda d: d.startswith("Terrain type-blend gather")))
    town = _one(nodes, "town ground", _custom(lambda d: d == TOWN_GROUND_DESCRIPTION))
    bindings = {"Types": _source(material, gather, "IdxTex"),
                "RoadMap": _source(material, gather, "WtTex"), "RoadUV": _source(material, gather, "UV"),
                "TownWear": _source(material, town, "GeneratedWear"),
                "Remastered": _source(material, town, "Strength"),
                "Hollow": _source(material, _weather_node(nodes), "CollectionMask")}
    # #8111: the block's Spring aridity corners (SW, SE, NW, NE) and its landblock x, y. UAcWorldStreamer binds both;
    # unbound reads 0, the full green-up.
    x = gather.get_editor_property("material_expression_editor_x") - 400
    y = gather.get_editor_property("material_expression_editor_y") + 300
    weather = unreal.load_asset(WEATHER_MPC)
    for offset, (pin, name) in enumerate((("Rain", "RainIntensity"), ("Wetness", "Wetness"))):
        source = next((node for node in nodes if isinstance(node, unreal.MaterialExpressionCollectionParameter)
                       and node.get_editor_property("collection") == weather
                       and str(node.get_editor_property("parameter_name")) == name), None)
        if not source:
            source = EDIT.create_material_expression(material, unreal.MaterialExpressionCollectionParameter,
                                                     x, y - 120 * (offset + 1))
            source.set_editor_property("collection", weather)
            source.set_editor_property("parameter_name", name)
        bindings[pin] = (source, "")
    # #8155: the block's Winter shelter corners, in the same order, read with the same origin.
    for offset, name in enumerate(("SpringArid", "SpringAridOrigin", "WinterShelter", "AutumnOpen",
                                   "WoodlandWest", "WoodlandCenter", "WoodlandEast")):
        bindings[name] = (_vector_parameter(material, nodes, name, x, y + 120 * offset), "RGBA")
    scour_node = _spell_scour_node(material, nodes, x, y - 360)
    bindings["SpellScour"] = (scour_node, "Scour")
    bindings["SpellScourRim"] = (scour_node, "Rim")
    bindings["LowDetail"] = (_low_detail_node(material, nodes, x, y - 520), "")
    return bindings


def _low_detail_node(material, nodes, x, y):
    """1 on the Low and Off surface tiers (SurfaceTierHigh off), 0 above: a literal the snow branch folds (#8554)."""
    for node in nodes:
        if isinstance(node, unreal.MaterialExpressionStaticSwitchParameter) and \
                str(node.get_editor_property("desc") or "") == LOW_DETAIL_DESCRIPTION:
            return node
    full = EDIT.create_material_expression(material, unreal.MaterialExpressionConstant, x - 160, y)
    reduced = EDIT.create_material_expression(material, unreal.MaterialExpressionConstant, x - 160, y + 60)
    quiet(reduced, "r", 1.0)
    switch = EDIT.create_material_expression(material, unreal.MaterialExpressionStaticSwitchParameter, x, y)
    switch.set_editor_property("parameter_name", "SurfaceTierHigh")
    switch.set_editor_property("default_value", True)
    quiet(switch, "desc", LOW_DETAIL_DESCRIPTION)
    if not EDIT.connect_material_expressions(full, "", switch, "True") or \
            not EDIT.connect_material_expressions(reduced, "", switch, "False"):
        raise RuntimeError("settled snow: cannot wire the Low tier switch")
    return switch


def _spell_scour_node(material, nodes, x, y):
    scour_mf = unreal.load_asset(SPELL_SCOUR_MF)
    if scour_mf is None:
        build_spell_scour_mf()
        scour_mf = unreal.load_asset(SPELL_SCOUR_MF)
    if scour_mf is None:
        raise RuntimeError("settled snow: missing MF_AcSpellScour")
    for node in nodes:
        if isinstance(node, unreal.MaterialExpressionMaterialFunctionCall):
            fn = node.get_editor_property("material_function")
            if fn and fn.get_name() == "MF_AcSpellScour":
                node.set_material_function(scour_mf)
                return node
    call = EDIT.create_material_expression(material, unreal.MaterialExpressionMaterialFunctionCall, x, y)
    if not call.set_material_function(scour_mf):
        raise RuntimeError("settled snow: cannot bind MF_AcSpellScour")
    return call


def _apply_live_snow_scour(material, nodes):
    """Gate MF_AcSurfaceWeather.SnowDepth by (1 - SpellScour) so active snowfall clears too."""
    weather = _weather_node(nodes)
    snow_source, snow_pin = _source(material, weather, "SnowDepth")
    if isinstance(snow_source, unreal.MaterialExpressionCustom) and \
            str(snow_source.get_editor_property("description") or "") == LIVE_SCOUR_DESCRIPTION:
        scour = _spell_scour_node(material, nodes,
                                  weather.get_editor_property("material_expression_editor_x") - 420,
                                  weather.get_editor_property("material_expression_editor_y") + 200)
        if not EDIT.connect_material_expressions(scour, "Scour", snow_source, "Scour"):
            raise RuntimeError("settled snow: cannot refresh live snow scour gate")
        return
    scour = _spell_scour_node(material, nodes,
                              weather.get_editor_property("material_expression_editor_x") - 420,
                              weather.get_editor_property("material_expression_editor_y") + 200)
    gate = EDIT.create_material_expression(material, unreal.MaterialExpressionCustom,
                                           weather.get_editor_property("material_expression_editor_x") - 220,
                                           weather.get_editor_property("material_expression_editor_y") + 160)
    quiet(gate, "description", LIVE_SCOUR_DESCRIPTION)
    quiet(gate, "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    inputs = []
    for name in ("Depth", "Scour"):
        entry = unreal.CustomInput()
        entry.set_editor_property("input_name", name)
        inputs.append(entry)
    quiet(gate, "inputs", inputs)
    quiet(gate, "code", "return Depth * (1.0 - saturate(Scour));")
    if not EDIT.connect_material_expressions(snow_source, snow_pin, gate, "Depth") or \
            not EDIT.connect_material_expressions(scour, "Scour", gate, "Scour") or \
            not EDIT.connect_material_expressions(gate, "", weather, "SnowDepth"):
        raise RuntimeError("settled snow: cannot wire live snow scour gate")


def _vector_parameter(material, nodes, name, x, y):
    for node in nodes:
        if isinstance(node, unreal.MaterialExpressionVectorParameter) and \
                str(node.get_editor_property("parameter_name")) == name:
            return node
    node = EDIT.create_material_expression(material, unreal.MaterialExpressionVectorParameter, x, y)
    quiet(node, "parameter_name", name)
    quiet(node, "default_value", unreal.LinearColor(0.0, 0.0, 0.0, 0.0))
    return node


def _season_weight(material, name, x, y):
    node = EDIT.create_material_expression(material, unreal.MaterialExpressionCollectionParameter, x, y)
    # Notified so the node resolves the parameter's id from the collection.
    node.set_editor_property("collection", unreal.load_asset(WORLD_MPC))
    node.set_editor_property("parameter_name", name)
    return node, ""


def _refresh_inputs(material, snow, nodes):
    """Upgrade existing graphs in place, retaining the upstream connections and pin order."""
    inputs = list(snow.get_editor_property("inputs"))
    names = {str(pin.get_editor_property("input_name")) for pin in inputs}
    bindings = _ground_bindings(material, nodes)
    for season, offset in (("Spring", 120), ("Autumn", 240)):
        if season in names:
            continue
        x = snow.get_editor_property("material_expression_editor_x")
        y = snow.get_editor_property("material_expression_editor_y")
        bindings[season] = _season_weight(material, "Season" + season, x - 200, y + offset)
    for name in bindings:
        if name in names:
            continue
        pin = unreal.CustomInput()
        pin.set_editor_property("input_name", name)
        inputs.append(pin)
    if not bindings.keys() <= names:
        snow.set_editor_property("inputs", inputs)
    for name, (node, output) in bindings.items():
        if not EDIT.connect_material_expressions(node, output, snow, name):
            raise RuntimeError(f"settled snow: cannot connect {name}")


def _refresh_sheen(material, snow):
    """Upgrade the previous constant sheen input to the packed snow / wet rut response."""
    for node in EDIT.get_material_expressions(material):
        if not isinstance(node, unreal.MaterialExpressionLinearInterpolate):
            continue
        pins = _pins(material, node)
        sheen = pins.get("B")
        if pins.get("Alpha") == snow and sheen == snow:
            return
        if pins.get("Alpha") == snow and isinstance(sheen, unreal.MaterialExpressionConstant):
            if not EDIT.connect_material_expressions(snow, "SnowRoughness", node, "B"):
                raise RuntimeError("settled snow: cannot refresh roughness")
            EDIT.delete_material_expression(material, sheen)
            return
    raise RuntimeError("settled snow: missing dry roughness blend")


def _configure_tracks(node):
    quiet(node, "description", TRACKS_DESCRIPTION)
    quiet(node, "output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    quiet(node, "code", TRACKS_HLSL)


def _tracks_node(nodes):
    return next((node for node in nodes if _custom(lambda d: d == TRACKS_DESCRIPTION)(node)), None)


def _freeze_shallows(water, snow, nodes):
    """Classic water's shallows freeze with the settled snow's sheltered Winter weight (#8155), and read the
    sea surface's shore planes up to its cut (#9475)."""
    inputs = list(water.get_editor_property("inputs"))
    named = {str(pin.get_editor_property("input_name")) for pin in inputs}
    missing = [name for name in ("Winter", *SHORE_PLANE_PINS) if name not in named]
    for name in missing:
        pin = unreal.CustomInput()
        pin.set_editor_property("input_name", name)
        inputs.append(pin)
    if missing:
        water.set_editor_property("inputs", inputs)
    shore = _one(nodes, "water shore texture", lambda node:
        isinstance(node, unreal.MaterialExpressionTextureSampleParameter2D) and
        str(node.get_editor_property("parameter_name")) == "WaterShoreDistance")
    for name, channel in SHORE_PLANE_PINS.items():
        if not EDIT.connect_material_expressions(shore, channel, water, name):
            raise RuntimeError(f"settled snow: cannot connect shallows to the shore texture for {name}")
    if not EDIT.connect_material_expressions(snow, "ShelteredWinter", water, "Winter"):
        raise RuntimeError("settled snow: cannot connect shallows to the sheltered Winter weight")
    includes = list(water.get_editor_property("include_file_paths"))
    if SHORE_ICE_INCLUDE not in includes:
        quiet(water, "include_file_paths", includes + [SHORE_ICE_INCLUDE])
    quiet(water, "code", shallow_water_code("Winter"))
    ripples = _one(nodes, "terrain water normal", _custom(lambda d: WATER_NORMAL_DESCRIPTION_KEY in d))
    quiet(ripples, "include_file_paths", WATER_NORMAL_INCLUDES)
    quiet(ripples, "code", WATER_NORMAL_HLSL)


def _add_tracks(material, snow, water, x, y):
    """Insert the tracks node between settled snow and Classic water (inside a batch). The compaction comes from the
    pixel snow-buffer sample the High-tier snow depth already reads (its G channel, times the same UV validity),
    behind the same SurfaceTierHigh switch, so Low and Medium masters compile it out."""
    nodes = list(EDIT.get_material_expressions(material))

    def is_tier_snow(node):
        if not isinstance(node, unreal.MaterialExpressionStaticSwitchParameter) or \
                str(node.get_editor_property("parameter_name")) != "SurfaceTierHigh":
            return False
        flat = _pins(material, node).get("False")
        return isinstance(flat, unreal.MaterialExpressionCollectionParameter) and \
            str(flat.get_editor_property("parameter_name")) == "SnowCover"
    tier_snow = _one(nodes, "SurfaceTierHigh snow depth switch", is_tier_snow)
    depth = _source(material, tier_snow, "True")[0]
    sample = _source(material, depth, "A")[0]
    valid = _source(material, depth, "B")

    def make(cls, dx, dy):
        return EDIT.create_material_expression(material, cls, x + dx, y + dy)

    def connect(source, output, target, pin):
        if not EDIT.connect_material_expressions(source, output, target, pin):
            raise RuntimeError(f"settled snow tracks: cannot connect {pin}")

    compaction = make(unreal.MaterialExpressionMultiply, 0, 300)
    connect(sample, "G", compaction, "A")
    connect(valid[0], valid[1], compaction, "B")
    untracked = make(unreal.MaterialExpressionConstant, 0, 360)
    tier = make(unreal.MaterialExpressionStaticSwitchParameter, 120, 320)
    tier.set_editor_property("parameter_name", "SurfaceTierHigh")
    tier.set_editor_property("default_value", True)
    connect(compaction, "", tier, "True")
    connect(untracked, "", tier, "False")
    tracks = make(unreal.MaterialExpressionCustom, 150, 0)
    inputs = []
    for name in ("Color", "Cover", "Compaction"):
        entry = unreal.CustomInput()
        entry.set_editor_property("input_name", name)
        inputs.append(entry)
    quiet(tracks, "inputs", inputs)
    _configure_tracks(tracks)
    connect(snow, "", tracks, "Color")
    connect(snow, "Cover", tracks, "Cover")
    connect(tier, "", tracks, "Compaction")
    connect(tracks, "", water, "A")
    return tracks


def _answer_shallows_on_off_tier(material):
    """Keep the shore foam, water optics and ripples on the Off tier too (#9490); idempotent.

    That tier skips MF_AcSurfaceWeather. It used to skip these nodes with it, so matte, still shallows met the sea
    surface at a hard line along its cut (ADR 0031). They need only a dry colour, roughness and normal: a switch
    feeds them those where the function is off, and the other tiers compile as before."""
    nodes = list(EDIT.get_material_expressions(material))
    foam = _one(nodes, "shore foam", _custom(lambda d: "shore foam and" in d))
    optics = _one(nodes, "water-fringe optics", _custom(lambda d: "water-fringe" in d))
    ripples = _one(nodes, "terrain water normal", _custom(lambda d: WATER_NORMAL_DESCRIPTION_KEY in d))
    weather = _weather_node(nodes)

    def is_tier_switch(node):
        return isinstance(node, unreal.MaterialExpressionStaticSwitchParameter) and \
            str(node.get_editor_property("parameter_name")) == "SurfaceTierEnabled"
    if is_tier_switch(_source(material, foam, "BaseCol")[0]):
        return
    tiers = [node for node in nodes if is_tier_switch(node)]

    def answered_by(node):
        # Without volcanic ground the optics node feeds the specular switch directly too.
        def takes_main_output(switch):
            source, output = _source(material, switch, "True")
            return source == node and output != "Specular"
        return _one(tiers, "tier output of " + node.get_name(), takes_main_output)
    colour, roughness, normal = (answered_by(node) for node in (foam, optics, ripples))
    specular = _one(tiers, "specular tier output", lambda n: n not in (colour, roughness, normal))

    def connect(source, output, target, pin):
        if not EDIT.connect_material_expressions(source, output, target, pin):
            raise RuntimeError(f"Off tier shallows: cannot connect {pin}")
    # _source names a node's first match, so an output of the function or of the optics is named here.
    for output, node, pin, node_output, enabled in (
            (colour, foam, "BaseCol", "", (weather, "BaseColor")),
            (roughness, optics, "RoughIn", "", (weather, "Roughness")),
            (specular, optics, "SpecIn", "Specular", (weather, "Specular")),
            (normal, ripples, "NormalIn", "", _source(material, ripples, "NormalIn"))):
        dry = _source(material, output, "False")
        switch = EDIT.create_material_expression(
            material, unreal.MaterialExpressionStaticSwitchParameter,
            node.get_editor_property("material_expression_editor_x") - 160,
            node.get_editor_property("material_expression_editor_y"))
        switch.set_editor_property("parameter_name", "SurfaceTierEnabled")
        switch.set_editor_property("default_value", True)
        connect(*enabled, switch, "True")
        connect(*dry, switch, "False")
        connect(switch, "", node, pin)
        connect(node, node_output, output, "False")


def apply_settled_snow(material):
    """Give a terrain master (the splat or a regional copy) the settled-snow branch; idempotent.

    On an existing master, refresh the cover, tracks, sheen and glints. Only the tracks node may sit between
    the settled cover and Classic water. Any intervening regional colour layer could paint over the snow."""
    require_no_play_session("Applying settled winter snow")
    nodes = list(EDIT.get_material_expressions(material))
    water = _one(nodes, "Classic water node", _custom(lambda d: WATER_DESCRIPTION_KEY in d))
    existing = _snow_node(nodes)
    if existing:
        ground = _source(material, water, "A")[0]
        tracks = _tracks_node(nodes)
        if ground != existing and not (tracks and ground == tracks and
                                       _source(material, tracks, "Color")[0] == existing):
            raise RuntimeError(f"{material.get_name()}: a layer sits between settled snow and Classic water; "
                               "apply_settled_snow must run after the regional compose")
        with batch(material) as build:
            _refresh_inputs(material, existing, nodes)
            _configure(existing)
            _freeze_shallows(water, existing, nodes)
            if tracks:
                _configure_tracks(tracks)
            else:
                _add_tracks(material, existing, water,
                            existing.get_editor_property("material_expression_editor_x"),
                            existing.get_editor_property("material_expression_editor_y"))
            _refresh_sheen(material, existing)
            _apply_live_snow_scour(material, list(EDIT.get_material_expressions(material)))
            apply_glints(material, existing)
            _answer_shallows_on_off_tier(material)
        if build.errors:
            raise RuntimeError(f"{material.get_name()}: settled snow does not compile: {build.errors}")
        return existing

    puddle = _one(nodes, "puddle affinity node", _custom(lambda d: d == PUDDLE_DESCRIPTION))
    weather = _weather_node(nodes)

    def is_rain_by_sky(node):
        if not isinstance(node, unreal.MaterialExpressionMultiply):
            return False
        rain = _pins(material, node).get("A")
        return isinstance(rain, unreal.MaterialExpressionCollectionParameter) and \
            str(rain.get_editor_property("parameter_name")) == "RainIntensity"
    rain_by_sky = _one(nodes, "RainIntensity x sky exposure", is_rain_by_sky)
    normal_stack = _one(nodes, "town normal stack", lambda n: isinstance(n, unreal.MaterialExpressionCustom)
                        and {"Town", "Common", "Snow"} <= _pins(material, n).keys())

    bindings = {
        "Ground": _source(material, water, "A"),
        "BaseType": _source(material, puddle, "BaseType"),
        "OverType": _source(material, puddle, "OverlayType"),
        "OverWeight": _source(material, puddle, "OverlayWeight"),
        "RoadWeight": _source(material, puddle, "RoadWeight"),
        "RoadCov": _source(material, water, "RoadCov"),
        "SkyOpen": _source(material, rain_by_sky, "B"),
        "AbsXY": _source(material, water, "AbsXY"),
    }
    puddle_in = _source(material, weather, "PuddleAffinity")
    bindings.update(_ground_bindings(material, nodes))
    wet_rim_roughness = _source(material, weather, "Roughness")[0]
    dry_roughness = _source(material, wet_rim_roughness, "A")
    town_snow = _source(material, normal_stack, "Snow")

    x = water.get_editor_property("material_expression_editor_x") - 300
    y = water.get_editor_property("material_expression_editor_y") - 400
    with batch(material) as build:
        def make(cls, dx, dy):
            return EDIT.create_material_expression(material, cls, x + dx, y + dy)

        def connect(source, output, target, pin):
            if not EDIT.connect_material_expressions(source, output, target, pin):
                raise RuntimeError(f"settled snow: cannot connect {pin}")

        # The streamer zeroes this where the block's baked roof coverage is missing or stale, so settled snow never
        # lies under a roof it cannot see. Unbound keeps the default: open sky, like the weather.
        valid = make(unreal.MaterialExpressionScalarParameter, -200, 60)
        quiet(valid, "parameter_name", "SeasonCoverValid")
        quiet(valid, "default_value", 1.0)
        bindings.update(CoverageValid=(valid, ""),
                        Winter=_season_weight(material, "SeasonWinter", x - 200, y),
                        Spring=_season_weight(material, "SeasonSpring", x - 200, y + 120),
                        Autumn=_season_weight(material, "SeasonAutumn", x - 200, y + 240),
                        NormalWS=(make(unreal.MaterialExpressionVertexNormalWS, -200, 180), ""),
                        PixelDepth=(make(unreal.MaterialExpressionPixelDepth, -200, 240), ""))

        snow = make(unreal.MaterialExpressionCustom, 0, 0)
        inputs = []
        for name in bindings:
            entry = unreal.CustomInput()
            entry.set_editor_property("input_name", name)
            inputs.append(entry)
        quiet(snow, "inputs", inputs)
        _configure(snow)
        for name, (source, output) in bindings.items():
            connect(source, output, snow, name)
        connect(snow, "", water, "A")
        _freeze_shallows(water, snow, nodes)

        # Puddles vanish under the cover: affinity x (1 - cover).
        bare = make(unreal.MaterialExpressionOneMinus, 200, 60)
        connect(snow, "Cover", bare, "")
        puddles = make(unreal.MaterialExpressionMultiply, 300, 60)
        connect(puddle_in[0], puddle_in[1], puddles, "A")
        connect(bare, "", puddles, "B")
        connect(puddles, "", weather, "PuddleAffinity")

        # Dry roughness takes the snow's sheen; the wet bank rim and live weather still act over it.
        roughness = make(unreal.MaterialExpressionLinearInterpolate, 300, 120)
        connect(dry_roughness[0], dry_roughness[1], roughness, "A")
        connect(snow, "SnowRoughness", roughness, "B")
        connect(snow, "Cover", roughness, "Alpha")
        connect(roughness, "", wet_rim_roughness, "A")

        # The town ground's relief flattens under settled cover as under a live fall of the same look.
        flat = make(unreal.MaterialExpressionConstant, 200, 180)
        quiet(flat, "r", TOWN_NORMAL_FLAT_DEPTH)
        depth = make(unreal.MaterialExpressionMultiply, 300, 180)
        connect(snow, "Cover", depth, "A")
        connect(flat, "", depth, "B")
        deeper = make(unreal.MaterialExpressionMax, 400, 180)
        connect(town_snow[0], town_snow[1], deeper, "A")
        connect(depth, "", deeper, "B")
        connect(deeper, "", normal_stack, "Snow")
        _add_tracks(material, snow, water, x, y)
        _apply_live_snow_scour(material, list(EDIT.get_material_expressions(material)))
        apply_glints(material, snow)
        _answer_shallows_on_off_tier(material)
    if build.errors:
        raise RuntimeError(f"{material.get_name()}: settled snow does not compile: {build.errors}")
    return snow
