#include "AcGharundimSmith.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

static constexpr const TCHAR* SmithSharedRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/");
static const TCHAR* SmithRoomPieces[] = {
	TEXT("Workyard"), TEXT("Workshop"), TEXT("Lobby"), TEXT("FrontDoor"), TEXT("RearDoor"),
	nullptr, TEXT("UpperRoom"), TEXT("ServiceWindow"), TEXT("LowPassage"), TEXT("InnerDoor"),
	TEXT("YardWindow"), TEXT("UpperDoor"), TEXT("WorkshopDoor"), TEXT("RearRoom")
};

bool AcGharundimSmith::IsRoom(uint32 Shape)
{
	return Shape >= 0x03B20000 && Shape <= 0x03B2000D;
}

bool AcGharundimSmith::Matches(uint32 Shape, const TArray<uint32>& Surfaces)
{
	return IsRoom(Shape) && Surfaces.Contains(0x080004BB) && Surfaces.Contains(0x0800071D);
}

static bool IsSmithOpening(uint32 Shape)
{
	return Shape == 0x03B20003 || Shape == 0x03B20004 || Shape == 0x03B20007 ||
		Shape == 0x03B20008 || Shape == 0x03B20009 || Shape == 0x03B2000A ||
		Shape == 0x03B2000B || Shape == 0x03B2000C;
}

static FString SmithSurfacePath(uint32 Shape, uint32 Surface)
{
	const bool bExterior = Shape == AcGharundimSmith::ExteriorId;
	const bool bPaved = Shape == 0x03B20000 || Shape == 0x03B20001 || Shape == 0x03B20008;
	const TCHAR* Relative = nullptr;
	switch (Surface)
	{
	case 0x080001C9: Relative = bExterior ? TEXT("Bazaar/M_native_timber") : TEXT("TerraceInterior/M_hall_ceiling"); break;
	case 0x08000372: Relative = bPaved ? TEXT("Smith/M_paving_grout") : TEXT("Terrace/M_viga_timber"); break;
	case 0x080004BB:
		Relative = bExterior ? TEXT("Bazaar/M_stone") : Shape == 0x03B20001
			? TEXT("Smith/M_workshop_stone") : TEXT("TerraceInterior/M_hall_stone"); break;
	case 0x0800071D: Relative = TEXT("BazaarInterior/M_floor_grout"); break;
	case 0x0800072D: Relative = TEXT("Bazaar/M_terracotta"); break;
	default:
		Relative = bExterior ? TEXT("Terrace/M_plaster") : IsSmithOpening(Shape)
			? TEXT("BazaarInterior/M_dome_hidden") : TEXT("TerraceInterior/M_rough_plaster"); break;
	}
	return FString(SmithSharedRoot) + Relative;
}

TArray<FSoftObjectPath> AcGharundimSmith::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_Exterior")));
	for (const TCHAR* Name : SmithRoomPieces)
	{
		if (Name) { Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_") + Name)); }
	}
	for (const TCHAR* Relative : {TEXT("Bazaar/M_native_timber"), TEXT("TerraceInterior/M_hall_ceiling"),
		TEXT("Smith/M_paving_grout"), TEXT("Terrace/M_viga_timber"), TEXT("Bazaar/M_stone"),
		TEXT("Smith/M_workshop_stone"), TEXT("TerraceInterior/M_hall_stone"),
		TEXT("BazaarInterior/M_floor_grout"), TEXT("Bazaar/M_terracotta"), TEXT("Terrace/M_plaster"),
		TEXT("BazaarInterior/M_dome_hidden"), TEXT("TerraceInterior/M_rough_plaster")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(SmithSharedRoot) + Relative));
	}
	return Result;
}

static bool IsSmithAvailable()
{
	for (const FSoftObjectPath& Path : AcGharundimSmith::AssetPaths())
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

void AcGharundimSmith::AttachExterior(UMeshComponent& Source, uint32 Identity)
{
	if (Identity != ExteriorId || !Source.GetOwner() || Source.ComponentHasTag(TEXT("GharundimSmithBound")) ||
		!IsSmithAvailable()) { return; }
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AssetRoot) + TEXT("SM_Exterior"));
	UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource);
	if (!Detail) { return; }
	Detail->ComponentTags.Add(TEXT("GharundimSmithAuthored"));
	for (const FName Slot : Source.GetMaterialSlotNames())
	{
		const FString Name = Slot.ToString();
		if (!Name.StartsWith(TEXT("surface_0x"))) { continue; }
		const uint32 Surface = FCString::Strtoui64(*Name.Mid(10), nullptr, 16);
		UAcHoltburgPresentationComponent::AddSurface(Source, Source.GetMaterialIndex(Slot),
			AcTownDecorationAssets::Resolve<UMaterialInterface>(SmithSurfacePath(Identity, Surface)));
	}
	Source.ComponentTags.Add(TEXT("GharundimSmithBound"));
}

void AcGharundimSmith::AttachRoom(UStaticMeshComponent& Source, uint32 Shape,
	const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces)
{
	if (!Matches(Shape, Surfaces) || !Source.GetStaticMesh() || !Source.GetOwner() ||
		Source.ComponentHasTag(TEXT("GharundimSmithBound")) || !IsSmithAvailable()) { return; }
	if (const TCHAR* Name = SmithRoomPieces[Shape - 0x03B20000])
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AssetRoot) + TEXT("SM_") + Name);
		UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource);
		if (!Detail) { return; }
		Detail->ComponentTags.Add(TEXT("GharundimSmithAuthored"));
	}
	for (const TPair<FName, int32>& Entry : Slots)
	{
		if (!Surfaces.IsValidIndex(Entry.Value)) { continue; }
		UAcHoltburgPresentationComponent::AddSurface(Source, Source.GetMaterialIndex(Entry.Key),
			AcTownDecorationAssets::Resolve<UMaterialInterface>(SmithSurfacePath(Shape, Surfaces[Entry.Value])));
	}
	Source.ComponentTags.Add(TEXT("GharundimSmithBound"));
}
