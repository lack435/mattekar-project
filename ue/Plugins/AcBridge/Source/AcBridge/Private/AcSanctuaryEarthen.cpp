#include "AcSanctuaryEarthen.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

static constexpr const TCHAR* EarthenRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/SanctuaryEarthen/");
static constexpr const TCHAR* EarthenMaterials[] = {TEXT("M_Earth"), TEXT("M_Rock"), TEXT("M_Ground"), TEXT("M_Join")};
static constexpr const TCHAR* EarthenSlots[] = {
	TEXT("surface_0x08000790"), TEXT("surface_0x0800027B"), TEXT("surface_0x08000372")};
static constexpr uint32 EarthenSurfaces[] = {0x08000790, 0x0800027B, 0x08000372};

bool AcSanctuaryEarthen::IsRoom(uint32 Identity)
{
	return Identity == 0x03E20006 || Identity == 0x03E20007 ||
		(Identity >= 0x03E2000C && Identity <= 0x03E2000E);
}

static TArray<const TCHAR*> EarthenParts(uint32 Identity)
{
	return Identity == 0x03E20006 || Identity == 0x03E20007
		? TArray<const TCHAR*>{TEXT("earth"), TEXT("join")}
		: TArray<const TCHAR*>{TEXT("earth"), TEXT("mural"), TEXT("paving"), TEXT("join")};
}

TArray<FSoftObjectPath> AcSanctuaryEarthen::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const TCHAR* Name : EarthenMaterials)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(EarthenRoot) + Name));
	}
	for (uint32 Identity : {0x03E20006u, 0x03E20007u, 0x03E2000Cu, 0x03E2000Du, 0x03E2000Eu})
	{
		for (const TCHAR* Part : EarthenParts(Identity))
		{
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(EarthenRoot) +
				FString::Printf(TEXT("SM_%08X_%s"), Identity, Part)));
		}
	}
	return Result;
}

TArray<UStaticMeshComponent*> AcSanctuaryEarthen::Attach(UMeshComponent& Source, uint32 Identity, const TArray<uint32>* Surfaces)
{
	if (!IsRoom(Identity) || !Surfaces || !Source.GetOwner() || Source.ComponentHasTag(TEXT("CragstoneAuthoredBound"))) { return {}; }
	const int32 Roles = Identity == 0x03E20006 || Identity == 0x03E20007 ? 1 : 3;
	TArray<int32> Materials;
	TArray<UMaterialInterface*> Finishes;
	for (int32 Role = 0; Role < Roles; ++Role)
	{
		// Slot labels describe the exported shape, not the cell's actual finish.
		const int32 PaletteIndex = 9 + Role;
		const int32 MaterialIndex = Source.GetMaterialIndex(EarthenSlots[Role]);
		UMaterialInterface* Finish = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(EarthenRoot) + EarthenMaterials[Role]);
		if (!Surfaces->IsValidIndex(PaletteIndex) || (*Surfaces)[PaletteIndex] != EarthenSurfaces[Role] ||
			MaterialIndex == INDEX_NONE || !Source.GetMaterial(MaterialIndex) || !Finish) { return {}; }
		Materials.Add(MaterialIndex);
		Finishes.Add(Finish);
	}
	TArray<UStaticMesh*> Meshes;
	for (const TCHAR* Part : EarthenParts(Identity))
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(EarthenRoot) +
			FString::Printf(TEXT("SM_%08X_%s"), Identity, Part));
		if (!Mesh || Mesh->GetStaticMaterials().IsEmpty() || Mesh->GetStaticMaterials().ContainsByPredicate(
			[](const FStaticMaterial& Material) { return !Material.MaterialInterface; })) { return {}; }
		Meshes.Add(Mesh);
	}
	// Admit the complete cell bundle before restyling its backing. The original
	// shell still owns occlusion, openings and collision beneath the shallow skin.
	TArray<UStaticMeshComponent*> Result;
	for (UStaticMesh* Mesh : Meshes)
	{
		UStaticMeshComponent* Addition = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh,
			EAcPresentationLighting::RetainSource);
		if (!Addition) { return {}; }
		Addition->ComponentTags.Add(TEXT("SanctuaryEarthenAuthored"));
		Result.Add(Addition);
	}
	for (int32 Role = 0; Role < Roles; ++Role)
	{
		UAcHoltburgPresentationComponent::AddSurface(Source, Materials[Role], Finishes[Role]);
	}
	Source.ComponentTags.Add(TEXT("CragstoneAuthoredBound"));
	return Result;
}
