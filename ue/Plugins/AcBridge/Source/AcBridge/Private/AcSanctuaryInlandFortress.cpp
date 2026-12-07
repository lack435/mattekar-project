#include "AcSanctuaryInlandFortress.h"

#include "AcArchitectureLighting.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

namespace
{
struct FInlandPart
{
	uint32 Identity = 0;
	const TCHAR* Name = nullptr;
	const TCHAR* Finish = nullptr;
};
struct FInlandSurface
{
	int32 Index = 0;
	UMaterialInterface* Material = nullptr;
};
}

static constexpr const TCHAR* StructureRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/");
static constexpr const TCHAR* InlandRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/InlandFortress/");
static const FInlandPart InlandParts[] = {
	{0x010041E6, TEXT("entrance_landing"), TEXT("Coastal/M_Paving")},
	{0x010041F5, TEXT("summit_ring"), TEXT("Coastal/M_GalleryFloor")},
	{0x010041F5, TEXT("summit_rim"), TEXT("SteppedFortress/M_Interior1")},
	{0x010041F5, TEXT("summit_walls"), TEXT("Coastal/M_Paving")},
	{0x01004190, TEXT("canopy_column"), TEXT("InlandFortress/M_Pillar")},
	{0x010041F2, TEXT("canopy"), TEXT("InlandFortress/M_Canopy")},
	{0x020014FB, TEXT("summit_obelisk"), TEXT("Coastal/M_Stone")},
	{0x062F0001, TEXT("shaft_062F0001"), TEXT("InlandFortress/M_Shaft")},
	{0x062F0002, TEXT("shaft_062F0002"), TEXT("InlandFortress/M_Shaft")},
	{0x062F0003, TEXT("shaft_062F0003"), TEXT("InlandFortress/M_Shaft")},
	{0x062F0004, TEXT("shaft_062F0004"), TEXT("InlandFortress/M_Shaft")},
	{0x062F0005, TEXT("shaft_062F0005"), TEXT("InlandFortress/M_Shaft")},
	{0x062F0007, TEXT("shaft_062F0007"), TEXT("InlandFortress/M_Shaft")},
	{0x062F0008, TEXT("shaft_062F0008"), TEXT("InlandFortress/M_Shaft")},
	{0x062F0009, TEXT("shaft_062F0009"), TEXT("InlandFortress/M_Shaft")},
	{0x062F000A, TEXT("shaft_062F000A"), TEXT("InlandFortress/M_Shaft")},
	{0x062F000B, TEXT("shaft_062F000B"), TEXT("InlandFortress/M_Shaft")},
	{0x062F000C, TEXT("shaft_062F000C"), TEXT("InlandFortress/M_Shaft")},
	{0x062F000D, TEXT("shaft_062F000D"), TEXT("InlandFortress/M_Shaft")},
	{0x062F000E, TEXT("shaft_062F000E"), TEXT("InlandFortress/M_Shaft")},
	{0x062F000F, TEXT("shaft_062F000F"), TEXT("InlandFortress/M_Shaft")},
	{0x062F0010, TEXT("shaft_062F0010"), TEXT("InlandFortress/M_Shaft")},
	{0x062F0011, TEXT("shaft_062F0011"), TEXT("InlandFortress/M_Shaft")},
	{0x062F0012, TEXT("shaft_062F0012"), TEXT("InlandFortress/M_Shaft")},
	{0x062F0013, TEXT("shaft_062F0013"), TEXT("InlandFortress/M_Shaft")},
	{0x062F0014, TEXT("shaft_062F0014"), TEXT("InlandFortress/M_Shaft")},
	{0x062F0015, TEXT("shaft_062F0015"), TEXT("InlandFortress/M_Shaft")}
};
static const TCHAR* NativeFinishes[] = {
	TEXT("Hilltop/M_2"), TEXT("Coastal/M_Roof"), TEXT("Coastal/M_NativeIron"),
	TEXT("Coastal/M_Plaque"), TEXT("Coastal/M_Paving"),
	TEXT("SteppedFortress/M_Interior0"), TEXT("SteppedFortress/M_Interior3"),
	TEXT("InlandFortress/M_RoomPaving")
};

static bool IsInlandRoom(uint32 Identity)
{
	return Identity >= 0x062F0000 && Identity <= 0x062F0015;
}

static bool ReplacesInlandSource(uint32 Identity)
{
	return Identity == 0x01004190 || Identity == 0x010041F2 || Identity == 0x020014FB;
}

bool AcSanctuaryInlandFortress::IsSupported(uint32 Identity)
{
	return IsInlandRoom(Identity) || ReplacesInlandSource(Identity) || Identity == 0x010041E6 || Identity == 0x010041F5;
}

bool AcSanctuaryInlandFortress::IsRoomPalette(uint32 Identity, const TArray<uint32>& Surfaces)
{
	static const TArray<uint32> Palette = {0x08000232, 0x080000DF, 0x080006FE, 0x08000230,
		0x08000427, 0x080006FB, 0x080001F7, 0x080004DA, 0x08000671};
	return IsInlandRoom(Identity) && Surfaces == Palette;
}

TArray<FSoftObjectPath> AcSanctuaryInlandFortress::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const FInlandPart& Part : InlandParts)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(InlandRoot) + TEXT("SM_") + Part.Name));
		Result.AddUnique(AcTownDecorationAssets::ObjectPath(FString(StructureRoot) + Part.Finish));
	}
	for (const TCHAR* Finish : NativeFinishes)
	{
		Result.AddUnique(AcTownDecorationAssets::ObjectPath(FString(StructureRoot) + Finish));
	}
	return Result;
}

static const TCHAR* InlandNativeFinish(uint32 Surface, bool bRoom)
{
	if (bRoom)
	{
		switch (Surface)
		{
		case 0x08000230:
		case 0x080006FB:
		case 0x08000427: return TEXT("SteppedFortress/M_Interior0");
		case 0x08000232: return TEXT("SteppedFortress/M_Interior3");
		case 0x080006FE:
		case 0x080001F7:
		case 0x08000671:
		case 0x080004DA: return TEXT("InlandFortress/M_RoomPaving");
		default: return nullptr;
		}
	}
	switch (Surface)
	{
	case 0x08000230:
	case 0x08000232:
	case 0x080006C8: return TEXT("Hilltop/M_2");
	case 0x080006FB: return TEXT("SteppedFortress/M_Interior0");
	case 0x080006DE: return TEXT("Coastal/M_NativeIron");
	case 0x08000671: return TEXT("Coastal/M_Paving");
	case 0x08000427: return TEXT("Coastal/M_Plaque");
	case 0x080001F7: return TEXT("Coastal/M_Roof");
	default: return nullptr;
	}
}

TArray<UStaticMeshComponent*> AcSanctuaryInlandFortress::Attach(UMeshComponent& Source, uint32 Identity,
	const TArray<uint32>* CellSurfaces)
{
	if (!IsSupported(Identity) || !Source.GetOwner() || Source.ComponentHasTag(TEXT("CragstoneAuthoredBound")))
	{
		return {};
	}
	const bool bRoom = IsInlandRoom(Identity);
	if (bRoom && (!CellSurfaces || !IsRoomPalette(Identity, *CellSurfaces))) { return {}; }
	UStaticMeshComponent* StaticSource = Cast<UStaticMeshComponent>(&Source);
	if (!StaticSource || !StaticSource->GetStaticMesh()) { return {}; }
	// Admit the full saved bundle before changing any native owner or its finish.
	for (const FSoftObjectPath& Path : AssetPaths())
	{
		if (!Path.ResolveObject()) { return {}; }
	}
	TArray<UStaticMesh*> Selected;
	for (const FInlandPart& Part : InlandParts)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(InlandRoot) + TEXT("SM_") + Part.Name);
		UMaterialInterface* Finish = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(StructureRoot) + Part.Finish);
		if (!Mesh || Mesh->GetNumLODs() != 4 || Mesh->GetStaticMaterials().Num() != 1 || Mesh->GetMaterial(0) != Finish)
		{
			return {};
		}
		if (ReplacesInlandSource(Part.Identity) && !AcArchitectureLighting::Check(*Mesh).IsEmpty()) { return {}; }
		if (Part.Identity == Identity) { Selected.Add(Mesh); }
	}
	const bool bReplacement = ReplacesInlandSource(Identity);
	TArray<FInlandSurface> Finishes;
	if (!bReplacement)
	{
		const TArray<FStaticMaterial>& Slots = StaticSource->GetStaticMesh()->GetStaticMaterials();
		if (Slots.Num() != Source.GetNumMaterials()) { return {}; }
		for (int32 Index = 0; Index < Slots.Num(); ++Index)
		{
			const FString Label = Slots[Index].MaterialSlotName.ToString();
			if (!Label.StartsWith(TEXT("surface_0x"))) { return {}; }
			const uint32 Surface = FCString::Strtoui64(*Label.RightChop(10), nullptr, 16);
			if (Surface == 0x080000DF) { continue; }
			const TCHAR* FinishName = InlandNativeFinish(Surface, bRoom);
			if (!FinishName) { return {}; }
			UMaterialInterface* Finish = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(StructureRoot) + FinishName);
			if (!Finish) { return {}; }
			Finishes.Add({Index, Finish});
		}
	}
	TArray<UStaticMeshComponent*> Result;
	for (UStaticMesh* Mesh : Selected)
	{
		UStaticMeshComponent* Piece = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh,
			bReplacement ? EAcPresentationLighting::AuthoredArchitecture : EAcPresentationLighting::RetainSource);
		if (!Piece)
		{
			for (UStaticMeshComponent* Added : Result) { Added->DestroyComponent(); }
			return {};
		}
		if (!bReplacement)
		{
			// Shallow stone dressing receives GI from the continuous native shell;
			// it must not add a second set of occluders and Lumen capture cards.
			Piece->SetAffectDistanceFieldLighting(false);
			Piece->SetAffectDynamicIndirectLighting(false);
		}
		Piece->ComponentTags.Add(TEXT("SanctuaryInlandFortressAuthored"));
		Result.Add(Piece);
	}
	if (bReplacement)
	{
		UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::AuthoredArchitecture);
	}
	else
	{
		for (const FInlandSurface& Finish : Finishes)
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Finish.Index, Finish.Material);
		}
	}
	Source.ComponentTags.Add(TEXT("CragstoneAuthoredBound"));
	return Result;
}
