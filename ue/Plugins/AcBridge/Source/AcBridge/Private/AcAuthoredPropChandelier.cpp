#include "AcAuthoredPropComponent.h"

#include "AcAuthoredPropPolicy.h"
#include "AcBridgeLog.h"
#include "AcChandelierChain.h"
#include "AcDungeonAmbientChannels.h"
#include "AcLightingController.h"
#include "AcSetupLightService.h"
#include "AcTownDecorationAssets.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Util/AcHangingSway.h"
#include "Util/AcWindWake.h"
#include "Util/AcMeshCollision.h"

// PropParts(Chandelier): the seven parts that hang, then the ceiling plate's three.
static constexpr int32 AcChandelierPlateFirstPart = 7;
// The drop chain's repeat unit (art-lab build_drop_scene.py): two links that hang from the ceiling eye.
static const TCHAR* AcChandelierLinkPath = TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_hex_chandelier_link_chain");
static const TCHAR* AcWeatherCollectionPath = TEXT("/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather");
// Close enough that a swing of a few centimetres can be seen.
static constexpr double AcChandelierSwayReachCm = 6000.0;
// How far a full-strength spell wake passing beneath kicks it, radians (about 3 degrees), and the most it swings so
// (about 6) (#4951): a pendulum at its chain's length, ringing down after.
static constexpr float AcChandelierWakeRadians = 0.06f;
static constexpr float AcChandelierWakeMaxRadians = 0.1f;

void UAcAuthoredPropComponent::SetChainSections(const UMeshComponent& Source, int32 Sections)
{
	TInlineComponentArray<UAcAuthoredPropComponent*> Props(Source.GetOwner());
	for (UAcAuthoredPropComponent* Prop : Props)
	{
		if (Prop->Source != &Source || AcAuthoredProp::Role(Prop->Identity) != AcAuthoredProp::ERole::Chandelier) { continue; }
		Prop->ChainSections = FMath::Max(Sections, 0);
		if (!Prop->Parts.IsEmpty()) { Prop->PlaceChandelierChain(); }
	}
}

void UAcAuthoredPropComponent::PlaceChandelierChain()
{
	if (Parts.Num() <= AcChandelierPlateFirstPart || !IsValid(Source)) { return; }
	const FTransform Mount = PartMount();
	// The plate rises a section's length for every section hung under it, so the top section hangs from it as
	// the first hangs from the ceiling eye.
	const FTransform Raised(FVector(0.0, 0.0, ChainSections * AcChandelierChain::SectionCm));
	for (int32 Index = AcChandelierPlateFirstPart; Index < Parts.Num(); ++Index)
	{
		Parts[Index]->SetRelativeTransform(Raised * Mount);
	}
	if (ChainSections == 0)
	{
		if (DropChain)
		{
			DropChain->DestroyComponent();
			DropChain = nullptr;
		}
		return;
	}
	if (!DropChain)
	{
		UStaticMesh* Link = AcTownDecorationAssets::Resolve<UStaticMesh>(AcChandelierLinkPath);
		if (!Link)
		{
			UE_LOG(LogAcBridge, Warning, TEXT("Chandelier %s: no drop chain mesh %s"), *Source->GetPathName(), AcChandelierLinkPath);
			return;
		}
		DropChain = NewObject<UInstancedStaticMeshComponent>(GetOwner());
		GetOwner()->AddInstanceComponent(DropChain);
		DropChain->SetupAttachment(Source);
		DropChain->SetMobility(EComponentMobility::Movable);
		DropChain->SetStaticMesh(Link);
		DropChain->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		DropChain->SetCollisionResponseToAllChannels(ECR_Ignore);
		AcUtil::OptOutOfCameraCollision(*DropChain);
		DropChain->SetGenerateOverlapEvents(false);
		DropChain->SetCanEverAffectNavigation(false);
		// A thin light housing, as the chandelier's own parts are (AcAuthoredProp::IsThinLightHousing).
		DropChain->SetAffectDistanceFieldLighting(false);
		DropChain->SetAffectDynamicIndirectLighting(false);
		DropChain->ComponentTags.Add(TEXT("MattekarAuthoredProp"));
		AcDungeonAmbientChannels::SelectProp(*DropChain);
		DropChain->SetVisibility(false);
		DropChain->SetRelativeTransform(Mount);
		DropChain->RegisterComponent();
	}
	DropChain->ClearInstances();
	for (int32 Section = 0; Section < ChainSections; ++Section)
	{
		DropChain->AddInstance(FTransform(FVector(0.0, 0.0, Section * AcChandelierChain::SectionCm)), false);
	}
}

void UAcAuthoredPropComponent::UpdateChandelierSway(bool bEnabled, bool bEffects)
{
	if (AcAuthoredProp::Role(Identity) != AcAuthoredProp::ERole::Chandelier || Parts.Num() <= AcChandelierPlateFirstPart ||
		!IsValid(Source))
	{
		return;
	}
	if (DropChain) { DropChain->SetVisibility(bEnabled && Parts[0]->GetVisibleFlag()); }
	const APlayerController* Controller = GetWorld()->GetFirstPlayerController();
	const APlayerCameraManager* Camera = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
	const FTransform Mount = PartMount();
	// Only a dungeon's breeze swings it: a building's room is sheltered, as its plants are, and the weather's wind
	// moving a tavern's chandelier read wrong. Retail's own flames stay where its particle program draws them, so
	// only the kit's flames, which burn on the cups, let it swing (Effects Remastered, its own program). Out of
	// reach it hangs straight.
	const bool bSway = bEnabled && bEffects && FlameCups && FlamePrimitives.IsEmpty() && Camera &&
		UAcLightingController::IsPlayerInDungeon() && !UAcSetupLightService::IsOutdoorPlacement(*GetOwner()) &&
		FVector::DistSquared(Camera->GetCameraLocation(), Source->GetComponentLocation()) <=
			AcChandelierSwayReachCm * AcChandelierSwayReachCm;
	if (!bSway)
	{
		if (bChandelierSwaying)
		{
			for (int32 Index = 0; Index < AcChandelierPlateFirstPart; ++Index) { Parts[Index]->SetRelativeTransform(Mount); }
			if (DropChain) { DropChain->SetRelativeTransform(Mount); }
			bChandelierSwaying = false;
		}
		return;
	}
	if (!WindCollection) { WindCollection = AcTownDecorationAssets::Resolve<UMaterialParameterCollection>(AcWeatherCollectionPath); }
	AcHangingSway::FWind Wind;
	AcWindWake::FState Wakes;
	if (const UMaterialParameterCollectionInstance* Weather =
		WindCollection ? GetWorld()->GetParameterCollectionInstance(WindCollection) : nullptr)
	{
		FLinearColor Value = FLinearColor::Transparent;
		if (Weather->GetVectorParameterValue(TEXT("BiomeWind"), Value)) { Wind.Wind = FVector2D(Value.R, Value.G); }
		if (Weather->GetVectorParameterValue(TEXT("WindPhaseOffset"), Value)) { Wind.PhaseOffset = FVector2D(Value.R, Value.G); }
		Weather->GetScalarParameterValue(TEXT("BiomeReducedMotion"), Wind.Reduced);
		AcWindWake::Read(*Weather, Wakes);
	}
	// It swings about the plate's underside, where the top of its chain hangs.
	const FVector Pivot(0.0, 0.0, AcChandelierChain::PivotZCm + ChainSections * AcChandelierChain::SectionCm);
	const FTransform KitToWorld = Mount * Source->GetComponentTransform();
	// The gust field is laid out in absolute world XY, so a rebase does not move it.
	const FVector Absolute = KitToWorld.TransformPosition(Pivot) + FVector(GetWorld()->OriginLocation);
	const FVector2D AbsoluteXY(Absolute.X, Absolute.Y);
	const AcHangingSway::FSwing Swing = AcHangingSway::Swing(Wind, AbsoluteXY,
		static_cast<float>(Pivot.Z - AcChandelierChain::RingZCm), static_cast<float>(GetWorld()->GetTimeSeconds()));
	FQuat Tilt = FQuat::Identity;
	const FVector Downwind = KitToWorld.InverseTransformVectorNoScale(FVector(Swing.Direction.X, Swing.Direction.Y, 0.0))
		.GetSafeNormal2D();
	if (!Downwind.IsZero())
	{
		// Turning about Cross(-Z, D) by a positive angle carries the bottom toward D.
		const FVector LeftOf(-Downwind.Y, Downwind.X, 0.0);
		Tilt = FQuat(FVector::CrossProduct(FVector::DownVector, Downwind), Swing.Along) *
			FQuat(FVector::CrossProduct(FVector::DownVector, LeftOf), Swing.Across);
	}
	// A spell flying past beneath kicks the body (#4951), which swings back and rings down at its pendulum's rate.
	const float LengthCm = static_cast<float>(Pivot.Z - AcChandelierChain::RingZCm);
	const FVector2D Kick = AcWindWake::Push(Wakes, KitToWorld.TransformPosition(FVector(0.0, 0.0, AcChandelierChain::RingZCm)),
		AcWindSqrt(980.0f / LengthCm) / 6.2831853f) * AcChandelierWakeRadians * (1.0f - AcWindClamp(Wind.Reduced));
	if (!Kick.IsNearlyZero())
	{
		const FVector Toward = KitToWorld.InverseTransformVectorNoScale(FVector(Kick.X, Kick.Y, 0.0)).GetSafeNormal2D();
		const float Angle = FMath::Min(static_cast<float>(Kick.Size()), AcChandelierWakeMaxRadians);
		if (!Toward.IsZero())
		{
			Tilt = FQuat(FVector::CrossProduct(FVector::DownVector, Toward), Angle) * Tilt;
		}
	}
	const FTransform Hang(Tilt, Pivot - Tilt.RotateVector(Pivot));
	for (int32 Index = 0; Index < AcChandelierPlateFirstPart; ++Index) { Parts[Index]->SetRelativeTransform(Hang * Mount); }
	if (DropChain) { DropChain->SetRelativeTransform(Hang * Mount); }
	bChandelierSwaying = true;
}
