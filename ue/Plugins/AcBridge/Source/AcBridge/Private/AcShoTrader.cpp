#include "AcShoTrader.h"
#include "AcAuthoredPropComponent.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcShoSmith.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

static bool IsTraderMeshReady(const UStaticMesh* Mesh)
{
	return Mesh && !Mesh->GetStaticMaterials().IsEmpty() &&
		!Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; });
}

bool AcShoTrader::IsRoom(uint32 Shape)
{
	return Shape >= 0x03A60000 && Shape <= 0x03A6001E;
}

TArray<FSoftObjectPath> AcShoTrader::AssetPaths()
{
	return {AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_exterior")),
		AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"))};
}

TArray<FSoftObjectPath> AcShoTrader::InteriorAssetPaths()
{
	TArray<FSoftObjectPath> Paths;
	for (uint32 Shape = 0x03A60000; Shape <= 0x03A6001E; ++Shape)
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + FString::Printf(TEXT("SM_room_%08X"), Shape)));
	}
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden")));
	return Paths;
}

bool AcShoTrader::IsReady()
{
	return IsTraderMeshReady(AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AssetRoot) + TEXT("SM_exterior"))) &&
		AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"));
}

bool AcShoTrader::MatchesCorner(const FVector& Position)
{
	return FMath::IsNearlyEqual(FMath::Abs(Position.X), 1150.0, 1.0) &&
		FMath::IsNearlyEqual(FMath::Abs(Position.Y), 1150.0, 1.0) &&
		FMath::IsNearlyEqual(Position.Z, 860.0, 1.0);
}

bool AcShoTrader::IsTraderCorner(const FAcScenePlacement& Prop, const TArray<FAcScenePlacement>& Placements)
{
	if (Prop.ModelId != CornerId)
	{
		return false;
	}
	for (const FAcScenePlacement& Building : Placements)
	{
		if (Building.ModelId == ExteriorId && Building.Scale > 0)
		{
			const FVector Local = Building.AcRot.UnrotateVector(Prop.AcPos - Building.AcPos) * (100.0 / Building.Scale);
			if (MatchesCorner(FVector(Local.X, -Local.Y, Local.Z)))
			{
				return true;
			}
		}
	}
	return false;
}

static void AttachTraderShape(UMeshComponent& Source, const FString& Name, FName BoundTag)
{
	if (!Source.GetOwner() || Source.ComponentHasTag(BoundTag))
	{
		return;
	}
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcShoTrader::AssetRoot) + Name);
	UMaterialInterface* Hidden = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"));
	if (!IsTraderMeshReady(Mesh) || !Hidden)
	{
		return;
	}
	if (UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource))
	{
		Detail->ComponentTags.Add(TEXT("ShoTraderAuthored"));
		for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Hidden);
		}
		Source.ComponentTags.Add(BoundTag);
	}
}

void AcShoTrader::AttachExterior(UMeshComponent& Source, uint32 Identity)
{
	if (Identity == ExteriorId && !Source.ComponentHasTag(TEXT("ShoTraderBound")))
	{
		AttachTraderShape(Source, TEXT("SM_exterior"), TEXT("ShoTraderBound"));
		if (Source.ComponentHasTag(TEXT("ShoTraderBound")))
		{
			if (UWorld* World = Source.GetWorld()) { UAcAuthoredPropComponent::RefreshShoLanternMounts(*World); }
		}
	}
}

void AcShoTrader::AttachRoom(UStaticMeshComponent& Source, uint32 Shape)
{
	if (IsRoom(Shape) && Source.GetStaticMesh())
	{
		AttachTraderShape(Source, FString::Printf(TEXT("SM_room_%08X"), Shape), TEXT("ShoTraderInteriorBound"));
	}
}
