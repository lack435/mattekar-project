#include "AcPortalRig.h"

#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/PostProcessComponent.h"
#include "Components/PointLightComponent.h"

// The component hierarchy + all the STATIC capture config live here as an archetype. Everything that
// depends on loaded assets, the viewport size, or a per-transition MID is deferred to the gate
// (UAcTeleportGate::EnsurePortalSpawned): meshes, materials, TextureTarget, dissolve instances, the
// show-only list (its weak-ptr remap on instancing is avoided by adding at runtime), and the warp
// blendable.
AAcPortalRig::AAcPortalRig()
{
	PrimaryActorTick.bCanEverTick = false;
	SetActorEnableCollision(false);
	// The rig is a camera-independent render island. Keep its small local coordinates stable when the
	// gameplay world rebases during the same teleport instead of translating it by the absolute AC-world
	// delta and feeding a multi-kilometre transform into the SceneCapture renderer.
	bIgnoresOriginShifting = true;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("PortalRoot"));
	SetRootComponent(Root);
	Root->SetMobility(EComponentMobility::Movable);

	const auto InitPrim = [Root](UPrimitiveComponent* C)
	{
		C->SetupAttachment(Root);
		C->SetMobility(EComponentMobility::Movable);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCastShadow(false);
		// Portal-only geometry is visible exclusively to the show-only SceneCapture. Registering
		// it with distance fields adds no visual value and makes malformed/stale imported bounds reach the
		// global distance-field matrix path.
		C->SetAffectDistanceFieldLighting(false);
		C->SetAffectDynamicIndirectLighting(false);
		C->SetVisibleInRayTracing(false);
	};

	Backdrop = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PortalBlackBackdrop"));
	InitPrim(Backdrop);
	Backdrop->SetRelativeScale3D(FVector(100.0f)); // 50 cm base radius -> 50 m behind the effect

	Tunnel = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PortalTunnel"));
	InitPrim(Tunnel);
	Tunnel->LightingChannels.bChannel0 = false;
	Tunnel->LightingChannels.bChannel1 = false;
	Tunnel->LightingChannels.bChannel2 = true;
	Tunnel2 = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PortalTunnel2"));
	InitPrim(Tunnel2);

	Dissolve = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("PortalPlayerDissolve"));
	InitPrim(Dissolve);

	Capture = CreateDefaultSubobject<USceneCaptureComponent2D>(TEXT("PortalCapture"));
	Capture->SetupAttachment(Root);
	Capture->SetMobility(EComponentMobility::Movable);
	Capture->bCaptureEveryFrame = true;   // keep mesh/camera motion live through the exit
	Capture->bCaptureOnMovement = false;
	Capture->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
	// Retail's projection uses a 0.1-unit near plane. At the 2.1 cm/unit reproduction scale that is
	// 0.21 cm; UE's normal ~10 cm near plane clips away the close arch that fills most of the frame.
	Capture->bOverride_CustomNearClippingPlane = true;
	Capture->CustomNearClippingPlane = 0.21f;
	Capture->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
	Capture->bAlwaysPersistRenderingState = true; // keep render state alive for every-frame capture
	Capture->ShowFlags.SetAtmosphere(false);
	Capture->ShowFlags.SetFog(false);
	Capture->ShowFlags.SetVolumetricFog(false);
	Capture->ShowFlags.SetCloud(false);
	Capture->ShowFlags.SetSkyLighting(false);
	// This isolated render island has no shadow casters or indirect/reflection lighting. Do not
	// spend the loading frame's GPU budget on world lighting features for a second camera.
	Capture->ShowFlags.SetDynamicShadows(false);
	Capture->ShowFlags.SetGlobalIllumination(false);
	Capture->ShowFlags.SetLumenGlobalIllumination(false);
	Capture->ShowFlags.SetLumenReflections(false);
	Capture->ShowFlags.SetAmbientOcclusion(false);
	Capture->ShowFlags.SetDistanceFieldAO(false);
	Capture->ShowFlags.SetReflectionEnvironment(false);
	Capture->ShowFlags.SetScreenSpaceReflections(false);
	// The portal capture must ignore post-process MATERIALS. The exit keeps this capture LIVE (the tunnel
	// geometry collapses in 3D), and AAcPortalRig::WorldWarp is an UNBOUND blendable -- without this it
	// would also run inside the capture and double-warp the portal on top of the world. Blendables off;
	// the tonemapper still runs, so SCS_FinalColorLDR output is unchanged.
	Capture->ShowFlags.SetPostProcessMaterial(false);
	// Clamp auto-exposure to unity so the native DAT surfaces stay stable against the black
	// background. This reproduces the capture's ORIGINAL post-process EXACTLY -- histogram
	// auto-exposure with the adaptation target pinned to 1.0, physical-camera exposure applied,
	// EV 0 bias, default vignette -- while now OWNING every exposure/grade field that
	// UAcLightingController's unbound ExposureGradeVolume sets, so that world grade (an unbound
	// volume, ~-5.6 EV manual, physical-camera exposure OFF, vignette 0) cannot leak into this
	// SceneCapture's SCS_FinalColorLDR view. A capture's own PostProcessSettings override world
	// volumes for its view exactly as a camera's do. Method/bias/physical are the engine defaults the
	// capture used before the volume existed; EV 0 here is the Classic (native DAT) baseline, so
	// Classic renders exactly as it originally did. (These are the values the volume would otherwise
	// force: keep them the ORIGINAL defaults here -- manual EV 0 or physical-off both shift the
	// funnel's brightness and blow out the classic/restored renditions.) The gate re-owns two of these
	// fields per rendition on the authored (Remastered) path only: physical-camera exposure OFF and a
	// tunable AutoExposureBias trim (ac.Portal.RemasteredEV, default +1.2 EV) -- see
	// UAcTeleportGate::EnsurePortalSpawned / UpdatePortal. The tone curve is disabled just below, so
	// the volume's film-curve fields are inert.
	Capture->PostProcessSettings.bOverride_AutoExposureMethod = true;
	Capture->PostProcessSettings.AutoExposureMethod = AEM_Histogram;
	Capture->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	Capture->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = true;
	Capture->PostProcessSettings.bOverride_AutoExposureBias = true;
	Capture->PostProcessSettings.AutoExposureBias = 0.0f;
	Capture->PostProcessSettings.bOverride_AutoExposureMinBrightness = true;
	Capture->PostProcessSettings.AutoExposureMinBrightness = 1.0f;
	Capture->PostProcessSettings.bOverride_AutoExposureMaxBrightness = true;
	Capture->PostProcessSettings.AutoExposureMaxBrightness = 1.0f;
	Capture->PostProcessSettings.bOverride_VignetteIntensity = true;
	Capture->PostProcessSettings.VignetteIntensity = 0.4f;
	// The volume also owns bloom: day-to-night intensity and a thresholded night bloom (#2970).
	// Pin the engine's physically based defaults so the funnel never changes with the world's
	// time of day.
	Capture->PostProcessSettings.bOverride_BloomIntensity = true;
	Capture->PostProcessSettings.BloomIntensity = 0.675f;
	Capture->PostProcessSettings.bOverride_BloomThreshold = true;
	Capture->PostProcessSettings.BloomThreshold = -1.0f;
	// Disable the filmic tone curve for this capture only. The accepted native DAT surfaces are already
	// sRGB; bypassing ACES gamut compression preserves their blue/purple chroma in the 8-bit PortalRT.
	Capture->PostProcessSettings.bOverride_ToneCurveAmount = true;
	Capture->PostProcessSettings.ToneCurveAmount = 0.0f;

	// A directional light has no range: on channel 2 it lit every dungeon prop and occupant in the
	// main view while a transition was on screen (#4221). A distant point light gives the tunnel
	// the same parallel N.L and cannot reach the world 5 km below.
	KeyLight = CreateDefaultSubobject<UPointLightComponent>(TEXT("PortalKeyLight"));
	KeyLight->SetupAttachment(Root);
	KeyLight->SetMobility(EComponentMobility::Movable);
	KeyLight->SetCastShadows(false);
	KeyLight->bUseInverseSquaredFalloff = true;
	KeyLight->IntensityUnits = ELightUnits::Candelas;
	KeyLight->AttenuationRadius = KeyLightRangeCm;
	KeyLight->VolumetricScatteringIntensity = 0.0f;
	// The directional default's 0.5357 deg disc, seen from the key light's distance.
	KeyLight->SourceRadius = static_cast<float>(KeyLightDistanceCm * FMath::Tan(FMath::DegreesToRadians(0.5357 * 0.5)));
	KeyLight->LightingChannels.bChannel0 = false;
	KeyLight->LightingChannels.bChannel1 = false;
	KeyLight->LightingChannels.bChannel2 = true;

	// World half of the reveal warp. Weight-zero until reveal. Self-feed (this unbound blendable running
	// INSIDE the portal capture and warping PortalRT into itself) is prevented by the capture's
	// ShowFlags.SetPostProcessMaterial(false) above -- NOT by freezing the capture, which the exit used to
	// do and no longer can: the collapse is a live geometry animation.
	WorldWarp = CreateDefaultSubobject<UPostProcessComponent>(TEXT("PortalWorldWarp"));
	WorldWarp->SetupAttachment(Root);
	WorldWarp->SetMobility(EComponentMobility::Movable);
	WorldWarp->bUnbound = true;
	WorldWarp->Priority = 1000.0f;
	WorldWarp->BlendWeight = 0.0f;
}

void AAcPortalRig::AimKeyLight(const FVector& Center, const FVector& TowardLight, float Lux) const
{
	if (!KeyLight) { return; }
	const FVector Toward = TowardLight.GetSafeNormal();
	KeyLight->SetWorldLocation(Center + (Toward.IsNearlyZero() ? FVector::UpVector : Toward) * KeyLightDistanceCm);
	// Candelas over the distance squared (in metres) give lux; divide out the inverse-square
	// window at the tunnel so its centre takes exactly Lux.
	const double DistanceM = KeyLightDistanceCm / 100.0;
	const double Window = FMath::Square(1.0 - FMath::Square(FMath::Square(KeyLightDistanceCm / KeyLightRangeCm)));
	KeyLight->SetIntensity(static_cast<float>(FMath::Max(0.0f, Lux) * DistanceM * DistanceM / Window));
}
