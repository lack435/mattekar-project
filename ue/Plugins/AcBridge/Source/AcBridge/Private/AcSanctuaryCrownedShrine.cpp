#include "AcSanctuaryCrownedShrine.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

namespace
{
struct FCrownedPart
{
	uint32 Identity = 0;
	const TCHAR* Name = nullptr;
};
struct FCrownedSlot
{
	uint32 RepresentativeSurface = 0;
	int32 PaletteIndex = 0;
};
struct FCrownedRoom
{
	uint32 Identity = 0;
	TArray<uint32> Palette;
	TArray<FCrownedSlot> Slots;
};
}

static constexpr const TCHAR* CrownedStructureRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/");
static constexpr const TCHAR* CrownedShrineRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/CrownedShrine/");
#include "AcSanctuaryCrownedShrineData.inl"
static const TCHAR* CrownedSharedFinishes[] = {
	TEXT("Hilltop/M_1"), TEXT("Hilltop/M_2"), TEXT("Coastal/M_Stair"), TEXT("Coastal/M_Foundation"),
	TEXT("Coastal/M_NativeIron"), TEXT("Coastal/M_Paving"), TEXT("Coastal/M_Plaque"), TEXT("Coastal/M_Roof"),
	TEXT("Coastal/M_Stone"), TEXT("Coastal/M_Iron"), TEXT("Coastal/M_GalleryFloor"),
	TEXT("SteppedFortress/M_Interior0"), TEXT("SteppedFortress/M_Interior1"),
	TEXT("SteppedFortress/M_Interior2"), TEXT("SteppedFortress/M_Interior3")
};

bool AcSanctuaryCrownedShrine::IsSupported(uint32 Identity)
{
	return Identity == 0x01003482 || (Identity >= 0x05B30000 && Identity <= 0x05B30019);
}

TArray<FSoftObjectPath> AcSanctuaryCrownedShrine::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const FCrownedPart& Part : CrownedParts)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(CrownedShrineRoot) + TEXT("SM_") + Part.Name));
	}
	for (const TCHAR* Finish : CrownedSharedFinishes)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(CrownedStructureRoot) + Finish));
	}
	return Result;
}

static FString CrownedInteriorFinish(uint32 Surface, uint32 Identity)
{
	if (Identity == 0x05B3000A && Surface == 0x080001F7) { return TEXT("Coastal/M_Roof"); }
	const int32 Kind = Surface == 0x08000232 || Surface == 0x080006C8 ? 3 :
		Surface == 0x080001F7 || Surface == 0x08000671 || Surface == 0x080006FE || Surface == 0x080004DA ? 2 : 0;
	return FString::Printf(TEXT("SteppedFortress/M_Interior%d"), Kind);
}

static const TCHAR* CrownedExteriorFinish(uint32 Surface)
{
	switch (Surface)
	{
	case 0x080000DF: return TEXT("Coastal/M_Stair");
	case 0x08000230:
	case 0x080006FB: return TEXT("Coastal/M_Foundation");
	case 0x080006DE: return TEXT("Coastal/M_NativeIron");
	case 0x080004A7: return TEXT("Coastal/M_Paving");
	case 0x08000427: return TEXT("Coastal/M_Plaque");
	case 0x080001F7: return TEXT("Coastal/M_Roof");
	default: return TEXT("Hilltop/M_2");
	}
}

TArray<UStaticMeshComponent*> AcSanctuaryCrownedShrine::Attach(UMeshComponent& Source, uint32 Identity,
	const TArray<uint32>* CellSurfaces)
{
	if (!IsSupported(Identity) || !Source.GetOwner() || Source.ComponentHasTag(TEXT("CragstoneAuthoredBound"))) { return {}; }
	const FCrownedRoom* Room = nullptr;
	for (const FCrownedRoom& Candidate : CrownedRooms)
	{
		if (Candidate.Identity == Identity) { Room = &Candidate; break; }
	}
	if (Room && (!CellSurfaces || *CellSurfaces != Room->Palette || Source.GetNumMaterials() != Room->Slots.Num())) { return {}; }
	TArray<UStaticMesh*> Selected;
	// Validate the complete async bundle before modifying any source.
	for (const FCrownedPart& Part : CrownedParts)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(CrownedShrineRoot) + TEXT("SM_") + Part.Name);
		if (!Mesh || Mesh->GetStaticMaterials().IsEmpty() || Mesh->GetStaticMaterials().ContainsByPredicate(
			[](const FStaticMaterial& Material) { return !Material.MaterialInterface; })) { return {}; }
		if (Part.Identity == Identity) { Selected.Add(Mesh); }
	}
	for (const FSoftObjectPath& Path : AssetPaths())
	{
		if (!Path.ResolveObject()) { return {}; }
	}
	TArray<UMaterialInterface*> Finishes;
	Finishes.Init(nullptr, Source.GetNumMaterials());
	if (Room)
	{
		for (const FCrownedSlot& Slot : Room->Slots)
		{
			const int32 MaterialIndex = Source.GetMaterialIndex(FName(*FString::Printf(TEXT("surface_0x%08X"), Slot.RepresentativeSurface)));
			if (!Finishes.IsValidIndex(MaterialIndex) || !CellSurfaces->IsValidIndex(Slot.PaletteIndex)) { return {}; }
			Finishes[MaterialIndex] = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(CrownedStructureRoot) +
				CrownedInteriorFinish((*CellSurfaces)[Slot.PaletteIndex], Identity));
		}
	}
	else
	{
		UStaticMeshComponent* StaticSource = Cast<UStaticMeshComponent>(&Source);
		if (!StaticSource || !StaticSource->GetStaticMesh()) { return {}; }
		const TArray<FStaticMaterial>& Materials = StaticSource->GetStaticMesh()->GetStaticMaterials();
		if (Materials.Num() != Finishes.Num()) { return {}; }
		for (int32 Index = 0; Index < Materials.Num(); ++Index)
		{
			const FString Label = Materials[Index].MaterialSlotName.ToString();
			if (!Label.StartsWith(TEXT("surface_0x"))) { return {}; }
			const uint32 Surface = FCString::Strtoui64(*Label.RightChop(10), nullptr, 16);
			Finishes[Index] = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(CrownedStructureRoot) + CrownedExteriorFinish(Surface));
		}
	}
	if (Finishes.Contains(nullptr)) { return {}; }
	TArray<UStaticMeshComponent*> Result;
	for (UStaticMesh* Mesh : Selected)
	{
		UStaticMeshComponent* Piece = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource);
		if (!Piece) { return {}; }
		Piece->ComponentTags.Add(TEXT("SanctuaryCrownedShrineAuthored"));
		Result.Add(Piece);
	}
	for (int32 Index = 0; Index < Finishes.Num(); ++Index)
	{
		UAcHoltburgPresentationComponent::AddSurface(Source, Index, Finishes[Index]);
	}
	Source.ComponentTags.Add(TEXT("CragstoneAuthoredBound"));
	return Result;
}
