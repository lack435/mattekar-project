#include "AcSanctuaryAscendingTowers.h"

#include "AcArchitectureLighting.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

namespace
{
struct FAscendingTowerPart
{
	uint32 Identity = 0;
	const TCHAR* Name = nullptr;
};
}

static constexpr const TCHAR* AscendingRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/AscendingTowers/");
static constexpr const TCHAR* StonePath = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Lighthouse/M_Stone");
static const FAscendingTowerPart AscendingParts[] = {
	{0x01002D37, TEXT("01002D37_walls")}, {0x01002D37, TEXT("01002D37_details")},
	{0x01002D38, TEXT("01002D38_walls")}, {0x01002D38, TEXT("01002D38_details")},
	{0x01002D39, TEXT("01002D39_walls")}, {0x01002D39, TEXT("01002D39_details")},
	{0x02000EA7, TEXT("02000EA7_crown")},
	{0x05570000, TEXT("05570000_walls")}, {0x05570000, TEXT("05570000_paving")}
};

bool AcSanctuaryAscendingTowers::IsSupported(uint32 Identity)
{
	return Identity == 0x01002D37 || Identity == 0x01002D38 || Identity == 0x01002D39 ||
		Identity == 0x02000EA7 || Identity == 0x05570000;
}

bool AcSanctuaryAscendingTowers::IsRoomPalette(uint32 Identity, const TArray<uint32>& Surfaces)
{
	static const TArray<uint32> Palette = {0x08000232, 0x0800022F, 0x080006FC};
	return Identity == 0x05570000 && Surfaces == Palette;
}

TArray<FSoftObjectPath> AcSanctuaryAscendingTowers::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const FAscendingTowerPart& Part : AscendingParts)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(AscendingRoot) + TEXT("SM_") + Part.Name));
	}
	Result.Add(AcTownDecorationAssets::ObjectPath(StonePath));
	return Result;
}

TArray<UStaticMeshComponent*> AcSanctuaryAscendingTowers::Attach(UMeshComponent& Source, uint32 Identity,
	const TArray<uint32>* CellSurfaces)
{
	if (!IsSupported(Identity) || !Source.GetOwner() || Source.ComponentHasTag(TEXT("CragstoneAuthoredBound")))
	{
		return {};
	}
	if (Identity == 0x05570000 && (!CellSurfaces || !IsRoomPalette(Identity, *CellSurfaces)))
	{
		return {};
	}
	UMaterialInterface* Stone = AcTownDecorationAssets::Resolve<UMaterialInterface>(StonePath);
	if (!Stone)
	{
		return {};
	}
	TArray<UStaticMesh*> Selected;
	// Admit the entire async bundle before claiming any source of the assembly.
	for (const FAscendingTowerPart& Part : AscendingParts)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AscendingRoot) + TEXT("SM_") + Part.Name);
		if (!Mesh || Mesh->GetNumLODs() != 4 || Mesh->GetStaticMaterials().Num() != 1 ||
			Mesh->GetMaterial(0) != Stone || !AcArchitectureLighting::Check(*Mesh).IsEmpty())
		{
			return {};
		}
		if (Part.Identity == Identity)
		{
			Selected.Add(Mesh);
		}
	}
	TArray<UStaticMeshComponent*> Result;
	for (UStaticMesh* Mesh : Selected)
	{
		UStaticMeshComponent* Piece = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh,
			EAcPresentationLighting::AuthoredArchitecture);
		if (!Piece)
		{
			for (UStaticMeshComponent* Added : Result)
			{
				Added->DestroyComponent();
			}
			return {};
		}
		Piece->ComponentTags.Add(TEXT("SanctuaryAscendingTowersAuthored"));
		Result.Add(Piece);
	}
	UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::AuthoredArchitecture);
	Source.ComponentTags.Add(TEXT("CragstoneAuthoredBound"));
	return Result;
}
