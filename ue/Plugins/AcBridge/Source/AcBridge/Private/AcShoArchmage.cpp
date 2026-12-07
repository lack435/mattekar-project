#include "AcShoArchmage.h"

#include "AcAuthoredPropComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcShoSmith.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

static uint32 ExteriorGeneration = 1;

uint32 AcShoArchmage::GetExteriorGeneration()
{
	return ExteriorGeneration;
}

static bool IsArchmageMeshReady(const UStaticMesh* Mesh)
{
	return Mesh && !Mesh->GetStaticMaterials().IsEmpty() &&
		!Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; });
}

bool AcShoArchmage::IsRoom(uint32 Shape)
{
	return Shape >= 0x03330000 && Shape <= 0x03330009;
}

TArray<FSoftObjectPath> AcShoArchmage::AssetPaths()
{
	return {AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_exterior")),
		AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"))};
}

TArray<FSoftObjectPath> AcShoArchmage::InteriorAssetPaths()
{
	TArray<FSoftObjectPath> Paths;
	for (uint32 Shape = 0x03330000; Shape <= 0x03330009; ++Shape)
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + FString::Printf(TEXT("SM_room_%08X"), Shape)));
	}
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden")));
	return Paths;
}

bool AcShoArchmage::IsReady()
{
	return IsArchmageMeshReady(AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AssetRoot) + TEXT("SM_exterior"))) &&
		AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"));
}

bool AcShoArchmage::MatchesCorner(const FVector& Position)
{
	static const FVector Corners[] = {
		FVector(-575, -575, 540), FVector(75, -575, 540), FVector(-575, 75, 540), FVector(75, 75, 540),
		FVector(425, 25, 390), FVector(425, -525, 390), FVector(675, 25, 290), FVector(675, -525, 290),
		FVector(25, 472.5, 390), FVector(-525, 475, 390), FVector(25, 890, 290), FVector(-525, 890, 290)};
	for (const FVector& Corner : Corners)
	{
		if (Position.Equals(Corner, 1.0))
		{
			return true;
		}
	}
	return false;
}

bool AcShoArchmage::FindDoorMount(const FVector& Position, FTransform& OutMount)
{
	if (Position.Equals(FVector(502.5, 4, 2.5), 1.0) || Position.Equals(FVector(-249.8, 867.5, 2.5), 1.0))
	{
		OutMount = FTransform(FQuat::Identity, FVector(0, 26, 0));
		return true;
	}
	if (Position.Equals(FVector(502.5, -502.5, 2.5), 1.0))
	{
		OutMount = FTransform(FQuat::Identity, FVector(0, -26, 0));
		return true;
	}
	return false;
}

bool AcShoArchmage::IsArchmageCorner(const FAcScenePlacement& Prop, const TArray<FAcScenePlacement>& Placements)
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

static void AttachArchmageShape(UMeshComponent& Source, const FString& Name, FName BoundTag)
{
	if (!Source.GetOwner() || Source.ComponentHasTag(BoundTag))
	{
		return;
	}
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcShoArchmage::AssetRoot) + Name);
	UMaterialInterface* Hidden = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"));
	if (!IsArchmageMeshReady(Mesh) || !Hidden)
	{
		return;
	}
	if (UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource))
	{
		Detail->ComponentTags.Add(TEXT("ShoArchmageAuthored"));
		for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Hidden);
		}
		Source.ComponentTags.Add(BoundTag);
	}
}

void AcShoArchmage::AttachExterior(UMeshComponent& Source, uint32 Identity)
{
	if (Identity == ExteriorId && !Source.ComponentHasTag(TEXT("ShoArchmageBound")))
	{
		AttachArchmageShape(Source, TEXT("SM_exterior"), TEXT("ShoArchmageBound"));
		if (Source.ComponentHasTag(TEXT("ShoArchmageBound")))
		{
			++ExteriorGeneration;
			if (UWorld* World = Source.GetWorld())
			{
				UAcAuthoredPropComponent::RefreshShoLanternMounts(*World);
			}
		}
	}
}

void AcShoArchmage::AttachRoom(UStaticMeshComponent& Source, uint32 Shape)
{
	if (IsRoom(Shape) && Source.GetStaticMesh())
	{
		AttachArchmageShape(Source, FString::Printf(TEXT("SM_room_%08X"), Shape), TEXT("ShoArchmageInteriorBound"));
	}
}
