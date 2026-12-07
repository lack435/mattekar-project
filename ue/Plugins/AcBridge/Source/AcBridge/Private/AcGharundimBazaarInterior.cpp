#include "AcGharundimBazaarInterior.h"
#include "AcAuthoredPropComponent.h"
#include "AcContainedWaterComponent.h"
#include "AcContainedWaterProfiles.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

static const TCHAR* RoomPieces[] = {
	TEXT("RoomDome"), TEXT("RoomEastLower"), TEXT("RoomEastUpper"),
	TEXT("RoomEntryLower"), TEXT("RoomEntryUpper"), TEXT("RoomHallLower"),
	TEXT("RoomHallUpper"), TEXT("RoomPassageEast"), TEXT("RoomPassageWest"),
	TEXT("RoomRearLower"), TEXT("RoomRearUpper"), TEXT("RoomStairEast"),
	TEXT("RoomStairWest"), TEXT("RoomWestLower"), TEXT("RoomWestUpper")
};

static const TCHAR* PropMesh(uint32 Model)
{
	switch (Model)
	{
	case 0x0200035E: return TEXT("PotTall");
	case 0x0200035B: return TEXT("PotBroad");
	case 0x0200036E: return TEXT("PotBanded");
	case 0x02000368: return TEXT("LowTable");
	case 0x02000369: return TEXT("LowTableSmall");
	case 0x0200027B: return TEXT("Fountain");
	default: return nullptr;
	}
}

bool AcGharundimBazaarInterior::IsRoom(uint32 Shape)
{
	return Shape >= 0x03B10000 && Shape <= 0x03B1001E;
}

bool AcGharundimBazaarInterior::Matches(uint32 Shape, const TArray<uint32>& Surfaces)
{
	return IsRoom(Shape) && Surfaces.Contains(0x0800071D) && Surfaces.Contains(0x08000720) &&
		Surfaces.Contains(0x08000719) && Surfaces.Contains(0x080004BB);
}

TArray<FSoftObjectPath> AcGharundimBazaarInterior::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const TCHAR* Name : RoomPieces)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_") + Name));
	}
	for (const uint32 Model : {0x0200035EU, 0x0200035BU, 0x0200036EU, 0x02000368U,
		0x02000369U, 0x0200027BU})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_") + PropMesh(Model)));
	}
	for (const TCHAR* Role : {TEXT("plaster"), TEXT("timber"), TEXT("stone_service_mask"),
		TEXT("dome_hidden"), TEXT("stair_wall"), TEXT("corridor_wall"), TEXT("upper_stair_timber")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("M_") + Role));
	}
	return Result;
}

static bool IsAvailable()
{
	// Native surfaces remain intact if any part of the optional family is absent.
	for (const FSoftObjectPath& Path : AcGharundimBazaarInterior::AssetPaths())
	{
		UObject* Asset = Path.ResolveObject();
		if (!Asset) { return false; }
		if (const UStaticMesh* Mesh = Cast<UStaticMesh>(Asset); Mesh &&
			(Mesh->GetStaticMaterials().IsEmpty() || Mesh->GetStaticMaterials().ContainsByPredicate(
				[](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; })))
		{
			return false;
		}
	}
	return true;
}

static UMaterialInterface* Finish(const TCHAR* Role)
{
	return AcTownDecorationAssets::Resolve<UMaterialInterface>(
		FString(AcGharundimBazaarInterior::AssetRoot) + TEXT("M_") + Role);
}

static bool IsStairShell(const FBox& Box)
{
	const FVector Center = Box.GetCenter();
	const FVector Extent = Box.GetExtent();
	return FMath::Abs(Center.X) - Extent.X >= 250 && FMath::Abs(Center.X) + Extent.X <= 726 &&
		Box.Min.Y >= 249 && Box.Max.Y <= 726 && Box.Max.Z <= 601;
}

static bool IsUpperCorridor(const FBox& Box)
{
	const FVector Center = Box.GetCenter();
	const FVector Extent = Box.GetExtent();
	return FMath::Abs(Center.X) - Extent.X >= 249 && FMath::Abs(Center.X) + Extent.X <= 726 &&
		Box.Min.Y >= -726 && Box.Max.Y <= -249 && Box.Min.Z >= 319 && Box.Max.Z <= 601;
}

void AcGharundimBazaarInterior::AttachRoom(UStaticMeshComponent& Source, uint32 Shape,
	const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces)
{
	if (!Matches(Shape, Surfaces) || !Source.GetStaticMesh() || !Source.GetOwner() ||
		Source.ComponentHasTag(TEXT("GharundimInteriorBound")) || !IsAvailable()) { return; }
	const FBox Box = Source.GetStaticMesh()->GetBounds().GetBox();
	const FVector Center = Box.GetCenter();
	const FVector Extent = Box.GetExtent();
	const bool bStairs = IsStairShell(Box);
	const bool bCorridor = IsUpperCorridor(Box);
	const bool bUpperRoom = Extent.Z > 250 && ((FMath::Abs(Center.X) < 1 && Extent.Y > 200) ||
		(FMath::Abs(Center.Y) < 1 && Extent.X > 200));
	const bool bDome = Box.Min.Z >= 899 && FMath::Abs(Extent.X - 500) < 1 && FMath::Abs(Extent.Y - 500) < 1;
	for (const TPair<FName, int32>& Entry : Slots)
	{
		if (!Surfaces.IsValidIndex(Entry.Value)) { continue; }
		const TCHAR* Role = nullptr;
		switch (Surfaces[Entry.Value])
		{
		case 0x080001C8: case 0x080001C9: Role = bCorridor ? TEXT("upper_stair_timber") : TEXT("timber"); break;
		case 0x08000604: case 0x08000719: case 0x0800071B:
		case 0x0800071C: case 0x08000721: Role = TEXT("plaster"); break;
		case 0x080004BB: Role = TEXT("stone_service_mask"); break;
		case 0x08000720:
			if (bStairs) { Role = TEXT("stair_wall"); }
			else if (bCorridor) { Role = TEXT("corridor_wall"); }
			else if (bUpperRoom || bDome) { Role = TEXT("dome_hidden"); }
			break;
		default: break;
		}
		if (Role)
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Source.GetMaterialIndex(Entry.Key), Finish(Role));
		}
	}
	if (Shape == 0x03B10019)
	{
		// Separate closed pieces keep their own bounds and LODs. The central hall
		// owns their shared building frame and streaming lifetime exactly once.
		// The native cells stay the hall's Lumen proxy: the pieces add no second field or cards (#4127).
		for (const TCHAR* Name : RoomPieces)
		{
			UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AssetRoot) + TEXT("SM_") + Name);
			if (UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::SourceProxy))
			{
				Detail->ComponentTags.Add(TEXT("GharundimInteriorAuthored"));
			}
		}
	}
	Source.ComponentTags.Add(TEXT("GharundimInteriorBound"));
}

void AcGharundimBazaarInterior::AttachProp(UStaticMeshComponent& Source, uint32 Shape,
	uint32 Model, const TArray<uint32>& Surfaces)
{
	if (!Matches(Shape, Surfaces) || !Source.GetStaticMesh() || !Source.GetOwner() ||
		Source.ComponentHasTag(TEXT("GharundimInteriorBound")) || !IsAvailable()) { return; }
	if (Model == 0x02000340 || Model == 0x02000341)
	{
		for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Finish(TEXT("upper_stair_timber")));
		}
	}
	else if (const TCHAR* Name = PropMesh(Model))
	{
		// This shared fountain is replaced only in the matching bazaar hall.
		if (Model == 0x0200027B && Shape != 0x03B10019) { return; }
		// The authored basin is empty without the contained-water kit: retail's fountain stays.
		if (Model == 0x0200027B && !UAcContainedWaterComponent::AreAssetsReady()) { return; }
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AssetRoot) + TEXT("SM_") + Name);
		if (UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::SourceProxy))
		{
			if (Model == 0x0200027B)
			{
				// The basin's water is the contained-water kit's (#4180), drawn while the fountain is.
				UAcContainedWaterComponent::Attach(*Detail, FTransform::Identity, AcContainedWater::BazaarFountain());
			}
			Detail->ComponentTags.Add(TEXT("GharundimInteriorAuthored"));
			// The room's own amphora wins over the global Meshy prop here.
			UAcAuthoredPropComponent::Release(Source);
			UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::SourceProxy);
		}
	}
	else { return; }
	Source.ComponentTags.Add(TEXT("GharundimInteriorBound"));
}
