#include "AcShoInn.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcAuthoredPropComponent.h"
#include "AcShoSmith.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

TArray<FSoftObjectPath> AcShoInn::AssetPaths()
{
	return {AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_exterior")),
		AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"))};
}

bool AcShoInn::IsReady()
{
	const UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AssetRoot) + TEXT("SM_exterior"));
	return Mesh && !Mesh->GetStaticMaterials().IsEmpty() &&
		!Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; }) &&
		AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"));
}

bool AcShoInn::MatchesCorner(const FVector& Position)
{
	static const FVector Corners[] = {
		FVector(-1050, -1050, 350), FVector(-850, -950, 750), FVector(850, -950, 750), FVector(1050, -1050, 350),
		FVector(1050, 1050, 350), FVector(850, 850, 750), FVector(-850, 850, 750), FVector(-1050, 1050, 350)};
	for (const FVector& Corner : Corners)
	{
		if (Position.Equals(Corner, 1.0))
		{
			return true;
		}
	}
	return false;
}

bool AcShoInn::IsInnCorner(const FAcScenePlacement& Prop, const TArray<FAcScenePlacement>& Placements)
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

void AcShoInn::AttachExterior(UMeshComponent& Source, uint32 Identity)
{
	if (Identity != ExteriorId || !Source.GetOwner() || Source.ComponentHasTag(TEXT("ShoInnBound")) || !IsReady())
	{
		return;
	}
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AssetRoot) + TEXT("SM_exterior"));
	UMaterialInterface* Hidden = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"));
	if (UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource))
	{
		Detail->ComponentTags.Add(TEXT("ShoInnAuthored"));
		for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Hidden);
		}
		Source.ComponentTags.Add(TEXT("ShoInnBound"));
		if (UWorld* World = Source.GetWorld())
		{
			UAcAuthoredPropComponent::RefreshShoLanternMounts(*World);
		}
	}
}

bool AcShoInn::IsRoom(uint32 Shape)
{
	return Shape >= 0x03640000 && Shape <= 0x03640007;
}

TArray<FSoftObjectPath> AcShoInn::InteriorAssetPaths()
{
	TArray<FSoftObjectPath> Paths;
	for (uint32 Shape = 0x03640000; Shape <= 0x03640007; ++Shape)
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + FString::Printf(TEXT("SM_room_%08X"), Shape)));
	}
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_stair_020002FE")));
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden")));
	return Paths;
}

void AcShoInn::AttachRoom(UStaticMeshComponent& Source, uint32 Shape)
{
	if (!IsRoom(Shape) || !Source.GetStaticMesh() || !Source.GetOwner() || Source.ComponentHasTag(TEXT("ShoInnInteriorBound")))
	{
		return;
	}
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AssetRoot) + FString::Printf(TEXT("SM_room_%08X"), Shape));
	UMaterialInterface* Hidden = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"));
	if (!Mesh || Mesh->GetStaticMaterials().IsEmpty() ||
		Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; }) || !Hidden)
	{
		return;
	}
	if (UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource))
	{
		Detail->ComponentTags.Add(TEXT("ShoInnAuthored"));
		for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Hidden);
		}
		Source.ComponentTags.Add(TEXT("ShoInnInteriorBound"));
	}
}
