#include "AcGharundimTerraceInterior.h"
#include "AcAuthoredPropComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

static constexpr const TCHAR* TerraceSharedBazaarRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/BazaarInterior/");
static constexpr const TCHAR* TerraceCeilingPath = TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/Bazaar/M_native_timber");
static const TCHAR* TerraceRoomPieces[] = {
	TEXT("SideRoom"), TEXT("StairHead"), TEXT("StairRoom"), TEXT("Hall"), TEXT("StairDoor"),
	TEXT("Shop"), TEXT("ServiceRoom"), TEXT("UpperDoor"), TEXT("Counter"),
	TEXT("SideDoor"), TEXT("ServiceDoor"), TEXT("ShopOuterDoor"),
	TEXT("SideOuterDoor"), TEXT("ShopHallDoor")
};

static const TCHAR* TerracePropMesh(uint32 Model)
{
	switch (Model)
	{
	case 0x0200035B: return TEXT("PotBroad");
	case 0x0200035E: return TEXT("PotTall");
	case 0x0200036E: return TEXT("PotBanded");
	case 0x02000368: return TEXT("LowTable");
	case 0x02000369: return TEXT("LowTableSmall");
	case 0x02000116: return TEXT("Basin");
	case 0x02000333: return TEXT("TurningStair");
	default: return nullptr;
	}
}

bool AcGharundimTerraceInterior::IsRoom(uint32 Shape)
{
	return Shape >= 0x03AD0000 && Shape <= 0x03AD000D;
}

bool AcGharundimTerraceInterior::Matches(uint32 Shape, const TArray<uint32>& Surfaces)
{
	return IsRoom(Shape) && Surfaces.Contains(0x0800071D) &&
		Surfaces.Contains(0x08000719) && Surfaces.Contains(0x0800071B) && Surfaces.Contains(0x080004BB);
}

TArray<FSoftObjectPath> AcGharundimTerraceInterior::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const TCHAR* Name : TerraceRoomPieces)
	{
		if (Name) { Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_") + Name)); }
	}
	Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_Basin")));
	Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_TurningStair")));
	Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_WallLantern")));
	Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_BlueFlame")));
	for (const TCHAR* Name : {TEXT("rough_plaster"), TEXT("hall_plaster"), TEXT("hall_ceiling"),
		TEXT("hall_stone"), TEXT("lower_tread"), TEXT("lower_stringer")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("M_") + Name));
	}
	Result.Add(AcTownDecorationAssets::ObjectPath(TerraceCeilingPath));
	for (const TCHAR* Name : {TEXT("SM_PotBroad"), TEXT("SM_PotTall"), TEXT("SM_PotBanded"),
		TEXT("SM_LowTable"), TEXT("SM_LowTableSmall"), TEXT("M_stone"), TEXT("M_upper_stair_timber")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(TerraceSharedBazaarRoot) + Name));
	}
	return Result;
}

static bool IsTerraceInteriorAvailable()
{
	for (const FSoftObjectPath& Path : AcGharundimTerraceInterior::AssetPaths())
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

void AcGharundimTerraceInterior::AttachRoom(UStaticMeshComponent& Source, uint32 Shape,
	const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces)
{
	if (!Matches(Shape, Surfaces) || !Source.GetStaticMesh() || !Source.GetOwner() ||
		Source.ComponentHasTag(TEXT("GharundimTerraceInteriorBound")) || !IsTerraceInteriorAvailable()) { return; }
	for (const TPair<FName, int32>& Entry : Slots)
	{
		if (!Surfaces.IsValidIndex(Entry.Value)) { continue; }
		FString Path;
		switch (Surfaces[Entry.Value])
		{
		case 0x08000719: case 0x0800071B: case 0x0800071C:
			Path = FString(AssetRoot) + (Shape == 0x03AD0003 ? TEXT("M_hall_plaster") : TEXT("M_rough_plaster")); break;
		case 0x080001C9:
			Path = Shape == 0x03AD0003 ? FString(AssetRoot) + TEXT("M_hall_ceiling") : TerraceCeilingPath; break;
		case 0x080004BB:
			Path = Shape == 0x03AD0003 ? FString(AssetRoot) + TEXT("M_hall_stone")
				: FString(TerraceSharedBazaarRoot) + TEXT("M_stone"); break;
		default: break;
		}
		if (!Path.IsEmpty())
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Source.GetMaterialIndex(Entry.Key),
				AcTownDecorationAssets::Resolve<UMaterialInterface>(Path));
		}
	}
	// Each piece follows the owning cell's pose, visibility and streaming lifetime. The cell stays the
	// room's Lumen proxy (drawn, or hidden but lit), so the piece adds no second field or cards (#4127).
	if (const TCHAR* Name = TerraceRoomPieces[Shape - 0x03AD0000])
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AssetRoot) + TEXT("SM_") + Name);
		if (UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::SourceProxy))
		{
			Detail->ComponentTags.Add(TEXT("GharundimTerraceInteriorAuthored"));
			// These complete authored linings replace the old plaster reveal too.
			if (Shape == 0x03AD0007 || Shape == 0x03AD0008 || Shape == 0x03AD000B || Shape == 0x03AD000C)
			{
				UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::SourceProxy);
			}
		}
	}
	Source.ComponentTags.Add(TEXT("GharundimTerraceInteriorBound"));
}

void AcGharundimTerraceInterior::AttachProp(UStaticMeshComponent& Source, uint32 Shape,
	uint32 Model, const TArray<uint32>& Surfaces)
{
	if (!Matches(Shape, Surfaces) || !Source.GetStaticMesh() || !Source.GetOwner() ||
		Source.ComponentHasTag(TEXT("GharundimTerraceInteriorBound")) || !IsTerraceInteriorAvailable()) { return; }
	if (Model == 0x02000332)
	{
		// Fit the visual beside the worked jamb. The far edge and native physics
		// stay fixed; the 19 cm inset is confined to this terrace stair identity.
		const FTransform Fit(FQuat::Identity, FVector(0, 9.5, 0), FVector(1, 180.0 / 199.0, 1));
		UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Source.GetStaticMesh(), EAcPresentationLighting::SourceProxy, NAME_None, Fit);
		if (!Detail) { return; }
		for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
		{
			Detail->SetMaterial(Slot, AcTownDecorationAssets::Resolve<UMaterialInterface>(
				FString(AssetRoot) + (Slot == 0 ? TEXT("M_lower_tread") : TEXT("M_lower_stringer"))));
		}
		Detail->ComponentTags.Add(TEXT("GharundimTerraceInteriorAuthored"));
		UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::SourceProxy);
	}
	else if (const TCHAR* Name = TerracePropMesh(Model))
	{
		const bool bBasin = Model == 0x02000116;
		if (bBasin && Shape != 0x03AD0003) { return; }
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(
			FString(bBasin || Model == 0x02000333 ? AssetRoot : TerraceSharedBazaarRoot) + TEXT("SM_") + Name);
		if (UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::SourceProxy))
		{
			Detail->ComponentTags.Add(TEXT("GharundimTerraceInteriorAuthored"));
			// The room's own amphora wins over the global Meshy prop here.
			UAcAuthoredPropComponent::Release(Source);
			UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::SourceProxy);
		}
	}
	else { return; }
	Source.ComponentTags.Add(TEXT("GharundimTerraceInteriorBound"));
}
