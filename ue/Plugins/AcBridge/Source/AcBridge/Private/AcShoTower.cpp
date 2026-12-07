#include "AcShoTower.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcAuthoredPropComponent.h"
#include "AcShoSmith.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

bool AcShoTower::IsExterior(uint32 Identity)
{
	return Identity == ExteriorId || Identity == PagodaExteriorId;
}

bool AcShoTower::IsPagodaRoom(uint32 Shape)
{
	return Shape >= 0x05620000 && Shape <= 0x05620014;
}

bool AcShoTower::IsRoom(uint32 Shape)
{
	return (Shape >= 0x03630000 && Shape <= 0x0363000E) || IsPagodaRoom(Shape);
}

bool AcShoTower::IsStair(uint32 Identity)
{
	return Identity == InnerStairId || Identity == EntryStairId;
}

TArray<FSoftObjectPath> AcShoTower::AssetPaths()
{
	return {AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_exterior")),
		AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_roof_lower")),
		AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_roof_upper")),
		AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"))};
}

TArray<FSoftObjectPath> AcShoTower::InteriorAssetPaths()
{
	TArray<FSoftObjectPath> Paths;
	for (uint32 Shape = 0x03630000; Shape <= 0x0363000E; ++Shape)
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + FString::Printf(TEXT("SM_room_%08X"), Shape)));
	}
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_stair_020002F7")));
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_stair_020002F8")));
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden")));
	return Paths;
}

static FString TowerRoomPath(uint32 Shape)
{
	if (AcShoTower::IsPagodaRoom(Shape))
	{
		// Shared returns retain the corrected native room ownership.
		static constexpr uint32 Matches[] = {0x03630000, 0x03630001, 0, 0, 0x03630007,
			0x03630008, 0x03630009, 0x0363000A, 0x0363000B, 0, 0, 0x03630004,
			0x03630005, 0x0363000C, 0x0363000D, 0x03630002, 0x0363000E, 0, 0, 0, 0};
		if (const uint32 MatchedShape = Matches[Shape - 0x05620000])
		{
			return FString(AcShoTower::AssetRoot) + FString::Printf(TEXT("SM_room_%08X"), MatchedShape);
		}
		return FString(AcShoTower::PagodaAssetRoot) + FString::Printf(TEXT("SM_room_%08X"), Shape);
	}
	return FString(AcShoTower::AssetRoot) + FString::Printf(TEXT("SM_room_%08X"), Shape);
}

TArray<FSoftObjectPath> AcShoTower::PagodaInteriorAssetPaths()
{
	TArray<FSoftObjectPath> Paths;
	for (uint32 Shape = 0x05620000; Shape <= 0x05620014; ++Shape)
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(TowerRoomPath(Shape)));
	}
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden")));
	return Paths;
}

static void AttachTowerShapes(UMeshComponent& Source, const TArray<FString>& Paths, FName BoundTag,
	const FTransform& Frame)
{
	if (!Source.GetOwner() || Source.ComponentHasTag(BoundTag))
	{
		return;
	}
	UMaterialInterface* Hidden = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"));
	if (!Hidden)
	{
		return;
	}
	TArray<UStaticMesh*> Meshes;
	for (const FString& Path : Paths)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(Path);
		if (!Mesh || Mesh->GetStaticMaterials().IsEmpty() ||
			Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; }))
		{
			return;
		}
		Meshes.Add(Mesh);
	}
	const FTransform RelativeFrame = Frame.GetRelativeTransform(Source.GetComponentTransform());
	for (UStaticMesh* Mesh : Meshes)
	{
		if (UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource, NAME_None, RelativeFrame))
		{
			Detail->ComponentTags.Add(TEXT("ShoTowerAuthored"));
		}
		else
		{
			return;
		}
	}
	for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
	{
		UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Hidden);
	}
	Source.ComponentTags.Add(BoundTag);
}

void AcShoTower::AttachExterior(UMeshComponent& Source, uint32 Identity)
{
	if (IsExterior(Identity) && !Source.ComponentHasTag(TEXT("ShoTowerBound")))
	{
		AttachTowerShapes(Source, {FString(AssetRoot) + TEXT("SM_exterior"), FString(AssetRoot) + TEXT("SM_roof_lower"),
			FString(AssetRoot) + TEXT("SM_roof_upper")}, TEXT("ShoTowerBound"), Source.GetComponentTransform());
		if (Source.ComponentHasTag(TEXT("ShoTowerBound")))
		{
			if (UWorld* World = Source.GetWorld())
			{
				UAcAuthoredPropComponent::RefreshShoLanternMounts(*World);
			}
		}
	}
}

void AcShoTower::AttachRoom(UStaticMeshComponent& Source, uint32 Shape, const FTransform& UnshrunkFrame)
{
	if (IsRoom(Shape) && Source.GetStaticMesh())
	{
		const bool bPagoda = IsPagodaRoom(Shape);
		AttachTowerShapes(Source, {TowerRoomPath(Shape)}, bPagoda ? TEXT("ShoPagodaInteriorBound") : TEXT("ShoTowerInteriorBound"),
			bPagoda ? UnshrunkFrame : Source.GetComponentTransform());
	}
}

void AcShoTower::ReposePagodaRoom(UStaticMeshComponent& Source, const FTransform& UnshrunkFrame)
{
	if (!Source.ComponentHasTag(TEXT("ShoPagodaInteriorBound")))
	{
		return;
	}
	const FTransform RelativeFrame = UnshrunkFrame.GetRelativeTransform(Source.GetComponentTransform());
	for (USceneComponent* Child : Source.GetAttachChildren())
	{
		if (Child && Child->ComponentHasTag(TEXT("ShoTowerAuthored")))
		{
			Child->SetRelativeTransform(RelativeFrame);
		}
	}
}
