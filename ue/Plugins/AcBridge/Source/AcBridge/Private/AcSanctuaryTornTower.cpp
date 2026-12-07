#include "AcSanctuaryTornTower.h"

#include "AcArchitectureLighting.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInterface.h"

namespace
{
struct FTornTowerPart
{
	uint32 Identity = 0;
	const TCHAR* Name = nullptr;
	bool bRock = false;
};
}

static constexpr const TCHAR* TornTowerRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/TornTower/");
static constexpr const TCHAR* TornStonePath = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Lighthouse/M_Stone");
static const FTornTowerPart TornTowerParts[] = {
	{0x01003933, TEXT("01003933_ashlar"), false},
	{0x01003933, TEXT("01003933_fracture"), true},
	{0x01003933, TEXT("01003933_ornament"), false},
	{0x01003931, TEXT("01003931_ashlar"), false},
	{0x01003931, TEXT("01003931_fracture"), true},
	{0x01003932, TEXT("01003932_ashlar"), false},
	{0x0100361B, TEXT("0100361B_ashlar"), false},
	{0x0100361B, TEXT("0100361B_fracture"), true},
	{0x0100361C, TEXT("0100361C_ashlar"), false},
	{0x0100361C, TEXT("0100361C_fracture"), true},
	{0x0100361D, TEXT("0100361D_ashlar"), false},
	{0x0100361D, TEXT("0100361D_fracture"), true}
};

bool AcSanctuaryTornTower::IsSupported(uint32 Identity)
{
	for (const FTornTowerPart& Part : TornTowerParts)
	{
		if (Part.Identity == Identity) { return true; }
	}
	return false;
}

TArray<FSoftObjectPath> AcSanctuaryTornTower::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const FTornTowerPart& Part : TornTowerParts)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(TornTowerRoot) + TEXT("SM_") + Part.Name));
	}
	Result.Add(AcTownDecorationAssets::ObjectPath(TornStonePath));
	Result.Add(AcTownDecorationAssets::ObjectPath(FString(TornTowerRoot) + TEXT("M_Rock")));
	Result.Add(AcTownDecorationAssets::ObjectPath(FString(TornTowerRoot) + TEXT("T_RockBase")));
	return Result;
}

TArray<UStaticMeshComponent*> AcSanctuaryTornTower::Attach(UMeshComponent& Source, uint32 Identity)
{
	if (!IsSupported(Identity) || !Source.GetOwner() || Source.ComponentHasTag(TEXT("CragstoneAuthoredBound"))) { return {}; }
	UMaterialInterface* Stone = AcTownDecorationAssets::Resolve<UMaterialInterface>(TornStonePath);
	UMaterialInterface* Rock = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(TornTowerRoot) + TEXT("M_Rock"));
	if (!Stone || !Rock || !AcTownDecorationAssets::Resolve<UTexture2D>(FString(TornTowerRoot) + TEXT("T_RockBase"))) { return {}; }
	TArray<UStaticMesh*> Selected;
	// Load the entire cross-owner bundle before claiming any native wall section.
	for (const FTornTowerPart& Part : TornTowerParts)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(TornTowerRoot) + TEXT("SM_") + Part.Name);
		if (!Mesh || Mesh->GetNumLODs() != 4 || Mesh->GetStaticMaterials().Num() != 1 ||
			Mesh->GetMaterial(0) != (Part.bRock ? Rock : Stone) || !AcArchitectureLighting::Check(*Mesh).IsEmpty()) { return {}; }
		if (Part.Identity == Identity) { Selected.Add(Mesh); }
	}
	TArray<UStaticMeshComponent*> Result;
	for (UStaticMesh* Mesh : Selected)
	{
		UStaticMeshComponent* Piece = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh,
			EAcPresentationLighting::AuthoredArchitecture);
		if (!Piece) { return {}; }
		Piece->ComponentTags.Add(TEXT("SanctuaryTornTowerAuthored"));
		Result.Add(Piece);
	}
	UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::AuthoredArchitecture);
	Source.ComponentTags.Add(TEXT("CragstoneAuthoredBound"));
	return Result;
}
