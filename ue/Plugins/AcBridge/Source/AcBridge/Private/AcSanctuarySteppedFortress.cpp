#include "AcSanctuarySteppedFortress.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

namespace
{
struct FSteppedPart
{
	uint32 Identity = 0;
	const TCHAR* Name = nullptr;
};
struct FSteppedSlot
{
	uint32 RepresentativeSurface = 0;
	int32 PaletteIndex = 0;
};
struct FSteppedRoom
{
	uint32 Identity = 0;
	TArray<uint32> Palette;
	TArray<FSteppedSlot> Slots;
};
}

static constexpr const TCHAR* SteppedStructureRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/");
static constexpr const TCHAR* FortressRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/SteppedFortress/");
#include "AcSanctuarySteppedFortressData.inl"
static const TCHAR* SharedFinishes[] = {
	TEXT("Hilltop/M_2"), TEXT("Hilltop/M_1"), TEXT("Coastal/M_Roof"), TEXT("Coastal/M_NativeIron"),
	TEXT("Coastal/M_Plaque"), TEXT("Coastal/M_Paving"), TEXT("Coastal/M_GalleryFloor"), TEXT("Coastal/M_HiddenRail"),
	TEXT("Coastal/M_Stone"), TEXT("Coastal/M_Iron"), TEXT("Coastal/M_Foundation")
};

bool AcSanctuarySteppedFortress::IsSupported(uint32 Identity)
{
	for (const FSteppedPart& Part : SteppedParts)
	{
		if (Part.Identity == Identity) { return true; }
	}
	for (const FSteppedRoom& Room : SteppedRooms)
	{
		if (Room.Identity == Identity) { return true; }
	}
	return false;
}

TArray<FSoftObjectPath> AcSanctuarySteppedFortress::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const FSteppedPart& Part : SteppedParts)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(FortressRoot) + TEXT("SM_") + Part.Name));
	}
	for (const TCHAR* Finish : SharedFinishes)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(SteppedStructureRoot) + Finish));
	}
	for (int32 Kind = 0; Kind < 4; ++Kind)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(FortressRoot) + FString::Printf(TEXT("M_Interior%d"), Kind)));
	}
	return Result;
}

static int32 InteriorKind(uint32 Surface)
{
	if (Surface == 0x08000232 || Surface == 0x080006C8) { return 3; }
	if (Surface == 0x080001F7 || Surface == 0x08000671 || Surface == 0x080006FC ||
		Surface == 0x080006FD || Surface == 0x080006FE) { return 2; }
	return 0;
}

static const TCHAR* ExteriorFinish(uint32 Surface, uint32 Identity)
{
	switch (Surface)
	{
	case 0x080001F7: return TEXT("Coastal/M_Roof");
	case 0x080006DE: return Identity == 0x010034D9 ? TEXT("Coastal/M_HiddenRail") : TEXT("Coastal/M_NativeIron");
	case 0x08000427: return TEXT("Coastal/M_Plaque");
	case 0x080006C8: return TEXT("Coastal/M_GalleryFloor");
	case 0x08000671:
	case 0x080006FC:
	case 0x080006FD:
	case 0x080006FE: return TEXT("Coastal/M_Paving");
	default: return TEXT("Hilltop/M_2");
	}
}

TArray<UStaticMeshComponent*> AcSanctuarySteppedFortress::Attach(UMeshComponent& Source, uint32 Identity,
	const TArray<uint32>* CellSurfaces)
{
	if (!IsSupported(Identity) || !Source.GetOwner() || Source.ComponentHasTag(TEXT("CragstoneAuthoredBound"))) { return {}; }
	const FSteppedRoom* Room = nullptr;
	for (const FSteppedRoom& Candidate : SteppedRooms)
	{
		if (Candidate.Identity == Identity) { Room = &Candidate; break; }
	}
	// A shape's slot labels name its representative export. Only the actual
	// cell palette authorizes this finish and geometry on a reused shape.
	if (Room && (!CellSurfaces || *CellSurfaces != Room->Palette || Source.GetNumMaterials() != Room->Slots.Num())) { return {}; }
	TArray<UStaticMesh*> Selected;
	for (const FSteppedPart& Part : SteppedParts)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(FortressRoot) + TEXT("SM_") + Part.Name);
		if (!Mesh || Mesh->GetStaticMaterials().IsEmpty() || Mesh->GetStaticMaterials().ContainsByPredicate(
			[](const FStaticMaterial& Material) { return !Material.MaterialInterface; })) { return {}; }
		if (Part.Identity == Identity) { Selected.Add(Mesh); }
	}
	// Resolve the complete async bundle before changing any source material.
	for (const FSoftObjectPath& Path : AssetPaths())
	{
		if (!Path.ResolveObject()) { return {}; }
	}
	TArray<UMaterialInterface*> Finishes;
	Finishes.Init(nullptr, Source.GetNumMaterials());
	if (Room)
	{
		for (const FSteppedSlot& Slot : Room->Slots)
		{
			const int32 MaterialIndex = Source.GetMaterialIndex(FName(*FString::Printf(TEXT("surface_0x%08X"), Slot.RepresentativeSurface)));
			if (!Finishes.IsValidIndex(MaterialIndex) || !CellSurfaces->IsValidIndex(Slot.PaletteIndex)) { return {}; }
			Finishes[MaterialIndex] = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(FortressRoot) +
				FString::Printf(TEXT("M_Interior%d"), InteriorKind((*CellSurfaces)[Slot.PaletteIndex])));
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
			Finishes[Index] = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(SteppedStructureRoot) + ExteriorFinish(Surface, Identity));
		}
	}
	if (Finishes.Contains(nullptr)) { return {}; }
	TArray<UStaticMeshComponent*> Result;
	for (UStaticMesh* Mesh : Selected)
	{
		// Shallow dressing on the native shell, which stays drawn and in Lumen as its GI proxy. The
		// dressing's own cards changed no lighting but pushed surface-cache demand past the High
		// atlas, and past Epic's in the upper room (#4054).
		UStaticMeshComponent* Piece = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh,
			EAcPresentationLighting::SourceProxy);
		if (!Piece) { return {}; }
		Piece->ComponentTags.Add(TEXT("SanctuarySteppedFortressAuthored"));
		Result.Add(Piece);
	}
	for (int32 Index = 0; Index < Finishes.Num(); ++Index)
	{
		UAcHoltburgPresentationComponent::AddSurface(Source, Index, Finishes[Index]);
	}
	Source.ComponentTags.Add(TEXT("CragstoneAuthoredBound"));
	return Result;
}
