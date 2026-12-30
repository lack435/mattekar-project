// Auberean's two moons (issue #1437) and the night lights they drive (issue #1468): the
// retail disc quads placed from the client's AcSky channel (plus the per-rendition glow, halo
// and atmosphere overlays, and Remastered's sun-lit disc with phases, issue #1478), and the
// second-moon geometry / atmosphere lights; plus the night-light slots (ChaseMoonSlot /
// UpdateMoonLightSlots) the sun path drives from the lit moons. The controller and sun
// application read the shared CVars through AcLightingControllerMoonShared.h.

#include "AcLightingController.h"
#include "AcLightingControllerMoonShared.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcAssetLibrary.h"                          // ResolveCelestialTexture (issue #1437)
#include "AcBridgeLog.h"
#include "MattekarPlayerSettings.h"                  // Environment rendition: retail flare vs modern halo (#1468)
#include "Util/AcLightingMath.h"                     // moon phase math (#1478)
#include "AcLightingControllerRigShared.h"           // ac.SkyNightElevationDeg for the night-light slots

#include "Engine/World.h"
#include "Engine/DirectionalLight.h"
#include "Components/DirectionalLightComponent.h"
#include "ProceduralMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture2D.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"

namespace AcLightingMoon
{
	// The cool moonlight tint (issue #1009 s5): Alb'arel's light and the no-moon fallback.
	const FLinearColor AcMoonlightColor(0.55f, 0.68f, 0.95f); // cool moon tint (s5 tunable)
	// The two Auberean moons pinned in re/offsets/weather.md: Rez'arel is the reddish moon,
	// Alb'arel the light one. The bridge publishes them (and the sun/stars) by GfxObj DID in
	// AcSky; the celestial corpus is keyed the same way. Only these two get sprites -- the sun
	// is the SkyAtmosphere disk and the stars are a backdrop.
	constexpr uint32 AcMoonRezarel = 0x01001F67u;
	constexpr uint32 AcMoonAlbarel = 0x01001F6Au;
	constexpr uint32 AcSunGfx = 0x01001348u;
	bool AcIsMoonGfx(uint32 GfxId) { return GfxId == AcMoonRezarel || GfxId == AcMoonAlbarel; }

	// The authored sky-arc keyframes (issue #1478): each swept body's RegionDesc SkyObject
	// BeginTime/EndTime (fraction of day it is drawn) and BeginAngle/EndAngle (the arc it
	// sweeps across that window, degrees), from `datpipe export-sky-objects`, pinned in
	// re/offsets/weather.md "Celestial bodies". The live array is time-of-day filtered (a body
	// outside its window is not published at all), so the sun is absent at night: a visible
	// moon's arc gives the day fraction, and the sun's line -- continued under the world
	// through the night -- gives the sun direction that lights the Remastered disc.
	struct FAcCelestialSweep { float BeginTime; float EndTime; float MinAngle; float MaxAngle; };
	constexpr FAcCelestialSweep AcSunSweep = { 0.16f, 0.94f, -23.0f, 203.0f };
	FAcCelestialSweep AcMoonSweep(uint32 GfxId)
	{
		switch (GfxId)
		{
			case AcMoonRezarel: return { 0.04f, 0.21f, -20.0f, 190.0f };
			case AcMoonAlbarel: return { 0.00f, 0.23f, -20.0f, 190.0f };
			default:            return { 0.0f, 0.0f, 0.0f, 0.0f };
		}
	}
	// Sun sky direction (UE space, ground -> sun) for an arc, by the same client transform as
	// the moons: the sun's SortCenter is (1050, 0, 0) AC, so it rises due east at arc 0 and
	// its whole path lies in the east-up plane (mirror Y is a no-op with north 0).
	FVector AcSunDirForArcDeg(float ArcDeg)
	{
		const float Rad = FMath::DegreesToRadians(ArcDeg);
		return FVector(FMath::Cos(Rad), 0.0f, FMath::Sin(Rad));
	}

	// The client places each celestial disc by rotating a FIXED per-body offset about the AC
	// north axis by the published arc angle. That offset is the disc GfxObj's SortCenter in AC
	// world axes (east=X, north=Y, up=Z); every authored celestial disc lies in the horizontal
	// plane (up component 0), so the arc lifts it off the horizon. Values from
	// `datpipe inspect <gfxobj>` (Rez'arel 0x01001F67 -> (1909.46,1874.78,0), Alb'arel
	// 0x01001F6A -> (2066.82,552.99,0)); the transform is GameSky_UseTime -> GameSky_CalcFrame
	// -> Frame_grotate(axis (0,-arc_rad,0)) in the retail client. See re/offsets/weather.md
	// "Celestial bodies". Only the east+north components matter (up is 0 and the vector is
	// normalized), so the ratio north/east sets how far the arc leans off the E-W meridian.
	//
	// The disc itself is the GfxObj's textured quad (`datpipe export <gfxobj>`, glTF axes back
	// to AC as (x, -z, y)): a VERTICAL square around the SortCenter, 260 units for Rez'arel and
	// 370 for Alb'arel's disc surface, roughly facing the sky origin. The client rotates that
	// whole quad with the arc, so drawing the retail corners (rather than a camera-facing
	// billboard) reproduces the apparent size (5.6 deg / 9.9 deg) AND the disc's roll, which the
	// AC-lore eye reads: a billboard's in-plane rotation is arbitrary and was ~70 deg off (#1468).
	// Corner order is the GfxObj vertex order; UVs are authored so v = 0 (image top) is the +up
	// edge and u = 0 is the left edge as seen from the sky origin, i.e. the art reads unmirrored.
	// Alb'arel carries a second, larger quad (518 units) with an Alpha+Additive glow texture
	// (0x06003899, corpus variant 1) centred on the same SortCenter: the bright core retail shows
	// on the pale moon (#1468). bHasGlow / GlowCorners describe it; the disc quad is Corners.
	struct FAcCelestialQuad
	{
		float East;              // SortCenter, AC east
		float North;             // SortCenter, AC north (up is 0)
		FVector Corners[4];      // disc quad, AC (east, north, up)
		bool bHasGlow;
		FVector GlowCorners[4];  // additive glow quad, AC (east, north, up)
	};
	constexpr float AcMoonQuadU[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
	constexpr float AcMoonQuadV[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
	FAcCelestialQuad AcMoonQuad(uint32 GfxId)
	{
		switch (GfxId)
		{
			case AcMoonRezarel: return { 1909.46f, 1874.78f, {
				FVector(1974.46f, 1762.19f, -130.0f), FVector(1974.46f, 1762.19f, 130.0f),
				FVector(1844.46f, 1987.36f, 130.0f), FVector(1844.46f, 1987.36f, -130.0f) },
				false, { FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector } };
			case AcMoonAlbarel: return { 2066.82f, 552.99f, {
				FVector(2122.24f, 334.91f, -185.0f), FVector(2122.24f, 334.91f, 185.0f),
				FVector(2010.01f, 738.00f, 185.0f), FVector(2010.01f, 738.00f, -185.0f) },
				true, {
				FVector(2143.53f, 288.29f, -259.0f), FVector(2143.53f, 288.29f, 259.0f),
				FVector(1990.11f, 817.70f, 259.0f), FVector(1990.11f, 817.70f, -259.0f) } };
			default: return { 1.0f, 0.0f, {
				FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector },
				false, { FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector, FVector::ZeroVector } };
		}
	}
	// Build one retail quad as a procedural mesh section in the SortCenter-centred local frame
	// (AC units, AC -> UE axes (x, -y, z)) with the authored UVs; the caller places it.
	UProceduralMeshComponent* AcMakeMoonQuad(AActor* Owner, const FAcCelestialQuad& Quad, const FVector* Corners)
	{
		UProceduralMeshComponent* Sprite = NewObject<UProceduralMeshComponent>(Owner);
		Sprite->SetCastShadow(false);
		Sprite->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Sprite->bReceivesDecals = false;
		Sprite->bUseAsyncCooking = false;
		TArray<FVector> Verts;
		TArray<FVector> Normals;
		TArray<FVector2D> UVs;
		const TArray<int32> Tris = { 0, 1, 2, 0, 2, 3 };
		const FVector CenterAc(Quad.East, Quad.North, 0.0f);
		const FVector NormalUe = FVector(-Quad.East, Quad.North, 0.0f).GetSafeNormal(); // toward the sky origin
		for (int32 Corner = 0; Corner < 4; ++Corner)
		{
			const FVector Local = Corners[Corner] - CenterAc;
			Verts.Add(FVector(Local.X, -Local.Y, Local.Z));
			Normals.Add(NormalUe);
			UVs.Add(FVector2D(AcMoonQuadU[Corner], AcMoonQuadV[Corner]));
		}
		Sprite->CreateMeshSection_LinearColor(0, Verts, Tris, Normals, UVs,
			TArray<FLinearColor>(), TArray<FProcMeshTangent>(), false);
		Sprite->AttachToComponent(Owner->GetRootComponent(), FAttachmentTransformRules::KeepWorldTransform);
		Sprite->RegisterComponent();
		return Sprite;
	}

	// Parent material (unlit translucent: MoonTexture param -> emissive * EmissiveBoost, texture
	// alpha * Opacity scalar -> opacity; "Apply Fogging" + per-pixel "Apply Cloud Fogging" so the
	// volumetric clouds draw over the disc). The disc texture's alpha is the retail clip-map
	// cutout baked by datpipe (palette indices below 8 keyed out). The material is a Content asset; if it
	// is absent the moons simply do not draw. The quad itself is a procedural mesh built from the
	// retail corners above.
	const TCHAR* const AcMoonMaterialPath = TEXT("/Game/Mattekar/Rendition/Sky/M_AcMoon.M_AcMoon");
	// The glow quad's parent: the same graph with BLEND_Additive (the retail surface is
	// Alpha+Additive). Optional -- without it the disc still draws, just without the core glow.
	const TCHAR* const AcMoonGlowMaterialPath = TEXT("/Game/Mattekar/Rendition/Sky/M_AcMoonGlow.M_AcMoonGlow");
	// The modern halo parent: a procedural radial falloff (no texture) on the same glow quad,
	// additive, tinted. Optional like the glow parent.
	const TCHAR* const AcMoonHaloMaterialPath = TEXT("/Game/Mattekar/Rendition/Sky/M_AcMoonHalo.M_AcMoonHalo");
	// Alb'arel's living-atmosphere overlay (modern renditions): an additive disc-sized quad with
	// a procedural limb rim and slowly drifting noise, so the pale moon reads as a world with
	// weather rather than a static texture. Optional like the other parents.
	const TCHAR* const AcMoonAtmosphereMaterialPath = TEXT("/Game/Mattekar/Rendition/Sky/M_AcMoonAtmosphere.M_AcMoonAtmosphere");
	// Remastered's lit disc (#1478): the disc quad with M_AcMoonRemastered, generated by the
	// AcBridgeCommandlets.AcMoonSkyAssetGen commandlet. It samples the same MoonTexture but
	// shades it as a sphere lit from SunDirDisc (the sun direction in the quad's own
	// right/up/toward-viewer frame): a soft terminator, an earthshine floor on the night side,
	// and Alb'arel's atmosphere limb + drifting haze on the lit limb only, so the phase reads
	// as one body instead of a rim ringing a flat disc. Optional like the other parents: absent,
	// Remastered draws the plain disc.
	const TCHAR* const AcMoonRemasteredMaterialPath = TEXT("/Game/Mattekar/Rendition/Sky/M_AcMoonRemastered.M_AcMoonRemastered");
	// The promoted Remastered disc art (#1478): clean-room unshaded albedo + surface map per
	// moon, imported by ue/Tools/import_remastered_moons.py from
	// ue/SourceArt/Mattekar/Rendition/Environment/Sky/RemasteredMoons (art-lab
	// `remastered-moons` set). Absent assets leave the moon on the retail corpus art.
	const TCHAR* AcMoonAuthoredAlbedoPath(uint32 GfxId)
	{
		switch (GfxId)
		{
			case AcMoonRezarel: return TEXT("/Game/Mattekar/Rendition/Sky/Authored/rezarel-remastered-disc-albedo.rezarel-remastered-disc-albedo");
			case AcMoonAlbarel: return TEXT("/Game/Mattekar/Rendition/Sky/Authored/albarel-remastered-disc-albedo.albarel-remastered-disc-albedo");
			default:            return nullptr;
		}
	}
	const TCHAR* AcMoonAuthoredSurfacePath(uint32 GfxId)
	{
		switch (GfxId)
		{
			case AcMoonRezarel: return TEXT("/Game/Mattekar/Rendition/Sky/Authored/rezarel-remastered-disc-surface.rezarel-remastered-disc-surface");
			case AcMoonAlbarel: return TEXT("/Game/Mattekar/Rendition/Sky/Authored/albarel-remastered-disc-surface.albarel-remastered-disc-surface");
			default:            return nullptr;
		}
	}
	// The live storm sheet (#1478): Alb'arel's cyclone as its own layer, projected onto the
	// sphere around a slowly drifting centre and spun with differential rotation by
	// M_AcMoonRemastered. Placement mirrors the promoted disc-set bundle's "storm" record
	// (eye in disc coordinates, sheet half-size in disc radii); the harness pins them equal.
	const TCHAR* AcMoonAuthoredStormPath(uint32 GfxId)
	{
		return GfxId == AcMoonAlbarel
			? TEXT("/Game/Mattekar/Rendition/Sky/Authored/albarel-remastered-disc-storm.albarel-remastered-disc-storm")
			: nullptr;
	}
	constexpr float AcAlbarelStormEyeX = 0.14f;
	constexpr float AcAlbarelStormEyeY = 0.30f;
	constexpr float AcAlbarelStormSheetRadius = 0.95f;
	// Per-moon halo tint: Alb'arel a warm white, Rez'arel the red moon's ember glow.
	FLinearColor AcMoonHaloTint(uint32 GfxId)
	{
		return GfxId == AcMoonRezarel ? FLinearColor(1.0f, 0.55f, 0.35f) : FLinearColor(1.0f, 0.92f, 0.75f);
	}

	// Live calibration knobs -- the client sky-arc convention is confirmed against the retail sky
	// at runtime, so these tune placement/size without a recompile.
	TAutoConsoleVariable<int32> CVarMoonsEnable(TEXT("ac.Moons"), 1,
		TEXT("1 = draw the client-authored AC moons as sprites; 0 = off (plain sky disc only)."));
	// The sprites must sit BEYOND the volumetric cloud layer along every sky ray, not merely far
	// away: the weather rig's cloud layer uses the engine defaults (bottom 5 km, 10 km deep), so
	// an 8 km sprite was under the clouds at every elevation and drew in front of them (#1468).
	// M_AcMoon is translucent with per-pixel "Apply Cloud Fogging", which occludes it by the
	// cloud in front only when its depth is past the cloud front, so 200 km keeps the discs
	// behind the layer down to ~4 deg above the horizon (15 km / sin 4 deg). Aerial perspective
	// is applied through the same fog path and dims a low moon, as the retail sky does. The
	// cloud's fog glow reaches the disc only with r.VolumetricCloud.ApplyFogLate.CloudOnTranslucent
	// (DefaultEngine.ini, #1964); without it a moon behind dense cloud draws as a black disc.
	TAutoConsoleVariable<float> CVarMoonSkyDistance(TEXT("ac.MoonSkyDistanceCm"), 20000000.0f,
		TEXT("Distance from the camera at which the moon sprites are placed (cm). Keep it past\n")
		TEXT("the volumetric cloud layer top (15 km) along low sky rays so clouds occlude the moons."));
	// The disc sits 200 km out (behind the cloud layer, #1468) and is fogged by aerial
	// perspective on the way in, so the material's authored EmissiveBoost (6, tuned at 8 km)
	// reads far too dark at night. Drive the boost live instead of baking it in the asset.
	TAutoConsoleVariable<float> CVarMoonEmissiveBoost(TEXT("ac.MoonEmissiveBoost"), 48.0f,
		TEXT("Emissive multiplier on the moon disc sprites (the M_AcMoon EmissiveBoost parameter,\n")
		TEXT("written every frame). Raise if the discs read dark behind aerial perspective."));
	// The moon look by Environment rendition (the sky belongs to the environment family).
	// ADR 0027 applied to the moons (#1468, #1478):
	//  - Classic draws what the client drew: the retail disc and, on Alb'arel, the static
	//    Alpha+Additive lens-flare quad -- the 1999 stand-in for a bright moon.
	//  - Restored repairs that intent for the modern sky every rendition shares: the flare
	//    sprite (which fights the physical sky) becomes a procedural corona on both moons, and
	//    Alb'arel gets its animated atmosphere overlay. Same art, same always-full disc.
	//  - Remastered is its own interpretation: the disc is lit from the client sun's sky
	//    direction (terminator, phases through the night, earthshine on the dark side), the
	//    atmosphere lives on the lit limb inside that material, the corona is a touch softer,
	//    and the night lights follow the phase. Placement, arc and the retail apparent size
	//    stay the ground truth; only the look changes.
	// Every boost cvar defaults to -1 = "the rendition's value" so a live override never has
	// to know which rendition is up; 0 hides the layer.
	struct FAcMoonRenditionLook
	{
		float GlowBoost;        // retail flare quad (M_AcMoonGlow)
		float HaloBoost;        // procedural corona (M_AcMoonHalo)
		float AtmosphereBoost;  // separate atmosphere overlay quad (M_AcMoonAtmosphere)
		bool bLitDisc;          // M_AcMoonRemastered on the disc (sun-lit, phases)
		float LitAtmosphere;    // in-material atmosphere strength on Alb'arel (lit disc only)
	};
	FAcMoonRenditionLook AcMoonLook(EMattekarRendition Rendition)
	{
		switch (Rendition)
		{
			case EMattekarRendition::Classic:    return { 50.0f, 0.0f, 0.0f, false, 0.0f };
			case EMattekarRendition::Remastered: return { 0.0f, 4.0f, 0.0f, true, 1.0f };
			case EMattekarRendition::Restored:
			default:                             return { 0.0f, 5.0f, 18.0f, false, 0.0f };
		}
	}
	TAutoConsoleVariable<float> CVarMoonGlowBoost(TEXT("ac.MoonGlowBoost"), -1.0f,
		TEXT("Emissive multiplier on Alb'arel's retail additive flare quad (M_AcMoonGlow\n")
		TEXT("EmissiveBoost). -1 = rendition default (Classic 50, Restored/Remastered 0); 0 hides it."));
	TAutoConsoleVariable<float> CVarMoonHaloBoost(TEXT("ac.MoonHaloBoost"), -1.0f,
		TEXT("Emissive multiplier on the moons' modern procedural halo (M_AcMoonHalo\n")
		TEXT("EmissiveBoost). -1 = rendition default (Classic 0, Restored 5, Remastered 4); 0 hides it."));
	// The modern halo lives OUTSIDE the limb: its quad is the disc quad scaled about the centre
	// by this, and the material masks the disc (InnerRadius = 1 / scale) so cranking the boost
	// widens the corona instead of flooding the disc into a white ball.
	TAutoConsoleVariable<float> CVarMoonHaloScale(TEXT("ac.MoonHaloScale"), 3.0f,
		TEXT("Modern halo quad size as a multiple of the disc quad (the halo fades out to this)."));
	TAutoConsoleVariable<float> CVarMoonAtmosphereBoost(TEXT("ac.MoonAtmosphereBoost"), -1.0f,
		TEXT("Emissive multiplier on Alb'arel's animated atmosphere overlay quad (M_AcMoonAtmosphere\n")
		TEXT("EmissiveBoost). -1 = rendition default (Classic 0, Restored 18, Remastered 0: its\n")
		TEXT("atmosphere is inside the lit disc material); 0 hides it."));
	// Remastered's lit disc (#1478).
	TAutoConsoleVariable<int32> CVarMoonLitDisc(TEXT("ac.MoonLitDisc"), -1,
		TEXT("1 = shade the moon discs as spheres lit from the client sun's sky direction\n")
		TEXT("(terminator + phases, M_AcMoonRemastered) and scale the moon lights by the phase;\n")
		TEXT("0 = the flat always-full retail disc. -1 = rendition default (Remastered 1, else 0)."));
	TAutoConsoleVariable<float> CVarMoonPhaseLightFloor(TEXT("ac.MoonPhaseLightFloor"), 0.35f,
		TEXT("With lit discs, the moon-light scale of a new moon as a fraction of a full moon\n")
		TEXT("(a full moon is 1; phases in between blend linearly by the lit fraction)."));
	TAutoConsoleVariable<float> CVarMoonTerminatorSoftness(TEXT("ac.MoonTerminatorSoftness"), 0.18f,
		TEXT("Lit disc: width of the day/night terminator as a fraction of the disc radius."));
	TAutoConsoleVariable<float> CVarMoonEarthshine(TEXT("ac.MoonEarthshine"), 0.07f,
		TEXT("Lit disc: brightness of the moon's night side as a fraction of the lit side."));
	TAutoConsoleVariable<float> CVarMoonDiscRadius(TEXT("ac.MoonDiscRadius"), 0.96f,
		TEXT("Lit disc: the sphere's radius as a fraction of the retail quad half-size (the\n")
		TEXT("clip-map disc art does not quite fill its quad)."));
	TAutoConsoleVariable<int32> CVarMoonAuthoredArt(TEXT("ac.MoonAuthoredArt"), -1,
		TEXT("1 = the lit disc samples the promoted clean-room Remastered disc art (albedo +\n")
		TEXT("surface relief/haze) when it is in Content; 0 = the retail corpus art. -1 = rendition\n")
		TEXT("default (Remastered 1, else 0). Only applies with ac.MoonLitDisc on."));
	TAutoConsoleVariable<float> CVarMoonReliefStrength(TEXT("ac.MoonReliefStrength"), 6.0f,
		TEXT("Lit disc with authored art: strength of the surface-map height relief on the terminator."));
	// Alb'arel's live storm (#1478): the promoted cloud sheet spins and drifts so the moon
	// reads as actively weathering. Real-time driven (smooth regardless of clock edits).
	TAutoConsoleVariable<int32> CVarMoonStorm(TEXT("ac.MoonStorm"), 1,
		TEXT("1 = draw Alb'arel's promoted storm sheet as a live spinning, drifting layer over the\n")
		TEXT("authored disc (Remastered lit disc with authored art only); 0 = ground only."));
	TAutoConsoleVariable<float> CVarMoonStormSpinCoreSec(TEXT("ac.MoonStormSpinCoreSec"), 180.0f,
		TEXT("Seconds per revolution at the storm's eye (differential rotation core)."));
	TAutoConsoleVariable<float> CVarMoonStormSpinOuterSec(TEXT("ac.MoonStormSpinOuterSec"), 600.0f,
		TEXT("Seconds per revolution of the storm's outer floor (far from the eye). 0 = still."));
	TAutoConsoleVariable<float> CVarMoonStormSpinFalloff(TEXT("ac.MoonStormSpinFalloff"), 0.35f,
		TEXT("Radius (sheet units, 1 = the sheet edge) at which the core spin has halved."));
	TAutoConsoleVariable<float> CVarMoonStormPeriodSec(TEXT("ac.MoonStormPeriodSec"), 45.0f,
		TEXT("Flow-map phase period: each of two crossfaded phases advects for this long before\n")
		TEXT("resetting, bounding the accumulated shear. Longer = more travel, more distortion."));
	TAutoConsoleVariable<float> CVarMoonStormDriftAmplitude(TEXT("ac.MoonStormDriftAmplitude"), 0.06f,
		TEXT("Half-size of the storm centre's slow drift loop, in disc radii about its authored eye."));
	TAutoConsoleVariable<float> CVarMoonStormDriftSec(TEXT("ac.MoonStormDriftSec"), 240.0f,
		TEXT("Seconds for one loop of the storm centre's drift."));
	TAutoConsoleVariable<float> CVarMoonLitAtmosphere(TEXT("ac.MoonLitAtmosphere"), -1.0f,
		TEXT("Lit disc: strength of Alb'arel's in-material atmosphere limb + drifting haze.\n")
		TEXT("-1 = rendition default (Remastered 1); 0 = off."));
	// Each disc is drawn at its retail quad size (AcMoonQuad); this is a pure fine-tune
	// multiplier about the disc centre on top, 1 = the client's own size.
	TAutoConsoleVariable<float> CVarMoonSizeScale(TEXT("ac.MoonSizeScale"), 1.0f,
		TEXT("Multiplier on each moon's retail quad size about its centre (1 = client-exact:\n")
		TEXT("Rez'arel 5.6 deg, Alb'arel 9.9 deg apparent diameter)."));
	// Fine-tune offsets on top of the client-exact sky-arc mapping (not the model itself): a
	// yaw about world up and a pitch, both 0 by default so the moons sit exactly where the
	// client places them. Kept as live cvars for calibration against the retail sky.
	TAutoConsoleVariable<float> CVarMoonAzimuthDeg(TEXT("ac.MoonAzimuthDeg"), 0.0f,
		TEXT("Azimuth (yaw about up) offset in degrees added to every moon's sky direction."));
	TAutoConsoleVariable<float> CVarMoonElevationDeg(TEXT("ac.MoonElevationDeg"), 0.0f,
		TEXT("Elevation (pitch) offset in degrees added to every moon's sky direction."));
	// Retire the fake "moon": the SkyAtmosphere draws the atmosphere sun light's disk, which the
	// night-elevated sun turns into the plain disc #1437 replaces. Shrink that disk toward nothing
	// as night falls (blended by the night anchor) so it stops masquerading once the real moons show.
	// Issue #1468: light the night from the moon(s) actually in the sky, so shadows and the
	// cloud lighting fall away from the visible discs. This is the modern rendition's own term
	// (the retail client has no directional night shading to match) and applies to every
	// rendition, classic included. Per-moon weight + tint: Alb'arel is the bright pale moon and
	// takes the primary directional at full ac.MoonLux whenever both are up, Rez'arel the dim
	// red one; each moon lights with its own tint, so a Rez'arel-only night reads warm.
	TAutoConsoleVariable<int32> CVarMoonLightFromMoons(TEXT("ac.MoonLightFromMoons"), 1,
		TEXT("1 = the ac.MoonLux night directional points at the dominant visible AC moon;\n")
		TEXT("0 = the pre-#1468 night-elevated client sun azimuth (also the fallback when no\n")
		TEXT("moon is above the horizon)."));
	TAutoConsoleVariable<float> CVarMoonLightMinElevationDeg(TEXT("ac.MoonLightMinElevationDeg"), 12.0f,
		TEXT("Minimum elevation (deg) of the moon-driven geometry directional. A lower moon still\n")
		TEXT("lights from its azimuth but is lifted to this, so a rising or setting moon does not\n")
		TEXT("drag kilometre-long shadows across the ground."));
	TAutoConsoleVariable<float> CVarMoonSecondaryScale(TEXT("ac.MoonSecondaryScale"), 0.5f,
		TEXT("Intensity of the SECOND lit moon's sky/cloud light as a fraction of ac.MoonLux (times\n")
		TEXT("that moon's brightness weight and visibility). Geometry is lit by the primary moon only.\n")
		TEXT("0 = single-moon sky lighting (the brightest moon only)."));
	// Night-light crossfade (#1477). UpdateAcMoons re-ranks the lit moons every frame, so when
	// the dominant moon changes (Alb'arel sets, or fades below Rez'arel's score), a moon crosses
	// the horizon, or the moons first draw, the sky and cloud lights' direction, tint and
	// intensity used to jump in a single frame. Each night-light slot (FAcMoonLightSlot) now
	// chases its target with an exponential response; this is the ~95% settle time in real
	// seconds, and the sun-disk retirement follows the same smoothing. The light on the ground
	// must not travel, or every shadow sweeps over the ground (#10291): it fades out for this
	// long, turns in the dark and fades in for as long (FAcGroundLight). A settled light stands
	// exactly at its target, so steady state is frame-exact. 0 = snap (the pre-#1477 behaviour,
	// for an A/B).
	TAutoConsoleVariable<float> CVarMoonLightBlendSeconds(TEXT("ac.MoonLightBlendSeconds"), 3.0f,
		TEXT("Real seconds the night lights take when the dominant moon changes, a moon crosses the horizon,\n")
		TEXT("or the moons first draw: the sky light blends over in this time, and the light on the ground\n")
		TEXT("fades out, turns while dark and fades in, each in this time. 0 = snap."));
	struct FAcMoonLight { float Weight; FLinearColor Tint; };
	FAcMoonLight AcMoonLight(uint32 GfxId)
	{
		switch (GfxId)
		{
			case AcMoonAlbarel: return { 1.0f, AcMoonlightColor };                 // pale: the validated cool tint
			case AcMoonRezarel: return { 0.6f, FLinearColor(0.95f, 0.66f, 0.50f) }; // reddish: warm, dimmer
			default:            return { 0.0f, FLinearColor::White };
		}
	}
	TAutoConsoleVariable<float> CVarSunDiscNightScale(TEXT("ac.SunDiscNightScale"), 0.0f,
		TEXT("Atmosphere sun-disk brightness, as a fraction of day, while the sky light points away from\n"
		     "the real sun (dusk and night, when ac.Moons is on). 0 = retire the disc so only the real\n"
		     "moons show; 1 = keep it."));
}

void UAcLightingController::HideAcMoons()
{
	for (auto& Pair : MoonSprites)
	{
		if (Pair.Value) { Pair.Value->SetVisibility(false); }
	}
	for (auto& Pair : MoonGlowSprites)
	{
		if (Pair.Value) { Pair.Value->SetVisibility(false); }
	}
	for (auto& Pair : MoonHaloSprites)
	{
		if (Pair.Value) { Pair.Value->SetVisibility(false); }
	}
	for (auto& Pair : MoonAtmosphereSprites)
	{
		if (Pair.Value) { Pair.Value->SetVisibility(false); }
	}
	LitMoons.Reset();
	MoonLightDir = FVector::ZeroVector;
	MoonLightGfxId = 0;
	bAcMoonsVisible = false;
}

void UAcLightingController::EnsureSecondMoonAtmosphereLight()
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr)
	{
		return;
	}
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	if (SecondMoonAtmosphereSun == nullptr)
	{
		// Sky/cloud light for the second moon on atmosphere light index 1 (SkyAtmosphere and the
		// volumetric clouds take two). Channel-excluded like AtmosphereSun; no disk (the sprite
		// IS the visible moon), no shadows. The disk is hidden by a black disk color, not a zero
		// angle: the engine draws it at illuminance over solid angle, so a zero angle is
		// infinitely bright wherever a pixel slips past the disc test.
		SecondMoonAtmosphereSun = World->SpawnActor<ADirectionalLight>(
			ADirectionalLight::StaticClass(), FTransform(FRotator(-45.0f, 45.0f, 0.0f)), Params);
		if (SecondMoonAtmosphereSun)
		{
			if (ULightComponent* Light = SecondMoonAtmosphereSun->GetLightComponent())
			{
				Light->SetMobility(EComponentMobility::Movable);
				Light->SetIntensity(0.0f);
				Light->SetCastShadows(false);
				Light->SetLightingChannels(false, false, false);
				if (UDirectionalLightComponent* D = Cast<UDirectionalLightComponent>(Light))
				{
					D->SetAtmosphereSunLight(true);
					D->SetAtmosphereSunLightIndex(1);
					D->ForwardShadingPriority = 7;
					D->AtmosphereSunDiskColorScale = FLinearColor::Black;
					D->CloudScatteredLuminanceScale = FLinearColor::Black;
					D->MarkRenderStateDirty();
				}
			}
			UE_LOG(LogAcLighting, Log, TEXT("AC lighting: spawned second-moon atmosphere light (#1468)"));
		}
	}
}

/** The frame-constant moon look UpdateAcMoons resolves once and every DrawAcMoonBody reads:
 *  the render viewpoint, the rendition-resolved boosts and switches, the calibration offsets
 *  and the lit disc's sun direction. */
struct UAcLightingController::FAcMoonDrawFrame
{
	FVector CameraLoc = FVector::ZeroVector;
	float DistanceCm = 0.0f;
	float SizeScale = 0.0f;
	float GlowBoost = 0.0f;
	float HaloBoost = 0.0f;
	float AtmosphereBoost = 0.0f;
	bool bLitDisc = false;
	float LitAtmosphere = 0.0f;
	bool bAuthoredArt = false;
	float PhaseLightFloor = 0.0f;
	float AzOffset = 0.0f;
	float ElOffset = 0.0f;
	UAcAssetLibrary* Assets = nullptr;
	bool bHaveSun = false;
	FVector SunDir = FVector::ZeroVector;
};

void UAcLightingController::UpdateAcMoons(const FAcFrameContextV2& Ctx, bool bIndoors)
{
	UWorld* World = GetWorld();
	if (World == nullptr || bIndoors || AcLightingMoon::CVarMoonsEnable.GetValueOnGameThread() == 0 ||
		!Ctx.bInWorld || Ctx.Frame == nullptr)
	{
		HideAcMoons();
		return;
	}
	const AcSky& Sky = Ctx.Frame->sky;
	if ((Sky.flags & AC_SKY_VALID) == 0)
	{
		HideAcMoons();
		return;
	}

	if (!EnsureMoonRigAndMaterials(*World))
	{
		return;
	}

	// Anchor the sky sprites to the ACTUAL render viewpoint. AC drives a custom follow
	// camera, so GetPlayerViewPoint (which reflects the real view, custom cameras included)
	// is authoritative where PlayerCameraManager->GetCameraLocation can lag/return the pawn.
	FVector CameraLoc = FVector::ZeroVector;
	if (APlayerController* PC = World->GetFirstPlayerController())
	{
		FRotator ViewRot;
		PC->GetPlayerViewPoint(CameraLoc, ViewRot);
	}

	const float DistanceCm = FMath::Max(1.0f, AcLightingMoon::CVarMoonSkyDistance.GetValueOnGameThread());
	const float SizeScale = FMath::Max(0.0f, AcLightingMoon::CVarMoonSizeScale.GetValueOnGameThread());
	// The look by the Environment rendition (the sky belongs to the environment family); each
	// boost cvar at -1 takes the rendition's value.
	const AcLightingMoon::FAcMoonRenditionLook Look = AcLightingMoon::AcMoonLook(
		UMattekarPlayerSettings::Get()->GetRenditionSelection().Environment);
	auto Pick = [](float Raw, float Default) { return Raw >= 0.0f ? Raw : Default; };
	const float GlowBoost = Pick(AcLightingMoon::CVarMoonGlowBoost.GetValueOnGameThread(), Look.GlowBoost);
	const float HaloBoost = Pick(AcLightingMoon::CVarMoonHaloBoost.GetValueOnGameThread(), Look.HaloBoost);
	const float AtmosphereBoost = Pick(AcLightingMoon::CVarMoonAtmosphereBoost.GetValueOnGameThread(), Look.AtmosphereBoost);
	const int32 LitDiscRaw = AcLightingMoon::CVarMoonLitDisc.GetValueOnGameThread();
	const bool bLitDisc = (LitDiscRaw < 0 ? Look.bLitDisc : LitDiscRaw != 0) && MoonRemasteredMaterialParent != nullptr;
	const float LitAtmosphere = Pick(AcLightingMoon::CVarMoonLitAtmosphere.GetValueOnGameThread(), Look.LitAtmosphere);
	const int32 AuthoredArtRaw = AcLightingMoon::CVarMoonAuthoredArt.GetValueOnGameThread();
	const bool bAuthoredArt = bLitDisc && (AuthoredArtRaw < 0 ? Look.bLitDisc : AuthoredArtRaw != 0);
	const float PhaseLightFloor = AcLightingMoon::CVarMoonPhaseLightFloor.GetValueOnGameThread();
	const float AzOffset = AcLightingMoon::CVarMoonAzimuthDeg.GetValueOnGameThread();
	const float ElOffset = AcLightingMoon::CVarMoonElevationDeg.GetValueOnGameThread();

	UAcAssetLibrary* Assets = Subsystem ? Subsystem->GetDomain<UAcAssetLibrary>() : nullptr;

	FVector SunDir = FVector::ZeroVector;
	const bool bHaveSun = bLitDisc && ResolveMoonSunDirection(Sky, SunDir);

	FAcMoonDrawFrame Frame;
	Frame.CameraLoc = CameraLoc;
	Frame.DistanceCm = DistanceCm;
	Frame.SizeScale = SizeScale;
	Frame.GlowBoost = GlowBoost;
	Frame.HaloBoost = HaloBoost;
	Frame.AtmosphereBoost = AtmosphereBoost;
	Frame.bLitDisc = bLitDisc;
	Frame.LitAtmosphere = LitAtmosphere;
	Frame.bAuthoredArt = bAuthoredArt;
	Frame.PhaseLightFloor = PhaseLightFloor;
	Frame.AzOffset = AzOffset;
	Frame.ElOffset = ElOffset;
	Frame.Assets = Assets;
	Frame.bHaveSun = bHaveSun;
	Frame.SunDir = SunDir;

	TSet<uint32> Present;
	// Re-pick the lighting moons every frame: a moon that is present but below the horizon must
	// not leave last frame's direction behind.
	LitMoons.Reset();
	for (uint32 i = 0; i < Sky.body_count && i < AC_BRIDGE_MAX_CELESTIAL_BODIES; ++i)
	{
		DrawAcMoonBody(Sky.bodies[i], Frame, Present);
	}
	// Brightest first: [0] drives the primary night directional, [1] the second-moon lights.
	LitMoons.Sort([](const FAcLitMoon& A, const FAcLitMoon& B) { return A.Score > B.Score; });
	MoonLightDir = LitMoons.Num() > 0 ? LitMoons[0].Dir : FVector::ZeroVector;
	MoonLightTint = LitMoons.Num() > 0 ? LitMoons[0].Tint : FLinearColor::White;
	MoonLightGfxId = LitMoons.Num() > 0 ? LitMoons[0].GfxId : 0;

	HideAbsentMoonSprites(Present);
	// Gate the sun-disk retirement (UpdateAcSun) on real moon output: if no moon actually
	// drew this frame, the fake disc must stay as the fallback rather than leaving an empty sky.
	bAcMoonsVisible = Present.Num() > 0;
}

bool UAcLightingController::EnsureMoonRigAndMaterials(UWorld& World)
{
	// Lazily resolve the shared parent materials (the glow parent is optional).
	if (MoonMaterialParent == nullptr)
	{
		MoonMaterialParent = LoadObject<UMaterialInterface>(nullptr, AcLightingMoon::AcMoonMaterialPath);
	}
	if (MoonGlowMaterialParent == nullptr)
	{
		MoonGlowMaterialParent = LoadObject<UMaterialInterface>(nullptr, AcLightingMoon::AcMoonGlowMaterialPath);
	}
	if (MoonHaloMaterialParent == nullptr)
	{
		MoonHaloMaterialParent = LoadObject<UMaterialInterface>(nullptr, AcLightingMoon::AcMoonHaloMaterialPath);
	}
	if (MoonAtmosphereMaterialParent == nullptr)
	{
		MoonAtmosphereMaterialParent = LoadObject<UMaterialInterface>(nullptr, AcLightingMoon::AcMoonAtmosphereMaterialPath);
	}
	if (MoonRemasteredMaterialParent == nullptr)
	{
		MoonRemasteredMaterialParent = LoadObject<UMaterialInterface>(nullptr, AcLightingMoon::AcMoonRemasteredMaterialPath);
	}
	if (MoonMaterialParent == nullptr)
	{
		if (!bMoonAssetsMissingLogged)
		{
			UE_LOG(LogAcLighting, Warning,
				TEXT("AC moons: material '%s' unavailable; moons will not draw"),
				AcLightingMoon::AcMoonMaterialPath);
			bMoonAssetsMissingLogged = true;
		}
		HideAcMoons();
		return false;
	}

	if (MoonRig == nullptr)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		MoonRig = World.SpawnActor<AActor>(AActor::StaticClass(), Params);
		if (MoonRig)
		{
			USceneComponent* Root = NewObject<USceneComponent>(MoonRig, TEXT("MoonRigRoot"));
			Root->RegisterComponent();
			MoonRig->SetRootComponent(Root);
		}
	}
	if (MoonRig == nullptr)
	{
		HideAcMoons();
		return false;
	}
	return true;
}

void UAcLightingController::DrawAcMoonBody(const AcCelestialBody& Body, const FAcMoonDrawFrame& Frame,
	TSet<uint32>& OutPresent)
{
	const FVector& CameraLoc = Frame.CameraLoc;
	const float DistanceCm = Frame.DistanceCm;
	const float SizeScale = Frame.SizeScale;
	const float GlowBoost = Frame.GlowBoost;
	const float HaloBoost = Frame.HaloBoost;
	const float AtmosphereBoost = Frame.AtmosphereBoost;
	const float AzOffset = Frame.AzOffset;
	const float ElOffset = Frame.ElOffset;
	if (!AcLightingMoon::AcIsMoonGfx(Body.gfx_id)) { return; }
	// transparent: -1 opaque, [0,99) translucent, 100 hidden.
	const float T = Body.transparent;
	const bool bVisible = (T == -1.0f) || (T >= 0.0f && T < 99.0f);
	if (!bVisible) { return; }

	// Client-exact sky direction. The retail client (GameSky_UseTime -> GameSky_CalcFrame)
	// takes the disc's fixed AC-space offset and rotates it about the AC north axis by the
	// published arc angle (Frame_grotate axis (0,-arc_rad,0)); the published `heading` is 0
	// for every celestial body, so the arc carries all placement. All discs start in the AC
	// horizontal plane (up == 0), so this lifts them off the horizon as the arc advances.
	const AcLightingMoon::FAcCelestialQuad Quad = AcLightingMoon::AcMoonQuad(Body.gfx_id);
	const float ArcRad = FMath::DegreesToRadians(Body.arc_angle);
	const float AcEast = Quad.East * FMath::Cos(ArcRad);
	const float AcNorth = Quad.North;
	const float AcUp = Quad.East * FMath::Sin(ArcRad);
	// AC -> UE: mirror Y, the same basis the sun/camera/objects use.
	const FVector DirClient = FVector(AcEast, -AcNorth, AcUp).GetSafeNormal();
	FVector Dir = DirClient;
	// Live calibration offsets (both 0 by default): yaw about up, then pitch. Applied in
	// (azimuth, elevation) so each is an independent nudge of the client-exact direction.
	if (AzOffset != 0.0f || ElOffset != 0.0f)
	{
		float Az = FMath::Atan2(Dir.Y, Dir.X) + FMath::DegreesToRadians(AzOffset);
		float El = FMath::Asin(FMath::Clamp((float)Dir.Z, -1.0f, 1.0f)) +
			FMath::DegreesToRadians(ElOffset);
		const float CosEl = FMath::Cos(El);
		Dir = FVector(CosEl * FMath::Cos(Az), CosEl * FMath::Sin(Az), FMath::Sin(El));
	}
	// The quad's placement rotation, exactly as the client rotates it: the SIGNED arc about
	// the AC north axis (UE -Y after the (x,-y,z) mirror): FQuat(axis, angle) is the
	// right-hand Rodrigues rotation, so (E,0,0) -> (E cos, 0, E sin) exactly as the direction
	// above, for every arc including 180 deg and moons below the horizon. A non-zero az/el
	// tune offset is composed on top as the minimal rotation from the client direction to
	// the nudged one. Shared by the placement below and the lit disc's sun basis (#1478) so
	// the shader's frame is the displayed quad's frame.
	FQuat ArcRot(FVector(0.0f, -1.0f, 0.0f), ArcRad);
	if (AzOffset != 0.0f || ElOffset != 0.0f)
	{
		ArcRot = FQuat::FindBetweenNormals(DirClient, Dir) * ArcRot;
	}

	UProceduralMeshComponent* Sprite = MoonSprites.FindRef(Body.gfx_id);
	if (Sprite == nullptr)
	{
		Sprite = AcLightingMoon::AcMakeMoonQuad(MoonRig, Quad, Quad.Corners);
		Sprite->SetTranslucentSortPriority(AcSkySort::MoonDisc);
		MoonSprites.Add(Body.gfx_id, Sprite);
	}
	UProceduralMeshComponent* Glow = MoonGlowSprites.FindRef(Body.gfx_id);
	if (Glow == nullptr && Quad.bHasGlow && MoonGlowMaterialParent != nullptr && GlowBoost > 0.0f)
	{
		Glow = AcLightingMoon::AcMakeMoonQuad(MoonRig, Quad, Quad.GlowCorners);
		// Same plane as the disc, so the translucent sort between them would be arbitrary and
		// the opaque disc usually won, leaving only the halo. Retail draws the disc first and
		// the additive glow over it: a higher sort priority draws the glow after the disc.
		Glow->SetTranslucentSortPriority(AcSkySort::MoonGlow);
		MoonGlowSprites.Add(Body.gfx_id, Glow);
	}
	UProceduralMeshComponent* Halo = MoonHaloSprites.FindRef(Body.gfx_id);
	if (Halo == nullptr && MoonHaloMaterialParent != nullptr && HaloBoost > 0.0f)
	{
		// Both moons get the modern halo (only Alb'arel has a retail flare). The halo quad is
		// the disc quad scaled about the SortCenter (baked at spawn; the scale cvar is a
		// tuning knob, re-read on the next PIE).
		const float HaloScale = FMath::Max(1.0f, AcLightingMoon::CVarMoonHaloScale.GetValueOnGameThread());
		const FVector CenterAc(Quad.East, Quad.North, 0.0f);
		FVector HaloCorners[4];
		for (int32 Corner = 0; Corner < 4; ++Corner)
		{
			HaloCorners[Corner] = CenterAc + (Quad.Corners[Corner] - CenterAc) * HaloScale;
		}
		Halo = AcLightingMoon::AcMakeMoonQuad(MoonRig, Quad, HaloCorners);
		Halo->SetTranslucentSortPriority(AcSkySort::MoonGlow);
		MoonHaloSprites.Add(Body.gfx_id, Halo);
	}
	UProceduralMeshComponent* Atmo = MoonAtmosphereSprites.FindRef(Body.gfx_id);
	if (Atmo == nullptr && Body.gfx_id == AcLightingMoon::AcMoonAlbarel &&
		MoonAtmosphereMaterialParent != nullptr && AtmosphereBoost > 0.0f)
	{
		// Disc-sized, over the disc (sort priority above the halo so the rim reads on top).
		Atmo = AcLightingMoon::AcMakeMoonQuad(MoonRig, Quad, Quad.Corners);
		Atmo->SetTranslucentSortPriority(AcSkySort::MoonAtmosphere);
		MoonAtmosphereSprites.Add(Body.gfx_id, Atmo);
	}
	UMaterialInstanceDynamic* Mid = nullptr;
	const float PhaseScale = UpdateMoonDiscMaterials(Body, Quad.Corners, ArcRot, Dir, Frame, Sprite, Glow, Halo, Atmo,
		Mid);

	// Until the disc art actually resolves, keep this moon hidden and uncounted so a
	// textureless plane never shows AND the fallback sun disc is not retired into a blank
	// night sky (bAcMoonsVisible below drives that retirement).
	if (Mid == nullptr || !MoonTextured.Contains(Body.gfx_id))
	{
		Sprite->SetVisibility(false);
		if (Glow) { Glow->SetVisibility(false); }
		if (Halo) { Halo->SetVisibility(false); }
		if (Atmo) { Atmo->SetVisibility(false); }
		return;
	}

	// Place the retail quad with ArcRot (above), its centre DistanceCm out along Dir, scaled
	// so that distance corresponds to |SortCenter| (K), times the live size scale.
	const float K = DistanceCm / FMath::Max(1.0f, FVector(Quad.East, Quad.North, 0.0f).Size());
	const FTransform QuadTransform(ArcRot, CameraLoc + Dir * DistanceCm, FVector(K * SizeScale));
	Sprite->SetWorldTransform(QuadTransform);
	Sprite->SetVisibility(true);
	if (Glow)
	{
		// Same SortCenter, same rotation: the glow quad rides the disc's transform. Shown only
		// once its own texture has resolved and the boost is on.
		Glow->SetWorldTransform(QuadTransform);
		Glow->SetVisibility(MoonGlowTextured.Contains(Body.gfx_id) && GlowBoost > 0.0f);
	}
	if (Halo)
	{
		Halo->SetWorldTransform(QuadTransform);
		Halo->SetVisibility(HaloBoost > 0.0f);
	}
	if (Atmo)
	{
		Atmo->SetWorldTransform(QuadTransform);
		Atmo->SetVisibility(AtmosphereBoost > 0.0f);
	}
	OutPresent.Add(Body.gfx_id);

	// Lit moons for the night directionals (#1468): visibility weighted by the moon's authored
	// brightness, and only a moon above the horizon can light the ground (a disc just below
	// it still draws, hidden by terrain, but must not pull shadows from underground).
	const float Visibility = (T < 0.0f) ? 1.0f : (1.0f - T * 0.01f);
	const AcLightingMoon::FAcMoonLight Light = AcLightingMoon::AcMoonLight(Body.gfx_id);
	// The phase scale (#1478) ranks too: a bright crescent can lose the primary slot to a
	// dim full moon, which is the moon actually lighting the ground.
	const float Score = Dir.Z > 0.0f ? Visibility * Light.Weight * PhaseScale : 0.0f;
	if (Score > 0.0f)
	{
		LitMoons.Add({ Dir, Light.Tint, Score, PhaseScale, Body.gfx_id });
	}
}

float UAcLightingController::UpdateMoonDiscMaterials(const AcCelestialBody& Body, const FVector* CornersAc,
	const FQuat& ArcRot, const FVector& Dir, const FAcMoonDrawFrame& Frame, UProceduralMeshComponent* Sprite,
	UProceduralMeshComponent* Glow, UProceduralMeshComponent* Halo, UProceduralMeshComponent* Atmo,
	UMaterialInstanceDynamic*& OutMid)
{
	const float T = Body.transparent;
	const bool bLitDisc = Frame.bLitDisc;
	const bool bAuthoredArt = Frame.bAuthoredArt;
	UAcAssetLibrary* Assets = Frame.Assets;
	const bool bHaveSun = Frame.bHaveSun;
	const FVector& SunDir = Frame.SunDir;
	const float LitAtmosphere = Frame.LitAtmosphere;
	const float PhaseLightFloor = Frame.PhaseLightFloor;
	const float GlowBoost = Frame.GlowBoost;
	const float HaloBoost = Frame.HaloBoost;
	const float AtmosphereBoost = Frame.AtmosphereBoost;
	// The disc MID: the flat retail parent, or Remastered's lit parent (#1478). A live
	// rendition switch (or ac.MoonLitDisc) rebuilds it from the other parent; the texture
	// latch below re-resolves on the fresh MID.
	UMaterialInstanceDynamic* Mid = MoonMIDs.FindRef(Body.gfx_id);
	const bool bMidLit = MoonMIDLit.Contains(Body.gfx_id);
	if (Mid != nullptr && bMidLit != bLitDisc)
	{
		MoonMIDs.Remove(Body.gfx_id);
		MoonMIDLit.Remove(Body.gfx_id);
		MoonTextured.Remove(Body.gfx_id);
		MoonAuthoredApplied.Remove(Body.gfx_id);
		MoonStormApplied.Remove(Body.gfx_id);
		Mid = nullptr;
	}
	if (Mid == nullptr)
	{
		Mid = UMaterialInstanceDynamic::Create(bLitDisc ? MoonRemasteredMaterialParent : MoonMaterialParent, MoonRig);
		if (Mid)
		{
			Sprite->SetMaterial(0, Mid);
			MoonMIDs.Add(Body.gfx_id, Mid);
			if (bLitDisc) { MoonMIDLit.Add(Body.gfx_id); }
		}
	}
	// The disc's phase (#1478): the lit fraction from the moon and sun sky directions,
	// and the moon-light scale it implies. 1 (full, unscaled) unless the disc is lit.
	float PhaseScale = 1.0f;
	if (Mid)
	{
		ApplyMoonDiscTexture(*Mid, Body.gfx_id, bAuthoredArt, Assets);
		const float Opacity = (T < 0.0f) ? 1.0f : FMath::Clamp(1.0f - T * 0.01f, 0.0f, 1.0f);
		Mid->SetScalarParameterValue(TEXT("Opacity"), Opacity);
		Mid->SetScalarParameterValue(TEXT("EmissiveBoost"),
			FMath::Max(0.0f, AcLightingMoon::CVarMoonEmissiveBoost.GetValueOnGameThread()));
		if (bLitDisc)
		{
			PhaseScale = ApplyLitMoonDisc(*Mid, Body.gfx_id, CornersAc, ArcRot, Dir,
				bHaveSun, SunDir, LitAtmosphere, PhaseLightFloor);
		}
		if (Glow)
		{
			UMaterialInstanceDynamic* GlowMid = MoonGlowMIDs.FindRef(Body.gfx_id);
			if (GlowMid == nullptr)
			{
				GlowMid = UMaterialInstanceDynamic::Create(MoonGlowMaterialParent, MoonRig);
				if (GlowMid)
				{
					Glow->SetMaterial(0, GlowMid);
					MoonGlowMIDs.Add(Body.gfx_id, GlowMid);
				}
			}
			if (GlowMid)
			{
				if (UTexture2D* GlowTex = Assets ? Assets->ResolveCelestialTexture(Body.gfx_id, 1) : nullptr)
				{
					GlowMid->SetTextureParameterValue(TEXT("MoonTexture"), GlowTex);
					MoonGlowTextured.Add(Body.gfx_id);
				}
				GlowMid->SetScalarParameterValue(TEXT("Opacity"), Opacity);
				GlowMid->SetScalarParameterValue(TEXT("EmissiveBoost"), GlowBoost);
			}
		}
		if (Halo)
		{
			UMaterialInstanceDynamic* HaloMid = MoonHaloMIDs.FindRef(Body.gfx_id);
			if (HaloMid == nullptr)
			{
				HaloMid = UMaterialInstanceDynamic::Create(MoonHaloMaterialParent, MoonRig);
				if (HaloMid)
				{
					Halo->SetMaterial(0, HaloMid);
					HaloMid->SetVectorParameterValue(TEXT("Tint"), AcLightingMoon::AcMoonHaloTint(Body.gfx_id));
					HaloMid->SetScalarParameterValue(TEXT("InnerRadius"),
						1.0f / FMath::Max(1.0f, AcLightingMoon::CVarMoonHaloScale.GetValueOnGameThread()));
					MoonHaloMIDs.Add(Body.gfx_id, HaloMid);
				}
			}
			if (HaloMid)
			{
				HaloMid->SetScalarParameterValue(TEXT("Opacity"), Opacity);
				HaloMid->SetScalarParameterValue(TEXT("EmissiveBoost"), HaloBoost);
			}
		}
		if (Atmo)
		{
			UMaterialInstanceDynamic* AtmoMid = MoonAtmosphereMIDs.FindRef(Body.gfx_id);
			if (AtmoMid == nullptr)
			{
				AtmoMid = UMaterialInstanceDynamic::Create(MoonAtmosphereMaterialParent, MoonRig);
				if (AtmoMid)
				{
					Atmo->SetMaterial(0, AtmoMid);
					MoonAtmosphereMIDs.Add(Body.gfx_id, AtmoMid);
				}
			}
			if (AtmoMid)
			{
				AtmoMid->SetScalarParameterValue(TEXT("Opacity"), Opacity);
				AtmoMid->SetScalarParameterValue(TEXT("EmissiveBoost"), AtmosphereBoost);
				// Feed the same disc texture the base samples so M_AcMoonAtmosphere can mask its
				// limb rim by the moon's own brightness -- the haze sits on the lit terrain and
				// fades over the baked dark side, instead of ringing the whole disc.
				if (UTexture2D* AtmoTex = Assets ? Assets->ResolveCelestialTexture(Body.gfx_id) : nullptr)
				{
					AtmoMid->SetTextureParameterValue(TEXT("MoonTexture"), AtmoTex);
				}
			}
		}
	}
	OutMid = Mid;
	return PhaseScale;
}

void UAcLightingController::HideAbsentMoonSprites(const TSet<uint32>& Present)
{
	auto HideAbsent = [&Present](auto& Sprites)
	{
		for (auto& Pair : Sprites)
		{
			if (Pair.Value && !Present.Contains(Pair.Key))
			{
				Pair.Value->SetVisibility(false);
			}
		}
	};
	HideAbsent(MoonSprites);
	HideAbsent(MoonGlowSprites);
	HideAbsent(MoonHaloSprites);
	HideAbsent(MoonAtmosphereSprites);
}

void UAcLightingController::ApplyMoonDiscTexture(UMaterialInstanceDynamic& Mid, uint32 GfxId,
	bool bAuthoredArt, UAcAssetLibrary* Assets)
{
	// The promoted Remastered art (#1478) wins over the retail corpus when the rendition
	// asks for it and the assets are in Content; toggling back re-latches the corpus.
	UTexture2D* AuthoredAlbedo = nullptr;
	UTexture2D* AuthoredSurface = nullptr;
	if (bAuthoredArt && ResolveMoonAuthoredArt(GfxId, AuthoredAlbedo, AuthoredSurface))
	{
		if (!MoonAuthoredApplied.Contains(GfxId))
		{
			Mid.SetTextureParameterValue(TEXT("MoonTexture"), AuthoredAlbedo);
			Mid.SetTextureParameterValue(TEXT("SurfaceMap"), AuthoredSurface);
			Mid.SetScalarParameterValue(TEXT("SurfaceTexel"), 1.0f / FMath::Max(1, AuthoredSurface->GetSizeX()));
			MoonAuthoredApplied.Add(GfxId);
			MoonTextured.Add(GfxId);
		}
		Mid.SetScalarParameterValue(TEXT("SurfaceMapValid"), 1.0f);
		Mid.SetScalarParameterValue(TEXT("ReliefStrength"),
			FMath::Max(0.0f, AcLightingMoon::CVarMoonReliefStrength.GetValueOnGameThread()));
		ApplyMoonStorm(Mid, GfxId);
		return;
	}
	if (MoonAuthoredApplied.Remove(GfxId) > 0)
	{
		MoonTextured.Remove(GfxId); // re-latch the corpus texture below
		Mid.SetScalarParameterValue(TEXT("SurfaceMapValid"), 0.0f);
		Mid.SetScalarParameterValue(TEXT("StormValid"), 0.0f);
	}
	// The corpus texture may only become resident a few frames after first request. Latch
	// once it resolves: the MID keeps the texture thereafter, so MoonTextured is the "this
	// disc has real art" gate in UpdateAcMoons.
	if (!MoonTextured.Contains(GfxId))
	{
		if (UTexture2D* Tex = Assets ? Assets->ResolveCelestialTexture(GfxId) : nullptr)
		{
			Mid.SetTextureParameterValue(TEXT("MoonTexture"), Tex);
			MoonTextured.Add(GfxId);
		}
	}
}

void UAcLightingController::ApplyMoonStorm(UMaterialInstanceDynamic& Mid, uint32 GfxId)
{
	// The storm sheet is optional per moon (Alb'arel only today) and its own toggle.
	UTexture2D* Storm = MoonAuthoredStorm.FindRef(GfxId);
	const bool bOn = Storm != nullptr && AcLightingMoon::CVarMoonStorm.GetValueOnGameThread() != 0;
	if (!bOn)
	{
		Mid.SetScalarParameterValue(TEXT("StormValid"), 0.0f);
		return;
	}
	if (!MoonStormApplied.Contains(GfxId))
	{
		Mid.SetTextureParameterValue(TEXT("StormMap"), Storm);
		MoonStormApplied.Add(GfxId);
	}
	// Drift: a slow bounded loop about the authored eye, so identity placement holds.
	const UWorld* World = GetWorld();
	const float Now = World ? static_cast<float>(World->GetTimeSeconds()) : 0.0f;
	const float DriftSec = FMath::Max(1.0f, AcLightingMoon::CVarMoonStormDriftSec.GetValueOnGameThread());
	const float Amp = FMath::Clamp(AcLightingMoon::CVarMoonStormDriftAmplitude.GetValueOnGameThread(), 0.0f, 0.3f);
	const float Phase = Now / DriftSec * 2.0f * PI;
	// A figure-eight on a common phase: exactly one loop per ac.MoonStormDriftSec.
	const float Cx = AcLightingMoon::AcAlbarelStormEyeX + Amp * FMath::Cos(Phase);
	const float Cy = AcLightingMoon::AcAlbarelStormEyeY + Amp * 0.6f * FMath::Sin(2.0f * Phase);
	Mid.SetVectorParameterValue(TEXT("StormCenter"),
		FLinearColor(Cx, Cy, AcLightingMoon::AcAlbarelStormSheetRadius, 0.0f));
	auto RadPerSec = [](float SecondsPerRev)
	{
		return SecondsPerRev > KINDA_SMALL_NUMBER ? 2.0f * PI / SecondsPerRev : 0.0f;
	};
	Mid.SetVectorParameterValue(TEXT("StormSpin"), FLinearColor(
		RadPerSec(AcLightingMoon::CVarMoonStormSpinCoreSec.GetValueOnGameThread()),
		RadPerSec(AcLightingMoon::CVarMoonStormSpinOuterSec.GetValueOnGameThread()),
		FMath::Max(0.02f, AcLightingMoon::CVarMoonStormSpinFalloff.GetValueOnGameThread()), 0.0f));
	Mid.SetScalarParameterValue(TEXT("StormPeriod"),
		FMath::Max(1.0f, AcLightingMoon::CVarMoonStormPeriodSec.GetValueOnGameThread()));
	Mid.SetScalarParameterValue(TEXT("StormValid"), 1.0f);
}

bool UAcLightingController::ResolveMoonAuthoredArt(uint32 GfxId, UTexture2D*& OutAlbedo, UTexture2D*& OutSurface)
{
	if (!MoonAuthoredResolved.Contains(GfxId))
	{
		MoonAuthoredResolved.Add(GfxId);
		const TCHAR* AlbedoPath = AcLightingMoon::AcMoonAuthoredAlbedoPath(GfxId);
		const TCHAR* SurfacePath = AcLightingMoon::AcMoonAuthoredSurfacePath(GfxId);
		UTexture2D* Albedo = AlbedoPath ? LoadObject<UTexture2D>(nullptr, AlbedoPath) : nullptr;
		UTexture2D* Surface = SurfacePath ? LoadObject<UTexture2D>(nullptr, SurfacePath) : nullptr;
		if (Albedo && Surface)
		{
			MoonAuthoredAlbedo.Add(GfxId, Albedo);
			MoonAuthoredSurface.Add(GfxId, Surface);
			const TCHAR* StormPath = AcLightingMoon::AcMoonAuthoredStormPath(GfxId);
			if (UTexture2D* Storm = StormPath ? LoadObject<UTexture2D>(nullptr, StormPath) : nullptr)
			{
				MoonAuthoredStorm.Add(GfxId, Storm);
			}
		}
		else if (AlbedoPath)
		{
			UE_LOG(LogAcLighting, Log, TEXT("AC moons: no promoted Remastered art for 0x%08X (%s); using the retail disc"),
				GfxId, AlbedoPath);
		}
	}
	OutAlbedo = MoonAuthoredAlbedo.FindRef(GfxId);
	OutSurface = MoonAuthoredSurface.FindRef(GfxId);
	return OutAlbedo != nullptr && OutSurface != nullptr;
}

bool UAcLightingController::ResolveMoonSunDirection(const AcSky& Sky, FVector& OutSunDir)
{
	// The live array carries the sun by day and the moons by night, never both (it is
	// time-of-day filtered), so: the sun body's own arc when it is published, else the day
	// fraction recovered from a published moon's arc (each swept body is a linear function of
	// the same client day fraction, re/offsets/weather.md) run through the sun's line,
	// continued under the world through the night. Without any swept body there is no lit
	// disc this frame (the moons are not drawn then either).
	bool bHaveSun = false;
	for (uint32 i = 0; i < Sky.body_count && i < AC_BRIDGE_MAX_CELESTIAL_BODIES; ++i)
	{
		const AcCelestialBody& Body = Sky.bodies[i];
		// The same visibility predicate the renderer applies: the bridge keeps a finite hidden
		// row (transparent 100), and a hidden or out-of-window body's arc must not stand in for
		// the day fraction of the moon actually drawn.
		const float T = Body.transparent;
		const bool bVisible = (T == -1.0f) || (T >= 0.0f && T < 99.0f);
		if (!bVisible || !FMath::IsFinite(Body.arc_angle)) { continue; }
		if (Body.gfx_id == AcLightingMoon::AcSunGfx)
		{
			OutSunDir = AcLightingMoon::AcSunDirForArcDeg(Body.arc_angle);
			return true; // the sun body itself wins over a moon-derived estimate
		}
		if (!bHaveSun && AcLightingMoon::AcIsMoonGfx(Body.gfx_id))
		{
			const AcLightingMoon::FAcCelestialSweep Sweep = AcLightingMoon::AcMoonSweep(Body.gfx_id);
			const float DayFraction = AcLightingMath::DayFractionFromArc(
				Body.arc_angle, Sweep.MinAngle, Sweep.MaxAngle, Sweep.BeginTime, Sweep.EndTime);
			OutSunDir = AcLightingMoon::AcSunDirForArcDeg(AcLightingMath::SunArcDeg(DayFraction,
				AcLightingMoon::AcSunSweep.MinAngle, AcLightingMoon::AcSunSweep.MaxAngle,
				AcLightingMoon::AcSunSweep.BeginTime, AcLightingMoon::AcSunSweep.EndTime));
			bHaveSun = true;
		}
	}
	return bHaveSun;
}

float UAcLightingController::ApplyLitMoonDisc(UMaterialInstanceDynamic& Mid, uint32 GfxId,
	const FVector* CornersAc, const FQuat& ArcRot, const FVector& Dir, bool bHaveSun,
	const FVector& SunDir, float LitAtmosphere, float PhaseLightFloor)
{
	// The sun direction in the quad's own frame: right = the authored u axis (corner 0 ->
	// corner 3), up = the authored v axis (corner 0 -> corner 1, v decreasing = image top),
	// toward-viewer = back along the sky direction (the viewer sits at the sky origin). The
	// material rebuilds the sphere normal from the disc UV in that frame, so no world-space
	// basis reaches the shader. ArcRot is the exact rotation the quad is placed with (arc plus
	// any az/el tune offset), so the basis is the displayed quad's.
	auto LocalUe = [](const FVector& Ac) { return FVector(Ac.X, -Ac.Y, Ac.Z); };
	const FVector Right = ArcRot.RotateVector(LocalUe(CornersAc[3] - CornersAc[0])).GetSafeNormal();
	const FVector Up = ArcRot.RotateVector(LocalUe(CornersAc[1] - CornersAc[0])).GetSafeNormal();
	const FVector ToViewer = -Dir;
	const FVector SunDisc = bHaveSun
		? FVector(FVector::DotProduct(SunDir, Right), FVector::DotProduct(SunDir, Up), FVector::DotProduct(SunDir, ToViewer))
		: FVector(0.0f, 0.0f, 1.0f); // no sun this frame: full
	Mid.SetVectorParameterValue(TEXT("SunDirDisc"), FLinearColor(SunDisc.X, SunDisc.Y, SunDisc.Z, 0.0f));
	Mid.SetScalarParameterValue(TEXT("TerminatorSoftness"),
		FMath::Max(0.001f, AcLightingMoon::CVarMoonTerminatorSoftness.GetValueOnGameThread()));
	Mid.SetScalarParameterValue(TEXT("Earthshine"),
		FMath::Clamp(AcLightingMoon::CVarMoonEarthshine.GetValueOnGameThread(), 0.0f, 1.0f));
	Mid.SetScalarParameterValue(TEXT("DiscRadius"),
		FMath::Clamp(AcLightingMoon::CVarMoonDiscRadius.GetValueOnGameThread(), 0.1f, 1.5f));
	Mid.SetScalarParameterValue(TEXT("AtmosphereStrength"),
		GfxId == AcLightingMoon::AcMoonAlbarel ? FMath::Max(0.0f, LitAtmosphere) : 0.0f);
	Mid.SetVectorParameterValue(TEXT("AtmosphereTint"), AcLightingMoon::AcMoonHaloTint(GfxId));
	if (!bHaveSun)
	{
		return 1.0f;
	}
	return AcLightingMath::PhaseLightScale(
		AcLightingMath::IlluminatedFraction(FVector::DotProduct(Dir, SunDir)), PhaseLightFloor);
}

void UAcLightingController::ChaseMoonSlot(FAcMoonLightSlot& Slot, const FVector& TargetDir,
	const FLinearColor& TargetTint, float TargetScale, float Alpha)
{
	if (!Slot.bValid || Alpha >= 1.0f)
	{
		Slot.Dir = TargetDir;
		Slot.Tint = TargetTint;
		Slot.Scale = TargetScale;
		Slot.bValid = true;
		return;
	}
	// Lerp + renormalise is enough for the direction: every target is lifted above the
	// horizon, so two of them are never opposite and the chord never collapses through zero.
	const FVector Blended = FMath::Lerp(Slot.Dir, TargetDir, Alpha).GetSafeNormal();
	Slot.Dir = Blended.IsNearlyZero() ? TargetDir : Blended;
	Slot.Tint = FMath::Lerp(Slot.Tint, TargetTint, Alpha);
	Slot.Scale = FMath::Lerp(Slot.Scale, TargetScale, Alpha);
	// Land exactly once within tolerance: a settled slot is frame-exact, not an asymptote.
	if (Slot.Dir.Equals(TargetDir, 1e-4f)) { Slot.Dir = TargetDir; }
	if (Slot.Tint.Equals(TargetTint, 1e-4f)) { Slot.Tint = TargetTint; }
	if (FMath::IsNearlyEqual(Slot.Scale, TargetScale, 1e-4f)) { Slot.Scale = TargetScale; }
}

// A moon below the minimum elevation lights from its azimuth, lifted to that elevation.
static FVector LiftToMinElevation(const FVector& In, float MinZ)
{
	FVector ToMoon = In.GetSafeNormal();
	if (ToMoon.Z < MinZ)
	{
		const FVector Azimuth = FVector(ToMoon.X, ToMoon.Y, 0.0f).GetSafeNormal();
		ToMoon = Azimuth * FMath::Sqrt(FMath::Max(0.0f, 1.0f - MinZ * MinZ)) +
			FVector::UpVector * MinZ;
	}
	return ToMoon;
}

// Elevation normalisation (#1476): the reference is the night lift itself, so the
// no-moon fallback (which sits exactly there) is scale 1 and the moon-driven and
// fallback paths meet without a step.
static float ElevationScale(const FVector& ToLight, float MinZ)
{
	const float RefZ = FMath::Sin(FMath::DegreesToRadians(FMath::Clamp(
		AcLightingRig::CVarSkyNightElevationDeg.GetValueOnGameThread(), 0.0f, 90.0f)));
	return AcLightingMath::MoonElevationScale(RefZ, ToLight.Z, MinZ);
}

void UAcLightingController::UpdateGroundLight(const FVector& SkyToLight, float SunLux, float MoonLux, float MoonBlend,
	bool bMoonDriven, float MinZ, float Dt)
{
	// The sun, and at night without a moon the night-lifted sun azimuth.
	FAcGroundLightBody Sky{0, SkyToLight, AcLightingMoon::AcMoonlightColor};
	TArray<FAcGroundLightBody, TInlineAllocator<4>> Bodies;
	if (bMoonDriven)
	{
		for (const FAcLitMoon& Moon : LitMoons)
		{
			const FVector Dir = LiftToMinElevation(Moon.Dir, MinZ);
			// The phase scale (#1478) is 1 unless the rendition draws lit discs, so the validated
			// full-moon night is unchanged for Classic and Restored.
			Bodies.Add({Moon.GfxId, Dir, Moon.Tint, ElevationScale(Dir, MinZ) * Moon.PhaseScale,
				AcLightingMath::FlatGroundScale(SkyToLight.Z, Dir.Z)});
		}
		Sky.MoonScale = Bodies[0].MoonScale * AcLightingMath::FlatGroundScale(Bodies[0].Dir.Z, SkyToLight.Z);
	}
	const bool bMoonStronger = Bodies.Num() > 0 && MoonLux * MoonBlend * Bodies[0].MoonScale * Bodies[0].Dir.Z
		> SunLux * (1.0f - MoonBlend) * SkyToLight.Z;
	Bodies.Insert(Sky, bMoonStronger ? Bodies.Num() : 0);
	GroundLight.Follow(Bodies, Dt, AcLightingMoon::CVarMoonLightBlendSeconds.GetValueOnGameThread());
}

void UAcLightingController::UpdateMoonLightSlots(
	const FVector& SkyToLight, float MoonBlend, bool bMoonDriven, float MinZ, float Dt)
{
	// Slot targets (#1477). The primary slot's target is the dominant lit moon, else the
	// night-elevated fallback; the second slot's is LitMoons[1] while both moons are up,
	// else scale 0 (its pose is held so a fade-out does not swing). Second moon (#1468):
	// the dimmer moon lights the sky and clouds from its own disc (its tint, its azimuth);
	// its intensity rides the same moon blend, scaled by ac.MoonSecondaryScale and the
	// moon's own score. It has no geometry light: a second shadowing directional re-rendered
	// its whole virtual shadow map at every step and did not show in the image (#4568).
	FVector PrimaryTargetDir = SkyToLight;
	FLinearColor PrimaryTargetTint = AcLightingMoon::AcMoonlightColor;
	float PrimaryTargetScale = 1.0f;
	if (bMoonDriven)
	{
		PrimaryTargetDir = LiftToMinElevation(LitMoons[0].Dir, MinZ);
		PrimaryTargetTint = LitMoons[0].Tint;
		// The phase scale (#1478) is 1 unless the rendition draws lit discs, so the validated
		// full-moon night is unchanged for Classic and Restored.
		PrimaryTargetScale = ElevationScale(PrimaryTargetDir, MinZ) * LitMoons[0].PhaseScale;
	}
	const float SecondaryScale = FMath::Max(0.0f, AcLightingMoon::CVarMoonSecondaryScale.GetValueOnGameThread());
	const bool bSecondTargetLit = bMoonDriven && LitMoons.Num() > 1 && SecondaryScale > 0.0f && MoonBlend > 0.0f;
	FVector SecondTargetDir = SecondMoonSlot.Dir;
	FLinearColor SecondTargetTint = SecondMoonSlot.Tint;
	float SecondTargetScale = 0.0f;
	if (bSecondTargetLit)
	{
		SecondTargetDir = LiftToMinElevation(LitMoons[1].Dir, MinZ);
		SecondTargetTint = LitMoons[1].Tint;
		// Score already carries the second moon's phase scale (#1478).
		SecondTargetScale = LitMoons[1].Score * SecondaryScale * ElevationScale(SecondTargetDir, MinZ);
	}
	// Crossfade alpha: an exponential response (~95% settled after ac.MoonLightBlendSeconds)
	// so overlapping transitions compose and a settled slot tracks the slow moon arc with
	// no visible lag. 0 s = snap.
	const float BlendSeconds = FMath::Max(0.0f, AcLightingMoon::CVarMoonLightBlendSeconds.GetValueOnGameThread());
	const float Alpha = (BlendSeconds > KINDA_SMALL_NUMBER && Dt > 0.0f)
		? 1.0f - FMath::Exp(-3.0f * Dt / BlendSeconds)
		: 1.0f;
	if (bNightLightsSnap)
	{
		PrimaryMoonSlot.bValid = false;
		SecondMoonSlot.bValid = false;
		GroundLight.bValid = false;
		MoonsVisibleBlend = bAcMoonsVisible ? 1.0f : 0.0f;
		bNightLightsSnap = false;
	}
	// By day the moon term is invisible (MoonBlend 0): snap both slots so the primary never
	// lags the client's authored sun, the second lands on dark at once (its sky light is not
	// gated by the moon blend, so a lingering fade would light the dawn sky), and a fresh
	// dusk starts from the live targets.
	if (MoonBlend <= 0.0f)
	{
		PrimaryMoonSlot.bValid = false;
		SecondMoonSlot.bValid = false;
	}
	// A dark second light can be posed freely: take the target's direction and tint so the
	// fade-in comes up in the right place, and crossfade only its intensity.
	if (SecondMoonSlot.bValid && SecondMoonSlot.Scale <= KINDA_SMALL_NUMBER)
	{
		SecondMoonSlot.Dir = SecondTargetDir;
		SecondMoonSlot.Tint = SecondTargetTint;
	}
	ChaseMoonSlot(PrimaryMoonSlot, PrimaryTargetDir, PrimaryTargetTint, PrimaryTargetScale, Alpha);
	ChaseMoonSlot(SecondMoonSlot, SecondTargetDir, SecondTargetTint, SecondTargetScale, Alpha);
	MoonsVisibleBlend = FMath::Lerp(MoonsVisibleBlend, bAcMoonsVisible ? 1.0f : 0.0f, Alpha);
	if (FMath::IsNearlyEqual(MoonsVisibleBlend, bAcMoonsVisible ? 1.0f : 0.0f, 1e-4f))
	{
		MoonsVisibleBlend = bAcMoonsVisible ? 1.0f : 0.0f;
	}
}
