#include "AcCameraDomain.h"
#include "AcCameraCVars.h"
#include "AcDepthOfField.h"
#include "AcSceneExposure.h"
#include "MattekarPlayerSettings.h"

#include "AcBridgeInput.h"
#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeSettings.h"
#include "AcBridgeSubsystem.h"
#include "AcCinematicCameraDomain.h"
#include "AcFrameContext.h"
#include "AcGroundWindow.h"
#include "AcLegacyViewDomain.h"
#include "AcLightingController.h"
#include "AcLobbyDomain.h"
#include "AcNativeOriginalViewFrame.h"
#include "AcObjectMirror.h"
#include "AcOriginalViewCamera.h"
#include "AcWallMountClearanceComponent.h"
#include "AcEffectsDomain.h"
#include "MattekarModernBehaviours.h"
#include "Util/AcFrameMath.h"
#include "Util/AcMeshCollision.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "CoreGlobals.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/SkeletalMeshActor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInterface.h"
#include "MaterialShared.h"
#include "Scalability.h"
#include "UnrealClient.h"

namespace
{
	// Queued by the teleport gate for one frame, one entry per owning world so simultaneous PIE
	// worlds cannot overwrite or consume each other's pulse. The world pointer is only ever compared,
	// never dereferenced, and each entry is removed on that world's camera tick, so a stale pointer
	// cannot outlive the frame it was queued for.
	struct FQueuedImpulse
	{
		const UWorld* World = nullptr;
		AcCameraArrival::FImpulse Impulse;
	};
	TArray<FQueuedImpulse, TInlineAllocator<2>> GQueuedImpulses;
	// The impulse consumed at the start of the current camera tick, applied by UpdateCamera. Reset
	// every tick, including ticks that return early, so nothing waits across a skipped update.
	AcCameraArrival::FImpulse GFrameImpulse;
	// Portal-space violet, expressed as a bright scene-colour multiplier so the tinted glare
	// still reads as light rather than a dark filter.
	const FLinearColor kArrivalTint(0.80f, 0.58f, 1.0f, 1.0f);
}

// The shot overrides' "use live input" values, shared with ac.CameraResetOverrides.
static constexpr float GAcCameraPitchOverrideOff = -1000.0f;
static constexpr float GAcCameraArmOverrideOff = -1.0f;
static constexpr float GAcCameraYawOverrideOff = -1000.0f;

static bool IsPassablePlacement(const FHitResult& Hit)
{
	const UPrimitiveComponent* Component = Hit.GetComponent();
	return Component && Component->ComponentHasTag(AcUtil::PassablePlacementTag);
}

namespace
{
	// -5.6 is the Lumen remaster day anchor (ADR 0041; matched by UAcBridgeSettings, which owns
	// it). Raster diagnostic: -4 by console.
	TAutoConsoleVariable<float> CVarCameraExposureEV(TEXT("ac.ExposureEV"), -5.6f,
		TEXT("Manual exposure EV bias for the follow camera (no eye adaptation). Higher = brighter."));
	TAutoConsoleVariable<float> CVarCameraBloomIntensity(TEXT("ac.BloomIntensity"), 0.675f,
		TEXT("Standard bloom intensity under Mattekar's fixed exposure and filmic tone curve."));
	TAutoConsoleVariable<float> CVarCameraFOV(TEXT("ac.CameraFOV"), 105.0f,
		TEXT("Horizontal field of view for the adaptive third-person camera."));
	TAutoConsoleVariable<float> CVarCameraPitchOverride(TEXT("ac.CameraPitchOverride"), GAcCameraPitchOverrideOff,
		TEXT("Override follow-camera pitch in degrees; values outside [-80,25] use live input."));
	TAutoConsoleVariable<float> CVarCameraArmOverrideCm(TEXT("ac.CameraArmOverrideCm"), GAcCameraArmOverrideOff,
		TEXT("Override follow-camera arm length in cm; values outside [120,1200] use live input."));
	TAutoConsoleVariable<float> CVarCameraYawOverride(TEXT("ac.CameraYawOverride"), GAcCameraYawOverrideOff,
		TEXT("Hold the follow camera at this yaw in degrees from behind the character, turning with it (90 from its "
			"left, -90 from its right, 180 from the front), without moving it; values outside [-180,180] use live input."));
	TAutoConsoleVariable<int32> CVarCameraCollisionDebug(TEXT("ac.CameraCollisionDebug"), 0,
		TEXT("Log accepted and ignored third-person camera collision hits (0=off, 1=on)."));
	// The near plane (10 cm) at the 105 deg FOV reaches ~18 cm to its corners, so the sphere must
	// be wider than that or a wall beside the camera still cuts into view.
	TAutoConsoleVariable<float> CVarCameraCollisionRadiusCm(TEXT("ac.CameraCollisionRadiusCm"), 25.0f,
		TEXT("Radius in cm of the sphere the third-person camera keeps clear of walls (0=ray only)."));
	TAutoConsoleVariable<float> CVarCameraPivotHeadScale(TEXT("ac.CameraPivotHeadScale"), 1.1f,
		TEXT("Follow-camera pivot height as a multiple of the reference-pose head (top bone) height."));
	TAutoConsoleVariable<int32> CVarCameraShoulder(TEXT("ac.CameraShoulder"), -2,
		TEXT("Override shoulder view: -2=input/V cycle, -1=left, 0=center, 1=right."));
	TAutoConsoleVariable<float> CVarCameraFadeStartCm(TEXT("ac.CameraFadeStartCm"), 220.0f,
		TEXT("Character fade begins when the resolved camera is this many cm from its pivot."));
	TAutoConsoleVariable<float> CVarCameraFadeEndCm(TEXT("ac.CameraFadeEndCm"), 140.0f,
		TEXT("Character reaches maximum fade when the resolved camera is this many cm from its pivot."));
	TAutoConsoleVariable<float> CVarCameraFadeMax(TEXT("ac.CameraFadeMax"), 0.9f,
		TEXT("Close-camera character dissolve at the fade end (0=opaque, 1=invisible); a camera inside 100 cm still hides it fully by 50 cm."));

	TAutoConsoleVariable<float> CVarCameraMapArmCm(TEXT("ac.CameraMapArmCm"), 45000.0f,
		TEXT("#3713: map mode's camera distance from the character, along its tilt (retail's 450 m)."));

	constexpr float CamYawOffsetDeg = -90.0f;
	// #3713: retail's map mode looks down along (0, 0.5, -1.8); its in-head camera sits 0.18 m ahead of the pivot.
	constexpr float MapPitchDeg = -74.5f;
	constexpr float FirstPersonArmCm = -18.0f;
	// A free camera this near the pivot is still inside the character's head.
	constexpr float InsideHeadCm = 35.0f;
	constexpr float FallbackHumanEyeHeightCm = 155.0f;
	constexpr float MinEyeHeightCm = 85.0f;
	constexpr float MaxEyeHeightCm = 310.0f;
	constexpr float CollisionSkinCm = 15.0f;

	// Picking and gamepad sight share the trace channel but keep their own occlusion rules.
	bool IsCameraOccluder(const FHitResult& Hit)
	{
		return !IsPassablePlacement(Hit) && AcUtil::IsOpaqueCameraBlocker(Hit);
	}

	// ac.CameraCollisionDebug names the mesh asset a hit lands on: component names alone are generated.
	FString DescribeCameraHitMesh(const FHitResult& Hit)
	{
		const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Hit.GetComponent());
		return Mesh && Mesh->GetStaticMesh() ? Mesh->GetStaticMesh()->GetPathName() : FString(TEXT("-"));
	}
}

/** Hand the follow camera back to the player: every shot override returns to live input. */
static void AcResetCameraOverrides()
{
	CVarCameraPitchOverride->Set(GAcCameraPitchOverrideOff, ECVF_SetByConsole);
	CVarCameraArmOverrideCm->Set(GAcCameraArmOverrideOff, ECVF_SetByConsole);
	CVarCameraYawOverride->Set(GAcCameraYawOverrideOff, ECVF_SetByConsole);
	// The project's own default shoulder (Project Settings > AC Bridge > Camera), not a fixed one.
	CVarCameraShoulder->Set(GetDefault<UAcBridgeSettings>()->CameraShoulder, ECVF_SetByConsole);
	UE_LOG(LogAcCamera, Display, TEXT("ac.CameraResetOverrides: pitch, arm and yaw follow live input again, the "
		"shoulder is the project default (%d)"), CVarCameraShoulder.GetValueOnGameThread());
}

static FAutoConsoleCommand GAcCameraResetOverridesCommand(
	TEXT("ac.CameraResetOverrides"),
	TEXT("Hand the follow camera back to the player: clears ac.CameraPitchOverride, ac.CameraArmOverrideCm and "
		"ac.CameraYawOverride, and returns ac.CameraShoulder to the project setting."),
	FConsoleCommandDelegate::CreateStatic(&AcResetCameraOverrides));

float AcCameraCVars::ExposureEV()
{
	return CVarCameraExposureEV.GetValueOnAnyThread();
}

float AcCameraCVars::BloomIntensity()
{
	return CVarCameraBloomIntensity.GetValueOnAnyThread();
}

void UAcCameraDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Mirror = Owner.GetDomain<UAcObjectMirror>();
	Effects = Owner.GetDomain<UAcEffectsDomain>();
	// Registered before this domain (ADR 0010 backward-only access): it computes this frame's
	// cinematic pose first, and this domain applies it to its own camera actor.
	Cinematic = Owner.GetDomain<UAcCinematicCameraDomain>();
	Input = Owner.GetInputSource();
}

void UAcCameraDomain::Deinitialize()
{
	OnBridgeLost();
	Cinematic = nullptr;
	Input = nullptr;
	Effects = nullptr;
	Mirror = nullptr;
	Subsystem = nullptr;
}

void UAcCameraDomain::OnBridgeLost()
{
	AcCameraArrival::Clear(Subsystem ? Subsystem->GetWorld() : nullptr);
	GFrameImpulse = AcCameraArrival::FImpulse();
	if (Effects && FadedPlayerGuid != 0)
	{
		Effects->SetCameraDissolve(FadedPlayerGuid, 0.0f);
	}
	if (ACameraActor* Cam = Camera.Get())
	{
		Cam->Destroy();
	}
	Camera = nullptr;
	// The camera that held the sky out of the depth of field is gone; give the cvar back.
	AcDepthOfField::ApplySkyTranslucency(*this, EAcDepthOfFieldShot::Off);
	bViewTargetSet = false;
	bHavePivotHeight = false;
	PivotHeightCm = 0.0f;
	FadedPlayerGuid = 0;
	PlayerDissolve = 0.0f;
	bFirstPersonView = false;
	bCinematicLastFrame = false;
	NextCollisionDebugSeconds = 0.0;
	OrbitYaw = FAcCameraOrbitYaw();
	OrbitRig.Reset();
	if (NativeViewerMode.IsSet())
	{
		StopNativeViewer();
	}
	NativeViewerMode.Reset();
	NativeViewerCell = 0;
	bNativeMapView = false;
	OrbitSourceEpoch = FPresentationSourceEpochV1();
	LastMovementFrameIndex = 0;
	LastPlayerMovementSeconds = -1.0;
}

AActor* UAcCameraDomain::GetCameraActor() const
{
	return Camera.Get();
}

// Height above the actor root of the highest bone in the reference pose (the head on every
// humanoid rig). Not the mesh bounds: equipment rebuilds the mesh from different part geometry,
// and FAcRuntimeSkeletalMesh::IncludeBounds widens the bounds with every new animation pose, so
// a bounds-derived pivot drifted up over play and jumped on every equip. Part swaps keep the
// setup's bone placements, so this is the same with or without armor.
static bool TryGetReferenceTopBoneHeight(const USkeletalMeshComponent& Mesh, double ActorZ,
	float& OutHeightCm)
{
	const USkeletalMesh* Asset = Mesh.GetSkeletalMeshAsset();
	if (!Asset)
	{
		return false;
	}
	const FReferenceSkeleton& RefSkeleton = Asset->GetRefSkeleton();
	const TArray<FTransform>& LocalPoses = RefSkeleton.GetRefBonePose();
	if (LocalPoses.Num() < 2)
	{
		return false;
	}
	TArray<FTransform, TInlineAllocator<64>> ComponentPoses;
	ComponentPoses.SetNum(LocalPoses.Num());
	double TopZ = -UE_BIG_NUMBER;
	for (int32 BoneIndex = 0; BoneIndex < LocalPoses.Num(); ++BoneIndex)
	{
		const int32 ParentIndex = RefSkeleton.GetParentIndex(BoneIndex);
		ComponentPoses[BoneIndex] = ParentIndex == INDEX_NONE
			? LocalPoses[BoneIndex] : LocalPoses[BoneIndex] * ComponentPoses[ParentIndex];
		TopZ = FMath::Max(TopZ,
			Mesh.GetComponentTransform().TransformPosition(ComponentPoses[BoneIndex].GetLocation()).Z);
	}
	OutHeightCm = static_cast<float>(TopZ - ActorZ);
	return OutHeightCm > 1.0f;
}

float UAcCameraDomain::ResolvePivotHeight(const FAcFrameContextV2& Ctx, float Dt)
{
	float Desired = FallbackHumanEyeHeightCm * FMath::Max(Ctx.PresentationFrame().PlayerScale, 0.25f);
	if (Mirror)
	{
		if (AActor* Player = Mirror->FindMirroredActor(Ctx.PlayerGuid))
		{
			USkeletalMeshComponent* Mesh = nullptr;
			if (ASkeletalMeshActor* SkeletalActor = Cast<ASkeletalMeshActor>(Player))
			{
				// Use the leader mesh, not one of the armor follower components whose
				// individual bounds may cover only a boot, sleeve, or helmet.
				Mesh = SkeletalActor->GetSkeletalMeshComponent();
			}
			if (Mesh == nullptr)
			{
				Mesh = Player->FindComponentByClass<USkeletalMeshComponent>();
			}
			float TopBoneHeight = 0.0f;
			if (Mesh && TryGetReferenceTopBoneHeight(*Mesh, Player->GetActorLocation().Z, TopBoneHeight))
			{
				Desired = TopBoneHeight * CVarCameraPivotHeadScale.GetValueOnGameThread();
			}
		}
	}
	Desired = FMath::Clamp(Desired, MinEyeHeightCm, MaxEyeHeightCm);
	if (!bHavePivotHeight || Dt <= 0.0f)
	{
		PivotHeightCm = Desired;
		bHavePivotHeight = true;
	}
	else
	{
		// Ease genuine mesh/scale changes without following individual animation poses.
		PivotHeightCm = FMath::FInterpTo(PivotHeightCm, Desired, Dt, 5.0f);
	}
	return PivotHeightCm;
}

static TAutoConsoleVariable<bool> CVarCameraWallCloth(TEXT("ac.CameraWallCloth"), true,
	TEXT("#9780: a camera stopped by a wall rests in front of a cloth hung on it, not behind it."));
/** Nine tenths of a pull in front of a wall cloth is done in about a quarter of a second. */
static constexpr float WallClothEaseSpeed = 10.0f;

/** How far a camera that a wall stops at BlockedDistance must come in when it would hang inside or behind a cloth
 *  on that wall (#9780). The camera passes thin dressing (AcUtil::PrepareCameraBody), but a Remastered cloth stands
 *  farther off its wall than the camera does, and from behind it the cloth fills the view. A cloth the arm only
 *  crosses on its way to somewhere else still lets it through. */
static float FindWallClothPull(const UWorld& World, const FVector& Pivot, const FVector& Direction,
	float BlockedDistance, float Radius, float SkinCm, const FCollisionQueryParams& Params)
{
	const FVector Rest = Pivot + Direction * BlockedDistance;
	float Pull = 0.0f;
	// The cloths ignore ECC_Camera; their triangles answer the weather channel, which keeps rain off below them.
	// A probe as thick as the clearance, so a cloth beside the line of sight counts before its edge is in it.
	TArray<FHitResult> Hits;
	World.SweepMultiByChannel(Hits, Pivot, Rest, FQuat::Identity, ECC_GameTraceChannel1,
		FCollisionShape::MakeSphere(SkinCm), Params, FCollisionResponseParams(ECR_Overlap));
	for (const FHitResult& Hit : Hits)
	{
		const UStaticMeshComponent* Cloth = Cast<UStaticMeshComponent>(Hit.GetComponent());
		const UStaticMesh* Mesh = Cloth && Cloth->IsVisible() ? Cloth->GetStaticMesh() : nullptr;
		if (Mesh && UAcWallMountClearanceComponent::IsRodHungCloth(*Mesh) &&
			Mesh->GetBoundingBox().ExpandBy(FMath::Max(Radius, SkinCm))
				.IsInside(Cloth->GetComponentTransform().InverseTransformPosition(Rest)))
		{
			Pull = FMath::Max(Pull, BlockedDistance - Hit.Distance);
		}
	}
	return Pull;
}

bool UAcCameraDomain::ResolveCollision(UWorld* World, const FVector& Pivot, const FVector& Desired,
	AActor* PlayerActor, FVector& OutLocation, float Radius, float SkinCm, float Dt)
{
	OutLocation = Desired;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(AcCameraCollision), /*bTraceComplex*/ true);
	Params.bReturnFaceIndex = true;
	if (PlayerActor)
	{
		Params.AddIgnoredActor(PlayerActor);
	}

	// A multi trace stops at the first BLOCK response, and every camera-enabled mesh
	// uses BLOCK. Iterate past rejected render-only faces so a real wall farther down
	// the same ray can still win.
	const FVector Direction = (Desired - Pivot).GetSafeNormal();
	FVector TraceStart = Pivot;
	const double Now = FPlatformTime::Seconds();
	const bool bLogThisTrace = CVarCameraCollisionDebug.GetValueOnGameThread() != 0 &&
		Now >= NextCollisionDebugSeconds;
	if (bLogThisTrace)
	{
		NextCollisionDebugSeconds = Now + 0.5;
	}
	float BlockedDistance = FVector::Distance(Pivot, Desired);
	bool bBlocked = false;
	int32 RejectedFaces = 0;
	while (RejectedFaces < 16)
	{
		FHitResult Hit;
		if (!World->LineTraceSingleByChannel(Hit, TraceStart, Desired, ECC_Camera, Params))
		{
			break;
		}
		const bool bBlocks = IsCameraOccluder(Hit);
		if (bLogThisTrace)
		{
			UE_LOG(LogAcCamera, Log, TEXT("camera collision ray %s: distance=%.1f actor=%s component=%s face=%d mesh=%s"),
				bBlocks ? TEXT("BLOCK") : TEXT("IGNORE"), FVector::Distance(Pivot, Hit.Location),
				*GetNameSafe(Hit.GetActor()), *GetNameSafe(Hit.GetComponent()), Hit.FaceIndex, *DescribeCameraHitMesh(Hit));
		}
		if (bBlocks)
		{
			BlockedDistance = FVector::Distance(Pivot, Hit.Location) - SkinCm;
			bBlocked = true;
			break;
		}
		// Skipping a whole placement or batch makes progress without advancing
		// the ray. Reserve the face limit for surfaces we have to step past.
		if (IsPassablePlacement(Hit) && !Params.GetIgnoredComponents().Contains(Hit.GetComponent()->GetUniqueID()))
		{
			Params.AddIgnoredComponent(Hit.GetComponent());
			continue;
		}
		++RejectedFaces;
		TraceStart = Hit.Location + Direction;
		if (FVector::DotProduct(Desired - TraceStart, Direction) <= 0.0f)
		{
			break;
		}
	}

	// The ray only sees what is dead ahead: grazing a tree trunk or wall leaves the camera a
	// few cm off the surface and the near plane cuts into it. Sweep a sphere along the same arm
	// as overlaps so every touch comes back, and keep the nearest real wall. A sweep reports one
	// face per component, so the ray pass above stays the authority for walls behind portal faces.
	FVector Depenetration = FVector::ZeroVector;
	if (Radius > 0.0f)
	{
		TArray<FHitResult> Hits;
		World->SweepMultiByChannel(Hits, Pivot, Desired, FQuat::Identity, ECC_Camera,
			FCollisionShape::MakeSphere(Radius), Params, FCollisionResponseParams(ECR_Overlap));
		// A pivot already inside the sphere's reach (player against a wall) must not collapse the
		// arm to zero. Push the camera off that wall by the pivot's overlap instead: for a wall
		// running along the arm, the camera overlaps it by the same depth.
		TArray<const FHitResult*, TInlineAllocator<4>> StartOverlaps;
		for (const FHitResult& Hit : Hits)
		{
			if (Hit.bStartPenetrating)
			{
				const bool bPushes = Hit.PenetrationDepth > 0.0f && IsCameraOccluder(Hit);
				if (bLogThisTrace)
				{
					// The pivot's own overlap pushes the camera off a wall with no hit along the arm, so the
					// ray and sweep lines above never name it.
					UE_LOG(LogAcCamera, Log, TEXT("camera collision pivot %s: depth=%.1f actor=%s component=%s mesh=%s"),
						bPushes ? TEXT("PUSH") : TEXT("IGNORE"), Hit.PenetrationDepth,
						*GetNameSafe(Hit.GetActor()), *GetNameSafe(Hit.GetComponent()), *DescribeCameraHitMesh(Hit));
				}
				if (bPushes)
				{
					StartOverlaps.Add(&Hit);
				}
				continue;
			}
			if (Hit.Distance >= BlockedDistance)
			{
				continue;
			}
			const bool bBlocks = IsCameraOccluder(Hit);
			if (bLogThisTrace)
			{
				UE_LOG(LogAcCamera, Log, TEXT("camera collision sweep %s: distance=%.1f actor=%s component=%s face=%d mesh=%s"),
					bBlocks ? TEXT("BLOCK") : TEXT("IGNORE"), Hit.Distance,
					*GetNameSafe(Hit.GetActor()), *GetNameSafe(Hit.GetComponent()), Hit.FaceIndex, *DescribeCameraHitMesh(Hit));
			}
			if (bBlocks)
			{
				BlockedDistance = Hit.Distance;
				bBlocked = true;
			}
		}
		// In a corner, add each wall's overlap not yet cleared along its normal, and revisit them
		// because a push off one angled wall can give back clearance from another. A gap narrower
		// than the sphere has no clear position; the passes just bound the push there. Sixteen
		// passes leave ~1% of the overlap in a sharp (150 deg) V, where each pass undoes most of
		// the last; a handful of overlaps makes that a few hundred flops.
		for (int32 Pass = 0; Pass < 16; ++Pass)
		{
			bool bAllClear = true;
			for (const FHitResult* Hit : StartOverlaps)
			{
				const double Uncleared = Hit->PenetrationDepth - FVector::DotProduct(Depenetration, Hit->Normal);
				if (Uncleared > UE_KINDA_SMALL_NUMBER)
				{
					Depenetration += Hit->Normal * Uncleared;
					bAllClear = false;
				}
			}
			if (bAllClear)
			{
				break;
			}
		}
	}

	if (bBlocked)
	{
		// The view turning past a cloth's edge would jump by the whole pull, so it eases in and out.
		const float WantedPull = CVarCameraWallCloth.GetValueOnGameThread()
			? FindWallClothPull(*World, Pivot, Direction, FMath::Max(BlockedDistance, 0.0f), Radius, SkinCm, Params) : 0.0f;
		WallClothPullCm = Dt > 0.0f ? FMath::FInterpTo(WallClothPullCm, WantedPull, Dt, WallClothEaseSpeed) : WantedPull;
		// With the character's back to the cloth there may be less room than the pull asks for: keep a short arm.
		BlockedDistance = FMath::Max(BlockedDistance - WallClothPullCm, FMath::Min(BlockedDistance, Radius));
		OutLocation = Pivot + Direction * FMath::Max(BlockedDistance, 0.0f);
	}
	else
	{
		WallClothPullCm = 0.0f;
	}
	if (!Depenetration.IsNearlyZero())
	{
		OutLocation += Depenetration;
		bBlocked = true;
	}
	return bBlocked;
}

void UAcCameraDomain::UpdatePlayerFade(uint32 PlayerGuid, float TargetDissolve, float Dt)
{
	if (Effects == nullptr)
	{
		return;
	}
	if (FadedPlayerGuid != 0 && FadedPlayerGuid != PlayerGuid)
	{
		Effects->SetCameraDissolve(FadedPlayerGuid, 0.0f);
		PlayerDissolve = 0.0f;
	}
	FadedPlayerGuid = PlayerGuid;
	// Enter smoothly, but restore the original opaque materials immediately once the
	// camera clears the fade zone. Interpolating toward zero asymptotically kept the
	// translucent overrides alive after a scroll-out and felt like input latency.
	PlayerDissolve = TargetDissolve <= KINDA_SMALL_NUMBER
		? 0.0f
		: (Dt > 0.0f ? FMath::FInterpTo(PlayerDissolve, TargetDissolve, Dt, 12.0f) : TargetDissolve);
	Effects->SetCameraDissolve(PlayerGuid, PlayerDissolve);
}

bool UAcCameraDomain::ApplyProximityFade(uint32 PlayerGuid, float PivotDistanceCm, bool bHidePlayer, float Dt)
{
	const float FadeStart = FMath::Max(CVarCameraFadeStartCm.GetValueOnGameThread(), 1.0f);
	const float FadeEnd = FMath::Clamp(CVarCameraFadeEndCm.GetValueOnGameThread(), 0.0f, FadeStart - 1.0f);
	UpdatePlayerFade(PlayerGuid, bHidePlayer ? 1.0f : FAcCameraProximityFade::Dissolve(PivotDistanceCm, FadeStart,
		FadeEnd, CVarCameraFadeMax.GetValueOnGameThread()), Dt);
	return PivotDistanceCm <= FadeEnd;
}

void UAcCameraDomain::StopNativeViewer() const
{
	if (!Subsystem)
	{
		return;
	}
	if (const UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>())
	{
		Lobby->SetNativeViewer(0, NativeViewerGeneration, nullptr, 0);
	}
}

static bool IsTemporaryOriginalView(EAcCameraView View)
{
	return View == EAcCameraView::LookDown || View == EAcCameraView::Map;
}

void UAcCameraDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	// Take the landing impulse BEFORE any early return. A pulse queued for a frame whose camera
	// update is skipped (out of world, invalid camera data) must die with that frame, never be
	// applied to a later ordinary or Classic update.
	GFrameImpulse = AcCameraArrival::Consume(Ctx.World);
	const bool bWasFirstPersonView = bFirstPersonView;
	bFirstPersonView = false;
	const TOptional<EAcCameraView> PreviousViewerMode = NativeViewerMode;
	if (!PreviousViewerMode.IsSet())
	{
		OriginalViewOrbitYaw = 0.0f;
	}
	NativeViewerMode.Reset();
	NativeViewerCell = 0;
	bNativeMapView = false;
	bResolvedOriginalViewEntryPose = false;
	OriginalViewEntryPose.Reset();
	PoseBeforeEntry.Reset();
	if (!Ctx.bInWorld || Ctx.Frame == nullptr || Ctx.World == nullptr)
	{
		if (PreviousViewerMode.IsSet())
		{
			StopNativeViewer();
		}
		return;
	}

	// A playing cinematic path owns the pose. It is applied to this domain's own camera actor (no
	// second actor, no view-target change), so every reader of GetCameraActor() follows it. No
	// collision and no proximity fade: the framing is authored.
	FAcCinematicPose CinematicPose;
	if (Cinematic && Cinematic->GetViewPose(CinematicPose))
	{
		if (PreviousViewerMode.IsSet())
		{
			StopNativeViewer();
		}
		bCinematicLastFrame = true;
		// Focus on the player's head when the player is in the scene; otherwise only the
		// distance blur applies.
		float CinematicFocusCm = 0.0f;
		const AActor* Player = Mirror ? Mirror->FindMirroredActor(Ctx.PlayerGuid) : nullptr;
		if (Player)
		{
			CinematicFocusCm = FVector::Distance(CinematicPose.Location,
				Player->GetActorLocation() + FVector(0.0f, 0.0f, bHavePivotHeight ? PivotHeightCm : 0.0f));
		}
		// The free camera is for looking around, the character up close included: everything sharp, and the
		// character solid at any distance (#10532). Only a take-off from first person starts inside its head,
		// which stays hidden until the camera has left it. A path is a shot: a real lens and no fade.
		const bool bFreeCamera = Cinematic->IsFreeCamera();
		bFirstPersonView = bFreeCamera && Player && bWasFirstPersonView && CinematicFocusCm <= InsideHeadCm;
		if (bFirstPersonView)
		{
			UpdatePlayerFade(Ctx.PlayerGuid, 1.0f, Dt);
		}
		else if (FadedPlayerGuid != 0)
		{
			UpdatePlayerFade(FadedPlayerGuid, 0.0f, Dt);
		}
		UpdateCamera(CinematicPose.Location, CinematicPose.Rotation, Ctx.WorldPresentation().bSuppressOverworld,
			FMath::Clamp(CinematicPose.FovDeg, 5.0f, 170.0f),
			bFreeCamera ? EAcDepthOfFieldShot::Off : EAcDepthOfFieldShot::Cinematic, CinematicFocusCm,
			Cinematic->UsesOriginalViewLens());
		return;
	}
	if (bCinematicLastFrame)
	{
		// Cut cleanly back to the follow view rather than easing the rig in from where it was.
		bCinematicLastFrame = false;
		OrbitRig.Reset();
	}
	const float FollowFovDeg = FMath::Clamp(CVarCameraFOV.GetValueOnGameThread(), 60.0f, 120.0f);

	const bool bNativeView = Ctx.Reader && Ctx.Reader->IsNative();
	if ((Input || bNativeView) && Ctx.PresentationFrame().bHavePlayerPose)
	{
		const FAcCoherentPresentationFrameV1& Frame = Ctx.PresentationFrame();
		const double Now = FPlatformTime::Seconds();
		const FVector AbsoluteLocation = Frame.PlayerUeLocation + FVector(Ctx.World->OriginLocation);
		bool bTeleported = false;
		const bool bNewCameraSource = !(OrbitSourceEpoch == Frame.SourceEpoch);
		if (bNewCameraSource)
		{
			OrbitYaw = FAcCameraOrbitYaw();
			OriginalViewOrbitYaw = 0.0f;
			OrbitRig.Reset();
			FollowStickyEase.Reset();
			OrbitSourceEpoch = Frame.SourceEpoch;
			LastPlayerAbsoluteLocation = AbsoluteLocation;
			LastPlayerYaw = Frame.PlayerUeYaw;
			LastMovementFrameIndex = Frame.SourceFrameIndex;
			LastPlayerMovementSeconds = -1.0;
		}
		if (Frame.bCoherent && Frame.SourceFrameIndex != LastMovementFrameIndex)
		{
			// Observe real horizontal displacement/turning instead of held keys: running into a wall is not
			// movement. Absolute coordinates ignore UE origin rebases; large jumps are teleports. A stance change
			// also steps the pose (about 20 cm) while standing Ready, so the player's interpreted motion must agree
			// before it counts; with no published row the pose alone decides.
			const FAcAnimatedObjectPresentationFrameV1* PlayerRow = Frame.FindObject(Frame.PlayerGuid);
			const bool bLocomotion = !PlayerRow || FAcCameraOrbitYaw::IsLocomotion(PlayerRow->Object.anim_state,
				PlayerRow->Object.side_speed, PlayerRow->Object.turn_speed);
			if (bLocomotion && FAcCameraOrbitYaw::HasPlayerMotion(LastPlayerAbsoluteLocation, AbsoluteLocation,
				LastPlayerYaw, Frame.PlayerUeYaw))
			{
				LastPlayerMovementSeconds = Now;
			}
			bTeleported = FVector::DistSquaredXY(LastPlayerAbsoluteLocation, AbsoluteLocation) >= 1000000.0;
			LastPlayerAbsoluteLocation = AbsoluteLocation;
			LastPlayerYaw = Frame.PlayerUeYaw;
			LastMovementFrameIndex = Frame.SourceFrameIndex;
		}
		// #9506: a gamepad's camera stays where the player left it, so an arrival starts it behind the character.
		const bool bHoldYaw = Input && Input->HoldsCameraForGamepad();
		const bool bRecentered = (Input && Input->ConsumeCameraRecenter()) || (bHoldYaw && bTeleported);
		if (bRecentered)
		{
			OrbitYaw.Recenter();
			OriginalViewOrbitYaw = 0.0f;
		}
		float OrbitDelta = 0.0f;
		const bool bRotated = Input && Input->ConsumeCameraOrbitRotation(OrbitDelta);
		const bool bMouseTurnsCharacter = Input && Input->IsMouseLookTurning();
		const bool bMouseOrbitsCamera = Input && Input->IsMouseLook() && !bMouseTurnsCharacter;
		const EAcCameraView View = Input ? Input->GetCameraView() : EAcCameraView::Follow;
		// The presentation mode is already latched and the Original View renderer ticks after this domain.
		const UAcLegacyViewDomain* LegacyView = bNativeView ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
		const bool bNativeOriginalView = LegacyView && LegacyView->GetNativePresentationMode() == EAcLegacyViewMode::Original;
		// #7142: the legacy view ticks after this domain and shows its first frame from this pose, so a pending entry
		// resolves Original View's pose (and starts its viewer) ahead of time while the Remastered view stays applied.
		// #6113: a warm viewer resolves it every Remastered frame, so an entry requested later in this frame has it already.
		const bool bResolveOriginalViewPose = LegacyView && !bNativeOriginalView
			&& (LegacyView->IsEmulationEntryPending() || LegacyView->ShouldWarmEntryPose());
		const bool bTemporaryView = bNativeOriginalView && IsTemporaryOriginalView(View);
		float FollowYaw = Frame.PlayerUeYaw + CamYawOffsetDeg;
		// #7283 Smooth Melee Turns: the camera follows the sim's own yaw, not the drawn body's, so it eases the same
		// sticky turn on that undelayed yaw (armed from the frame the sim sticks), or it would pop while the body turns.
		if (Ctx.IsSmoothingLocalPlayer(Frame.PlayerGuid) &&
			MattekarModernBehaviours::IsModern(FAcStickyEase::BehaviourId, Ctx.World))
		{
			FollowYaw = static_cast<float>(FollowStickyEase.Apply(FVector::ZeroVector, FollowYaw,
				Frame.LocalPlayerStickyTargetId, Now, Now, FAcStickyEaseTuning::FromConsole()).Yaw);
		}
		else
		{
			FollowStickyEase.Reset();
		}
		// A side or front view of the character for a shot (a wielded weapon's effect), relative to its heading.
		// #3713: first person and map mode are views of their own; the shot overrides and the shoulder are the follow
		// view's.
		const bool bFirstPersonMode = View == EAcCameraView::FirstPerson;
		const bool bMapMode = View == EAcCameraView::Map;
		const float InputPitch = Input ? Input->GetCameraPitchDeg() : UAcBridgeInput::DefaultPitchDeg;
		const float InputArm = Input ? Input->GetCameraArmLengthCm() : UAcBridgeInput::DefaultArmLengthCm;
		const bool bDungeon = Ctx.WorldPresentation().bSuppressOverworld;
		AActor* Player = Mirror ? Mirror->FindMirroredActor(Ctx.PlayerGuid) : nullptr;
		if (bNativeOriginalView || bResolveOriginalViewPose)
		{
			if (bNativeOriginalView && !bTemporaryView && bRotated)
			{
				OriginalViewOrbitYaw = FRotator3f::NormalizeAxis(OriginalViewOrbitYaw + OrbitDelta);
			}
			if (OriginalViewPreferences.Poll(Subsystem))
			{
				OriginalViewLensDegrees = AcOriginalView::ParseGameLensDegrees(
					OriginalViewPreferences.Read(TEXT("Render.FieldOfView")));
				bOriginalViewAlignToSlope = !OriginalViewPreferences.Read(TEXT("Camera.AlignToSlope"))
					.TrimStartAndEnd().Equals(TEXT("False"), ESearchCase::IgnoreCase);
			}
			if (bNativeOriginalView)
			{
				// The Remastered rig is idle here. Restart it from the current target when its view returns.
				OrbitRig.Reset();
			}
			const FAcOriginalViewCameraControls DefaultControls;
			const FAcOriginalViewCameraControls& CameraControls = Input ? Input->GetOriginalViewCamera() : DefaultControls;
			const FVector Offset = View == EAcCameraView::Follow ? CameraControls.GetOffset()
				.RotateAngleAxis(OriginalViewOrbitYaw, FVector::UpVector) : CameraControls.GetOffset();
			const FAcNativeViewerControls Controls{Offset, CamYawOffsetDeg, CameraControls.GetAimPitch(),
				CameraControls.GetStiffness(), View, bOriginalViewAlignToSlope};
			const FAcNativeOriginalViewFrame* NativeFrame = Ctx.Reader->ReadNativePresentation(Frame.SourceFrameIndex);
			const FVector Origin(Ctx.World->OriginLocation);
			if (!PreviousViewerMode || bNewCameraSource)
			{
				++NativeViewerGeneration;
			}
			NativeViewerMode = View;
			const UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>();
			const uint32 TeleportSequence = Ctx.Reader->GetNativeTeleportSequence();
			const uint16 TeleportStamp = TeleportSequence ? static_cast<uint16>(TeleportSequence - 1) : 0;
			FQuat RealizedRotation = FRotator(Controls.AimPitch, FollowYaw, 0.0).Quaternion();
			uint64 RealizedRequestFrame = 0;
			const bool bViewerReady = NativeFrame && NativeFrame->Viewer &&
				NativeFrame->Viewer->Generation == NativeViewerGeneration;
			FVector Resolved = Frame.PlayerUeLocation + FVector(0.0, 0.0, AcOriginalView::EyeHeightCm);
			if (bViewerReady)
			{
				const FAcNativeViewerPose& Viewer = NativeFrame->Viewer.GetValue();
				NativeViewerCell = Viewer.Cell;
				bNativeMapView = Viewer.View == EAcCameraView::Map;
				Resolved = Viewer.Cell ? Viewer.Realized.GetLocation() - Origin : Frame.PlayerUeLocation;
				RealizedRotation = Viewer.Realized.GetRotation();
				RealizedRequestFrame = Viewer.RequestFrame;
			}
			if (Lobby && TeleportSequence)
			{
				Lobby->SetNativeViewer(TeleportStamp, NativeViewerGeneration, &Controls, GFrameCounter);
			}
			const UGameViewportClient* GameViewport = Ctx.World->GetGameViewport();
			const FIntPoint Size = GameViewport && GameViewport->Viewport
				? GameViewport->Viewport->GetSizeXY() : FIntPoint::ZeroValue;
			const FAppliedPose Pose{Resolved, RealizedRotation.Rotator(), bDungeon,
				AcOriginalView::CameraHorizontalFovDeg(Size, OriginalViewLensDegrees), EAcDepthOfFieldShot::Off, 0.0f,
				/*bUseOriginalViewLens=*/true};
			if (!bNativeOriginalView)
			{
				// Only the native viewer's own pose: the eye fallback before it answers is not where Original View looks.
				// With no viewer asked for (no teleport sequence yet), the entry does not wait for one.
				bResolvedOriginalViewEntryPose = Lobby && TeleportSequence;
				if (bViewerReady)
				{
					OriginalViewEntryPose = Pose;
				}
			}
			else
			{
				bFirstPersonView = bFirstPersonMode;
				UpdatePlayerFade(Ctx.PlayerGuid, bFirstPersonMode ? 1.0f : 0.0f, Dt);
#if WITH_EDITOR
				if (AcOriginalView::IsMouseReplayTraceEnabled() && RealizedRequestFrame && NativeViewerCell)
				{
					const FRotator Rotation = RealizedRotation.Rotator();
					const FVector ToPlayer = Frame.PlayerUeLocation - Resolved;
					UE_LOG(LogAcBridge, Display, TEXT("AC_OV_DRAG_VIEW frame=%llu clock=%.9f physics=%.9f request=%llu paired=1 ")
						TEXT("heading=%.6f yaw=%.6f pitch=%.6f radius=%.6f orbit=%.6f stiffness=%.6f"),
						GFrameCounter, Now, NativeFrame->PlayerPhysicsSeconds, RealizedRequestFrame, FollowYaw, Rotation.Yaw, Rotation.Pitch,
						ToPlayer.Size2D() / 100.0, ToPlayer.Rotation().Yaw, Controls.Stiffness.Translation);
				}
#endif
				ApplyPose(Pose);
				return;
			}
		}
		if (PreviousViewerMode.IsSet() && !NativeViewerMode.IsSet())
		{
			StopNativeViewer();
		}
		const float LiveYaw = OrbitYaw.Update(FollowYaw, OrbitDelta, bRotated || (bHoldYaw && !bRecentered),
			bHoldYaw || bMouseOrbitsCamera || (Input && Input->IsCameraOrbitDragging()), bMouseTurnsCharacter,
			Now - LastPlayerMovementSeconds < 0.15, Now, Dt);
		const float YawOverride = CVarCameraYawOverride.GetValueOnGameThread();
		const float Yaw = View == EAcCameraView::Follow && YawOverride >= -180.0f && YawOverride <= 180.0f
			? Frame.PlayerUeYaw + CamYawOffsetDeg + YawOverride : LiveYaw;
		if (Input)
		{
			Input->SetCameraYawDeg(Yaw);
		}
		const float PivotHeight = ResolvePivotHeight(Ctx, Dt);

		// Scale shoulder separation from the same visual height used for the eye target.
		// This keeps humans subtle while giving large races enough lateral clearance.
		const float ShoulderMagnitude = FMath::Clamp(PivotHeight * 0.34f, 38.0f, 85.0f);
		const int32 ShoulderOverride = CVarCameraShoulder.GetValueOnGameThread();
		const int32 ShoulderSide = ShoulderOverride >= -1 && ShoulderOverride <= 1
			? ShoulderOverride : (Input ? Input->GetCameraShoulderSide() : 0);
		const float ShoulderOffset = View == EAcCameraView::Follow
			? ShoulderMagnitude * static_cast<float>(ShoulderSide) : 0.0f;
		// Follow the rendered actor, not the raw protocol target it interpolates toward.
		// ResolvePivotHeight measures an offset above this SAME actor root, so vertical
		// movement cannot introduce a raw-vs-rendered position error into the pivot.
		const FVector WorldOrigin(Ctx.World->OriginLocation);
		const FVector FollowLocation = Player ? Player->GetActorLocation() : Frame.PlayerUeLocation;
		// Keep pivot history in absolute coordinates so an origin rebase cannot pull
		// the camera across the world. Derive position from the SAME smoothed rotation
		// used to aim it, keeping a constant-radius orbit around a stationary target.
		const float CameraPitch = bMapMode ? MapPitchDeg : bFirstPersonMode ? InputPitch
			: FAcCameraOverrideRange::Resolve(CVarCameraPitchOverride.GetValueOnGameThread(), InputPitch,
				-80.0f, 25.0f);
		const float CameraArmLength = bMapMode ? FMath::Max(CVarCameraMapArmCm.GetValueOnGameThread(), 120.0f)
			: bFirstPersonMode ? FirstPersonArmCm
			: FAcCameraOverrideRange::Resolve(CVarCameraArmOverrideCm.GetValueOnGameThread(),
				InputArm, 120.0f, 1200.0f);
		OrbitRig.Update(FollowLocation + WorldOrigin + FVector(0.0f, 0.0f, PivotHeight),
			FRotator(CameraPitch, Yaw, 0.0f), CameraArmLength, ShoulderOffset, Dt);
		const FVector Pivot = OrbitRig.GetPivot() - WorldOrigin;
		const FVector Desired = OrbitRig.GetCameraLocation() - WorldOrigin;
		FVector Resolved = Desired;
		// Map mode looks down on the surface from over its trees and roofs, as retail's does; in a dungeon the ceiling
		// still holds it.
		const bool bIgnoreWorldCollision = bMapMode && !bDungeon;
		const bool bOccluded = !bIgnoreWorldCollision &&
			ResolveCollision(Ctx.World, Pivot, Desired, Player, Resolved,
				FMath::Max(CVarCameraCollisionRadiusCm.GetValueOnGameThread(), 0.0f), CollisionSkinCm, Dt);
		const float CollisionDistance = FVector::Distance(Pivot, Resolved);
		// Snap inward to respect blockers, but ease back out along the current arm.
		// Interpolating world positions here would reintroduce the orbit wobble.
		const float ResolvedCameraDistanceCm = bIgnoreWorldCollision && !bOccluded
			? OrbitRig.IgnoreCollision(CollisionDistance)
			: OrbitRig.ResolveCollisionDistance(CollisionDistance, bOccluded, Dt);
		if (!bOccluded)
		{
			Resolved = Pivot + (Resolved - Pivot).GetSafeNormal() * ResolvedCameraDistanceCm;
		}
		// The first-person view hides the character, as retail's does; a camera pushed in close fades it,
		// and one pushed into the head hides it.
		const bool bInFadeZone = ApplyProximityFade(Ctx.PlayerGuid, FVector::Distance(Pivot, Resolved),
			bFirstPersonMode, Dt);
		bFirstPersonView = bFirstPersonMode || bInFadeZone;
		// First person has no subject to hold in focus, and the near walls it sees are the view.
		UpdateCamera(Resolved, OrbitRig.GetRotation(), bDungeon, FollowFovDeg,
			bFirstPersonView ? EAcDepthOfFieldShot::Off : EAcDepthOfFieldShot::Gameplay,
			FVector::Distance(Pivot, Resolved));
		return;
	}
	if (PreviousViewerMode.IsSet())
	{
		StopNativeViewer();
	}
	if (FadedPlayerGuid != 0)
	{
		UpdatePlayerFade(FadedPlayerGuid, 0.0f, Dt);
	}

	const AcCamera& Source = Ctx.Frame->header.camera;
	if (!Ctx.PresentationFrame().bHavePlayerLandblock || Source.mode == 0 || Source.cell_id == 0)
	{
		return;
	}
	const float LbX = static_cast<float>((Source.cell_id >> 24) & 0xFF);
	const float LbY = static_cast<float>((Source.cell_id >> 16) & 0xFF);
	const FVector AcWorld(LbX * AcUtil::AcLandblockMeters + Source.origin.x,
		LbY * AcUtil::AcLandblockMeters + Source.origin.y, Source.origin.z);
	const FVector Location = AcUtil::AcWorldToUe(AcWorld, Ctx.World);
	const FQuat AcRotation(Source.rotation.x, Source.rotation.y, Source.rotation.z, Source.rotation.w);
	const FVector AcForward = AcRotation.RotateVector(FVector(0.0f, 1.0f, 0.0f));
	const FVector AcUp = AcRotation.RotateVector(FVector(0.0f, 0.0f, 1.0f));
	const FRotator Rotation = FRotationMatrix::MakeFromXZ(
		FVector(AcForward.X, -AcForward.Y, AcForward.Z),
		FVector(AcUp.X, -AcUp.Y, AcUp.Z)).Rotator();
	UpdateCamera(Location, Rotation, Ctx.WorldPresentation().bSuppressOverworld, FollowFovDeg,
		EAcDepthOfFieldShot::Gameplay, 0.0f);
}

void AcCameraArrival::SetImpulse(const UWorld* World, float FovDeltaDeg, float RollDeg, float DropCm,
	float ExposureEV, float TintAmount)
{
	if (World == nullptr)
	{
		return;
	}
	FImpulse Impulse;
	Impulse.FovDeltaDeg = FMath::Clamp(FovDeltaDeg, -30.0f, 45.0f);
	Impulse.RollDeg = FMath::Clamp(RollDeg, -20.0f, 20.0f);
	Impulse.DropCm = FMath::Clamp(DropCm, -120.0f, 120.0f);
	Impulse.ExposureEV = FMath::Clamp(ExposureEV, -6.0f, 6.0f);
	Impulse.TintAmount = FMath::Clamp(TintAmount, 0.0f, 1.0f);
	for (FQueuedImpulse& Entry : GQueuedImpulses)
	{
		if (Entry.World == World)
		{
			Entry.Impulse = Impulse; // one pulse per world per frame: the latest wins
			return;
		}
	}
	GQueuedImpulses.Add({ World, Impulse });
}

AcCameraArrival::FImpulse AcCameraArrival::Consume(const UWorld* World)
{
	// Only this world's entry is taken and removed; other worlds' pulses wait for their own camera.
	for (int32 Index = 0; Index < GQueuedImpulses.Num(); ++Index)
	{
		if (World != nullptr && GQueuedImpulses[Index].World == World)
		{
			const FImpulse Taken = GQueuedImpulses[Index].Impulse;
			GQueuedImpulses.RemoveAtSwap(Index);
			return Taken;
		}
	}
	return FImpulse();
}

void AcCameraArrival::Clear(const UWorld* World)
{
	if (World == nullptr)
	{
		GQueuedImpulses.Reset();
		return;
	}
	GQueuedImpulses.RemoveAllSwap([World](const FQueuedImpulse& Entry) { return Entry.World == World; });
}

void UAcCameraDomain::UpdateCamera(const FVector& InLocation, const FRotator& InRotation, bool bDungeon,
	float FovDeg, EAcDepthOfFieldShot DepthOfFieldShot, float FocusDistanceCm, bool bUseOriginalViewLens)
{
	LastAppliedPose = FAppliedPose{InLocation, InRotation, bDungeon, FovDeg, DepthOfFieldShot, FocusDistanceCm,
		bUseOriginalViewLens};
	// This frame's portal-landing impulse, consumed at the top of TickDomain (zero unless a
	// Remastered arrival is landing in this world).
	const AcCameraArrival::FImpulse Impulse = bUseOriginalViewLens ? AcCameraArrival::FImpulse{} : GFrameImpulse;
	const FVector Location = InLocation - FVector(0.0f, 0.0f, Impulse.DropCm);
	FRotator Rotation = InRotation;
	Rotation.Roll += Impulse.RollDeg;
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	if (PC == nullptr)
	{
		return;
	}
	ACameraActor* Cam = Camera.Get();
	if (Cam == nullptr)
	{
		Cam = World->SpawnActor<ACameraActor>();
		Camera = Cam;
		bViewTargetSet = false;
		if (Cam == nullptr)
		{
			return;
		}
		Cam->GetCameraComponent()->SetConstraintAspectRatio(false);
	}

	if (UCameraComponent* CC = Cam->GetCameraComponent())
	{
		CC->bOverrideAspectRatioAxisConstraint = bUseOriginalViewLens;
		if (bUseOriginalViewLens)
		{
			CC->AspectRatioAxisConstraint = AspectRatio_MaintainXFOV;
		}
		CC->SetFieldOfView(FovDeg + Impulse.FovDeltaDeg);
		FPostProcessSettings& PP = CC->PostProcessSettings;
		CC->PostProcessBlendWeight = 1.0f;
		// Scene exposure + the filmic tone curve, bloom and vignette are owned by the lighting
		// controller's unbound ExposureGradeVolume so they grade EVERY view -- the follow camera
		// AND the editor's ejected (Shift+F8) camera (a camera-component post-process applies only
		// while that camera is the view target, which is why ejecting used to blow the scene out).
		// In the ordinary case the follow view reads exposure STRAIGHT from that volume, so it
		// cannot drift from the ejected view during weather transitions or lightning flashes: the
		// camera domain ticks before the lighting controller, so a per-frame camera exposure
		// override here would carry last frame's weather EV while the volume already has this
		// frame's. The camera therefore overrides exposure ONLY for the transient portal-arrival
		// impulse, which is possessed-only by nature (there is no spectator mid-arrival), and clears
		// the override otherwise so a prior arrival frame cannot linger.
		const UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
		AcSceneExposure::ApplyArrival(PP, PlayerSettings->GetAutoExposureEnabled(),
			bDungeon ? EAcExposureZone::Dungeon : EAcExposureZone::Surface, UAcLightingController::GetEffectiveExposureEV(),
			UAcLightingController::GetWeatherExposureOffsetEV(),
			UAcLightingController::GetTimeOfDayExposureOffsetEV(), Impulse.ExposureEV,
			PlayerSettings->GetBrightnessEV(), AcSceneExposure::FRoomOffset{
				UAcLightingController::GetRoomExposureRangeEV(), UAcLightingController::GetRoomExposureBiasEV()});
		// Landing tint: only while a Remastered arrival is tinting; identity (untouched) otherwise.
		if (Impulse.TintAmount > 0.0f)
		{
			PP.bOverride_SceneColorTint = true;
			PP.SceneColorTint = FMath::Lerp(FLinearColor::White, kArrivalTint, Impulse.TintAmount);
		}
		else
		{
			PP.bOverride_SceneColorTint = false;
		}
		// Depth of field belongs to this camera, not the scene-wide grade volume: its focus is
		// this view's subject, and the ejected spectator view should stay sharp.
		const EAcDepthOfFieldShot Shot = PlayerSettings->GetDepthOfFieldEnabled() ? DepthOfFieldShot : EAcDepthOfFieldShot::Off;
		AcDepthOfField::Apply(PP, Shot, FocusDistanceCm, Scalability::GetQualityLevels().PostProcessQuality,
			AcGroundWindow::GetRadius());
		AcDepthOfField::ApplySkyTranslucency(*this, Shot);
	}

	Cam->SetActorLocation(Location);
	Cam->SetActorRotation(Rotation);
	if (!bViewTargetSet)
	{
		PC->SetViewTarget(Cam);
		bViewTargetSet = true;
		UE_LOG(LogAcCamera, Log, TEXT("adaptive third-person camera attached"));
	}
}

bool UAcCameraDomain::GetViewWithoutLanding(FVector& OutLocation, float& OutFovDeg) const
{
	const ACameraActor* CameraActor = Camera.Get();
	if (!CameraActor)
	{
		return false;
	}
	OutLocation = CameraActor->GetActorLocation();
	if (!LastAppliedPose.bUseOriginalViewLens)
	{
		OutLocation.Z += GFrameImpulse.DropCm;
	}
	OutFovDeg = LastAppliedPose.FovDeg;
	return true;
}

void UAcCameraDomain::ApplyPose(const FAppliedPose& Pose)
{
	UpdateCamera(Pose.Location, Pose.Rotation, Pose.bDungeon, Pose.FovDeg, Pose.DepthOfFieldShot, Pose.FocusDistanceCm,
		Pose.bUseOriginalViewLens);
}

UAcCameraDomain::EOriginalViewEntryPose UAcCameraDomain::GetOriginalViewEntryPose() const
{
	if (OriginalViewEntryPose.IsSet())
	{
		return EOriginalViewEntryPose::Ready;
	}
	return bResolvedOriginalViewEntryPose ? EOriginalViewEntryPose::Waiting : EOriginalViewEntryPose::None;
}

bool UAcCameraDomain::ApplyOriginalViewEntryPose()
{
	if (!OriginalViewEntryPose.IsSet())
	{
		return false;
	}
	if (!PoseBeforeEntry.IsSet())
	{
		PoseBeforeEntry = LastAppliedPose;
	}
	ApplyPose(OriginalViewEntryPose.GetValue());
	return true;
}

void UAcCameraDomain::RestorePresentedPose()
{
	if (PoseBeforeEntry.IsSet())
	{
		const FAppliedPose Pose = PoseBeforeEntry.GetValue();
		PoseBeforeEntry.Reset();
		ApplyPose(Pose);
	}
}

void UAcCameraDomain::RefreshForPresentation(const FAcFrameContextV2& Ctx)
{
	TickDomain(Ctx, 0.0f);
}
