// Portal-space visual pipeline: the tunnel-rig actor spawn, the per-frame capture/motion/dissolve
// update, the exit-warp reveal arc, and the rig teardown. UAcTeleportGate is declared once in the
// public header and implemented across several translation units; this file carries the portal
// actor spawn / visual update / dissolve-despawn pipeline. The pure choreography math it drives
// lives in AcTeleportGatePortalVisualMath.h (namespace AcTeleportGatePortalPrivate); the automation
// tests for that math live in AcTeleportGatePortalVisualTests.cpp. Pure code motion split out of
// AcTeleportGate.cpp -- behavior is unchanged.

#include "AcTeleportGate.h"
#include "AcUiZBands.h"

#include "AcTeleportGateInternal.h"

#include "AcTeleportGatePortalVisualMath.h"
#include "AcPortalRig.h"
#include "AcBridgeSubsystem.h"
#include "AcLegacyViewDomain.h"
#include "AcAssetLibrary.h"
#include "AcSeasonAssets.h"
#include "AcSeasonDomain.h"
#include "AcBridgeLog.h"

#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/PostProcessComponent.h"
#include "Components/PointLightComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "AcCameraDomain.h"
#include "AcPrimitiveDataSlots.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "PipelineStateCache.h"
#include "UnrealClient.h"
#include "Scalability.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Styling/SlateBrush.h"

#if WITH_EDITOR
#include "Editor.h"
#endif

namespace
{
	static TAutoConsoleVariable<int32> CVarPortalRenderCoveredWorld(TEXT("ac.Portal.RenderCoveredWorld"), 0,
		TEXT("DEV comparison: 1 renders the player view behind the opaque loading tunnel; 0 skips it."));
	// The DEV slow-motion multiplier for the Remastered exit choreography. Passed to
	// AcTeleportGatePortalPrivate::EvaluateInboundExitVisual as TimeScale at the call site (the exit
	// envelope stays a pure function of it); the other ac.Portal.* CVars follow later.
	static TAutoConsoleVariable<float> CVarPortalExitTimeScale(TEXT("ac.Portal.ExitTimeScale"), 1.0f,
		TEXT("DEV: slow-motion multiplier for the Remastered exit choreography (0.25..20). Stretches the fixed "
		     "budget AND control release; evaluation only, reset to 1 for real play."));

	// Backstop for stale/fail-safe reveal paths. The normal inbound path uses the fixed duration above.
	constexpr double kRevealMaxSeconds = 4.0;
	// Portal-space visual tuning (ADR 0012 P2). Geometry and pixels come from the exact DAT-authored
	// setup; only the UE compositor/material implementation is project-authored.
	// Keep the cvars for A/B tuning against re/assets/portal-space/reference_gap15.png.
	static TAutoConsoleVariable<int32> CVarPortalEnable(TEXT("ac.Portal.Enable"), 1,
		TEXT("ADR 0012 P2: 1=show the portal-space tunnel visual during a teleport; 0=plain black fade."));
	// On-screen phase readout for A/B-ing our exit against acclient's by eye. The logs prove the EDGE is
	// exact (UE_REVEAL lands on the bridge's CM_OFF tick, same ms), but an exact edge can still LOOK late:
	// Warp ramps from 0 through a SmoothStep, whose derivative at t=0 is zero, so the first slice of the
	// collapse is imperceptible. This prints what the transition is actually doing per frame, so what is on
	// screen can be compared against acclient's window without inferring it from a ramp.
	static TAutoConsoleVariable<int32> CVarPortalDebugHud(TEXT("ac.Portal.DebugHud"), 0,
		TEXT("DEV: 1=print the live exit-transition phase (HOLD/COLLAPSE/UNCOLLAPSE, T, Warp, ms) on screen."));
	static TAutoConsoleVariable<float> CVarPortalDist(TEXT("ac.Portal.Dist"), 5.67f,
		TEXT("Distance (cm) from the capture eye to the centered DAT Setup; retail depth 2.7 at scale 0.021."));
	static TAutoConsoleVariable<float> CVarPortalOffsetY(TEXT("ac.Portal.OffsetY"), 0.0f,
		TEXT("Horizontal offset (cm) of the tunnel rig."));
	static TAutoConsoleVariable<float> CVarPortalOffsetZ(TEXT("ac.Portal.OffsetZ"), 0.0f,
		TEXT("Vertical offset (cm) of the tunnel rig."));
	static TAutoConsoleVariable<float> CVarPortalScale(TEXT("ac.Portal.Scale"), 0.021f,
		TEXT("Uniform scale of the tunnel Setup (runtime DAT meshes store centimeters, 100x AC source units)."));
	// Retail portal-space motion is transform-driven, not a forward dolly (live-measured across a
	// recall -- re/chorizite/portal-space-render.md "Motion"). The DAT-authored asymmetric tunnel rolls
	// steadily while the CAMERA is a rigid off-axis body (fixed radius 0.91, depth 2.7, roll locked to
	// orbital position, forward pinned down the axis) spinning about the axis by a single angle -- but that spin
	// is NON-uniform: a ~60 deg/s base drift plus a large slow wander that periodically overpowers it and
	// REVERSES (the measured velocity swings +88 -> -45 -> +277 -> ... deg/s), i.e. the "water slide"
	// feel. We reproduce the wander with summed incommensurate sinusoids (never repeats), driving ONE
	// spin angle that feeds both the eye-orbit position and the roll.
	// Depth is fixed (no dolly) and projection is fixed during the hold. Angular rates map 1:1 from
	// retail (scale-independent); the orbit radius is in rig cm, tuned live against reference footage.
	static TAutoConsoleVariable<float> CVarPortalRollRate(TEXT("ac.Portal.RollRate"), 60.0f,
		TEXT("Half-arch mesh roll rate (deg/sec); retail-measured steady ~60."));
	static TAutoConsoleVariable<float> CVarPortalOrbitRate(TEXT("ac.Portal.OrbitRate"), 60.0f,
		TEXT("Camera-spin base drift (deg/sec); retail net ~60."));
	static TAutoConsoleVariable<float> CVarPortalOrbitRadius(TEXT("ac.Portal.OrbitRadius"), 2.0f,
		TEXT("Camera-eye off-axis radius (cm) -- the off-centre parallax; 0 = on-axis."));
	// Camera-spin wander (the "water slide"): two summed sinusoids on top of the base drift. WobbleA1
	// is large/slow so A1*2pi*F1 exceeds the base rate -> the spin reverses, as measured. WobbleA2
	// adds finer texture. Tune live against acclient.
	static TAutoConsoleVariable<float> CVarPortalWobbleA1(TEXT("ac.Portal.WobbleA1"), 90.0f,
		TEXT("Camera-spin wander amplitude 1 (deg) -- slow/large; reverses the spin."));
	static TAutoConsoleVariable<float> CVarPortalWobbleF1(TEXT("ac.Portal.WobbleF1"), 0.15f,
		TEXT("Camera-spin wander frequency 1 (Hz)."));
	static TAutoConsoleVariable<float> CVarPortalWobbleA2(TEXT("ac.Portal.WobbleA2"), 40.0f,
		TEXT("Camera-spin wander amplitude 2 (deg) -- faster/finer texture."));
	static TAutoConsoleVariable<float> CVarPortalWobbleF2(TEXT("ac.Portal.WobbleF2"), 0.35f,
		TEXT("Camera-spin wander frequency 2 (Hz)."));
	// Exit warp: the exit never touches UE's camera FOV. A screen-space radial UV remap drives the portal
	// composite and world post-process from the same normalized Warp. The normal inbound schedule is the
	// fixed measured arc above; this cvar remains only for stale/fail-safe reveal paths.
	static TAutoConsoleVariable<float> CVarPortalRevealSeconds(TEXT("ac.Portal.RevealSeconds"), 1.0f,
		TEXT("FALLBACK ONLY (legacy release path): exit duration (s). The live path uses the fixed measured arc."));
	// Strength of the exit radial distortion (M_AcPortalWarp / composite): the magnitude of the NEGATIVE
	// radius-remap exponent at Warp=1 (the emulated wide FOV). Higher = the centre recedes harder to a
	// vanishing point and the periphery stretches more. 0 = no distortion.
	// Exit radial-distortion strength: the magnitude of the NEGATIVE box-radius remap exponent at Warp=1
	// (exp = -Warp*WarpStrength). The material pins the source's rect edge, so this bends the WHOLE frame
	// -- no clamp, hence no ring/square boundary where the bend starts. 0 = none; 1 = every pixel samples
	// the rect edge, the full radial-ray collapse. Clamped to [0,1]: the material's in-bounds guarantee
	// needs exp >= -1, and past 1 the remap would sample off the source and need the clamp back.
	static TAutoConsoleVariable<float> CVarPortalWarpStrength(TEXT("ac.Portal.WarpStrength"), 1.0f,
		TEXT("Exit radial-distortion strength at max warp: 0 = none, 1 = full collapse to radial rays."));
	static TAutoConsoleVariable<float> CVarPortalCollapseAccent(TEXT("ac.Portal.CollapseAccent"), 2.0f,
		TEXT("DEV: violet wall-accent strength during the Remastered collapse [0,2]; 1 = the earlier "
		     "full-strength accent, above 1 pushes it harder."));
	static TAutoConsoleVariable<float> CVarPortalCollapseSqueeze(TEXT("ac.Portal.CollapseSqueeze"), 1.0f,
		TEXT("DEV: tunnel centreline straightening during the collapse [0,1]; 1 = up to 25% axial stretch "
		     "at full warp so the bend races into the vanishing point, 0 = geometry untouched."));
	static TAutoConsoleVariable<float> CVarPortalCollapseStrength(TEXT("ac.Portal.CollapseStrength"), 1.0f,
		TEXT("DEV: Remastered exit collapse depth [0,1]: the radial-ray exponent reached at the cut. "
		     "1 = retail's full collapse to rays; independent of EjectionStrength."));
	static TAutoConsoleVariable<float> CVarPortalEjectionStrength(TEXT("ac.Portal.EjectionStrength"), 0.0f,
		TEXT("Remastered arrival screen-recoil intensity [0,1]; collapse depth, violet accent and squeeze "
		     "have their own controls. 0=user-tuned default: no recoil once the full retail collapse arc "
		     "and the camera landing carry the arrival."));
	// The landing is tuned separately from the ejection: EjectionStrength is how hard the tunnel
	// spits you out, LandingStrength is how hard the world catches you.
	static TAutoConsoleVariable<float> CVarPortalLandingStrength(TEXT("ac.Portal.LandingStrength"), 1.0f,
		TEXT("DEV: Remastered arrival landing master intensity [0,1]: scales every landing ingredient below. "
		     "0 = none. Independent of EjectionStrength."));
	// User-bisected defaults after an over-the-top first pass: no FOV punch (the retail collapse arc
	// carries the hit), a deep drop with a modest roll, a 1 EV quartic glare, no focus blur.
	static TAutoConsoleVariable<float> CVarPortalLandingFovDeg(TEXT("ac.Portal.LandingFovDeg"), 0.0f,
		TEXT("DEV: real camera FOV punch (deg) at the cut, decaying over ~300 ms."));
	static TAutoConsoleVariable<float> CVarPortalLandingDropCm(TEXT("ac.Portal.LandingDropCm"), 100.0f,
		TEXT("DEV: real camera drop amplitude (cm) of the damped landing stumble."));
	static TAutoConsoleVariable<float> CVarPortalLandingRollDeg(TEXT("ac.Portal.LandingRollDeg"), 5.0f,
		TEXT("DEV: real camera roll amplitude (deg) of the damped landing stumble."));
	static TAutoConsoleVariable<float> CVarPortalLandingGlareEV(TEXT("ac.Portal.LandingGlareEV"), 2.5f,
		TEXT("DEV: exposure over-shoot (EV) at the cut, recovering over ~0.5 s: eyes adjusting from the dark "
		     "tunnel to daylight. Negative lands dark instead."));
	static TAutoConsoleVariable<float> CVarPortalLandingGlareTint(TEXT("ac.Portal.LandingGlareTint"), 0.6f,
		TEXT("DEV: how far the landing glare is tinted toward portal violet [0,1], following the glare curve. "
		     "0 = neutral white glare."));
	static TAutoConsoleVariable<float> CVarPortalLandingGlareCurve(TEXT("ac.Portal.LandingGlareCurve"), 4.0f,
		TEXT("DEV: glare recovery exponent N in 1 - x^N over ~0.6 s (1..8). 1 = linear fade, 3 = cubic, "
		     "4 = quartic hold-then-recover."));
	static TAutoConsoleVariable<float> CVarPortalLandingBlur(TEXT("ac.Portal.LandingBlur"), 0.0f,
		TEXT("DEV: radial focus blur [0,1] on the landed world, resolving with the glare."));
	static TAutoConsoleVariable<float> CVarPortalEntryStrength(TEXT("ac.Portal.EntryStrength"), 1.0f,
		TEXT("Remastered entry snatch intensity [0,1]: 1=forceful trial, 0=no entry view motion. "
		     "Independent of arrival intensity; the pulse always settles within 400 ms."));
	// Split point of the exit: the fraction spent COLLAPSING portal space (Warp 0->1) before the hard cut to
	// the world, which then UNCOLLAPSES (Warp 1->0) over the remainder. Both sides are at Warp=1 at this
	// instant -- each reduced to its own edge ring smeared into converging rays -- so the peak distortion
	// masks the cut (see the two-phase note in AdvancePortalVisual for why it masks rather than hides).
	// Lower = a quicker collapse and a longer world open-out.
	// FALLBACK ONLY. The live inbound cut is fixed at the measured 991/1983-second boundary above.
	static TAutoConsoleVariable<float> CVarPortalRevealCollapseAt(TEXT("ac.Portal.RevealCollapseAt"), 0.15f,
		TEXT("FALLBACK ONLY (stale bridge): collapse fraction before the cut (0.05..0.95). The live path "
		     "cuts on acclient's own portal-space exit instead."));
	// Directional shading of the tunnel (2026-07-18). acclient's tunnel is lit; an unlit emissive
	// reproduction reads flat because it is uniform by construction.
	// Measured off the live device INSIDE the tunnel's draw (portalspace_d3dlight_probe.js): LIGHTING=TRUE,
	// AMBIENT=0xff4d4d4d (0.302), stage0=MODULATE(TEXTURE,DIFFUSE), and exactly ONE enabled light --
	// index 0, DIRECTIONAL, diffuse (2,2,2), dir (0.1478,0.3201,-0.9358). i.e. the tunnel is literally
	//   texture * (0.302 + 2.0 * max(0, N.L)).
	// That vector is (0.3,1.9,0.65) normalised under AC->D3D (x,y,z)->(x,z,-y): the SAME light chargen,
	// the paperdoll and examination all set via UIElement_Viewport_SetLight(DISTANT_LIGHT, 2.0, ...).
	// Portal space uses the house-standard UI viewport light -- an earlier pass found that call site and
	// wrongly ruled it out as "not portal space".
	//
	// Intensity/Ambient are the measured constants and want no tuning. DIRECTION is exposed because
	// retail's vector lives in ITS viewport world space while our rig poses the mesh its own way
	// (YawDeg/PitchDeg), so the axis convention must be settled by LOOKING. Default = the measured
	// direction negated (D3D's Direction is where light travels; N.L wants the vector toward the light).
	static TAutoConsoleVariable<float> CVarPortalLightDirX(TEXT("ac.Portal.LightDirX"), -0.1478f,
		TEXT("Portal-tunnel light direction X (world, toward the light). Retail-derived; convention tuned live."));
	static TAutoConsoleVariable<float> CVarPortalLightDirY(TEXT("ac.Portal.LightDirY"), 0.9358f,
		TEXT("Portal-tunnel light direction Y (world, toward the light)."));
	static TAutoConsoleVariable<float> CVarPortalLightDirZ(TEXT("ac.Portal.LightDirZ"), -0.3201f,
		TEXT("Portal-tunnel light direction Z (world, toward the light)."));
	static TAutoConsoleVariable<float> CVarPortalLightIntensity(TEXT("ac.Portal.LightIntensity"), 10.0f,
		TEXT("Portal-only key light illuminance on the tunnel (lux, as the directional light it stands in\n")
		TEXT("for); presentation-tuned default 10."));
	static TAutoConsoleVariable<float> CVarPortalLightAmbient(TEXT("ac.Portal.LightAmbient"), 1.2f,
		TEXT("Portal native-material emissive floor; presentation-tuned default 1.2. 1 = texture at full emissive strength."));
	// Remastered exposure trim. The rig OWNS AutoExposureBias (histogram auto-exposure clamped to unity,
	// physical-camera exposure OFF on the authored path) so the world ExposureGradeVolume cannot touch it;
	// this cvar lifts/drops that owned bias by whole EV stops for the authored (Remastered) funnel only,
	// applied live each tick in UpdatePortal so it can be A/B-tuned under ac.Portal.DebugHold without a
	// re-teleport. Classic (native DAT) keeps its original EV 0 baseline and is unaffected. The default is
	// the tuned +1.2 EV Remastered look; the cvar stays for future retuning.
	static TAutoConsoleVariable<float> CVarPortalRemasteredEV(TEXT("ac.Portal.RemasteredEV"), 1.2f,
		TEXT("Remastered portal-space exposure lift (EV stops) on top of its owned auto-exposure bias. "
		     "Authored funnel only; Classic is unaffected. Tuned default 1.2."));
	// The SceneCapture looks down its local +X at the funnel. FOV widens/narrows how much of the
	// tube walls fill the frame (a wider FOV reads as being deeper inside the tube). This value is the
	// retail-matched HORIZONTAL FOV *at 4:3* (kPortalRefAspect); UpdatePortal holds the vertical FOV it
	// implies and re-derives horizontal from the live RT aspect so wide viewports don't squish the funnel
	// (ADR 0012 P2 follow-up 2).
	static TAutoConsoleVariable<float> CVarPortalFov(TEXT("ac.Portal.Fov"), 89.2f,
		TEXT("Portal SceneCapture HORIZONTAL FOV (deg) at 4:3; vertical is held fixed and horizontal "
		     "re-derived from the RT aspect. Wider = more enclosed inside the tube."));
	static TAutoConsoleVariable<float> CVarPortalYaw(TEXT("ac.Portal.YawDeg"), 0.0f,
		TEXT("Tunnel funnel orientation yaw (deg), relative to the capture's view axis."));
	static TAutoConsoleVariable<float> CVarPortalPitch(TEXT("ac.Portal.PitchDeg"), 90.0f,
		TEXT("Tunnel orientation pitch (deg); +90 aligns the imported DAT ring with the capture."));
	static TAutoConsoleVariable<float> CVarPortalRoll(TEXT("ac.Portal.RollDeg"), 90.0f,
		TEXT("Tunnel funnel orientation roll (deg), relative to the capture's view axis."));
	static TAutoConsoleVariable<float> CVarPortalParticleDist(TEXT("ac.Portal.ParticleDist"), 150.0f,
		TEXT("Player-dissolve silhouette distance (cm) in front of the fixed capture."));
	static TAutoConsoleVariable<float> CVarPortalParticleSpread(TEXT("ac.Portal.ParticleSpread"), 45.0f,
		TEXT("Maximum purple dissolve-particle scatter distance (cm)."));
	static TAutoConsoleVariable<float> CVarPortalParticleScale(TEXT("ac.Portal.ParticleScale"), 0.025f,
		TEXT("Base scale of each player-dissolve shard."));
	static TAutoConsoleVariable<float> CVarPortalParticleBoost(TEXT("ac.Portal.ParticleBoost"), 1.8f,
		TEXT("Purple player-dissolve emissive brightness."));
	static TAutoConsoleVariable<float> CVarPortalParticleSpeed(TEXT("ac.Portal.ParticleSpeed"), 1.7f,
		TEXT("Angular speed of the dissolved player particle cloud (rad/sec)."));
	static TAutoConsoleVariable<float> CVarPortalCloudOpacity(TEXT("ac.Portal.CloudOpacity"), 0.7f,
		TEXT("DEV: Remastered exterior-sky formation opacity [0,1]; tune live, then bake the accepted value."));
	static TAutoConsoleVariable<float> CVarPortalCloudBrightness(TEXT("ac.Portal.CloudBrightness"), 5.0f,
		TEXT("DEV: Remastered exterior-sky formation emissive multiplier; tune live, then bake the accepted value."));
	static TAutoConsoleVariable<float> CVarPortalCloudSpeed(TEXT("ac.Portal.CloudSpeed"), 4.0f,
		TEXT("DEV: Remastered exterior-sky travel rate (authored m/s reference); 0 freezes both structures."));
	constexpr int32 kDissolveParticleCount = 24;
	// The exterior is painted on the opaque backdrop sphere, so it is always the farthest surface
	// behind the masked outer shell and the translucent inner membrane. Two virtual ray-march volumes
	// are described in authored tunnel metres and scaled into the rig like the tunnel itself. Each
	// approaches from its far mark over its travel length, fades at both ends and re-enters far away;
	// the nearer one moves several times faster, so the exterior carries real parallax.
	struct FSkyStructure
	{
		const TCHAR* CenterParam;
		const TCHAR* RadiusParam;
		const TCHAR* VisibilityParam;
		float FarM;
		float TravelM;
		float SpeedScale;   // times ac.Portal.CloudSpeed
		float HorizontalM;
		float VerticalM;
		float RadiusM;
		float Phase01;
	};
	constexpr FSkyStructure kSkyStructures[] = {
		// The superstructure: large, far, slow. It never comes closer than 28 m.
		{ TEXT("VolumeCenter"), TEXT("VolumeRadius"), TEXT("Visibility"),
		  52.0f, 24.0f, 0.45f, 22.0f, -8.0f, 24.0f, 0.10f },
		// A nearer fragment passing on the other side, several times faster.
		{ TEXT("VolumeCenter2"), TEXT("VolumeRadius2"), TEXT("Visibility2"),
		  40.0f, 34.0f, 1.80f, -13.0f, 7.0f, 8.0f, 0.55f },
	};
	// Fraction of the capture roll the sky follows. 1 keeps the exterior fixed in view; below 1 the
	// tunnel and the exterior turn against each other, which reads as tumbling through space. The
	// user found 0.65 too much roll and chose 0.8 live; keep that as the default.
	static TAutoConsoleVariable<float> CVarPortalSkyRollFollow(TEXT("ac.Portal.SkyRollFollow"), 0.8f,
		TEXT("DEV: fraction [0,1] of the capture roll the Remastered exterior sky follows. 1 = sky fixed in view "
		     "(no counter-roll), 0 = sky fixed to the rig (full counter-roll against the camera)."));
	// Retail portal space was framed at 4:3; ac.Portal.Fov is the horizontal FOV at this aspect.
	constexpr float kPortalRefAspect = 4.0f / 3.0f;
}

float AcTeleportGatePortalPrivate::GetPortalEntryStrength()
{
	return CVarPortalEntryStrength.GetValueOnGameThread();
}

static FIntPoint GetPortalCaptureSize(FIntPoint ViewportSize)
{
	static const IConsoleVariable* ScreenPercentage =
		IConsoleManager::Get().FindConsoleVariable(TEXT("r.ScreenPercentage"));
	return AcTeleportGatePortalPrivate::PortalCaptureSize(ViewportSize,
		ScreenPercentage ? ScreenPercentage->GetFloat() : 100.0f,
		Scalability::GetQualityLevels().EffectsQuality);
}

#if WITH_DEV_AUTOMATION_TESTS
bool UAcTeleportGate::OwnsRetailPortalSurface(const SWidget& Widget) const
{
	// There is also an owned black loading fallback, with no capture mounted.
	return PortalWidget.Get() == &Widget && (!PortalRig.IsValid() || !bPortalTunnelAuthored);
}
#endif

bool UAcTeleportGate::EnsurePortalSpawned(UWorld* World)
{
	const uint8 Rendition = Assets ? Assets->GetPortalEffectsRendition() : 0;
	if (PortalRig.IsValid())
	{
		if (MountedPortalRendition == Rendition)
		{
			return true;
		}
		// Keep the current hold and exit phase. Only the capture and its composite belong to the old view.
		ReleasePortalVisual();
	}
	if (World == nullptr || Assets == nullptr || Subsystem == nullptr
		|| CVarPortalEnable.GetValueOnGameThread() == 0)
	{
		return false;
	}
	UGameViewportClient* ViewportClient = World->GetGameViewport();
	bPortalTunnelAuthored = false;
	UStaticMesh* Tunnel = Assets->GetPortalTunnelMesh(bPortalTunnelAuthored);
	if (!Tunnel)
	{
		return false;
	}
	// The resolver prewarms these assets to avoid flushing in-flight packages in the hold.
	UStaticMesh* Sphere = Assets->GetPortalBackdropMesh();
	UStaticMesh* Shard = Assets->GetPortalShardMesh();
	UMaterialInstanceDynamic* Backdrop = Assets->MakePortalBackdropMID(this);
	UMaterialInstanceDynamic* Composite = Assets->MakePortalCompositeMID(this);
	UMaterialInstanceDynamic* Warp = Assets->MakePortalWarpMID(this);
	// Remastered paints its exterior sky on the backdrop sphere. The sky master is optional: when it
	// is absent the plain black backdrop remains, so the authored tunnel never regresses to the P1 fade.
	UMaterialInstanceDynamic* Dissolve = bPortalTunnelAuthored ? nullptr : Assets->MakePortalDissolveMID(this);
	UMaterialInstanceDynamic* Sky = nullptr;
	if (bPortalTunnelAuthored)
	{
		Sky = Assets->MakePortalSkyMID(this);
		if (Sky == nullptr)
		{
			UE_LOG(LogAcTeleport, Warning, TEXT("[teleport] Remastered sky master unavailable; using the plain black backdrop"));
		}
	}
	UStaticMesh* ParticleMesh = Shard;
	if (ViewportClient == nullptr || ViewportClient->Viewport == nullptr
		|| Tunnel->GetStaticMaterials().Num() < 2 || Sphere == nullptr || ParticleMesh == nullptr
		|| Backdrop == nullptr || Composite == nullptr || Warp == nullptr
		|| (!bPortalTunnelAuthored && Dissolve == nullptr))
	{
		if (Tunnel->GetStaticMaterials().Num() < 2)
		{
			UE_LOG(LogAcTeleport, Warning, TEXT("[teleport] tunnel asset has %d material slot(s); expected outer+inner"),
				Tunnel->GetStaticMaterials().Num());
		}
		return false; // assets not imported/current -> caller uses the P1 black fade
	}
	const FBoxSphereBounds TunnelBounds = Tunnel->GetBounds();
	if (TunnelBounds.Origin.ContainsNaN() || TunnelBounds.BoxExtent.ContainsNaN()
		|| !FMath::IsFinite(TunnelBounds.SphereRadius) || TunnelBounds.SphereRadius <= 0.0f)
	{
		UE_LOG(LogAcTeleport, Error, TEXT("[teleport] tunnel asset has invalid bounds; using black fallback (re-import portal-space assets)"));
		return false;
	}

	// Park the whole rig 5 km above the current origin so the main view never includes the funnel. The
	// SceneCapture is co-located and uses a show-only list, so this placement is camera-independent.
	// In particular, do not seed it from CameraManager here: a teleport can rebase the world before the
	// camera domain consumes the new frame, leaving the camera location stale by the entire rebase delta.
	// AAcPortalRig also ignores later origin shifts, keeping this origin-relative location stable.
	const FVector RigLoc(0.0f, 0.0f, 500000.0f);
	AAcPortalRig* Rig = World->SpawnActor<AAcPortalRig>(RigLoc, FRotator::ZeroRotator);
	if (Rig == nullptr)
	{
		return false;
	}

	PortalRig = Rig;
	MountedPortalRendition = Rendition;
	CompositeMID = Composite;
	WarpMID = Warp;
	// Remastered reuses this slot for its exterior-sky MID; Classic keeps the dissolve shards here.
	DissolveMID = bPortalTunnelAuthored ? Sky : Dissolve;
	// Per-rendition portal exposure. The rig constructor pins histogram auto-exposure clamped to unity
	// and OWNS the method/bias/physical fields so the world-wide ExposureGradeVolume cannot touch this
	// capture; it defaults physical-camera exposure ON, which is the native DAT (Classic) calibration.
	// The exposure policy is deliberately keyed on the tunnel's MESH SOURCE, not on the rendition
	// label: authored clean-room funnels are built for the brighter physical-exposure-OFF path, while
	// the native DAT surfaces are calibrated for physical-ON and blow out without it. That mesh source
	// IS what determines the correct path, so bPortalTunnelAuthored is the right axis -- a future
	// authored rendition (e.g. an authored "restored") is clean-room content and correctly inherits the
	// authored (physical-off) policy, whereas keying on a rendition index would misclassify it. A
	// restored request with no authored row falls back to Classic (DAT, not authored), so today this is
	// exactly Remastered. Set per spawn so a rendition change gets a fresh rig with the right policy.
	if (Rig->Capture)
	{
		Rig->Capture->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = !bPortalTunnelAuthored;
		// Seed the owned bias so the very first captured frame already reflects the tuned Remastered EV
		// lift; UpdatePortal re-applies it every tick for live tuning. Classic stays at the EV 0 baseline.
		Rig->Capture->PostProcessSettings.AutoExposureBias =
			bPortalTunnelAuthored ? CVarPortalRemasteredEV.GetValueOnGameThread() : 0.0f;
	}

	// The rig created the components as an archetype (see AAcPortalRig); assign the asset-dependent
	// meshes + materials here. The black backdrop keeps the capture's unused pixels black (ClearColor
	// alone is insufficient with FinalColorLDR: atmosphere/fog can render outside the show-only list).
	// The Remastered sky material is opaque and returns black wherever its formation is absent, so it
	// preserves that cover contract while painting the distant superstructure behind the tunnel walls.
	Rig->Backdrop->SetStaticMesh(Sphere);
	Rig->Backdrop->SetMaterial(0, Sky != nullptr ? Sky : Backdrop);
	// Setup 0x02000306 already contains both transformed copies of GfxObj 0x0100080B. Assign it once;
	// duplicating the component would submit four copies and recreate the geometry error we just removed.
	Rig->Tunnel->SetStaticMesh(Tunnel);
	// Collapse straightens the authored loop by stretching its centerline at most
	// tenfold along local -Y. Keep that WPO inside the transient component's culling bounds.
	if (bPortalTunnelAuthored)
	{
		Rig->Tunnel->SetBoundsScale(10.0f);
	}
	// Keep the runtime mesh's DAT-derived surface materials. The former portal-specific override
	// replaced these correct bindings with a separate authored material path, so the component looked
	// radically different from the same mesh in the Static Mesh preview.
	Rig->Tunnel2->SetVisibility(false, true);

	// Remastered has no floating particle pool: localized accents remain fissures in the wall
	// material and the distant formation lives on the backdrop. Classic shows the player as purple
	// dissolve/reform particles. Its exact setup is still unknown, so use a deterministic sparse
	// humanoid silhouette that scatters into the few elongated purple shards visible in the capture,
	// then reforms during fade-out. One ISM is one draw call.
	Rig->Dissolve->SetStaticMesh(ParticleMesh);
	Rig->Dissolve->SetVisibility(!bPortalTunnelAuthored);
	if (Dissolve != nullptr)
	{
		Rig->Dissolve->SetMaterial(0, Dissolve);
	}
	DissolveBaseLocations.Reset(kDissolveParticleCount);
	DissolveScatterOffsets.Reset(kDissolveParticleCount);
	DissolvePhases.Reset(kDissolveParticleCount);
	DissolveScales.Reset(kDissolveParticleCount);
	FRandomStream Random(0xAC0012);
	for (int32 Index = 0; !bPortalTunnelAuthored && Index < kDissolveParticleCount; ++Index)
	{
		FVector Base;
		if (Index < 4) // head
		{
			const float Angle = Random.GetFraction() * 2.0f * PI;
			const float Radius = 14.0f * FMath::Sqrt(Random.GetFraction());
			Base = FVector(Random.FRandRange(-5.0f, 5.0f), FMath::Cos(Angle) * Radius,
				68.0f + FMath::Sin(Angle) * Radius);
		}
		else if (Index < 12) // torso
		{
			Base = FVector(Random.FRandRange(-7.0f, 7.0f), Random.FRandRange(-21.0f, 21.0f),
				Random.FRandRange(-30.0f, 50.0f));
		}
		else if (Index < 18) // arms
		{
			const float Side = (Index & 1) != 0 ? 1.0f : -1.0f;
			const float T = Random.GetFraction();
			Base = FVector(Random.FRandRange(-6.0f, 6.0f),
				Side * (24.0f + T * 46.0f) + Random.FRandRange(-4.0f, 4.0f),
				42.0f - T * 52.0f + Random.FRandRange(-5.0f, 5.0f));
		}
		else // legs
		{
			const float Side = (Index & 1) != 0 ? 1.0f : -1.0f;
			const float T = Random.GetFraction();
			Base = FVector(Random.FRandRange(-6.0f, 6.0f),
				Side * (8.0f + T * 12.0f) + Random.FRandRange(-4.0f, 4.0f),
				-30.0f - T * 76.0f + Random.FRandRange(-5.0f, 5.0f));
		}
		DissolveBaseLocations.Add(Base);
		DissolveScatterOffsets.Add(FVector(Random.FRandRange(0.2f, 1.4f),
			Random.FRandRange(0.35f, 1.0f), Random.FRandRange(-0.45f, 0.45f)));
		DissolvePhases.Add(Random.GetFraction() * 2.0f * PI);
		DissolveScales.Add(Random.FRandRange(0.7f, 1.3f));
		Rig->Dissolve->AddInstance(FTransform::Identity);
	}

	// The SceneCapture renders only the tunnel band + dissolve shards over black into the RT,
	// looking down its local +X. The full-screen Slate image below is NOT a world post-process, so it
	// cannot feed PortalRT back into the capture that is producing it.
	const FIntPoint CaptureSize = GetPortalCaptureSize(ViewportClient->Viewport->GetSizeXY());
	const int32 RtW = CaptureSize.X;
	const int32 RtH = CaptureSize.Y;
	PortalRT = UKismetRenderingLibrary::CreateRenderTarget2D(World, RtW, RtH, RTF_RGBA8,
		FLinearColor::Black, /*bAutoGenerateMipMaps*/ false);
	if (PortalRT == nullptr)
	{
		ReleasePortalVisual();
		return false;
	}

	// The rig configured the capture's static settings (near clip, show-only render mode, disabled
	// sky/fog, unity exposure clamp); wire the runtime render target + show-only primitives here. The
	// show-only list is added at runtime because its weak-ptr entries do not remap onto the instance.
	Rig->Capture->TextureTarget = PortalRT;
	Rig->Capture->ShowOnlyComponents.Add(Rig->Backdrop);
	Rig->Capture->ShowOnlyComponents.Add(Rig->Tunnel);
	Rig->Capture->ShowOnlyComponents.Add(Rig->Dissolve);

	// The rig's unbound world post-process drives the reveal warp; attach the runtime MID as its
	// blendable (weight stays 0 until reveal). PortalRT can't self-feed because the capture neutralises
	// that warp in its own view (AAcPortalRig::KeepWorldWarpOutOfCapture), not because it is frozen --
	// the exit keeps it live.
	Rig->WorldWarp->Settings.AddBlendable(WarpMID, 1.0f);
	Rig->KeepWorldWarpOutOfCapture(*WarpMID->Parent);
	// Portal space has no season (#8117). Neutralised in the capture rather than switched off in the world, so
	// the world under the collapse and the reveal keeps its grade and nothing pops when the tunnel lifts. Only
	// while seasons are offered: otherwise no grade can stand, and the grade is not preloaded to find resident.
	if (AcSeason::IsAvailable())
	{
		if (UMaterialInterface* SeasonGrade = LoadObject<UMaterialInterface>(nullptr, AcSeasonAssets::WinterGradeMaterial))
		{
			Rig->KeepSeasonGradeOutOfCapture(*SeasonGrade);
		}
	}

	// Retail composites its CreatureMode viewport during the UI pass. Mirror that shape directly:
	// draw the RT as a hit-test-invisible full-screen Slate image over the world and its overlays and
	// under the HUD and windows, as retail draws its UI over portal space. Opacity is the
	// transition Alpha. During reveal its UI warp matches the separate loaded-world post-process.
	CompositeMID->SetTextureParameterValue(TEXT("PortalTexture"), PortalRT);
	CompositeMID->SetScalarParameterValue(TEXT("Warp"), 0.0f);
	CompositeMID->SetScalarParameterValue(TEXT("Rupture"), 0.0f);
	CompositeMID->SetVectorParameterValue(TEXT("EjectionMotion"), FLinearColor(0, 0, 0, 0));
	PortalBrush = MakeShared<FSlateBrush>();
	PortalBrush->SetResourceObject(CompositeMID);
	PortalBrush->ImageSize = FVector2D((double)RtW, (double)RtH);
	PortalBrush->DrawAs = ESlateBrushDrawType::Image;
	if (PortalWidget.IsValid() && PortalViewport.IsValid())
	{
		PortalViewport->RemoveViewportWidgetContent(PortalWidget.ToSharedRef());
	}
	PortalWidget = SNew(SScaleBox)
		.Stretch(EStretch::Fill)
		.Visibility(EVisibility::HitTestInvisible)
		[
			SNew(SImage).Image(PortalBrush.Get())
		];
	PortalWidget->SetRenderOpacity(0.0f);
	ViewportClient->AddViewportWidgetContent(PortalWidget.ToSharedRef(), AcUiZBands::TeleportPortal);
	PortalViewport = ViewportClient;

	const int32 ParticleCount = bPortalTunnelAuthored ? 0 : kDissolveParticleCount;
	UE_LOG(LogAcTeleport, Log, TEXT("[teleport] portal visual spawned (capture %dx%d, %s tunnel=%s, %d particles, sky=%s)"),
		RtW, RtH, bPortalTunnelAuthored ? TEXT("authored Effects") : TEXT("native DAT"),
		*Tunnel->GetPathName(), ParticleCount, Sky != nullptr ? TEXT("formation") : TEXT("black"));
	return true;
}

void UAcTeleportGate::UpdatePortal(UWorld* World, float Alpha, float Warp)
{
	AAcPortalRig* Rig = PortalRig.Get();
	if (Rig == nullptr || World == nullptr)
	{
		return;
	}
	// Local aliases onto the rig's archetype components (always non-null while the rig lives).
	USceneCaptureComponent2D* CaptureComp = Rig->Capture;
	UStaticMeshComponent* TunnelComp = Rig->Tunnel;
	UInstancedStaticMeshComponent* DissolveComp = Rig->Dissolve;
	UPostProcessComponent* PostProcessComp = Rig->WorldWarp;
	Alpha = FMath::Clamp(Alpha, 0.0f, 1.0f);
	Warp = FMath::Clamp(Warp, 0.0f, 1.0f);
	const bool bRemasteredArrival = bPortalTunnelAuthored && !bWorldExitHold;
	const float EjectionStrength = bRemasteredArrival
		? FMath::Clamp(CVarPortalEjectionStrength.GetValueOnGameThread(), 0.0f, 1.0f) : 1.0f;
	// The wall response follows the collapse itself, not the recoil. The violet accent and the
	// centreline squeeze each have their own scale; EjectionStrength is only the screen recoil.
	const AcTeleportGatePortalPrivate::FPortalCollapseResponse Collapse = AcTeleportGatePortalPrivate::EvaluatePortalCollapseResponse(
		bPortalTunnelAuthored, bWorldExitHold, Alpha, Warp,
		CVarPortalCollapseAccent.GetValueOnGameThread(), CVarPortalCollapseSqueeze.GetValueOnGameThread());
	if (bPortalTunnelAuthored && TunnelComp)
	{
		// M_AcPortalRemasteredFlow reads accent/settle/straighten in slots 0/1/2.
		// No shared material edits or per-layer dynamic instances are needed.
		TunnelComp->SetCustomPrimitiveDataVector3(AcPrimitiveDataSlots::PortalCollapse,
			FVector(Collapse.Accent, Collapse.Settle, Collapse.Straighten));
	}

	// Follow viewport aspect, render scale and Effects quality during the load hold. The capture is
	// spatially upsampled by the Slate composite; it keeps animating every frame. Keep the allocation
	// stable through both exit phases so a resize cannot blank a frame of the collapse/reveal.
	if (!bRevealing && !bInboundExitPlaying && PortalRT != nullptr
		&& PortalViewport.IsValid() && PortalViewport->Viewport != nullptr)
	{
		const FIntPoint Vp = PortalViewport->Viewport->GetSizeXY();
		const FIntPoint CaptureSize = GetPortalCaptureSize(Vp);
		if (Vp.X > 16 && Vp.Y > 16 && (CaptureSize.X != PortalRT->SizeX || CaptureSize.Y != PortalRT->SizeY))
		{
			PortalRT->ResizeTarget(CaptureSize.X, CaptureSize.Y);
			if (PortalBrush.IsValid())
			{
				PortalBrush->ImageSize = FVector2D(CaptureSize);
			}
		}
	}

	// Fixed capture FOV; the Setup placement/orientation is cvar-driven (re-applied each tick for live
	// tuning). There is no forward dolly: the capture eye spins off-centre while the arch itself rolls.
	const double Now = World->GetTimeSeconds();
	const float CaptureSpinRad = UpdatePortalCaptureView(CaptureComp, Now);
	const float RollDeg = FMath::Fmod(float(Now) * CVarPortalRollRate.GetValueOnGameThread(), 360.0f);
	// The complete DAT Setup is baked into UE coordinates before it reaches this component. Its
	// authored ring presents around UE Y in the runtime mesh, so apply the measured mesh motion about
	// that imported axis rather than assuming the capture's +X view axis is also the mesh axis.
	const FVector RollAxis = bPortalTunnelAuthored
		? FVector::ForwardVector : FVector::RightVector;
	const FQuat RollQ(RollAxis, FMath::DegreesToRadians(RollDeg));
	const float Scale = CVarPortalScale.GetValueOnGameThread();
	const FVector DesiredCenter(CVarPortalDist.GetValueOnGameThread(),
		CVarPortalOffsetY.GetValueOnGameThread(), CVarPortalOffsetZ.GetValueOnGameThread());
	const FRotator BaseRot = AcTeleportGatePortalPrivate::PortalTunnelBaseRotation(bPortalTunnelAuthored,
		CVarPortalPitch.GetValueOnGameThread(), CVarPortalYaw.GetValueOnGameThread(),
		CVarPortalRoll.GetValueOnGameThread());
	const FQuat BaseQ = BaseRot.Quaternion();
	const FQuat MeshQ = RollQ * BaseQ;
	const FRotator Rot = MeshQ.Rotator();
	if (TunnelComp != nullptr)
	{
		// The Setup's ring center is offset from its component origin (local X ~= 51 source units).
		// Rotating the component at a fixed location therefore makes the ring orbit the origin like a
		// hoop around a pole. Preserve the authored zero-roll placement, but counter-translate by the
		// rotated bounds origin so the ring spins about its own fixed center like an axle with spokes.
		// The authored passage bends away from its mouth, so its bounds center is not
		// the bore axis. Roll it about the authored origin; keep Classic's compensation.
		const FVector ScaledLocalCenter = bPortalTunnelAuthored ? FVector::ZeroVector
			: TunnelComp->GetStaticMesh()->GetBounds().Origin * Scale;
		const FVector FixedCenter = DesiredCenter + BaseQ.RotateVector(ScaledLocalCenter);
		const FVector CompensatedPivot = FixedCenter - MeshQ.RotateVector(ScaledLocalCenter);
		TunnelComp->SetRelativeLocation(CompensatedPivot);
		TunnelComp->SetRelativeRotation(Rot);
		TunnelComp->SetRelativeScale3D(FVector(Scale));
	}
	UpdatePortalTunnelLighting(*Rig, TunnelComp);
	UpdatePortalSky(*Rig, Now, CaptureSpinRad, BaseQ, DesiredCenter, Scale);
	// Classic alone uses the Boost-driven dissolve material; the existing composite owns both
	// renditions' visibility and exit timing.
	if (!bPortalTunnelAuthored && DissolveMID != nullptr)
	{
		DissolveMID->SetScalarParameterValue(TEXT("Boost"),
			CVarPortalParticleBoost.GetValueOnGameThread()
				* (1.0f + 0.45f * Collapse.Accent) * (1.0f - 0.85f * Collapse.Settle));
	}
	UpdatePortalDissolveParticles(DissolveComp, Alpha, Now);
	// Remastered's forceful trial carries the same screen-space stretch/recoil across the
	// rupture into the destination. No gameplay camera transform, FOV or authority is changed.
	// Outside the entry pulse, reset on ordinary holds, cancelled exits and Classic/logout every frame.
	// [0,1] keeps exp = -Warp*WarpStrength within [-1,0], which the material's in-bounds (no-clamp) remap
	// relies on; past that it would sample off the source and reintroduce a visible boundary.
	// The collapse depth is its own control: EjectionStrength scales recoil and tunnel squeeze, not
	// how far the frame collapses into rays. 1 reproduces retail's full collapse.
	const float WarpStrength = bRemasteredArrival
		? FMath::Clamp(CVarPortalCollapseStrength.GetValueOnGameThread(), 0.0f, 1.0f)
		: FMath::Clamp(CVarPortalWarpStrength.GetValueOnGameThread(), 0.0f, 1.0f);
	const AcTeleportGatePortalPrivate::FInboundExitVisual Ejection = AcTeleportGatePortalPrivate::EvaluateInboundExitVisual(
		bRemasteredArrival && bInboundExitPlaying, FPlatformTime::Seconds() - InboundExitStartSeconds, true,
		CVarPortalExitTimeScale.GetValueOnGameThread(), CVarPortalLandingGlareCurve.GetValueOnGameThread());
	const FLinearColor EjectionMotion = Ejection.Motion * EjectionStrength;
	const double VisualNow = FPlatformTime::Seconds();
	if (Alpha > 0.0f && PortalFirstVisibleSeconds == 0.0)
	{
		// Do not spend the entry pulse on asset setup / the initial hidden capture. Latch once,
		// even if entry is disabled, so later tuning or cancelled exits cannot restart it.
		PortalFirstVisibleSeconds = VisualNow;
	}
	const AcTeleportGatePortalPrivate::FPortalEntryVisual Entry = AcTeleportGatePortalPrivate::EvaluatePortalEntryVisual(
		bRemasteredArrival && bHolding && !bInboundExitPlaying && !bRevealing && !bDebugWarpActive && Alpha > 0.0f && EntryFade <= 0.0f,
		VisualNow - PortalFirstVisibleSeconds, AcTeleportGatePortalPrivate::GetPortalEntryStrength());
	const UAcLegacyViewDomain* Legacy = Subsystem->GetDomain<UAcLegacyViewDomain>();
	const bool bEmulatedReveal = Legacy && Legacy->IsSceneEmulationActive() && Warp > 0.0f && Alpha <= 0.0f;
	if (CompositeMID != nullptr)
	{
		// Original View presents its world as a Slate texture, above the UE post process.
		// Either direction of the Classic arc swaps textures at peak distortion on this surface.
		UTextureRenderTarget2D* Destination = bEmulatedReveal ? Legacy->GetEmulatedPortalDestination() : nullptr;
		CompositeMID->SetTextureParameterValue(TEXT("PortalTexture"), Destination ? Destination : PortalRT.Get());
		CompositeMID->SetScalarParameterValue(TEXT("Warp"), Entry.Warp > 0.0f ? Entry.Warp : Warp);
		CompositeMID->SetScalarParameterValue(TEXT("WarpStrength"), Entry.Warp > 0.0f ? 1.0f : WarpStrength);
		CompositeMID->SetScalarParameterValue(TEXT("Rupture"), Ejection.Rupture);
		// The shared material's bounded UV transform also carries entry's one-shot jolt.
		// Do not send Entry to WorldWarp: the world stays covered and unmodified on entry.
		CompositeMID->SetVectorParameterValue(TEXT("EjectionMotion"), EjectionMotion + Entry.Motion);
	}
	if (PostProcessComp != nullptr)
	{
		// Logout is the reverse source handoff: distort the still-visible world from 0->1, cut to the
		// portal at the client's peak, then let the portal unwarp 1->0. The capture neutralises WorldWarp
		// in its own view, so enabling it before the cut cannot double-warp the portal source.
		const bool bWarpLogoutWorld = bWorldExitHold && !bWorldExitPortalPhase &&
			(bClientWarpValid || NativeWorldExitEpoch);
		if (WarpStrength > 0.0f && (bRevealing || bInboundExitPlaying || bDebugWarpActive || bWarpLogoutWorld))
		{
			if (WarpMID != nullptr)
			{
				WarpMID->SetScalarParameterValue(TEXT("Warp"), Warp);
				WarpMID->SetScalarParameterValue(TEXT("WarpStrength"), WarpStrength);
				WarpMID->SetVectorParameterValue(TEXT("EjectionMotion"), EjectionMotion);
				// The world image only carries the resolving focus blur; camera motion and exposure
				// are applied to the real camera below. The envelope is zero outside a Remastered arrival.
				const float LandingStrength = FMath::Clamp(CVarPortalLandingStrength.GetValueOnGameThread(), 0.0f, 1.0f);
				WarpMID->SetVectorParameterValue(TEXT("Landing"), FLinearColor(0.0f, 0.0f, 0.0f,
					Ejection.Landing.A * LandingStrength
						* FMath::Clamp(CVarPortalLandingBlur.GetValueOnGameThread(), 0.0f, 1.0f)));
				if (bRemasteredArrival && bInboundExitPlaying && LandingStrength > 0.0f)
				{
					// Real camera landing: FOV punch, drop/roll stumble and exposure glare. One-frame
					// impulse, so nothing persists past the arrival or a cancelled exit. The roll
					// direction is picked once per arrival from the exit start timestamp (no per-frame
					// randomness, no new gate state) so successive portals do not always lurch the same way.
					const float RollSign = (static_cast<uint64>(InboundExitStartSeconds * 1000.0) & 1u) ? 1.0f : -1.0f;
					AcCameraArrival::SetImpulse(World,
						Ejection.Landing.B * LandingStrength * CVarPortalLandingFovDeg.GetValueOnGameThread(),
						Ejection.Landing.G * RollSign * LandingStrength * CVarPortalLandingRollDeg.GetValueOnGameThread(),
						Ejection.Landing.R * LandingStrength * CVarPortalLandingDropCm.GetValueOnGameThread(),
						Ejection.Landing.A * LandingStrength * CVarPortalLandingGlareEV.GetValueOnGameThread(),
						Ejection.Landing.A * LandingStrength * CVarPortalLandingGlareTint.GetValueOnGameThread());
				}
			}
			PostProcessComp->BlendWeight = 1.0f;
		}
		else
		{
			PostProcessComp->BlendWeight = 0.0f;
		}
	}
	bool bOpaqueCover = false;
	if (PortalWidget.IsValid())
	{
#if WITH_EDITOR
		// If the player ejects (Simulate), suppress the widget so the rig is visible in-world. GEditor
		// is null in a WITH_EDITOR binary run as -game / in commandlets, so guard before dereferencing.
		if (GEditor != nullptr && GEditor->bIsSimulatingInEditor)
		{
			PortalWidget->SetRenderOpacity(0.0f);
		}
		else
#endif
		{
			// Slate draws nothing at 0, so under the scene's picture a share nobody sees has the image ready for its cue.
			static constexpr float UnseenOpacity = 0.002f;
			PortalWidget->SetRenderOpacity(bEmulatedReveal ? 1.0f : bEntryFades ? FMath::Max(Alpha, UnseenOpacity) : Alpha);
			bOpaqueCover = bEmulatedReveal || Alpha >= 1.0f;
		}
	}
	// Periodically render the covered destination during loading; every exit
	// frame renders normally before the first exposed world pixel.
	const bool bCoveredPhase = bOpaqueCover && !bDestinationReady
		&& !bInboundExitPlaying && !bRevealing && !bWorldExitHold && !bDebugWarpActive
		&& CVarPortalRenderCoveredWorld.GetValueOnGameThread() == 0;
	const bool bSuspendWorld = ShouldSuspendCoveredWorld(bCoveredPhase, FPlatformTime::Seconds(),
		PipelineStateCache::NumActivePrecacheRequests());
	SetCoveredWorldRenderingSuspended(bSuspendWorld);
	bLastFrameRenderedWorld = !bSuspendWorld;
	// A frame generator would switch itself off and on around every periodic render; hold it off
	// until the world renders every frame again (the destination is ready, still under the cover).
	SetFrameGenerationSuspended(bCoveredPhase);
	if (CaptureComp)
	{
		// Deferred scene captures are serviced by the main view renderer, which is
		// skipped with bDisableWorldRendering. Explicit capture keeps motion live.
		const bool bExplicitCapture = PortalViewport.IsValid() && PortalViewport->bDisableWorldRendering;
		CaptureComp->bCaptureEveryFrame = !bExplicitCapture;
		if (bExplicitCapture) { CaptureComp->CaptureScene(); }
	}
}

float UAcTeleportGate::UpdatePortalCaptureView(USceneCaptureComponent2D* CaptureComp, double Now) const
{
	FQuat CaptureSpinQ = FQuat::Identity;
	float CaptureSpinRad = 0.0f;
	if (CaptureComp != nullptr)
	{
		// Live Remastered exposure trim (re-applied each tick so ac.Portal.RemasteredEV tunes under
		// DebugHold without a re-teleport). The rig owns AutoExposureBias; drive it here for the authored
		// funnel only and hold Classic (native DAT) at its original EV 0 baseline.
		CaptureComp->PostProcessSettings.AutoExposureBias =
			bPortalTunnelAuthored ? CVarPortalRemasteredEV.GetValueOnGameThread() : 0.0f;
		// Aspect-correct the capture (ADR 0012 P2 follow-up 2). ac.Portal.Fov (89.2) is the retail-matched
		// HORIZONTAL FOV at retail's 4:3, which implies a fixed VERTICAL FOV (~73 deg, = retail m11). Hold
		// that vertical FOV and re-derive the horizontal from the live RT aspect, so a 16:9+ viewport just
		// shows more to the sides instead of stretching the funnel off-proportion. UE's SceneCapture FOVAngle
		// is horizontal, so: Vfov = 2*atan(tan(Href/2)/refAspect); Hfov = 2*atan(tan(Vfov/2)*aspect).
		const float HFovRefRad = FMath::DegreesToRadians(CVarPortalFov.GetValueOnGameThread());
		const float VFovRad = 2.0f * FMath::Atan(FMath::Tan(HFovRefRad * 0.5f) / kPortalRefAspect);
		float Aspect = kPortalRefAspect;
		if (PortalRT != nullptr && PortalRT->SizeY > 0)
		{
			Aspect = float(PortalRT->SizeX) / float(PortalRT->SizeY);
		}
		const float HFovRad = 2.0f * FMath::Atan(FMath::Tan(VFovRad * 0.5f) * Aspect);
		CaptureComp->FOVAngle = FMath::RadiansToDegrees(HFovRad);
		// The camera is a rigid off-axis body spinning about the bore axis by a single angle. The spin
		// is non-uniform -- a base drift plus a large slow wander (summed incommensurate sinusoids)
		// that reverses it: the measured "water slide" (see the block comment above). ONE angle feeds
		// BOTH the eye-orbit position (fixed radius, in the capture's local Y/Z plane) and the roll
		// (about the +X view axis), which is why they stay rigidly locked as measured.
		const float T = float(Now);
		const float SpinDeg = CVarPortalOrbitRate.GetValueOnGameThread() * T
			+ CVarPortalWobbleA1.GetValueOnGameThread()
				* FMath::Sin(2.0f * PI * CVarPortalWobbleF1.GetValueOnGameThread() * T)
			+ CVarPortalWobbleA2.GetValueOnGameThread()
				* FMath::Sin(2.0f * PI * CVarPortalWobbleF2.GetValueOnGameThread() * T + 2.3f);
		CaptureSpinRad = FMath::DegreesToRadians(SpinDeg);
		CaptureSpinQ = FQuat(FVector::ForwardVector, CaptureSpinRad);
		const float R = CVarPortalOrbitRadius.GetValueOnGameThread();
		CaptureComp->SetRelativeLocation(FVector(0.0f, R * FMath::Cos(CaptureSpinRad),
			R * FMath::Sin(CaptureSpinRad)));
		CaptureComp->SetRelativeRotation(CaptureSpinQ);
	}
	return CaptureSpinRad;
}

void UAcTeleportGate::UpdatePortalTunnelLighting(const AAcPortalRig& Rig, UStaticMeshComponent* TunnelComp) const
{
	// Reproduces acclient's fixed-function shading: lambert = LightAmbient + LightIntensity*max(0,N.L).
	// Not normalised here -- the material does it, so a half-typed cvar can't silently scale the term.
	const FLinearColor PortalLightDir(CVarPortalLightDirX.GetValueOnGameThread(),
		CVarPortalLightDirY.GetValueOnGameThread(), CVarPortalLightDirZ.GetValueOnGameThread(), 0.0f);
	const float PortalLightIntensity = CVarPortalLightIntensity.GetValueOnGameThread();
	const float PortalLightAmbient = CVarPortalLightAmbient.GetValueOnGameThread();
	// Keep the runtime mesh's native DAT material bindings, but light them inside this otherwise-isolated
	// capture. Channel 2 pairs the tunnel with its key light, which cannot reach gameplay geometry on the
	// default channel, nor (by range) the dungeon receivers sharing channel 2. The native masters expose
	// EmissiveScale; the accepted presentation-tuned floor keeps the DAT texture readable while the key
	// light supplies N.L.
	if (TunnelComp != nullptr)
	{
		FLightingChannels PortalChannels;
		PortalChannels.bChannel0 = false;
		PortalChannels.bChannel1 = false;
		PortalChannels.bChannel2 = true;
		if (TunnelComp->LightingChannels.bChannel0 || TunnelComp->LightingChannels.bChannel1
			|| !TunnelComp->LightingChannels.bChannel2)
		{
			TunnelComp->LightingChannels = PortalChannels;
			TunnelComp->MarkRenderStateDirty();
		}
		for (int32 MaterialIndex = 0; MaterialIndex < TunnelComp->GetNumMaterials(); ++MaterialIndex)
		{
			if (UMaterialInstanceDynamic* NativeMID = Cast<UMaterialInstanceDynamic>(TunnelComp->GetMaterial(MaterialIndex)))
			{
				NativeMID->SetScalarParameterValue(TEXT("EmissiveScale"), PortalLightAmbient);
			}
		}
		Rig.AimKeyLight(TunnelComp->Bounds.Origin, FVector(PortalLightDir.R, PortalLightDir.G, PortalLightDir.B),
			PortalLightIntensity);
	}
	// The authored tunnel and sky are emissive/unlit; Classic needs its channel-2 key. The key goes out
	// rather than the capture's DirectLighting show flag, which a Shipping build fixes on (#7468).
	if (Rig.KeyLight)
	{
		Rig.KeyLight->SetVisibility(!bPortalTunnelAuthored);
	}
}

void UAcTeleportGate::UpdatePortalSky(const AAcPortalRig& Rig, double Now, float CaptureSpinRad,
	const FQuat& BaseQ, const FVector& DesiredCenter, float Scale) const
{
	// The exterior formation is painted on the backdrop sphere: the sky material ray-marches one
	// virtual volume along each view ray and returns black where the ray misses. Because the backdrop
	// is the farthest opaque surface, the masked outer shell occludes it wherever the wall is solid and
	// the translucent inner membrane blends over it, with no translucent sort order to get wrong.
	if (bPortalTunnelAuthored && DissolveMID != nullptr && Rig.Backdrop != nullptr)
	{
		UMaterialInstanceDynamic* SkyMID = DissolveMID;
		SkyMID->SetScalarParameterValue(TEXT("CloudOpacity"),
			FMath::Clamp(CVarPortalCloudOpacity.GetValueOnGameThread(), 0.0f, 1.0f));
		SkyMID->SetScalarParameterValue(TEXT("CloudBrightness"),
			FMath::Max(0.0f, CVarPortalCloudBrightness.GetValueOnGameThread()));
		// The exterior follows only part of the capture roll. Unlike the wall it does not inherit the
		// tunnel's animated roll or curved centreline, but it is not pinned to the view either: the
		// remaining fraction turns the sky against the conduit, so the traveller reads as tumbling.
		const float SkySpinRad = CaptureSpinRad
			* FMath::Clamp(CVarPortalSkyRollFollow.GetValueOnGameThread(), 0.0f, 1.0f);
		SkyMID->SetScalarParameterValue(TEXT("CloudViewSpin"), SkySpinRad);
		const float BaseSpeedMps = FMath::Max(0.0f, CVarPortalCloudSpeed.GetValueOnGameThread());
		const FQuat SkyQ = FQuat(FVector::ForwardVector, SkySpinRad) * BaseQ;
		const FTransform SkyFrame(SkyQ, DesiredCenter, FVector(Scale));
		const FTransform RigToWorld = Rig.GetActorTransform();
		for (const FSkyStructure& Structure : kSkyStructures)
		{
			// One approach per cycle: enter far, travel toward the eye, fade before the wrap. The fade
			// hides the re-entry, so a long hold never shows a structure snapping back into the distance.
			const float SpeedMps = BaseSpeedMps * Structure.SpeedScale;
			const float Cycle = SpeedMps > KINDA_SMALL_NUMBER
				? FMath::Fmod(float(Now) * SpeedMps / Structure.TravelM + Structure.Phase01, 1.0f)
				: 0.5f;
			const float AlongM = Structure.FarM - Structure.TravelM * Cycle;
			const float Visibility = FMath::Clamp(Cycle / 0.18f, 0.0f, 1.0f)
				* FMath::Clamp((1.0f - Cycle) / 0.18f, 0.0f, 1.0f);
			// Keep both structures out of the vanishing point: each intrudes from one side, above or
			// below the axis, so they read as surrounding geography rather than a target.
			const float Wobble = float(Now) * 0.11f + Structure.Phase01 * 6.2f;
			const float HorizontalM = Structure.HorizontalM + 0.75f * FMath::Sin(Wobble * 0.73f + 1.7f);
			const float VerticalM = Structure.VerticalM + 0.45f * FMath::Sin(Wobble * 0.47f + 0.8f);
			// Authored -Y is the mouth's forward tangent; the structures sit in its X/Z cross-section.
			const FVector MeshLocalCm(100.0f * HorizontalM, -100.0f * AlongM, 100.0f * VerticalM);
			const FVector WorldCenter = RigToWorld.TransformPosition(SkyFrame.TransformPosition(MeshLocalCm));
			// Radius follows the same authored-metre -> rig scale as the tunnel, so each structure keeps
			// its proportion to the bore instead of the unscaled instance size the volume prototype used.
			SkyMID->SetVectorParameterValue(Structure.CenterParam,
				FLinearColor(float(WorldCenter.X), float(WorldCenter.Y), float(WorldCenter.Z), 0.0f));
			SkyMID->SetScalarParameterValue(Structure.RadiusParam, 100.0f * Structure.RadiusM * Scale);
			SkyMID->SetScalarParameterValue(Structure.VisibilityParam, Visibility);
		}
	}
}

void UAcTeleportGate::UpdatePortalDissolveParticles(UInstancedStaticMeshComponent* DissolveComp, float Alpha,
	double Now) const
{
	if (!bPortalTunnelAuthored && DissolveComp != nullptr
		&& DissolveBaseLocations.Num() == kDissolveParticleCount)
	{
		const float ParticleDist = CVarPortalParticleDist.GetValueOnGameThread();
		const float Spread = CVarPortalParticleSpread.GetValueOnGameThread();
		const float BaseScale = CVarPortalParticleScale.GetValueOnGameThread();
		const float SpinTime = float(Now) * CVarPortalParticleSpeed.GetValueOnGameThread();
		for (int32 Index = 0; Index < kDissolveParticleCount; ++Index)
		{
			const FVector& Scatter = DissolveScatterOffsets[Index];
			const float Angle = DissolvePhases[Index] + SpinTime;
			float SinAngle, CosAngle;
			FMath::SinCos(&SinAngle, &CosAngle, Angle);
			const FVector Motion(Scatter.X * Spread, CosAngle * Scatter.Y * Spread,
				(SinAngle * Scatter.Y + Scatter.Z) * Spread);
			const FVector Position = DissolveBaseLocations[Index]
				+ FVector(ParticleDist, 0.0f, 0.0f) + Motion * Alpha;
			const float Pulse = 0.82f + 0.18f * FMath::Sin(Angle * 1.7f);
			const float ParticleScale = BaseScale * DissolveScales[Index] * Pulse;
			const bool bLast = Index == kDissolveParticleCount - 1;
			const FRotator ShardRotation(FMath::RadiansToDegrees(Angle * 0.7f),
				FMath::RadiansToDegrees(Angle), FMath::RadiansToDegrees(DissolvePhases[Index] * 0.5f));
			DissolveComp->UpdateInstanceTransform(Index,
				FTransform(ShardRotation, Position,
					FVector(ParticleScale * 0.45f, ParticleScale * 0.45f, ParticleScale * 2.2f)),
				/*bWorldSpace*/ false, /*bMarkRenderStateDirty*/ bLast, /*bTeleport*/ true);
		}
	}
}

bool UAcTeleportGate::AdvancePortalVisual(UWorld* World)
{
	if (!bHolding)
	{
		return false;
	}
	if (bPortalActive || (bPortalReplacementPending && !bRevealing && !bReadySent))
	{
		bPortalActive = EnsurePortalSpawned(World);
		bPortalReplacementPending = !bPortalActive;
		if (!bPortalActive)
		{
			// A missing replacement uses the normal black-fade release. It has no collapse to finish.
			bInboundExitPlaying = false;
		}
	}
	const double Now = FPlatformTime::Seconds();
	if (bWorldExitHold)
	{
		return AdvanceWorldExitVisual(World, Now);
	}
	const float RevealSeconds = FMath::Max(0.05f, CVarPortalRevealSeconds.GetValueOnGameThread());
	if (bPortalActive)
	{
		float Alpha;
		float Warp = 0.0f;
		if (bInboundExitPlaying)
		{
			const AcTeleportGatePortalPrivate::FInboundExitVisual Exit = AcTeleportGatePortalPrivate::EvaluateInboundExitVisual(
				true, Now - InboundExitStartSeconds, bPortalTunnelAuthored,
				CVarPortalExitTimeScale.GetValueOnGameThread());
			Warp = Exit.Warp;
			Alpha = Exit.Alpha;
		}
		else if (bRevealing && bSawClientWarp)
		{
			// The client's arc just ENDED (it drove this reveal, and its warp fell away). The despawn below
			// fires this same tick -- but UpdatePortal still runs first, so fall through to the timed ramp
			// here and it would render one frame from a model that never applied: at a small elapsed T (a
			// hitch, or a reveal that started late) the timed branch picks Alpha=1 and flashes an opaque
			// portal back OVER the revealed world for a frame. The arc ends AT the undistorted end of the
			// world reveal, so this is what it converged to.
			Warp  = 0.0f;
			Alpha = 0.0f;
		}
		else if (bRevealing)
		{
			// FALLBACK ONLY -- an older bridge that never sets AC_TP_CLIENT_WARP. Structurally late (see
			// above): it starts the whole arc at CM_OFF. Kept because it degrades rather than hangs, which
			// is the same contract AC_TP_CLIENT_EXITED made; it is not the intended path and its cvars are
			// not worth tuning.
			// Exit = the radial distortion (extreme-FOV emulation), in TWO phases that share one Warp ramp:
			//   [0, CollapseAt)  COLLAPSE:   the portal composite warps 0 -> 1. Portal space inverts and
			//                                collapses to a singularity. Alpha=1, so it still covers the world.
			//   [CollapseAt, 1]  UNCOLLAPSE: the loaded world warps 1 -> 0, opening back out from that same
			//                                singularity to normal. Alpha=0.
			// The swap is a HARD CUT at CollapseAt, not a fade: a crossfade smears the two together and
			// hides the distortion, which is the transition.
			// Honest about what the cut does and does not hide: at Warp=1 (exp=-1) every pixel samples the
			// source's RECT EDGE along its own direction, so each side becomes its own edge ring smeared
			// radially. That is a matched STRUCTURE (rays converging on the centre), not a single point, and
			// the two rings are different images -- so the cut is masked by the extreme distortion, not made
			// literally invisible by it. It degrades with WarpStrength: below ~1 the sides stay recognisable
			// and the cut becomes plainly visible. If a lower WarpStrength is ever wanted for the peak, the
			// cut needs a short crossfade back, or Warp must be driven to 1 at CollapseAt independently.
			// Warp must START at 0 -- ramping 0->1 is what makes the collapse read as motion. (Starting at 1
			// snapped portal space to full distortion in a single frame: a sudden jump, no collapse at all.)
			// (No UE FOV change: the screen-space distortion carries the extreme angle without the 170 deg cap.)
			const float T = FMath::Clamp(float((Now - RevealStartSeconds) / RevealSeconds), 0.0f, 1.0f);
			const float CollapseAt = FMath::Clamp(CVarPortalRevealCollapseAt.GetValueOnGameThread(), 0.05f, 0.95f);
			if (T < CollapseAt)
			{
				Warp  = FMath::SmoothStep(0.0f, CollapseAt, T);   // 0 -> 1: portal space collapses
				Alpha = 1.0f;
			}
			else
			{
				Warp  = 1.0f - FMath::SmoothStep(CollapseAt, 1.0f, T); // 1 -> 0: the world uncollapses
				Alpha = 0.0f;                                          // hard cut, hidden at the singularity
			}
		}
		else
		{
			// Enter: SNAP the portal on -- no crossfade. The instant hit is the "yanked into portal space"
			// feel; UpdatePortal adds Remastered's bounded entry snatch over the already-moving tunnel.
			// Entering from the character's scene, Classic comes up softly over that scene's last frame instead.
			Alpha = AdvanceEntryFade(World ? World->GetDeltaSeconds() : 0.0f);
		}
		UpdatePortal(World, Alpha, Warp);
		const AcTeleportGatePortalPrivate::FInboundExitVisual InboundExit = AcTeleportGatePortalPrivate::EvaluateInboundExitVisual(
			bInboundExitPlaying, Now - InboundExitStartSeconds, bPortalTunnelAuthored,
			CVarPortalExitTimeScale.GetValueOnGameThread());
		if (bInboundExitPlaying && InboundExit.bComplete)
		{
			// The constant cosmetic beat is complete. Remove the transition, then let TickDomain publish
			// ue_ready so the bridge restores native control only after the world is fully visible.
			DespawnPortal();
			bInboundExitPlaying = false;
			bVisualCompleteAwaitingRelease = true;
			UE_LOG(LogAcTeleport, Log,
				TEXT("[teleport] fixed inbound cosmetic exit complete; awaiting control release"));
		}

		// Per-frame phase readout (ac.Portal.DebugHud). Stamped with the SAME GetTickCount clock as the
		// bridge's portal_trace.log and our UE_HOLD/UE_REVEAL lines, so a frozen frame of this HUD can be
		// diffed straight against CM_OFF/ACK without correlating two logs after the fact.
		if (GEngine != nullptr && CVarPortalDebugHud.GetValueOnGameThread() != 0)
		{
			const float ElapsedMs = bInboundExitPlaying
				? float((Now - InboundExitStartSeconds) * 1000.0)
				: (bRevealing ? float((Now - RevealStartSeconds) * 1000.0) : 0.0f);
			// Phase is named off what is actually on screen, which is what Alpha says: it is the cut. Neither
			// Alpha NOR bRevealing distinguishes these alone -- a collapse now runs before the cut (Alpha=1,
			// warp rising), and on the fallback path bRevealing is true THROUGH its collapse half, so keying
			// on it printed "UNCOLLAPSE ... alpha=1" over a collapsing portal. Alpha=1 means portal space is
			// still covering the world; warp>0 there means it is collapsing.
			const TCHAR* Phase = bWorldExitHold
				? (bWorldExitPortalPhase ? TEXT("LOGOUT PORTAL (1->0)") : TEXT("LOGOUT WORLD (0->1)"))
				: (Alpha <= 0.0f)  ? TEXT("UNCOLLAPSE (world 1->0)")
				: (Warp > 0.001f)  ? TEXT("COLLAPSE (portal 0->1)")
				:                    TEXT("HOLD (portal space)");
			GEngine->AddOnScreenDebugMessage(
				// Keyed + a lifetime just over one frame: the key makes each tick REPLACE the line rather
				// than stack, and the short lifetime clears it on its own once the transition stops ticking.
				/*Key=*/0xAC12, /*TimeToDisplay=*/0.12f, FColor::Yellow,
				FString::Printf(TEXT("[portal] %s  src=%s  warp=%.3f alpha=%.0f  +%.0fms  tick=%lu"),
					Phase, bInboundExitPlaying ? TEXT("fixed-inbound")
						: (bClientWarpValid ? TEXT("CLIENT") : TEXT("timed-fallback")),
					Warp, Alpha, ElapsedMs, AcTeleportGatePrivate::AcTraceTick()));
		}
	}
	else if (!bRevealing && !bVisualCompleteAwaitingRelease)
	{
		StartHoldFade(World);
	}

	// Stale/fail-safe reveal paths retain their prior completion rules. The normal fixed inbound path exits
	// above by setting bVisualCompleteAwaitingRelease and does not enter bRevealing.
	const bool bClientArcDone = bSawClientWarp && !bClientWarpValid;
	const bool bTimedDone = !bSawClientWarp
		&& (Now - RevealStartSeconds) >= RevealSeconds;
	const bool bBackstop = (Now - RevealStartSeconds) >= kRevealMaxSeconds;
	if (bRevealing && (bClientArcDone || bTimedDone || bBackstop))
	{
		DespawnPortal();
		bHolding = false;
		bRevealing = false;
		bSawClientWarp = false;
		bInboundExitRequested = false;
		bDestinationReady = false;
		bWorldEntryHold = false;
		bWorldExitHold = false;
		bInboundExitPlaying = false;
		bVisualCompleteAwaitingRelease = false;
		InboundExitStartSeconds = 0.0;
		UE_LOG(LogAcTeleport, Log, TEXT("[teleport] reveal complete tick=%lu (clientArc=%d timed=%d backstop=%d)"),
			AcTeleportGatePrivate::AcTraceTick(), bClientArcDone ? 1 : 0, bTimedDone ? 1 : 0, bBackstop ? 1 : 0);
		return true;
	}
	return false;
}

void UAcTeleportGate::DespawnPortal()
{
	ReleasePortalVisual();
	bPortalReplacementPending = false;
	PortalFirstVisibleSeconds = 0.0;
}

void UAcTeleportGate::ReleasePortalVisual()
{
	SetCoveredWorldRenderingSuspended(false);
	SetFrameGenerationSuspended(false);
	bDebugWarpActive = false;
	// A queued landing pulse belongs to the released visual.
	AcCameraArrival::Clear(Subsystem ? Subsystem->GetWorld() : nullptr);
	if (PortalRig.IsValid())
	{
		PortalRig->WorldWarp->BlendWeight = 0.0f;
	}
	if (PortalWidget.IsValid() && PortalViewport.IsValid())
	{
		PortalViewport->RemoveViewportWidgetContent(PortalWidget.ToSharedRef());
	}
	if (PortalBrush.IsValid())
	{
		PortalBrush->SetResourceObject(nullptr);
	}
	PortalWidget.Reset();
	PortalBrush.Reset();
	PortalViewport = nullptr;
	if (AAcPortalRig* Rig = PortalRig.Get())
	{
		Rig->Destroy();
	}
	PortalRig = nullptr;
	bPortalTunnelAuthored = false;
	PortalRT = nullptr;
	CompositeMID = nullptr;
	WarpMID = nullptr;
	DissolveMID = nullptr;
	DissolveBaseLocations.Reset();
	DissolveScatterOffsets.Reset();
	DissolvePhases.Reset();
	DissolveScales.Reset();
	bPortalActive = false;
}
