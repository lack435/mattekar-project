// ============================================================================
// AcObjectMirror setup-light spawning and live ac.Light* CVar re-application,
// extracted from AcObjectMirrorEffects.cpp (issue #524 split) into an owned service.
// ============================================================================

#include "AcSetupLightService.h"
#include "AcFlameFlicker.h"
#include "AcGroundWindow.h"
#include "AcTorchLight.h"
#include "AcGeneralStore.h"
#include "AcAuthoredPropComponent.h"
#include "AcExteriorLightSchedule.h"
#include "AcFireComponent.h"
#include "AcGiantMushroomLightComponent.h"
#include "AcOlthoiWholeRoom.h"
#include "AcWorldStreamer.h"
#include "AcFireLightLook.h"
#include "AcFireProfiles.h"
#include "AcFixtureLight.h"
#include "AcOlthoiAcid.h"
#include "AcOlthoiAcidBasinMotion.h"
#include "AcOlthoiLightOrganComponent.h"
#include "AcOwnPrimitiveData.h"
#include "AcRetailLight.h"
#include "AcRetiredMarkers.h"
#include "AcReviewHotkey.h"
#include "AcTownNetworkScrolls.h"
#include "AcWorldPortalComponent.h"

#include "AcAssetLibrary.h"
#include "AcLightingController.h"
#include "AcParticlePresentation.h"
#include "Util/AcFrameMath.h"
#include "HAL/IConsoleManager.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "UObject/ObjectKey.h"
#include "Components/StaticMeshComponent.h"
#include "Components/MeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/LocalLightComponent.h"

#include "AcBridgeLog.h"
#include "AcPrimitiveDataSlots.h"

using AcUtil::AcToUe;

static float OrganLuminance(const FLinearColor& Colour)
{
	return .2126f * Colour.R + .7152f * Colour.G + .0722f * Colour.B;
}

// acclient submits Diffuse.rgb = authored color * intensity. UE's Unitless local-light
// mode preserves that arbitrary fixed-function scale; this CVar is the one explicit
// exposure-space conversion. Point/spot range is already the client mapping Falloff * 1.5
// before LightRadiusScale is applied. The default 5 is the Holtburg VSM lighting value
// (ADR 0041; matched by UAcBridgeSettings, which owns it): AC's authored ~100-intensity
// lights barely register at the remaster exposure at 1x. 1 (identity) is the raster
// diagnostic, set by console.
static TAutoConsoleVariable<float> CVarLightIntensityScale(TEXT("ac.LightIntensityScale"), 5.0f,
	TEXT("Exposure-space conversion on AC setup-light intensity (all light types)."));
static TAutoConsoleVariable<float> CVarLightRadiusScale(TEXT("ac.LightRadiusScale"), 1.0f,
	TEXT("Scale on acclient point/spot range (LIGHTINFO falloff * 1.5)."));
// AC's outdoor setup lights were authored for a shadowless nearest-N vertex renderer as broad
// area fills (falloffs up to 15 m, some buried below grade purely to tint the street). Under a
// shadowed renderer at the remaster's indoor boost (8x) they flood whole facades into
// incoherent 'sky-lit' walls (s5 Holtburg night finding), so the outdoor population gets its
// own scale: 3x keeps lantern pools attached to their fixtures. -1 = follow the indoor scale.
static TAutoConsoleVariable<float> CVarLightIntensityScaleOutdoor(
	TEXT("ac.LightIntensityScaleOutdoor"), 3.0f,
	TEXT("Outdoor override for ac.LightIntensityScale (landscape building/scenery setup lights\n")
	TEXT("and outdoor-cell objects). 3 default; -1 = follow ac.LightIntensityScale."));
// The size of a spawned outdoor light's emitter, which sets how soft its shadows are. A source
// sphere reaching past a wall lights what is behind it however the wall casts: the old 750 cm
// (tuned to soften fixture-housing shadows on facades, which the housing treatment below now
// handles) let a sconce on a cottage's outer wall tint the room inside green (#4297). Keep it
// smaller than the gap between a wall light and the room behind its wall.
static TAutoConsoleVariable<float> CVarLightSourceRadius(TEXT("ac.LightSourceRadius"), 50.0f,
	TEXT("Source radius (cm) for spawned outdoor AC point/spot lights. 50 (default); 0 = razor\n")
	TEXT("point-source shadows. Much larger wraps exterior wall lights into the rooms behind them."));
// Indoors a broad source a few metres from the occupants wraps light around a character until
// the character's own shadow vanishes (tavern / dungeon finding), so interior lights have their
// own knob. ac.InteriorObjectAmbient gives occupants the fill a broad source once did, so the
// small source does not leave them black out of a lantern's direct line. 50 cm default; -1 = follow.
static TAutoConsoleVariable<float> CVarLightSourceRadiusInterior(
	TEXT("ac.LightSourceRadiusInterior"), 50.0f,
	TEXT("ac.LightSourceRadius (cm) for interior lights (building interiors and dungeons).\n")
	TEXT("50 default (occupants cast shadows); -1 = follow ac.LightSourceRadius."));
// UE drops a point light's whole-scene shadow once the light is small on screen
// (r.Shadow.FadeResolution / r.Shadow.MinResolution) but keeps the light lighting. A room
// lantern under a thatched roof then shines straight through it, and from across town every
// lit building's roof glows where its lanterns hang. The per-light resolution scale feeds that
// fade, so raising it keeps a room light's shadow until it is a few pixels across. Virtual
// shadow maps size their pages from the screen, not from this scale, so under VSM it costs no
// shadow memory; conventional shadow maps would grow every cube with it, so they keep 1.
static TAutoConsoleVariable<float> CVarLightRoomShadowResolutionScale(
	TEXT("ac.LightRoomShadowResolutionScale"), 8.0f,
	TEXT("Shadow resolution scale for room (non-outdoor) local lights under virtual shadow maps.\n")
	TEXT("Keeps their shadow from fading out at distance while they still light, so they do not\n")
	TEXT("shine through roofs. 8 default; 1 = engine default. Ignored without VSM."));
// A handful of authored lights are district-scale outliers (falloff 15 -> 22.5 m realized radius;
// the corpus median is ~5-6 m). In retail's shadowless renderer they were town-square glow; under
// the remaster boost they exit their building through real openings and wash facades 20 m away
// (s5 Holtburg finding: ONE such light was the tavern's incoherent gable patch). Cap the realized
// radius so interiors stay lit for occupants while no light can floodlight the neighborhood:
// 10 m keeps every interior lit for its occupants -- caves and walk-in cellars included. The
// single authored FLT_MAX flood sentinel stays exempt: it exists to be unbounded.
static TAutoConsoleVariable<float> CVarLightRadiusMaxM(TEXT("ac.LightRadiusMaxM"), 10.0f,
	TEXT("Cap (meters) on spawned AC point/spot light attenuation radius, applied before\n")
	TEXT("ac.LightRadiusScale. 10 default; 0 = uncapped. The unbounded flood sentinel is\n")
	TEXT("exempt."));
// Fixture-housing treatment (s5 follow-up). AC authored fixture lights AT the housing origin,
// and the housings are tiny single-quad meshes millimeters from their own light: under real
// shadow maps the housing swallows most of the light (razor frame projections, near-field
// blackout), and the fixture itself renders dark -- the light never looks like it comes FROM
// the lantern. Two spawn-time knobs (the masters' EmissiveScale rides surface color, so glass
// panes glow while frames stay dark; the bounds gate stops housing-scale meshes from swallowing
// their own light with shadow casting). 0 on either = untouched authored state, restores live:
static TAutoConsoleVariable<float> CVarLightFixtureEmissive(TEXT("ac.LightFixtureEmissive"), 200.0f,
	TEXT("EmissiveScale pushed onto light-owning fixture meshes so lanterns/candles read lit\n")
	TEXT("(0 = authored look, and restores it live). Exposure-relative: 200 (default) reads\n")
	TEXT("as a lit lantern at the remaster night anchor. Applied at light spawn and\n")
	TEXT("re-applied/restored live on change."));
static TAutoConsoleVariable<float> CVarLightFixtureShadowMaxBoundsM(
	TEXT("ac.LightFixtureShadowMaxBoundsM"), 1.5f,
	TEXT("Light-owning fixture meshes with bounds radius under this many meters (1.5 default)\n")
	TEXT("stop casting shadows so a housing cannot swallow its own light (0 = everything\n")
	TEXT("casts, and restores live). Housing-scale meshes cast no visible sun shadow, so the\n")
	TEXT("trade is free; large light-owning meshes (lamppost/brazier and up) keep casting."));
// Dungeon overrides for the interior light knobs. The globals above are shared by building
// interiors (shops, basements, taverns) and dungeons, so a dungeon could not be tuned without
// re-lighting every town room. These replace them for INTERIOR lights while the player is in a
// dungeon (the overworld suppressed): every interior light on screen is then a dungeon light,
// since building interiors and the outdoors are not rendered. -1 = follow the global.
// Intensity 8 and source radius 10 cm are the 2026-09 dungeon retune (10 vs the town's 5 was
// the first pass). The 7.5 m cap keeps the later Remastered tunnel pass's pools local;
// radius scale still follows the global.
// An earlier uncapped boost had only been compensating for the missing light markers
// (SpawnMeshlessEffectsHolder), and blew rooms out once they spawned.
static TAutoConsoleVariable<float> CVarDungeonLightIntensityScale(
	TEXT("ac.DungeonLightIntensityScale"), 3.35f,
	TEXT("ac.LightIntensityScale for interior lights while the player is in a dungeon\n")
	TEXT("(exposure-compensated the same way). 3.35 default; -1 = follow ac.LightIntensityScale."));
static TAutoConsoleVariable<float> CVarDungeonLightRadiusMaxM(
	TEXT("ac.DungeonLightRadiusMaxM"), 15.0f,
	TEXT("ac.LightRadiusMaxM for interior lights while the player is in a dungeon (0 =\n")
	TEXT("uncapped). 15 default; -1 = follow ac.LightRadiusMaxM."));
static TAutoConsoleVariable<float> CVarDungeonLightRadiusScale(
	TEXT("ac.DungeonLightRadiusScale"), 2.5f,
	TEXT("ac.LightRadiusScale for interior lights while the player is in a dungeon.\n")
	TEXT("2.5 default; -1 = follow ac.LightRadiusScale."));
// 8 cm, a flame's own size, was chosen with the falloff below (2026-11, Drudge Hideout and the
// Training Academy): at 35 a pooled torch's shadows went too soft to model the stone beside it.
static TAutoConsoleVariable<float> CVarDungeonLightSourceRadius(
	TEXT("ac.DungeonLightSourceRadius"), 8.0f,
	TEXT("ac.LightSourceRadiusInterior (cm) while the player is in a dungeon.\n")
	TEXT("8 default; -1 = follow ac.LightSourceRadiusInterior."));
// At the global flat falloff a wall torch lights its whole room almost evenly, so each wall is
// lit head-on by the torches across from it and carved relief reads flat when faced (Drudge
// Hideout finding). A higher exponent pools each light on the surfaces beside its fixture.
// One value is one pool size on every dungeon light: see AcDungeonFalloffFloor. 5 halves a light
// about 4 m from its fixture; the user chose it across the Drudge Hideout and the Academy.
static TAutoConsoleVariable<float> CVarDungeonLightFalloffExponent(
	TEXT("ac.DungeonLightFalloffExponent"), 5.0f,
	TEXT("How tightly every interior light pools while the player is in a dungeon: the falloff exponent\n")
	TEXT("a standard wall torch (11.25 m reach) gets. Lights with another reach, fixture profiles and\n")
	TEXT("retail room lights are matched to the same pool; one already tighter keeps its own. 5 default;\n")
	TEXT("-1 = off (ac.LightFalloffExponent and each profile's own)."));
// Retail light markers (invisible empty-by-design setups; SpawnMeshlessEffectsHolder) are most
// dungeon lighting. Only the player's cell + PVS is built, so at most 211 are resident anywhere
// (0x02E0036C); there, shadowing them measured ~0.5 ms GPU / ~1 ms render thread (issue #1560),
// cheap enough to keep them shadowed, since an unshadowed light is not occluded by walls.
// 0 and 1 remain for A/B measurement.
static TAutoConsoleVariable<int32> CVarLightMarkers(
	TEXT("ac.LightMarkers"), 2,
	TEXT("Retail light-marker lights: 0 = off, 1 = lit without shadows,\n")
	TEXT("2 = lit and shadowed like authored fixture lights (default)."));
// Retail's room lighting (AcRetailLight, re/offsets/d3d-lights.md): interior retail setup lights take
// retail's colour, reach and curve. Outdoors, remastered fixtures, world portals and creature-carried
// lights keep theirs. Retail's white viewer light is left out: it erases cast shadows (#3873).
static TAutoConsoleVariable<int32> CVarRetailLightShape(
	TEXT("ac.RetailLightShape"), 1,
	TEXT("Retail's room lighting: 1 (default) gives interior retail setup lights retail's colour, reach\n")
	TEXT("and curve, and dungeons ac.DungeonFilmToe and ac.RetailDungeonExposureBias; 0 uses the\n")
	TEXT("ac.Light* policy and the world toe. Shift+Pause flips it."));
bool AcRetailLight::IsRoomLightingOn()
{
	return CVarRetailLightShape.GetValueOnGameThread() != 0;
}
// A/B review of #4225: 0 keeps every retail light a whole-room Olthoi remaster would retire.
static TAutoConsoleVariable<int32> CVarOlthoiRetailLightRetire(
	TEXT("ac.OlthoiRetailLightRetire"), 1,
	TEXT("1 (default): a whole-room Olthoi remaster owns its room's light, so an unclaimed retail light\n")
	TEXT("standing in it is dark. 0 keeps them (A/B review only)."));
static TAutoConsoleVariable<float> CVarRetailLightLevel(
	TEXT("ac.RetailLightLevel"), 400.0f,
	TEXT("UE intensity (exposure-compensated) of a retail light at full colour under ac.RetailLightShape."));
static TAutoConsoleVariable<float> CVarDungeonRetailLightLevel(
	TEXT("ac.DungeonRetailLightLevel"), -1.0f,
	TEXT("ac.RetailLightLevel for interior retail lights while the player is in a dungeon.\n")
	TEXT("-1 (default) follows ac.RetailLightLevel."));
static TAutoConsoleVariable<float> CVarRetailLightGamma(
	TEXT("ac.RetailLightGamma"), AcRetailLight::DisplayGamma,
	TEXT("Decode of a retail light's display-space colour under ac.RetailLightShape; 1 = as stored."));
// The hue-preserving dungeon grade (#3951) shows a fire's light in its own colour, and retail's are pale;
// the per-channel curve had deepened them toward their strongest channel, which this restores on the light.
static TAutoConsoleVariable<float> CVarDungeonFlameLightDepth(
	TEXT("ac.DungeonFlameLightDepth"), 2.0f,
	TEXT("In dungeons under ac.RetailLightShape, the power on an open fire's light colour at its own luminance,\n")
	TEXT("deepening it toward its strongest channel whatever its hue (1 = as is). Lanterns keep theirs."));

// Colour raised to Power (normalised by its brightest channel), at its own luminance: its hue deepens.
static FLinearColor AcDeepenHue(const FLinearColor& Colour, float Power)
{
	const float Max = FMath::Max3(Colour.R, Colour.G, Colour.B);
	if (Max <= 0.0f)
	{
		return Colour;
	}
	FLinearColor Deep(FMath::Pow(Colour.R / Max, Power), FMath::Pow(Colour.G / Max, Power),
		FMath::Pow(Colour.B / Max, Power), Colour.A);
	const float DeepLuminance = Deep.GetLuminance();
	if (DeepLuminance > 0.0f)
	{
		const float Scale = Colour.GetLuminance() / DeepLuminance;
		Deep.R *= Scale;
		Deep.G *= Scale;
		Deep.B *= Scale;
	}
	return Deep;
}

static bool AcUsesDungeonLightValues(bool bOutdoor)
{
	return !bOutdoor && UAcLightingController::IsPlayerInDungeon();
}
static float AcDungeonOverride(const TAutoConsoleVariable<float>& Override, float Global, bool bOutdoor)
{
	const float Value = Override.GetValueOnGameThread();
	return AcUsesDungeonLightValues(bOutdoor) && Value >= 0.0f ? Value : Global;
}
static float AcEffectiveLightRadiusScale(bool bOutdoor)
{
	return FMath::Max(0.01f, AcDungeonOverride(CVarDungeonLightRadiusScale,
		CVarLightRadiusScale.GetValueOnGameThread(), bOutdoor));
}
static float AcEffectiveLightSourceRadius(bool bOutdoor)
{
	float Radius = CVarLightSourceRadius.GetValueOnGameThread();
	const float Interior = CVarLightSourceRadiusInterior.GetValueOnGameThread();
	if (!bOutdoor && Interior >= 0.0f)
	{
		Radius = Interior;
	}
	return FMath::Max(0.0f, AcDungeonOverride(CVarDungeonLightSourceRadius, Radius, bOutdoor));
}
static float AcCappedLightRangeM(float RangeM, bool bUnboundedLocal, bool bOutdoor,
	const ULightComponent* Light)
{
	// Approved hillside-house lamp (0x020001BC in room 0x034E0011, Holtburg's cell 0x0162 and every copy): its
	// 4.5 m falloff missed the occupied opposite corner, so it reaches 12 m. Other lamps retain the cap.
	if (const AActor* Fixture = Light ? Light->GetOwner() : nullptr;
		Fixture && Fixture->ActorHasTag(AcFixtureLight::LongReachLampTag))
	{
		return 12.0f;
	}
	const float CapM = AcDungeonOverride(
		CVarDungeonLightRadiusMaxM, CVarLightRadiusMaxM.GetValueOnGameThread(), bOutdoor);
	if (CapM <= 0.0f || bUnboundedLocal)
	{
		return RangeM;
	}
	return FMath::Min(RangeM, CapM);
}
static float AcEffectiveLightIntensityScale(bool bOutdoor)
{
	const float Base = FMath::Max(0.0f, AcDungeonOverride(
		CVarDungeonLightIntensityScale, CVarLightIntensityScale.GetValueOnGameThread(), bOutdoor));
	if (!bOutdoor)
	{
		// INTERIOR lights render exposure-constant (same compensation as the CPD glows):
		// interiors do not see the sky, so a lantern-lit room must read identically at any
		// hour. Without this the day/night EV swing lifted lantern-lit characters ~0.6 stops
		// at noon, pushing skin into the tonemapper shoulder where it desaturates to plastic
		// (s5 midday finding, user-caught A/B). Outdoor lights stay uncompensated -- they
		// live in the day/night world and ride its exposure like everything else outside.
		return Base * UAcLightingController::GetGlowExposureCompensation();
	}
	const float Outdoor = CVarLightIntensityScaleOutdoor.GetValueOnGameThread();
	return Outdoor >= 0.0f ? Outdoor : Base;
}
// One retail setup (0x02001096) uses FLT_MAX as an explicitly unbounded point-light
// falloff. Multiplying that by 1.5 and centimeters overflows. Mattekar realizes at most
// the largest ground window (AcGroundWindow, 17x17 landblocks at Landscape Ultra); its
// corner-to-corner span as the finite renderer bound preserves the light everywhere geometry
// can exist while keeping UE's light bounds and inverse radius valid.
static constexpr float AcUnboundedLocalLightRangeM =
	(2 * AcGroundWindow::MaxRadius + 1) * AcUtil::AcLandblockMeters * UE_SQRT_2;
static constexpr float AcUnboundedFalloffThreshold = 1.0e30f;
static float AcLocalLightRangeM(float FalloffM)
{
	return FalloffM >= AcUnboundedFalloffThreshold
		? AcUnboundedLocalLightRangeM
		: FalloffM * 1.5f;
}
// The one retail FLT_MAX sentinel must illuminate the realized world, but a 4096 m movable
// point-light shadow cube is pathological and has no meaningful fixed-function analogue, so it
// never shadows. A light marker lights and shadows as ac.LightMarkers says. A creature's retail
// setup light sits inside its own opaque skeletal mesh (e.g. a Magma Golem's core), so casting
// shadows makes its own torso/pelvis block half its light into a one-sided wedge. An exterior
// lamp dark by day (#3010) leaves the scene entirely, so a street of unlit lamps costs no shadow maps.
static void AcApplyLightShadowing(ULightComponent* Light, bool bUnboundedLocal, bool bMarker,
	bool bScheduleLit, bool bCreatureLight = false)
{
	const int32 Markers = CVarLightMarkers.GetValueOnGameThread();
	const bool bShadow = !bUnboundedLocal && !bCreatureLight && (!bMarker || Markers >= 2);
	Light->SetCastShadows(bShadow);
	Light->SetCastVolumetricShadow(bShadow);
	// No engine setter: the render state reads bAffectsWorld when it is (re)created.
	const bool bAffectsWorld = (!bMarker || Markers > 0) && bScheduleLit;
	if (Light->bAffectsWorld != bAffectsWorld)
	{
		Light->bAffectsWorld = bAffectsWorld;
		Light->MarkRenderStateDirty();
	}
}
static void AcHoldShadows(ULightComponent& Light)
{
	Light.SetCastShadows(false);
	Light.SetCastVolumetricShadow(false);
}
static TAutoConsoleVariable<int32> CVarMissileLightShadows(TEXT("ac.MissileLightShadows"), 1,
	TEXT("How many lights of flying objects (spell projectiles) cast shadows at once, the nearest to the camera first\n")
	TEXT("(1 default; 0 = none; -1 = all). Read as each object appears."));
static bool AcUsesVirtualShadows()
{
	static const IConsoleVariable* VirtualShadows =
		IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shadow.Virtual.Enable"));
	return VirtualShadows && VirtualShadows->GetInt() != 0;
}
// The shadow resolution scale a light should carry now (CVarLightRoomShadowResolutionScale).
static float AcRoomShadowResolutionScale(bool bLocal, bool bOutdoor)
{
	if (!bLocal || bOutdoor || !AcUsesVirtualShadows())
	{
		return 1.0f;
	}
	return FMath::Max(1.0f, CVarLightRoomShadowResolutionScale.GetValueOnGameThread());
}
static TAutoConsoleVariable<int32> CVarLightStillTreeShadows(TEXT("ac.LightStillTreeShadows"), 2,
	TEXT("The lights whose shadows of outdoor trees and plants hold still instead of swaying. The engine redraws a\n")
	TEXT("swaying tree every frame for each light that reaches it. 0 = none, 1 = lamps indoors, whose walls hide\n")
	TEXT("those shadows, 2 = world portals too (default)."));
bool UAcSetupLightService::HoldsPortalTreeShadows()
{
	return CVarLightStillTreeShadows.GetValueOnGameThread() >= 2 && AcUsesVirtualShadows();
}
static void AcApplyLocalShadows(ULightComponent& Light, float ResolutionScale, bool bRoom, bool bWorldPortal)
{
	// No engine setter: the render state reads ShadowResolutionScale when it is (re)created.
	if (Light.ShadowResolutionScale != ResolutionScale)
	{
		Light.ShadowResolutionScale = ResolutionScale;
		Light.MarkRenderStateDirty();
	}
	// Our engine's virtual shadow maps hold the wind still for such a light; a mesh that moves still updates its shadow.
	// Only for those: with classic shadow maps the flag would draw moving meshes into the light's cached shadow.
	Light.SetForceCachedShadowsForMovablePrimitives(
		(bRoom && CVarLightStillTreeShadows.GetValueOnGameThread() >= 1 && AcUsesVirtualShadows()) ||
		(bWorldPortal && UAcSetupLightService::HoldsPortalTreeShadows()));
}
// D3D9 used reciprocal-linear distance attenuation (0,1,0). UE has no identical
// built-in local-light profile, so use its non-inverse-square path with exponent 1 as
// the closest bounded modern-Lumen representation; retain a calibration knob.
static TAutoConsoleVariable<float> CVarLightFalloffExponent(TEXT("ac.LightFalloffExponent"), 1.0f,
	TEXT("UE bounded falloff exponent for AC point/spot lights (1 approximates linear attenuation)."));
// UE's bounded falloff is a function of distance over the light's radius, so one exponent is a
// wider pool on a longer light (a brazier reaches 27.5 m, a candle 15 m, a wall torch 11.25 m).
// The dungeon override is stated for the wall torch and scaled by the squared radius ratio, which
// gives every light the same pool; it is a floor, so a light that is already tighter keeps its own.
static constexpr float AcDungeonFalloffReferenceM = 11.25f;
static float AcDungeonFalloffFloor(float Exponent, float RadiusM, float Override, bool bDungeonLight)
{
	if (!bDungeonLight || Override < 0.0f)
	{
		return Exponent;
	}
	return FMath::Max(Exponent, FMath::Min(512.0f, Override * FMath::Square(RadiusM / AcDungeonFalloffReferenceM)));
}
// Flame flicker (issue #1009 s5 interior finding). Retail lights are constant, but under the
// remaster's shadowed renderer a perfectly steady lantern reads as studio lighting: without any
// movement in the light, same-albedo interior faces at different angles converge to identical
// values and depth cues die. A small deterministic two-sine wobble on FLAME-COLORED lights
// (strictly R > G > B: candles, lanterns, torches; portal magenta and magic blues never pass)
// makes the pools breathe just enough that geometry differences re-read. Mesh-less retail light
// markers stay steady: flicker belongs to a visible flame. Not a horror flicker:
// 0.2 (default, the s5 value) is a fireside sway, both noise octaves are slow and the amplitude
// is a fraction of base.
static TAutoConsoleVariable<float> CVarLightFlicker(TEXT("ac.LightFlicker"), 0.2f,
	TEXT("Fractional intensity wobble on warm (flame-colored) spawned lights (0.2 default;\n")
	TEXT("0 = steady, and restores it live). Cool-colored lights (portals, magic) never\n")
	TEXT("flicker, except a magic torch's visible flame (the cyan gilded sconce)."));
// Round-robin cadence for the wobble (issue #1269). Each SetIntensity dirties the light's render
// state, and a town holds 100+ warm lights, so writing every one every UE tick (~100 Hz) cost
// 0.12-0.3 ms per tick in Arwic. Lights are interleaved across N ticks, so each samples the wave
// at 100/N Hz and holds the value between samples. The waveform, phase and amplitude are
// unchanged; what changes is the step between consecutive samples of one light. Simulated over
// the wave below at the default 0.2 amplitude, as a fraction of base intensity: 10 ms hold
// (N=1) mean 1.1%, p95 2.4%, max 4.2%; 20 ms (N=2) mean 2.1%, p95 4.8%, max 8.5%; 30 ms (N=3)
// mean 3.1%, p95 7.1%, max 12%. 2 is the default: 50 Hz stays above flicker-fusion for steps of
// this size and halves the writes; 3 saves more at the cost of the occasional visible step on the
// fast octave. 1 restores the every-tick write.
static TAutoConsoleVariable<int32> CVarLightFlickerStride(TEXT("ac.LightFlickerStride"), 2,
	TEXT("Write each flame-flickering light's intensity every N ticks, lights interleaved\n")
	TEXT("(2 default; 1 = every tick; 3 = ~33 Hz, occasional visible step). The wobble\n")
	TEXT("waveform itself is unchanged."));
// Re-deriving a light's treatment (its owner's fire and replacement, the fixture and torch looks, colour,
// reach, retirement) cost about 2.8 us per light per update even in a Development build, and a dense town
// at night registers about 700 lights (2 ms a frame in Shoushi, #4568). Nearly all of it repeats from one
// update to the next. Each light now re-derives on its own slot every N updates, lights interleaved, and
// on any update where something it reads globally changed (a cvar, exposure, the dungeon flag, its
// visibility or its night schedule) or its look moves every frame; between derivations flicker rides on
// the last derived intensity. An owner's own change (a fire lit, a replacement shown) reaches its light
// within N updates. 1 re-derives every light every update.
static TAutoConsoleVariable<int32> CVarLightDeriveStride(TEXT("ac.LightDeriveStride"), 4,
	TEXT("Re-derive each spawned light's treatment every N updates, lights interleaved (4 default;\n")
	TEXT("1 = every update). Global changes and per-frame looks always re-derive at once."));
// The wobble waveform: two octaves of 1D Perlin noise -- a slow wander carrying a faster
// shimmer. Sines were tried first and read as quantized "stages" (a dominant slow sine dwells
// at its extremes); Perlin wanders without ever settling, which is what a flame does.
// Deterministic in world time + per-light phase (no RNG): identical every session and cheap to
// evaluate. The source wave is smooth; the rendered intensity is this wave sampled and held at
// the ac.LightFlickerStride cadence (see the step sizes there), which is what TAA/TSR sees.
// Perlin output clusters well inside [-1,1], so the sum is renormalized to use the full range.
float AcFlameFlicker::Wave(double TimeSeconds, float Phase)
{
	const float T = static_cast<float>(TimeSeconds);
	const float N = 0.65f * FMath::PerlinNoise1D(T * 1.7f + Phase) +
		0.35f * FMath::PerlinNoise1D(T * 7.3f + Phase * 3.1f);
	return FMath::Clamp(N * 2.2f, -1.0f, 1.0f);
}

float AcFlameFlicker::Strength()
{
	return FMath::Clamp(CVarLightFlicker.GetValueOnGameThread(), 0.0f, 1.0f);
}

uint32 AcFlameFlicker::Stride()
{
	return static_cast<uint32>(FMath::Max(1, CVarLightFlickerStride.GetValueOnGameThread()));
}
// Marks an outdoor placement's actor, so an authored fixture on it can tell a street lamp from the
// same fixture standing in a room or dungeon (#3765, #3768).
static const FName AcOutdoorPlacementTag(TEXT("MattekarOutdoorPlacement"));
// Marks every placed object's actor, indoors or out (a static or a mirrored server object), as opposed to
// an env cell's own room geometry (#4596).
static const FName AcPlacementTag(TEXT("MattekarPlacement"));
// Counts every change to either tag on any actor, so a light reads its owner's tags once per change (#9386).
static uint32 AcPlacementRevision = 1;

bool UAcSetupLightService::IsOutdoorPlacement(const AActor& Actor)
{
	return Actor.ActorHasTag(AcOutdoorPlacementTag);
}

void UAcSetupLightService::SetOutdoorPlacement(AActor& Actor, bool bOutdoor)
{
	++AcPlacementRevision;
	if (bOutdoor)
	{
		Actor.Tags.AddUnique(AcOutdoorPlacementTag);
	}
	else
	{
		Actor.Tags.Remove(AcOutdoorPlacementTag);
	}
	UAcAuthoredPropComponent::RefreshPlacementAmbient(Actor);
}

bool UAcSetupLightService::IsPlacement(const AActor& Actor)
{
	return Actor.ActorHasTag(AcPlacementTag);
}

// Defined next to AttachSetupLights; also used by the SetLightHook toggle path above it.
static void AcApplyFixtureHousingTreatment(AActor* Actor, bool bActive, float LitFraction);

// Reversible: bActive true applies the treatment at the CURRENT cvar values, false restores
// the authored state (cast shadows on, fixture boost 0 -- the per-primitive default, since
// unset primitives fall back to the parameter's 0). SetLightHook toggles and live cvar
// flips both route through here (review rv-58080-1 f1/f2). LitFraction is the exterior night
// schedule (#3010): a lamp dark by day keeps its treatment but loses its glow.
// Under hard local shadows (r.Shadow.Virtual.SMRT.RayCountLocal 0: Medium and High shadow
// quality, #3816) a lamp post's own frame throws razor-edged wedges from its light across the
// road. Ultra's soft shadows blur them away. So while
// local shadows are hard, light-owning fixtures up to lamppost size stop casting shadows too.
static constexpr float AcHardShadowFixtureMaxBoundsM = 4.0f;
static const FName AcFixtureShadowSuppressedTag(TEXT("MattekarFixtureShadowSuppressed"));

static float AcEffectiveFixtureShadowMaxBoundsM()
{
	const float Configured = CVarLightFixtureShadowMaxBoundsM.GetValueOnGameThread();
	static const TConsoleVariableData<int32>* RayCountLocal =
		IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.Shadow.Virtual.SMRT.RayCountLocal"));
	const bool bHardLocalShadows = RayCountLocal && RayCountLocal->GetValueOnGameThread() <= 0;
	return Configured > 0.0f && bHardLocalShadows
		? FMath::Max(Configured, AcHardShadowFixtureMaxBoundsM) : Configured;
}

static void AcApplyFixtureHousingTreatment(AActor* Actor, bool bActive, float LitFraction)
{
	const float Emissive = FMath::Max(0.0f, CVarLightFixtureEmissive.GetValueOnGameThread());
	const float MaxBoundsM = CVarLightFixtureShadowMaxBoundsM.GetValueOnGameThread();
	// With both knobs at 0 an ACTIVE apply has nothing to write -- leave the components
	// byte-for-byte untouched. A restore (bActive false) always proceeds so a flip-to-zero
	// can undo.
	if (bActive && Emissive <= 0.0f && MaxBoundsM <= 0.0f) { return; }
	// Emissive shares the housing-scale definition; with the shadow cvar unset it still
	// needs a gate (a building owning interior lights must not glow), so it falls back to
	// the validated 1.5 m housing bound. The shadow gate widens under hard local shadows
	// (AcEffectiveFixtureShadowMaxBoundsM); the glow gate does not, so a lamp post's pole
	// never glows.
	const float HousingGateM = MaxBoundsM > 0.0f ? MaxBoundsM : 1.5f;
	const float ShadowGateCm = FMath::Max(0.0f, AcEffectiveFixtureShadowMaxBoundsM()) * 100.0f;
	const bool bSuppressShadow = bActive && MaxBoundsM > 0.0f;
	// Exposure-compensated so the lantern glow reads constant across the day cycle, then lifted
	// by the night glow gain so a lit lantern has the headroom bloom needs for a halo (#2970).
	const float EmissiveTarget = bActive
		? Emissive * UAcLightingController::GetGlowExposureCompensation() * UAcLightingController::GetGlowGain() * LitFraction : 0.0f;
	TInlineComponentArray<UStaticMeshComponent*> Meshes(Actor);
	for (UStaticMeshComponent* Mesh : Meshes)
	{
		if (Mesh == nullptr || AcOwnPrimitiveData::IsOwned(*Mesh)
			// Authored lanterns own both their light-following CPD and shadow policy.
			|| Mesh->ComponentHasTag(TEXT("MattekarLampGlow")))
		{
			continue;
		}
		// The tag records what this pass suppressed, so a gate that shrinks (hard -> soft
		// shadows, a cvar edit) hands the shadow back instead of leaving it off until the cell
		// re-streams. A mesh that already cast none (a part its prop keeps shadowless, #4283) is
		// not this pass's to suppress, so it is never handed a shadow back.
		if (bSuppressShadow && Mesh->Bounds.SphereRadius <= ShadowGateCm)
		{
			if (Mesh->CastShadow)
			{
				Mesh->SetCastShadow(false);
				Mesh->ComponentTags.AddUnique(AcFixtureShadowSuppressedTag);
			}
		}
		else if (Mesh->ComponentTags.Remove(AcFixtureShadowSuppressedTag) > 0)
		{
			Mesh->SetCastShadow(true);
		}
		if (Mesh->Bounds.SphereRadius > HousingGateM * 100.0f)
		{
			continue;
		}
		// Restore-to-0 only touches primitives the apply pass actually wrote (an unset CPD
		// slot already reads as the parameter's 0 default), so a zero-knob path -- including
		// the sentinel-triggered first UpdateSpawnedLights pass and inactive spawns -- never
		// dirties render state (review rv-58080-3 f5).
		const bool bCpdWritten = Mesh->GetCustomPrimitiveData().Data.IsValidIndex(
			AcPrimitiveDataSlots::FixtureGlow);
		if (EmissiveTarget > 0.0f || bCpdWritten)
		{
			Mesh->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::FixtureGlow, EmissiveTarget);
		}
	}
}

void UAcSetupLightService::AttachSetupLights(AActor* Actor, uint32 SetupId, bool bActive,
	TArray<TWeakObjectPtr<ULightComponent>>* OutComponents, bool bOutdoor, bool bFixtureHousing,
	bool bCreatureLight, uint32 SourceCellId, uint32 PlacementModelId)
{
	if (Actor == nullptr) { return; }
	if (PlacementModelId == 0) { PlacementModelId = SetupId; }
	const FTransform SetupOrigin = PlacementModelId == SetupId ? FTransform::Identity :
		UAcAuthoredPropComponent::RestingMount(PlacementModelId);
	// Every placement passes through here, lit or not: a fixture whose light is authored (a lamp
	// retail gave none) still needs to know where it stands.
	++AcPlacementRevision;
	Actor->Tags.AddUnique(AcPlacementTag);
	if (bOutdoor)
	{
		Actor->Tags.AddUnique(AcOutdoorPlacementTag);
	}
	const TArray<FAcLight>* Lights = Assets->SetupLightDefs.Find(SetupId);
	if (Lights == nullptr) { return; }

	const float IntensityScale = AcEffectiveLightIntensityScale(bOutdoor);
	const float RadiusScale = AcEffectiveLightRadiusScale(bOutdoor);
	const float FalloffExp = FMath::Max(0.1f, CVarLightFalloffExponent.GetValueOnGameThread());
	const float SourceRadius = AcEffectiveLightSourceRadius(bOutdoor);
	const bool bMarker = Assets->IsSetupMeshEmptyByDesign(SetupId);
	USceneComponent* Root = Actor->GetRootComponent();
	// One dusk moment per fixture, so every light, glow and flame on it lights together (#3010).
	const float DuskFraction = AcExteriorLightSchedule::DuskFraction(*Actor);
	const float ScheduleLit = AcExteriorLightSchedule::CurrentLitFraction(
		DuskFraction, Assets->GetRequestedEffectsRendition());
	float HousingLit = 1.0f;
	int32 Made = 0, Points = 0, Directionals = 0, Spots = 0;
	const float AppliedShadowM = bFixtureHousing ? AcEffectiveFixtureShadowMaxBoundsM() : -1.0f;
	for (const FAcLight& L : *Lights)
	{
		ULightComponent* Light = nullptr;
		switch (L.Type)
		{
		case EAcSetupLightType::Point:
			Light = NewObject<UPointLightComponent>(Actor);
			++Points;
			break;
		case EAcSetupLightType::Directional:
			Light = NewObject<UDirectionalLightComponent>(Actor);
			++Directionals;
			break;
		case EAcSetupLightType::Spot:
			Light = NewObject<USpotLightComponent>(Actor);
			++Spots;
			break;
		}
		if (Light == nullptr) { continue; }

		Actor->AddInstanceComponent(Light);
		Light->SetMobility(EComponentMobility::Movable);
		if (Root) { Light->SetupAttachment(Root); }
		// Same setup-space reflection as meshes and object transforms. AC's light
		// direction is the frame +Y axis; UE light components emit along +X, so the
		// final -90 deg local yaw maps +X to converted AC +Y (UE -Y).
		const FQuat FrameRotation(
			L.AcOrientation.X, -L.AcOrientation.Y, L.AcOrientation.Z, -L.AcOrientation.W);
		const FQuat ForwardBasis = FRotator(0.0f, -90.0f, 0.0f).Quaternion();
		const FTransform Relative = FTransform(FrameRotation * ForwardBasis,
			FVector(L.AcOffset.X * AcToUe, -L.AcOffset.Y * AcToUe, L.AcOffset.Z * AcToUe)) * SetupOrigin;
		const FVector RelativeLocation = Relative.GetLocation();
		Light->SetRelativeTransform(Relative);
		const bool bLocal = L.Type != EAcSetupLightType::Directional;
		const bool bUnboundedLocal = bLocal && L.FalloffM >= AcUnboundedFalloffThreshold;
		const float RangeM = bLocal ? AcLocalLightRangeM(L.FalloffM) : 0.0f;
		const bool bSchedule = !bCreatureLight && AcExteriorLightSchedule::Follows(bOutdoor, L.Color, SetupId);
		const float LightLit = bSchedule ? ScheduleLit : 1.0f;
		if (bSchedule)
		{
			Light->ComponentTags.Add(AcExteriorLightSchedule::LightTag);
			HousingLit = ScheduleLit;
		}
		Light->SetLightColor(L.Color);
		Light->SetIntensity(L.Intensity * IntensityScale * LightLit);
		// Ordinary authored point/spot/directional lights stay fully shadowed; creature-carried
		// lights sit inside the creature's own opaque body so they radiate 360 deg without self-shadowing.
		AcApplyLightShadowing(Light, bUnboundedLocal, bMarker, LightLit > 0.0f, bCreatureLight);
		AcApplyLocalShadows(*Light, AcRoomShadowResolutionScale(bLocal, bOutdoor), bLocal && !bOutdoor, false);
		Light->SetVisibility(bActive);
		if (bActive) { Light->ComponentTags.AddUnique(AcFixtureLight::ServerLitTag); }
		if (ULocalLightComponent* Local = Cast<ULocalLightComponent>(Light))
		{
			Local->SetIntensityUnits(ELightUnits::Unitless);
			Local->SetAttenuationRadius(
				AcCappedLightRangeM(RangeM, bUnboundedLocal, bOutdoor, Light) * RadiusScale * AcToUe);
		}
		if (UPointLightComponent* Point = Cast<UPointLightComponent>(Light))
		{
			Point->SetUseInverseSquaredFalloff(false);
			Point->SetLightFalloffExponent(FalloffExp);
			Point->SetSourceRadius(AcGeneralStore::LightSourceRadius(Actor, SourceRadius)); // covers spot too
		}
		if (USpotLightComponent* Spot = Cast<USpotLightComponent>(Light))
		{
			// D3D Theta/Phi are full cone angles; UE stores half-angles from axis.
			const float HalfConeDeg = FMath::Clamp(
				FMath::RadiansToDegrees(L.ConeAngleRad) * 0.5f, 0.1f, 89.0f);
			Spot->SetInnerConeAngle(HalfConeDeg);
			Spot->SetOuterConeAngle(HalfConeDeg);
		}
		Light->RegisterComponent();
		// Warm gate for ac.LightFlicker: strictly flame-ordered channels only, only local
		// lights (a directional is never a flame), and only lights with a visible source. A
		// retail light marker has no mesh, so there is no flame on screen to justify the
		// wobble; it lights the room steadily. Phase from the component id decorrelates
		// neighboring flames without RNG.
		// A magic torch's flame flickers whatever its colour (AcTorchLight::IsMagicTorch), and so does a light its
		// remastered look recolours to a flame's (the oil lamp's white retail light, warmed at its wick).
		const AcFixtureLight::FProfile* Look = AcFire::FindLightLook(SetupId);
		const bool bFlameLook = Look && Look->Colour && Look->Colour->R > Look->Colour->G && Look->Colour->G > Look->Colour->B;
		const bool bWarm = bLocal && !bMarker &&
			((L.Color.R > L.Color.G && L.Color.G > L.Color.B) || AcTorchLight::IsMagicTorch(SetupId) || bFlameLook);
		const float FlickerPhase = static_cast<float>(Light->GetUniqueID() % 628u) * 0.01f;
		SpawnedLights.Add(
			{ Light, L.Intensity, RangeM, bLocal, bOutdoor, bFixtureHousing, bWarm, FlickerPhase,
				// Slots advance only for lights that flicker, so a regular warm/cool spawn
				// pattern cannot land every warm light on one slot.
				bWarm ? NextFlickerSlot++ : 0u, /*bLastVisible=*/false, bMarker,
				SetupId, RelativeLocation, L.Color, /*bLampTreatment=*/false,
				bSchedule, DuskFraction, LightLit });
		SpawnedLights.Last().bRetailShape = !bOutdoor && !bCreatureLight && !bUnboundedLocal && bLocal;
		SpawnedLights.Last().SourceCellId = SourceCellId;
		SpawnedLights.Last().PlacementModelId = PlacementModelId;
		SpawnedLights.Last().SetupOrigin = SetupOrigin;
		SpawnedLights.Last().AppliedFixtureShadowM = AppliedShadowM;
		if (OutComponents != nullptr) { OutComponents->Add(Light); }
		++Made;
	}
	if (Made > 0)
	{
		// Fixture treatment only for actors whose model IS the fixture (world statics and
		// non-creature placed objects); a creature carrying a light must keep its part
		// shadows and must not glow. bActive rides through so a server-unlit lamp stays
		// dark (and activates later via the SynchronizeMirroredEffects toggle path).
		if (bFixtureHousing)
		{
			AcApplyFixtureHousingTreatment(Actor, bActive, HousingLit);
		}
		// Keep the just-spawned lights consistent with any live CVar edits since the last apply.
		LastLightIntensityScale = -1.0f;
		// Per-setup light attach; fires for every lit object streamed in, so
		// thousands during a teleport/warmup. Verbose.
		UE_LOG(LogAcLighting, Verbose,
			TEXT("AttachSetupLights: setup 0x%08X -> %d light(s) [point=%d directional=%d spot=%d] active=%s"),
			SetupId, Made, Points, Directionals, Spots, bActive ? TEXT("yes") : TEXT("no"));
	}
}

void UAcSetupLightService::RegisterAuthoredLight(UPointLightComponent& Light, const FLinearColor& Color, bool bOutdoor,
	float RangeMeters, uint32 SetupId, const AcFixtureLight::FProfile* Look)
{
	Light.SetIntensityUnits(ELightUnits::Unitless);
	Light.SetUseInverseSquaredFalloff(false);
	Light.SetLightColor(Color);
	Light.SetCastShadows(true);
	AcApplyLocalShadows(Light, AcRoomShadowResolutionScale(true, bOutdoor), !bOutdoor, false);
	Light.SetIntensity(0.0f);
	const float Phase = static_cast<float>(Light.GetUniqueID() % 628u) * 0.01f;
	// The streamed room owns the housing, so never apply fixture treatment to
	// its entire actor. Only the fixture meshes disable their own shadow casting.
	SpawnedLights.Add({ &Light, 100.0f, RangeMeters, true, bOutdoor, false, true,
		Phase, NextFlickerSlot++, false, false });
	SpawnedLights.Last().SetupId = SetupId;
	SpawnedLights.Last().NativeColor = Color;
	// Where its owner placed it: a profile that moves the emitter (a fire's look) returns it here.
	SpawnedLights.Last().NativeLocation = Light.GetRelativeLocation();
	SpawnedLights.Last().AuthoredLook = Look;
	LastLightIntensityScale = -1.0f;
}

void UAcSetupLightService::BindStreamer(const UAcWorldStreamer* InStreamer)
{
	Streamer = InStreamer;
}

void UAcSetupLightService::DescribeCellLights(const TSet<uint32>& Cells, TMap<uint32, TArray<FString>>& OutLines) const
{
	for (const FSpawnedLight& Entry : SpawnedLights)
	{
		const ULightComponent* Light = Entry.Light.Get();
		if (!Light || Entry.SourceCellId == 0 || !Cells.Contains(Entry.SourceCellId))
		{
			continue;
		}
		TArray<FString> Claims;
		if (Entry.DungeonTreatment == EDungeonTreatment::DiffuseFill) { Claims.Add(TEXT("diffuse_fill")); }
		if (Entry.bOrganStyle) { Claims.Add(TEXT("organ")); }
		if (Entry.bAcidStyle) { Claims.Add(TEXT("acid")); }
		if (Entry.bFireTreatment) { Claims.Add(TEXT("fire")); }
		if (Entry.bLampTreatment) { Claims.Add(TEXT("lamp")); }
		if (Entry.bDrawnRemastered) { Claims.Add(TEXT("remastered")); }
		if (Entry.SetupId == UAcGiantMushroomLightComponent::RetailMarkerSetupId &&
			UAcGiantMushroomLightComponent::ClaimsNativeLight(*Light)) { Claims.Add(TEXT("mushroom")); }
		const ULocalLightComponent* Local = Cast<ULocalLightComponent>(Light);
		const FVector Location = Light->GetComponentLocation();
		const FLinearColor Colour = Light->GetLightColor();
		OutLines.FindOrAdd(Entry.SourceCellId).Add(FString::Printf(
			TEXT("setup=0x%08X type=%s marker=%d visible=%d retired=%d at=(%.0f,%.0f,%.0f) colour=(%.2f,%.2f,%.2f) intensity=%.3f reach_cm=%.0f claims=%s"),
			Entry.SetupId, Light->IsA<USpotLightComponent>() ? TEXT("spot") : Local ? TEXT("point") : TEXT("directional"),
			Entry.bMarker ? 1 : 0, Light->IsVisible() ? 1 : 0, Entry.DungeonTreatment == EDungeonTreatment::Retired ? 1 : 0,
			Location.X, Location.Y, Location.Z,
			Colour.R, Colour.G, Colour.B, Light->Intensity, Local ? Local->AttenuationRadius : 0.0f,
			Claims.IsEmpty() ? TEXT("none") : *FString::Join(Claims, TEXT(","))));
	}
}

namespace
{
	// An owner's fires, authored replacements and world portal, the parts its lights' treatment reads.
	struct FAcLightOwnerParts
	{
		TArray<const UAcFireComponent*, TInlineAllocator<4>> Fires;
		TArray<const UAcAuthoredPropComponent*, TInlineAllocator<4>> Replacements;
		bool bWorldPortal = false;
	};
	// Every service's owners, kept until one of those components is created or destroyed anywhere.
	struct FAcLightOwnerPartsCache
	{
		TMap<TObjectKey<AActor>, FAcLightOwnerParts> Owners;
		bool bStale = false;
	};
}
static FAcLightOwnerPartsCache AcLightOwnerPartsCache;

void UAcSetupLightService::NoteOwnerPartsChanged()
{
	AcLightOwnerPartsCache.bStale = true;
}

// Each owner's parts, gathered once: a building in a dense town owns hundreds of components and many
// lights, and every light used to scan them up to seven times (#4568), then once per update (#9386).
// The sets hold until one of these components is created or destroyed; the tests on them still read
// each component's live state.
static const FAcLightOwnerParts& AcGatherLightOwnerParts(const AActor& Owner)
{
	if (AcLightOwnerPartsCache.bStale)
	{
		AcLightOwnerPartsCache.Owners.Reset();
		AcLightOwnerPartsCache.bStale = false;
	}
	if (const FAcLightOwnerParts* Found = AcLightOwnerPartsCache.Owners.Find(&Owner))
	{
		return *Found;
	}
	FAcLightOwnerParts& Parts = AcLightOwnerPartsCache.Owners.Add(&Owner);
	for (const UActorComponent* Component : Owner.GetComponents())
	{
		if (const UAcFireComponent* Fire = Cast<UAcFireComponent>(Component))
		{
			Parts.Fires.Add(Fire);
		}
		else if (const UAcAuthoredPropComponent* Replacement = Cast<UAcAuthoredPropComponent>(Component))
		{
			Parts.Replacements.Add(Replacement);
		}
		else if (Component && Component->IsA<UAcWorldPortalComponent>())
		{
			Parts.bWorldPortal = true;
		}
	}
	return Parts;
}

uint32 UAcSetupLightService::AllocateDerivePhase()
{
	static uint32 NextPhase = 0;
	return NextPhase++;
}

bool UAcSetupLightService::FSpawnedLight::StandsOutdoors(const ULightComponent& OwnLight)
{
	if (PlacementRevision != AcPlacementRevision)
	{
		const AActor* Owner = OwnLight.GetOwner();
		PlacementRevision = AcPlacementRevision;
		bPlacement = Owner && IsPlacement(*Owner);
		bOutdoorPlacement = bPlacement && IsOutdoorPlacement(*Owner);
	}
	return bPlacement ? bOutdoorPlacement : bOutdoor;
}

bool UAcSetupLightService::FSpawnedLight::FollowGlow(float ExposureComp, float Gain, bool bOnTurn)
{
	constexpr float MaxTrail = 0.01f;
	if ((AppliedGlowExposureComp == ExposureComp && AppliedGlowGain == Gain) ||
		(!bOnTurn && FMath::Abs(AppliedGlowExposureComp - ExposureComp) <= MaxTrail * AppliedGlowExposureComp &&
			FMath::Abs(AppliedGlowGain - Gain) <= MaxTrail * AppliedGlowGain))
	{
		return false;
	}
	AppliedGlowExposureComp = ExposureComp;
	AppliedGlowGain = Gain;
	return true;
}

void UAcSetupLightService::LimitMissileShadows(const TArray<TWeakObjectPtr<ULightComponent>>& Lights)
{
	if (CVarMissileLightShadows.GetValueOnGameThread() < 0)
	{
		return;
	}
	for (const TWeakObjectPtr<ULightComponent>& Weak : Lights)
	{
		if (ULightComponent* Light = Weak.Get())
		{
			// One whose policy forbids shadows is decided already, until the policy changes.
			MissileLights.Add({ Light, !Light->CastShadows });
			AcHoldShadows(*Light);
		}
	}
}

void UAcSetupLightService::ApplyMissileRules(bool bMissile, const TArray<TWeakObjectPtr<ULightComponent>>& Lights,
	bool& bInOutApplied)
{
	if (!bMissile || bInOutApplied || Lights.IsEmpty())
	{
		return;
	}
	bInOutApplied = true;
	LimitMissileShadows(Lights);
	for (const TWeakObjectPtr<ULightComponent>& Light : Lights)
	{
		if (Light.IsValid())
		{
			Light->SetSpecularScale(0.0f);
		}
	}
}

void UAcSetupLightService::ReapplyLightShadowing(const FSpawnedLight& Entry, ULightComponent& Light)
{
	AcApplyLightShadowing(&Light, Entry.bLocal && Entry.BaseRangeM >= AcUnboundedLocalLightRangeM,
		Entry.bMarker, Entry.ScheduleLit > 0.0f);
	// A projectile's light that may now cast shadows waits for DecideMissileShadows, like a new one.
	FMissileLight* Missile = Light.CastShadows ? MissileLights.FindByPredicate(
		[&Light](const FMissileLight& Candidate) { return Candidate.Light == &Light; }) : nullptr;
	if (Missile)
	{
		AcHoldShadows(Light);
		Missile->bDecided = false;
	}
}

void UAcSetupLightService::DecideMissileShadows()
{
	int32 Free = CVarMissileLightShadows.GetValueOnGameThread();
	TArray<FMissileLight*, TInlineAllocator<16>> Waiting;
	for (int32 Index = MissileLights.Num() - 1; Index >= 0; --Index)
	{
		if (!MissileLights[Index].Light.IsValid())
		{
			MissileLights.RemoveAtSwap(Index);
		}
	}
	for (FMissileLight& Missile : MissileLights)
	{
		ULightComponent* Light = Missile.Light.Get();
		// A light that a remastered look or the day keeps dark takes no shadow and is not decided until it shows.
		// One that goes dark gives its shadow back, and is decided anew if it ever returns.
		if (!Light->IsVisible() || !Light->bAffectsWorld)
		{
			if (Light->CastShadows)
			{
				AcHoldShadows(*Light);
			}
			Missile.bDecided = false;
			continue;
		}
		if (!Missile.bDecided)
		{
			Waiting.Add(&Missile);
		}
		else if (Light->CastShadows)
		{
			--Free;
		}
	}
	if (Waiting.IsEmpty())
	{
		return;
	}
	const APlayerCameraManager* Camera = UGameplayStatics::GetPlayerCameraManager(Waiting[0]->Light.Get(), 0);
	const FVector Eye = Camera ? Camera->GetCameraLocation() : FVector::ZeroVector;
	Waiting.Sort([&Eye](const FMissileLight& A, const FMissileLight& B)
	{
		return FVector::DistSquared(A.Light->GetComponentLocation(), Eye) <
			FVector::DistSquared(B.Light->GetComponentLocation(), Eye);
	});
	for (FMissileLight* Missile : Waiting)
	{
		Missile->bDecided = true;
		if (Free-- > 0)
		{
			Missile->Light->SetCastShadows(true);
			Missile->Light->SetCastVolumetricShadow(true);
		}
	}
}

void UAcSetupLightService::UpdateSpawnedLights()
{
	DecideMissileShadows();
	// Re-apply the intensity/radius scale to already-spawned lights when the CVars change (they read the
	// scale only at spawn). Cheap no-op when unchanged; prunes lights whose actor has despawned.
	const float IScale = FMath::Max(0.0f, CVarLightIntensityScale.GetValueOnGameThread());
	const float IScaleOutdoor = CVarLightIntensityScaleOutdoor.GetValueOnGameThread();
	const float RScale = FMath::Max(0.01f, CVarLightRadiusScale.GetValueOnGameThread());
	const float RCapM = CVarLightRadiusMaxM.GetValueOnGameThread();
	const float FalloffExp = FMath::Max(0.1f, CVarLightFalloffExponent.GetValueOnGameThread());
	const float SourceRadius = FMath::Max(0.0f, CVarLightSourceRadius.GetValueOnGameThread());
	const float FixtureEmissive = FMath::Max(0.0f, CVarLightFixtureEmissive.GetValueOnGameThread());
	// The effective gate, so a shadow-quality change (hard <-> soft local shadows) re-applies too,
	// and the configured one, which the glow gate uses and the widened shadow gate can mask.
	const float FixtureShadowM = AcEffectiveFixtureShadowMaxBoundsM();
	const float FixtureConfiguredM = CVarLightFixtureShadowMaxBoundsM.GetValueOnGameThread();
	const float Flicker = AcFlameFlicker::Strength();
	const float DungeonIScale = CVarDungeonLightIntensityScale.GetValueOnGameThread();
	const float DungeonRScale = CVarDungeonLightRadiusScale.GetValueOnGameThread();
	const float DungeonRCapM = CVarDungeonLightRadiusMaxM.GetValueOnGameThread();
	const float InteriorSourceRadius = CVarLightSourceRadiusInterior.GetValueOnGameThread();
	const float DungeonSourceRadius = CVarDungeonLightSourceRadius.GetValueOnGameThread();
	const float DungeonFalloffExp = CVarDungeonLightFalloffExponent.GetValueOnGameThread();
	const bool bInDungeon = UAcLightingController::IsPlayerInDungeon();
	const int32 Markers = CVarLightMarkers.GetValueOnGameThread();
	const bool bMarkersChanged = Markers != LastLightMarkers;
	const bool bSignScaleChanged = AcTownNetworkScrolls::ConfiguredLampScale() != LastSignLampScale;
	LastLightMarkers = Markers;
	LastSignLampScale = AcTownNetworkScrolls::ConfiguredLampScale();
	const bool bRetailShapeOn = CVarRetailLightShape.GetValueOnGameThread() != 0;
	const float RetailLevel = FMath::Max(0.0f, CVarRetailLightLevel.GetValueOnGameThread());
	const float RawDungeonRetailLevel = CVarDungeonRetailLightLevel.GetValueOnGameThread();
	const float DungeonRetailLevel = FMath::IsFinite(RawDungeonRetailLevel) ? RawDungeonRetailLevel : -1.0f;
	const float EffectiveRetailLevel = bInDungeon && DungeonRetailLevel >= 0.0f
		? DungeonRetailLevel : RetailLevel;
	const float RetailGamma = FMath::Max(0.1f, CVarRetailLightGamma.GetValueOnGameThread());
	const bool bRetailShapeChanged = bRetailShapeOn != bLastRetailShapeOn || RetailLevel != LastRetailLightLevel ||
		DungeonRetailLevel != LastDungeonRetailLightLevel || RetailGamma != LastRetailLightGamma;
	bLastRetailShapeOn = bRetailShapeOn;
	LastRetailLightLevel = RetailLevel;
	LastDungeonRetailLightLevel = DungeonRetailLevel;
	LastRetailLightGamma = RetailGamma;
	const float FlameDepth = FMath::Clamp(CVarDungeonFlameLightDepth.GetValueOnGameThread(), 1.0f, 8.0f);
	const bool bFlameDepthOn = bRetailShapeOn && bInDungeon && FlameDepth > 1.0f;
	const bool bFlameDepthChanged = FlameDepth != LastDungeonFlameLightDepth;
	LastDungeonFlameLightDepth = FlameDepth;
	// Re-apply intensity/radius/falloff to placed lights only when a CVar actually changed -- but ALWAYS
	// prune lights whose actor has despawned (cells/weenies churn constantly). Pruning must NOT sit behind
	// the CVar gate, or SpawnedLights grows unbounded with stale null weak-ptrs in steady state.
	// A flicker-amplitude change joins the reapply set so flipping ac.LightFlicker to 0
	// writes every warm light back to its steady base intensity exactly once. Entering or
	// leaving a dungeon joins it too: interior lights switch between the ac.DungeonLight*
	// overrides and the globals.
	const float GlowCompForLights = UAcLightingController::GetGlowExposureCompensation();
	const bool bReapply = (IScale != LastLightIntensityScale ||
		IScaleOutdoor != LastLightIntensityScaleOutdoor || RScale != LastLightRadiusScale ||
		RCapM != LastLightRadiusMaxM || FalloffExp != LastLightFalloffExp ||
		SourceRadius != LastLightSourceRadius || Flicker != LastLightFlicker ||
		DungeonIScale != LastDungeonLightIntensityScale ||
		DungeonRScale != LastDungeonLightRadiusScale ||
		DungeonRCapM != LastDungeonLightRadiusMaxM ||
		InteriorSourceRadius != LastLightSourceRadiusInterior ||
		DungeonSourceRadius != LastDungeonLightSourceRadius ||
		DungeonFalloffExp != LastDungeonLightFalloffExp || bInDungeon != bLastPlayerInDungeon ||
		bRetailShapeChanged || bFlameDepthChanged);
	// The fixture cvars are live-tunable, so a console change must re-apply/restore
	// treatment on already-spawned fixtures, not just future streams (review rv-58080-1
	// f2). Seeded at -1 so the first tick "changes"; that first apply is idempotent (spawn
	// already ran with the same values) or a zero-knob no-op.
	const float FixtureGlowGain = UAcLightingController::GetGlowGain();
	const uint8 EffectsRendition = Assets ? Assets->GetRequestedEffectsRendition() : 0;
	const bool bFixtureChanged = (FixtureEmissive != LastLightFixtureEmissive ||
		FixtureShadowM != LastLightFixtureShadowMaxBoundsM ||
		FixtureConfiguredM != LastLightFixtureConfiguredMaxBoundsM);
	LastLightIntensityScale = IScale;
	LastLightIntensityScaleOutdoor = IScaleOutdoor;
	LastLightRadiusScale = RScale;
	LastLightRadiusMaxM = RCapM;
	LastLightFalloffExp = FalloffExp;
	LastLightSourceRadius = SourceRadius;
	LastLightFixtureEmissive = FixtureEmissive;
	LastLightFixtureShadowMaxBoundsM = FixtureShadowM;
	LastLightFixtureConfiguredMaxBoundsM = FixtureConfiguredM;
	LastLightFlicker = Flicker;
	LastDungeonLightIntensityScale = DungeonIScale;
	LastDungeonLightRadiusScale = DungeonRScale;
	LastDungeonLightRadiusMaxM = DungeonRCapM;
	LastLightSourceRadiusInterior = InteriorSourceRadius;
	LastDungeonLightSourceRadius = DungeonSourceRadius;
	LastDungeonLightFalloffExp = DungeonFalloffExp;
	bLastPlayerInDungeon = bInDungeon;
	// A room light's shadow scale this tick; follows a VSM toggle (a scalability change) or a console edit.
	const float RoomShadowScale = AcRoomShadowResolutionScale(true, false);
	double FlickerTime = -1.0; // lazily read from the first flickering light's world
	// Interleave: this tick writes the lights whose spawn-assigned slot falls on the current
	// stride slot (the slot, not the registry index, so RemoveAtSwap pruning cannot shift a
	// light's cadence). A reapply tick writes every light regardless (the base write below must
	// be followed by the wobble on the same tick, or a warm light would sit at steady base until
	// its slot comes up), and so does a hidden-to-visible transition.
	const uint32 FlickerStride = AcFlameFlicker::Stride();
	const uint32 FlickerSlot = FlickerTick++ % FlickerStride;
	// ac.LightDeriveStride time-slices treatment; a global input change (or an automation test) derives all.
	const uint32 DeriveStride = static_cast<uint32>(FMath::Max(1, CVarLightDeriveStride.GetValueOnGameThread()));
	const uint32 DeriveSlot = DeriveTick++ % DeriveStride;
	const bool bDeriveAll = DeriveStride == 1 || GIsAutomationTesting || bReapply || bFixtureChanged ||
		bMarkersChanged || bSignScaleChanged;
	// The wobble on top of a light's base intensity, on its flicker slot or when forced.
	const auto WriteFlicker = [Flicker, FlickerStride, FlickerSlot, &FlickerTime](
		ULightComponent& Light, const FSpawnedLight& Entry, bool bVisible, float Intensity, bool bForce)
	{
		if (Flicker > 0.0f && Entry.bWarm && bVisible && Entry.ScheduleLit > 0.0f &&
			(bForce || Entry.FlickerSlot % FlickerStride == FlickerSlot))
		{
			if (FlickerTime < 0.0)
			{
				const UWorld* World = Light.GetWorld();
				FlickerTime = World ? World->GetTimeSeconds() : 0.0;
			}
			Light.SetIntensity(Intensity * (1.0f + Flicker * AcFlameFlicker::Wave(FlickerTime, Entry.FlickerPhase)));
		}
	};
	// One treatment pass per owner actor (fixtures own several mesh slots but usually one
	// light; stacked-light setups share the owner). Values of 0 restore the authored look.
	TSet<AActor*> FixtureOwnersDone;
	// Whether a whole-room Olthoi remaster owns a cell's lighting now, once per cell per update.
	TMap<uint32, bool> CellOwnsLighting;
	// Whether the exterior schedule applies at all; without it every lamp is lit.
	const bool bNightSchedule = AcExteriorLightSchedule::IsEnabled(EffectsRendition);
	for (int32 i = SpawnedLights.Num() - 1; i >= 0; --i)
	{
		ULightComponent* Light = SpawnedLights[i].Light.Get();
		if (Light == nullptr)
		{
			NoteOwnerPartsChanged(); // Its owner may have streamed out: do not keep that entry.
			SpawnedLights.RemoveAtSwap(i);
			continue;
		}
		FSpawnedLight& Entry = SpawnedLights[i];
		// The exterior night schedule (#3010) moves with the night blend, so it is evaluated every
		// tick; only lights whose lit fraction moved (a lamp inside its dusk fade) are rewritten.
		const float ScheduleLit = Entry.bExteriorSchedule && bNightSchedule
			? AcExteriorLightSchedule::CurrentLitFraction(Entry.DuskFraction, EffectsRendition) : 1.0f;
		const bool bScheduleChanged = ScheduleLit != Entry.ScheduleLit;
		const bool bScheduleToggled = (ScheduleLit > 0.0f) != (Entry.ScheduleLit > 0.0f);
		Entry.ScheduleLit = ScheduleLit;
		const bool bGlowMoved = Entry.FollowGlow(GlowCompForLights, FixtureGlowGain,
			bDeriveAll || (Entry.FlickerSlot + DeriveSlot) % DeriveStride == 0);
		const bool bReapplyLight = bReapply || bGlowMoved;
		const bool bEntryShadowGateChanged = Entry.bFixtureHousing && Entry.AppliedFixtureShadowM != FixtureShadowM;
		if ((bFixtureChanged || bEntryShadowGateChanged || bGlowMoved || bScheduleChanged) && Entry.bFixtureHousing)
		{
			if (AActor* Owner = Light->GetOwner())
			{
				bool bAlreadyDone = false;
				FixtureOwnersDone.Add(Owner, &bAlreadyDone);
				if (!bAlreadyDone)
				{
					// Light visibility IS the SetLightHook active state; zeroed cvars make
					// the helper restore regardless.
					const bool bActive = Light->IsVisible() &&
						(FixtureEmissive > 0.0f || FixtureShadowM > 0.0f);
					// Every light on one fixture shares its dusk moment; a fixture with no
					// scheduled light keeps its glow around the clock.
					const float HousingLit = AcExteriorLightSchedule::OwnsScheduledLight(*Owner)
						? AcExteriorLightSchedule::CurrentLitFraction(Entry.DuskFraction, EffectsRendition) : 1.0f;
					AcApplyFixtureHousingTreatment(Owner, bActive, HousingLit);
				}
				Entry.AppliedFixtureShadowM = FixtureShadowM;
			}
		}
		if ((bMarkersChanged && Entry.bMarker) || bScheduleToggled)
		{
			ReapplyLightShadowing(Entry, *Light);
		}
		// A mirrored object that walks out of (or into) a building moves its owner's outdoor tag without
		// reattaching its lights, so the placement tag, not the spawn-time flag, says which scale it takes.
		const bool bRoom = Entry.bLocal && !Entry.StandsOutdoors(*Light);
		AcApplyLocalShadows(*Light, bRoom ? RoomShadowScale : 1.0f, bRoom, Entry.bWorldPortal);
		// Between derivations only the flicker moves: everything below repeats the last derivation.
		if (!bDeriveAll && Entry.bDerived && !Entry.bLiveLook && !bScheduleChanged && !bGlowMoved &&
			Light->IsVisible() == Entry.bLastVisible && (Entry.FlickerSlot + DeriveSlot) % DeriveStride != 0)
		{
			WriteFlicker(*Light, Entry, Entry.bLastVisible, Entry.Intensity, false);
			continue;
		}
		// A remastered fixture's light (AcFixtureLight): an authored lamp's while the lamp is shown,
		// the fire kit's while its fire burns (GH #3558; Effects Classic's retail fire keeps the
		// native light). A setup carries at most one of the two.
		const AActor* Owner = Light->GetOwner();
		// Whether the owner draws this light's authored replacement or burns a kit fire, open or behind glass.
		bool bReplacementShown = false;
		bool bOwnerBurning = false;
		bool bOwnerOpenFireBurning = false;
		bool bWorldPortalLight = false;
		if (Owner)
		{
			const FAcLightOwnerParts& Parts = AcGatherLightOwnerParts(*Owner);
			bReplacementShown = UAcAuthoredPropComponent::HasVisibleReplacement(
				Parts.Replacements, Entry.ReplacementModelId(), Owner->GetActorLocation());
			bOwnerBurning = UAcFireComponent::IsBurning(Parts.Fires);
			bOwnerOpenFireBurning = UAcFireComponent::IsOpenFireBurning(Parts.Fires);
			bWorldPortalLight = Parts.bWorldPortal;
			Entry.bWorldPortal = bWorldPortalLight;
		}
		const bool bPoint = Light->IsA<UPointLightComponent>();
		const AcFixtureLight::FProfile* LampLight = bPoint ? AcFixtureLight::FindLamp(Entry.SetupId, bInDungeon,
			Owner && Owner->ActorHasTag(AcFixtureLight::WarmChandelierTag),
			Owner && Owner->ActorHasTag(AcFixtureLight::BroadChandelierTag),
			Owner && Owner->ActorHasTag(AcFixtureLight::FixedLanternTag)) : nullptr;
		const bool bLampTreatment = LampLight && bReplacementShown;
		const bool bLampChanged = bLampTreatment != Entry.bLampTreatment;
		Entry.bLampTreatment = bLampTreatment;
		const AcFixtureLight::FProfile* FireLook = bPoint ? AcFire::FindLightLook(Entry.SetupId) : nullptr;
		const bool bFireTreatment = FireLook && bOwnerBurning;
		const bool bFireChanged = bFireTreatment != Entry.bFireTreatment;
		Entry.bFireTreatment = bFireTreatment;
		const AcFixtureLight::FProfile* Profiled = FireLook ? FireLook : LampLight;
		const AcFixtureLight::FProfile* Fixture = bFireTreatment ? FireLook : bLampTreatment ? LampLight : Entry.AuthoredLook;
		// Room tuning stays off outdoor placements (#3768). A zero source radius is the policy's,
		// read only when it is written.
		const AcFixtureLight::FShape Shape = AcFixtureLight::Resolve(Fixture, Entry.bOutdoor,
			{Entry.BaseRangeM, FalloffExp, 0.f, 1.f}, bInDungeon);
		const bool bVisible = Light->IsVisible();
		// A Remastered world portal's light swells with its heart cycle; Classic, a restored portal or any
		// other light returns exactly 1. A hidden light holds its last factor until it shows again.
		const float PortalPulse = bVisible ? UAcWorldPortalComponent::GetNativeLightScale(*Light) : Entry.PortalPulse;
		const bool bPulseChanged = PortalPulse != Entry.PortalPulse;
		Entry.PortalPulse = PortalPulse;
		float AcidPulse = 1.f;
		float AcidWhite = 0.f;
		const bool bAcidStyle = AcOlthoiAcid::IsBasinSetup(Entry.SetupId) && bVisible &&
			UAcOlthoiAcidBasinMotion::FindNativeLightLook(*Light, AcidPulse, AcidWhite);
		const bool bAcidChanged = bAcidStyle != Entry.bAcidStyle;
		const bool bAcidPulseChanged = AcidPulse != Entry.AcidPulse;
		Entry.bAcidStyle = bAcidStyle;
		Entry.AcidPulse = AcidPulse;
		FAcOlthoiOrganLightLook OrganLook;
		const bool bOrganStyle = bPoint && Entry.SetupId == 0x02000817 && bVisible &&
			UAcOlthoiLightOrganComponent::FindNativeLightLook(*Light, OrganLook);
		const bool bOrganChanged = bOrganStyle != Entry.bOrganStyle;
		Entry.bOrganStyle = bOrganStyle;
		const float SignLamp = Entry.bMarker && bVisible ? AcTownNetworkScrolls::LampScale(*Light) : Entry.SignLamp;
		const bool bSignLampChanged = SignLamp != Entry.SignLamp;
		Entry.SignLamp = SignLamp;
		// A world portal keeps its light as remastered: retail's room formula leaves the portal and
		// its hall dull (#3873). Decided once the portal component is on the actor.
		bool bLeftRetailShape = false;
		if (Entry.bRetailShape && bWorldPortalLight)
		{
			Entry.bRetailShape = false;
			bLeftRetailShape = true;
			Light->SetLightColor(Entry.NativeColor);
		}
		// A remastered fixture's look wins over retail's: it is drawn as authored. So does any light whose
		// owner draws a remastered replacement or a burning fire kit, profiled or not, and the
		// ac.Dungeon* light settings then reach it.
		// The accepted acid basin keeps the native room-light shape and baseline;
		// only its owned presentation scale/tint change, in this service.
		const bool bDrawnRemastered = bRetailShapeOn && Entry.bRetailShape && Owner && !AcOlthoiAcid::IsBasinSetup(Entry.SetupId) &&
			(bLampTreatment || bFireTreatment || bOwnerBurning || bReplacementShown);
		const bool bDrawnChanged = bDrawnRemastered != Entry.bDrawnRemastered;
		Entry.bDrawnRemastered = bDrawnRemastered;
		const UAcGiantMushroomLightComponent* Mushroom = Entry.SourceCellId && bPoint &&
			Entry.SetupId == UAcGiantMushroomLightComponent::RetailMarkerSetupId
			? UAcGiantMushroomLightComponent::FindMarkerOwner(*Light) : nullptr;
		FVector Underlight = FVector::ZeroVector;
		const USceneComponent* Parent = Light->GetAttachParent();
		const bool bMoveMarker = Mushroom && Parent &&
			Mushroom->FindUnderlightLocation(Parent->GetComponentTransform().TransformPosition(Entry.NativeLocation), Underlight);
		if (bMoveMarker && !Light->GetComponentLocation().Equals(Underlight, 0.02))
		{
			Light->SetWorldLocation(Underlight);
		}
		else if (!bMoveMarker && Entry.bMovedMushroomMarker)
		{
			Light->SetRelativeLocation(Entry.NativeLocation);
		}
		Entry.bMovedMushroomMarker = bMoveMarker;
		// Looks that move every frame derive every update: the portal's swell, the acid basin's pulse, the
		// light organ and the mushroom's underlight.
		Entry.bLiveLook = AcOlthoiAcid::IsBasinSetup(Entry.SetupId) || (bPoint && Entry.SetupId == 0x02000817) ||
			(bPoint && Entry.SetupId == UAcGiantMushroomLightComponent::RetailMarkerSetupId) ||
			bWorldPortalLight;
		// A remastered owner claims the light: the lilac or acid basin restyling it, the fire kit or an authored lamp
		// taking it, its owner drawn as a remastered replacement, or the giant mushroom it stands at.
		const EDungeonTreatment Treatment = ResolveDungeonTreatment(Entry, Owner, bOrganStyle || bAcidStyle ||
			bFireTreatment || bLampTreatment || bOwnerBurning || bReplacementShown || Mushroom, CellOwnsLighting);
		const bool bTreatmentChanged = Treatment != Entry.DungeonTreatment;
		const bool bDiffuseFill = Treatment == EDungeonTreatment::DiffuseFill;
		if (bDiffuseFill != (Entry.DungeonTreatment == EDungeonTreatment::DiffuseFill))
		{
			// Bare emitters reflected as bright dots on the tread even at low intensity.
			Light->SetSpecularScale(bDiffuseFill ? 0.f : 1.f);
		}
		Entry.DungeonTreatment = Treatment;
		const bool bRemasteredOpenFire = bOwnerOpenFireBurning;
		const bool bOpenFire = bFlameDepthOn && bRemasteredOpenFire && !(Fixture && Fixture->bFinalFlameColour);
		const bool bOpenFireChanged = bOpenFire != Entry.bOpenFire;
		Entry.bOpenFire = bOpenFire;
		const bool bRetailShape = bRetailShapeOn && Entry.bRetailShape && !Fixture && !bDrawnRemastered;
		const float PolicyIntensity = bRetailShape
			? EffectiveRetailLevel * GlowCompForLights * FMath::Min(1.0f, Entry.BaseIntensity)
			: Entry.BaseIntensity * AcEffectiveLightIntensityScale(Entry.bOutdoor) * Shape.IntensityScale;
		const FLinearColor Colour = Fixture && Fixture->Colour ? *Fixture->Colour
			: bRetailShape ? AcRetailLight::LinearColour(Entry.NativeColor, RetailGamma) : Entry.NativeColor;
		// Resolve against the previous pool, then replace its hue once. Authored profiles keep priority.
		const AcTorchLight::FLook Torch = AcTorchLight::Resolve(Entry.SetupId,
			bPoint && bRemasteredOpenFire && !(Fixture && Fixture->Colour), Entry.NativeColor,
			bOpenFire ? AcDeepenHue(Colour, FlameDepth) : Colour);
		const bool bTorchChanged = Torch.bApplied != Entry.bWarmTorch;
		Entry.bWarmTorch = Torch.bApplied;
		const float OrganGain = bOrganStyle ? OrganLuminance(Colour) / FMath::Max(.001f, OrganLuminance(OrganLook.Colour)) : 1.f;
		const bool bDimFill = bDiffuseFill && (Entry.SetupId == AcRetiredMarkers::GreenPassageMarker ||
			Entry.SetupId == AcRetiredMarkers::RedChamberMarker);
		const float DungeonScale = Treatment == EDungeonTreatment::Retired ? 0.f : bDimFill ? .07f : 1.f;
		const float Intensity = PolicyIntensity * ScheduleLit * PortalPulse * SignLamp * AcidPulse * OrganGain *
			Torch.IntensityScale * DungeonScale;
		// The pulse moves every tick while a portal presents, so it rewrites intensity alone.
		const bool bRewrite = bReapplyLight || bLampChanged || bScheduleChanged || bFireChanged || bLeftRetailShape ||
			bDrawnChanged || bOpenFireChanged || bAcidChanged || bOrganChanged || bTorchChanged || bTreatmentChanged;
		if (bRewrite || bPulseChanged || bSignLampChanged || bAcidPulseChanged)
		{
			Light->SetIntensity(Intensity);
		}
		if (bRewrite)
		{
			if (bOrganStyle)
			{
				Light->SetLightColor(OrganLook.Colour);
				Light->SetWorldLocation(OrganLook.Location);
			}
			else if (bOrganChanged)
			{
				Light->SetRelativeLocation(Entry.NativeLocation);
				Light->SetLightColor(Colour);
			}
			// A profiled setup returns to its native colour and emitter whenever its fixture is not drawn.
			if (!bOrganStyle && !bAcidStyle && ((Fixture && Fixture->Colour) || Entry.bRetailShape || (Profiled && Profiled->Colour) || bOpenFire ||
				bOpenFireChanged || bAcidChanged || Torch.bApplied || bTorchChanged))
			{
				// Retail's dungeon grade no longer deepens a fire's pool (#3951), so its light carries that itself.
				Light->SetLightColor(Torch.Colour);
			}
			if (Profiled && Profiled->EmitterLocation)
			{
				Light->SetRelativeLocation(Fixture && Fixture->EmitterLocation
					? Entry.SetupOrigin.TransformPosition(*Fixture->EmitterLocation) : Entry.NativeLocation);
			}
			if (bRetailShape)
			{
				// Retail's own reach, which ac.DungeonLightRadiusMaxM would cut short.
				const float RetailRangeM = AcRetailLight::RangeM(Entry.BaseRangeM / 1.5f);
				Cast<ULocalLightComponent>(Light)->SetAttenuationRadius(RetailRangeM * AcToUe);
				if (UPointLightComponent* Point = Cast<UPointLightComponent>(Light))
				{
					Point->SetLightFalloffExponent(AcDungeonFalloffFloor(
						AcRetailLight::FalloffExponent(Entry.BaseIntensity, RetailRangeM), RetailRangeM,
						DungeonFalloffExp, AcUsesDungeonLightValues(Entry.bOutdoor)));
					Point->SetSourceRadius(AcGeneralStore::LightSourceRadius(Light->GetOwner(), AcEffectiveLightSourceRadius(false)));
				}
			}
			else if (SpawnedLights[i].bLocal)
			{
				// The unbounded sentinel is recognizable by its clamped realized range.
				const bool bUnbounded = SpawnedLights[i].BaseRangeM >= AcUnboundedLocalLightRangeM;
				const bool bLightOutdoor = SpawnedLights[i].bOutdoor;
				const float RadiusM = AcCappedLightRangeM(Shape.RangeM, bUnbounded, bLightOutdoor, Light) *
					AcEffectiveLightRadiusScale(bLightOutdoor);
				if (ULocalLightComponent* Local = Cast<ULocalLightComponent>(Light))
				{
					Local->SetAttenuationRadius(RadiusM * AcToUe);
				}
				if (UPointLightComponent* Point = Cast<UPointLightComponent>(Light))
				{
					// The unbounded flood exists to be unbounded.
					const float PoolWidthScale = Fixture ? Fixture->Room.DungeonPoolWidthScale : 1.f;
					Point->SetLightFalloffExponent(AcDungeonFalloffFloor(Shape.FalloffExponent, RadiusM / PoolWidthScale,
						DungeonFalloffExp, !bUnbounded && AcUsesDungeonLightValues(bLightOutdoor)));
					Point->SetSourceRadius(Shape.SourceRadiusCm > 0.f ? Shape.SourceRadiusCm
						: AcGeneralStore::LightSourceRadius(Light->GetOwner(), AcEffectiveLightSourceRadius(SpawnedLights[i].bOutdoor)));
				}
			}
			if (bOrganStyle)
			{
				CastChecked<UPointLightComponent>(Light)->SetSourceRadius(12.f);
			}
		}
		if (bAcidStyle) { Light->SetLightColor(AcOlthoiAcid::Tint(Colour, AcidWhite)); }
		// Flame flicker rides on top of (and after) the base-intensity write so the wobble is
		// always centered on the current scale. Per-tick writes touch only visible warm lights;
		// with the amplitude at 0 this path is never taken and the reapply above restored base.
		const bool bBecameVisible = bVisible && !Entry.bLastVisible;
		Entry.bLastVisible = bVisible;
		Entry.Intensity = Intensity;
		Entry.bDerived = true;
		WriteFlicker(*Light, Entry, bVisible, Intensity,
			bReapplyLight || bBecameVisible || bScheduleChanged || bFireChanged || bPulseChanged || bTorchChanged);
	}
}

bool UAcSetupLightService::IsWorldArtRemastered(const AActor& Owner) const
{
	if (WorldArtRemasteredForTesting.IsSet()) { return WorldArtRemasteredForTesting.GetValue(); }
	const UWorld* World = Owner.GetWorld();
	return World && UAcLightingController::IsWorldArtRemastered(*World);
}

UAcSetupLightService::EDungeonTreatment UAcSetupLightService::ResolveDungeonTreatment(const FSpawnedLight& Entry,
	const AActor* Owner, bool bClaimed, TMap<uint32, bool>& CellOwnsLighting) const
{
	if (Entry.bMarker && Owner && Owner->ActorHasTag(AcRetiredMarkers::Tag) && IsWorldArtRemastered(*Owner))
	{
		return EDungeonTreatment::Retired;
	}
	// A whole-room Olthoi remaster owns its room's light (#4225): an unclaimed retail light standing in that cell.
	if (Entry.SourceCellId != 0 && !bClaimed)
	{
		bool* bOwns = CellOwnsLighting.Find(Entry.SourceCellId);
		if (!bOwns)
		{
			const UAcWorldStreamer* CellStreamer = CVarOlthoiRetailLightRetire.GetValueOnGameThread() != 0 ? Streamer.Get() : nullptr;
			const AActor* Shell = CellStreamer ? CellStreamer->FindEnvCellShellActor(Entry.SourceCellId) : nullptr;
			const UMeshComponent* Mesh = Shell ? Cast<UMeshComponent>(Shell->GetRootComponent()) : nullptr;
			bOwns = &CellOwnsLighting.Add(Entry.SourceCellId, Mesh && AcOlthoiWholeRoom::OwnsLighting(*Mesh));
		}
		if (*bOwns) { return EDungeonTreatment::Retired; }
		if (Entry.bMarker && (AcRetiredMarkers::IsGradeMarker(Entry.SetupId) || Entry.SetupId == 0x02000363 ||
			Entry.SetupId == AcRetiredMarkers::GalleryMarker || Entry.SetupId == AcRetiredMarkers::RedChamberMarker ||
			Entry.SetupId == AcRetiredMarkers::GreenPassageMarker || Entry.SetupId == AcRetiredMarkers::WarmChamberMarker) &&
			Owner && IsWorldArtRemastered(*Owner))
		{
			const UAcWorldStreamer* CellStreamer = Streamer.Get();
			const AActor* Shell = CellStreamer ? CellStreamer->FindEnvCellShellActor(Entry.SourceCellId) : nullptr;
			if (const USceneComponent* Root = Shell ? Shell->GetRootComponent() : nullptr)
			{
				const FVector Location = Entry.Light->GetComponentLocation();
				if (AcRetiredMarkers::IsMineGalleryPool(*Root, Entry.SetupId, Location)) { return EDungeonTreatment::Retired; }
				if (AcRetiredMarkers::IsDiffuseFill(*Root, Entry.SetupId, Location)) { return EDungeonTreatment::DiffuseFill; }
				if (AcRetiredMarkers::IsCoveredByQuartz(*Root, Entry.SetupId, Location)) { return EDungeonTreatment::Retired; }
			}
		}
	}
	return EDungeonTreatment::Unchanged;
}

void UAcSetupLightService::ApplyFixtureHousingTreatment(AActor* Actor, bool bActive)
{
	float LitFraction = 1.0f;
	if (Actor && AcExteriorLightSchedule::OwnsScheduledLight(*Actor))
	{
		LitFraction = AcExteriorLightSchedule::CurrentLitFraction(AcExteriorLightSchedule::DuskFraction(*Actor),
			Assets ? Assets->GetRequestedEffectsRendition() : 0);
	}
	AcApplyFixtureHousingTreatment(Actor, bActive, LitFraction);
}

void UAcSetupLightService::RefreshFixtureHousing(AActor& Actor)
{
	for (const FSpawnedLight& Spawned : SpawnedLights)
	{
		const ULightComponent* Light = Spawned.Light.Get();
		if (Spawned.bFixtureHousing && Light && Light->GetOwner() == &Actor)
		{
			ApplyFixtureHousingTreatment(&Actor, Light->IsVisible());
			return;
		}
	}
}

bool UAcSetupLightService::HasFixtureLightNear(const FVector& Location, float RadiusCm) const
{
	const double RadiusSquared = FMath::Square(static_cast<double>(RadiusCm));
	for (const FSpawnedLight& Spawned : SpawnedLights)
	{
		const ULightComponent* Light = Spawned.Light.Get();
		if (Light && !Spawned.bMarker && FVector::DistSquared(Light->GetComponentLocation(), Location) <= RadiusSquared)
		{
			return true;
		}
	}
	return false;
}

void UAcSetupLightService::PollReviewHotkey(UWorld* World)
{
#if !UE_BUILD_SHIPPING
	if (AcReviewHotkey::WasPressed(World, EKeys::Pause, /*bShifted*/ true))
	{
		const int32 Retail = CVarRetailLightShape.GetValueOnGameThread() != 0 ? 0 : 1;
		CVarRetailLightShape->Set(Retail, ECVF_SetByConsole);
		UE_LOG(LogConsoleResponse, Display, TEXT("ac.RetailLightShape = %d (%s)"), Retail,
			Retail ? TEXT("retail's room lighting") : TEXT("ac.Light* policy"));
	}
#endif
}

void UAcSetupLightService::Reset()
{
	// Reproduces the former UAcEffectsDomain::OnBridgeLost lighting teardown exactly: drop the
	// spawned-light registry and re-seed only these three CVar latches (the rest keep their last
	// value so a bridge blip does not force a redundant full reapply on the next tick).
	SpawnedLights.Reset();
	MissileLights.Reset();
	LastLightIntensityScale = -1.0f;
	LastLightRadiusScale = -1.0f;
	LastLightFalloffExp = -1.0f;
	LastLightFixtureShadowMaxBoundsM = -1.0f;
}
