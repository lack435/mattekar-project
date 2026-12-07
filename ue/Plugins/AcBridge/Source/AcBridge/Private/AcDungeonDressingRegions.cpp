#include "AcDungeonDressing.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Util/AcMeshCollision.h"

const FAcDungeonRecipeKit* UAcDungeonDressing::FindRegionKit(const FAcEnvCell& Cell, const FAcEnvCellRegion& Region) const
{
	if (!Cell.Surfaces.IsValidIndex(Region.Slot)) { return nullptr; }
	const uint32 Surface = Cell.Surfaces[Region.Slot];
	return RecipeKits.FindByPredicate([&Region, Surface](const FAcDungeonRecipeKit& Kit)
	{
		return (Region.Kind == 1 && Kit.FloorSurfaces.Contains(Surface)) ||
			(Region.Kind == 2 && !Kit.CeilingPieces.IsEmpty() && Kit.CeilingSurfaces.Contains(Surface));
	});
}

bool UAcDungeonDressing::HasStyledFloor(const FAcEnvCell& Cell) const
{
	return AcSanctuaryDungeon::HasFloor(Cell) || Cell.Regions.ContainsByPredicate([this, &Cell](const FAcEnvCellRegion& Region)
	{
		return Region.Kind == 1 && FindRegionKit(Cell, Region);
	});
}

void UAcDungeonDressing::DressCeilings(UStaticMeshComponent& Shell, const FAcEnvCell& Cell, const TMap<FName, int32>& Slots)
{
	for (int32 Index = 0; Index < Cell.Regions.Num(); ++Index)
	{
		const FAcEnvCellRegion& Region = Cell.Regions[Index];
		const FAcDungeonRecipeKit* Kit = Region.Kind == 2 ? FindRegionKit(Cell, Region) : nullptr;
		// The ceiling slot must be one this shell draws.
		const FName* SlotName = Kit ? Slots.FindKey(Region.Slot) : nullptr;
		if (!SlotName || Shell.GetMaterialIndex(*SlotName) == INDEX_NONE) { continue; }
		const FName Tag(*FString::Printf(TEXT("MattekarDungeonRegion%d"), Index));
		if (Shell.ComponentHasTag(Tag)) { continue; }
		TArray<UStaticMesh*> Pieces;
		for (const FSoftObjectPath& Path : Kit->CeilingPieces)
		{
			UStaticMesh* Piece = Cast<UStaticMesh>(Path.ResolveObject());
			if (!Piece || Piece->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; }))
			{
				Pieces.Reset();
				break; // the whole set or none: never a ceiling without its beams
			}
			Pieces.Add(Piece);
		}
		if (Pieces.IsEmpty()) { continue; }
		// The pieces span the 10 m tile; drop them from their modelled height to the region's.
		const FTransform Frame(FVector(0, 0, Region.Height * 100.0 - Kit->CeilingPieceHeight));
		for (UStaticMesh* Piece : Pieces)
		{
			if (UStaticMeshComponent* Addition = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, Piece, EAcPresentationLighting::RetainSource, NAME_None, Frame))
			{
				Addition->ComponentTags.Add(TEXT("MattekarDungeonCeiling"));
				AcUtil::OptOutOfCameraCollision(*Addition);
			}
		}
		Shell.ComponentTags.Add(Tag);
	}
}
