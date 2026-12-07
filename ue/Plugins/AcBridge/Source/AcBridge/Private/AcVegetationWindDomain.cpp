#include "AcVegetationWindDomain.h"
#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcVegetationWind.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Util/AcWindWake.h"

static bool FindCameraLocation(const UWorld* World, FVector& OutLocation)
{
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	if (!Controller || !Controller->PlayerCameraManager)
	{
		return false;
	}
	OutLocation = Controller->PlayerCameraManager->GetCameraLocation();
	return true;
}

void UAcVegetationWindDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Assets = Owner.GetDomain<UAcAssetLibrary>();
}

void UAcVegetationWindDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	FVector Camera{FVector::ZeroVector};
	if (!Ctx.bInWorld || !FindCameraLocation(Ctx.World, Camera))
	{
		return;
	}
	// The wind fade in MF_AcBiomeMotion measures from the main camera in every pass, as the
	// engine's own disable distance does; shadow passes cannot see it otherwise.
	// The spell wakes the plants feel this frame (#4951; the spell wake domain writes them before this ticks).
	AcWindWake::FState Wakes;
	if (Assets && Assets->BiomeMotionMPC)
	{
		if (UMaterialParameterCollectionInstance* Instance =
			Ctx.World->GetParameterCollectionInstance(Assets->BiomeMotionMPC))
		{
			Instance->SetVectorParameterValue(TEXT("WindView"),
				FLinearColor(Camera.X, Camera.Y, Camera.Z, 1.0f));
			AcWindWake::Read(*Instance, Wakes);
		}
	}
	const float GroundCoverRadius = AcVegetationWind::GroundCoverRadiusCm();
	const float TreeRadius = AcVegetationWind::TreeRadiusCm();
	// A still camera re-checks one slice a tick: a component's bounds still grow after it is tracked
	// (staging adds its instances afterwards), so every component is revisited within the slice count.
	const float EngineScale = AcVegetationWind::EngineDistanceScale();
	const bool bFullPass = FVector::DistSquared(Camera, LastPassCamera) >= FMath::Square(100.0) ||
		GroundCoverRadius != LastPassGroundCoverRadius || TreeRadius != LastPassTreeRadius ||
		EngineScale != LastPassEngineScale;
	if (bFullPass)
	{
		LastPassCamera = Camera;
		LastPassEngineScale = EngineScale;
		LastPassGroundCoverRadius = GroundCoverRadius;
		LastPassTreeRadius = TreeRadius;
	}
	// A passing spell's wake must show wherever the camera stands, so while one reaches a component its radius is
	// raised to take in the wake's stretch (AcVegetationWind::WakeRadiusCm), and dropped back the tick after. Not
	// where wind is off by choice (a zero radius) or already unlimited (the -1 baseline).
	const bool bWakes = !Wakes.Slots.IsEmpty() && GroundCoverRadius > 0.0f;
	constexpr uint32 Slices = 32;
	const uint32 Slice = SliceTick++ % Slices;
	uint32 Index = 0;
	for (auto It = Tracked.CreateIterator(); It; ++It)
	{
		const bool bInPass = bFullPass || Index++ % Slices == Slice;
		if (!bInPass && !bWakes && WakeRaised.IsEmpty())
		{
			continue;
		}
		UStaticMeshComponent* Mesh = It.Key().Get();
		if (!Mesh)
		{
			WakeRaised.Remove(It.Key());
			It.RemoveCurrent();
			continue;
		}
		if (!Mesh->IsRegistered() || Mesh->GetWorld() != Ctx.World)
		{
			continue;
		}
		const float WakeRadius = bWakes && It.Value().bVisibleMotion
			? AcVegetationWind::WakeRadiusCm(Mesh->Bounds.GetBox(), Camera, Wakes) : 0.0f;
		const bool bWasRaised = WakeRaised.Contains(It.Key());
		if (WakeRadius > 0.0f)
		{
			WakeRaised.Add(It.Key());
		}
		else if (bWasRaised)
		{
			WakeRaised.Remove(It.Key());
		}
		else if (!bInPass)
		{
			continue;
		}
		Apply(*Mesh, It.Value(), Camera, FMath::Max(GroundCoverRadius, WakeRadius),
			TreeRadius > 0.0f ? FMath::Max(TreeRadius, WakeRadius) : TreeRadius);
	}
}

void UAcVegetationWindDomain::OnBridgeLost()
{
	Tracked.Reset();
	WakeRaised.Reset();
	LastPassTreeRadius = -1.0f;
}

void UAcVegetationWindDomain::AddWorldArt(UStaticMeshComponent& Mesh, bool bSheltered)
{
	const UStaticMesh* Asset = Mesh.GetStaticMesh();
	const AcVegetationWind::EClass Class = Asset
		? AcVegetationWind::ClassifyWorldArt(Asset->GetPathName()) : AcVegetationWind::EClass::None;
	if (Class == AcVegetationWind::EClass::None)
	{
		return;
	}
	if (bSheltered)
	{
		// The material's wind reads the one outdoor wind, so only the component can keep it still.
		Mesh.SetEvaluateWorldPositionOffset(false);
		return;
	}
	// Authored world-art ground cover (shrubs, ferns, sparse grass) all visibly sways.
	Track(Mesh, FTracked{Class == AcVegetationWind::EClass::Tree, true});
}

void UAcVegetationWindDomain::AddEnclosedWorldArt(UStaticMeshComponent& Mesh)
{
	const UStaticMesh* Asset = Mesh.GetStaticMesh();
	if (!Asset || AcVegetationWind::ClassifyWorldArt(Asset->GetPathName()) == AcVegetationWind::EClass::None)
	{
		return;
	}
	Mesh.ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Rigid;
	Mesh.SetEvaluateWorldPositionOffset(true);
	AddWorldArt(Mesh, false);
}

void UAcVegetationWindDomain::AddGroundCover(UStaticMeshComponent& Mesh, bool bVisibleMotion)
{
	Track(Mesh, FTracked{false, bVisibleMotion});
}

void UAcVegetationWindDomain::Track(UStaticMeshComponent& Mesh, const FTracked& Entry)
{
	Tracked.Add(&Mesh, Entry);
	// Resolve now so a newly streamed block never draws one frame of far-away wind.
	FVector Camera{FVector::ZeroVector};
	if (FindCameraLocation(Mesh.GetWorld(), Camera))
	{
		Apply(Mesh, Entry, Camera, AcVegetationWind::GroundCoverRadiusCm(), AcVegetationWind::TreeRadiusCm());
	}
}

void UAcVegetationWindDomain::Apply(UStaticMeshComponent& Mesh, const FTracked& Entry,
	const FVector& Camera, float GroundCoverRadius, float TreeRadius)
{
	const double DistanceCm = FMath::Sqrt(Mesh.Bounds.GetBox().ComputeSquaredDistanceToPoint(Camera));
	const AcVegetationWind::FSetting Setting = AcVegetationWind::Resolve(
		Entry.bTree ? AcVegetationWind::EClass::Tree : AcVegetationWind::EClass::GroundCover,
		Entry.bVisibleMotion, TreeRadius, GroundCoverRadius, DistanceCm,
		Mesh.bEvaluateWorldPositionOffset);
	// Both setters return early when nothing changes, so the per-tick pass is a bounds check. The engine scales the
	// disable distance by the view distance (#4968); this undoes it, so the edge stays at the wind radius.
	Mesh.SetWorldPositionOffsetDisableDistance(
		AcVegetationWind::EngineDisableDistance(Setting.DisableDistanceCm, AcVegetationWind::EngineDistanceScale()));
	Mesh.SetEvaluateWorldPositionOffset(Setting.bEvaluate);
}
