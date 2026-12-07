#include "AcSanctuarySummitTower.h"

#include "AcArchitectureLighting.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

namespace
{
struct FSummitPart
{
	uint32 Identity = 0;
	const TCHAR* Name = nullptr;
};
}

static constexpr const TCHAR* SummitRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/SummitTower/");
static constexpr const TCHAR* SummitFinish = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Lighthouse/M_Stone");
static const FSummitPart SummitParts[] = {
	{0x01003700, TEXT("walls")}, {0x01003700, TEXT("fins")}, {0x01003700, TEXT("paving")},
	{0x05EA0000, TEXT("chamber")}, {0x05EA0001, TEXT("threshold")}
};

bool AcSanctuarySummitTower::IsSupported(uint32 Identity)
{
	return Identity == 0x01003700 || Identity == 0x05EA0000 || Identity == 0x05EA0001;
}

bool AcSanctuarySummitTower::IsRoomPalette(uint32 Identity, const TArray<uint32>& Surfaces)
{
	static const TArray<uint32> Palette = {0x080001F6, 0x08000427, 0x08000426, 0x08000232,
		0x080004DA, 0x080007A6, 0x080007A7};
	return (Identity == 0x05EA0000 || Identity == 0x05EA0001) && Surfaces == Palette;
}

TArray<FSoftObjectPath> AcSanctuarySummitTower::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const FSummitPart& Part : SummitParts)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(SummitRoot) + TEXT("SM_") + Part.Name));
	}
	Result.Add(AcTownDecorationAssets::ObjectPath(SummitFinish));
	return Result;
}

TArray<UStaticMeshComponent*> AcSanctuarySummitTower::Attach(UMeshComponent& Source, uint32 Identity,
	const TArray<uint32>* CellSurfaces)
{
	if (!IsSupported(Identity) || !Source.GetOwner() || Source.ComponentHasTag(TEXT("CragstoneAuthoredBound"))) { return {}; }
	if (Identity != 0x01003700 && (!CellSurfaces || !IsRoomPalette(Identity, *CellSurfaces))) { return {}; }
	if (!AcTownDecorationAssets::Resolve<UMaterialInterface>(SummitFinish)) { return {}; }
	TArray<UStaticMesh*> Selected;
	// Admit the entire async bundle before claiming any native source.
	for (const FSummitPart& Part : SummitParts)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(SummitRoot) + TEXT("SM_") + Part.Name);
		if (!Mesh || Mesh->GetNumLODs() != 4 || Mesh->GetStaticMaterials().Num() != 1 ||
			!Mesh->GetMaterial(0) || !AcArchitectureLighting::Check(*Mesh).IsEmpty()) { return {}; }
		if (Part.Identity == Identity) { Selected.Add(Mesh); }
	}
	TArray<UStaticMeshComponent*> Result;
	for (UStaticMesh* Mesh : Selected)
	{
		UStaticMeshComponent* Piece = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh,
			EAcPresentationLighting::AuthoredArchitecture);
		if (!Piece) { return {}; }
		Piece->ComponentTags.Add(TEXT("SanctuarySummitTowerAuthored"));
		Result.Add(Piece);
	}
	UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::AuthoredArchitecture);
	Source.ComponentTags.Add(TEXT("CragstoneAuthoredBound"));
	return Result;
}
