#include "AcTowerHouse.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"

static constexpr const TCHAR* TowerHouseRoot = TEXT("/Game/Mattekar/Rendition/Holtburg/Town/TowerHouse/");
static constexpr const TCHAR* TowerHouseTownRoot = TEXT("/Game/Mattekar/Rendition/Holtburg/Town/");

TArray<const TCHAR*> AcTowerHouse::ExteriorParts()
{
	return {TEXT("stone"), TEXT("plaster"), TEXT("oak"), TEXT("slate"),
		TEXT("mortar"), TEXT("iron"), TEXT("glass"), TEXT("footing")};
}

bool AcTowerHouse::AttachExterior(UStaticMeshComponent& Source, uint32 Model, TArray<UStaticMeshComponent*>* OutParts)
{
	if (Model != ExteriorId) { return false; }
	if (!Source.GetOwner() || !Source.GetStaticMesh() || Source.ComponentHasTag(TEXT("TowerHouseExterior"))) { return true; }
	TArray<UStaticMesh*> Meshes;
	for (const TCHAR* Name : ExteriorParts())
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(TowerHouseRoot) + TEXT("SM_") + Name);
		if (!Mesh) { return true; }
		Meshes.Add(Mesh);
	}
	for (UStaticMesh* Mesh : Meshes)
	{
		UStaticMeshComponent* Part = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource);
		if (Part && OutParts) { OutParts->Add(Part); }
	}
	UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
	Source.ComponentTags.Add(TEXT("TowerHouseExterior"));
	return true;
}

void AcTowerHouse::AttachRoom(UStaticMeshComponent& Source, uint32 Shape,
	const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces)
{
	if (!IsRoom(Shape) || !Source.GetOwner() || !Source.GetStaticMesh() || Source.ComponentHasTag(TEXT("TowerHouseInterior"))) { return; }
	const bool bReveal = Shape == 0x04C70000 || Shape == 0x04C70001 || Shape == 0x04C70004;
	TArray<TPair<int32, UMaterialInterface*>> Materials;
	for (const TPair<FName, int32>& Entry : Slots)
	{
		if (!Surfaces.IsValidIndex(Entry.Value)) { continue; }
		const TCHAR* Relative = nullptr;
		switch (Surfaces[Entry.Value])
		{
		case 0x08000722:
			// Main-room trim shares this surface with upper plaster. Authored oak
			// backbands cover the openings without changing the shared wall finish.
			Relative = bReveal ? TEXT("Remaster/M_Joinery") : TEXT("GeneralStore/M_Plaster"); break;
		case 0x080008DE:
			Relative = bReveal ? TEXT("Remaster/M_Joinery") : TEXT("GeneralStore/M_Plaster"); break;
		case 0x08000909: Relative = TEXT("TowerHouse/M_interior_stone"); break;
		case 0x0800032A: Relative = TEXT("Remaster/M_Planks"); break;
		case 0x08000723: Relative = TEXT("Remaster/M_Joinery"); break;
		case 0x08000724: Relative = TEXT("Remaster/M_Panel_14"); break;
		case 0x080001A5: Relative = TEXT("GeneralStore/M_BasementWall"); break;
		case 0x08000372: Relative = TEXT("GeneralStore/M_StoneFloor"); break;
		default: break;
		}
		if (!Relative) { continue; }
		UMaterialInterface* Material = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(TowerHouseTownRoot) + Relative);
		if (!Material) { return; }
		Materials.Emplace(Source.GetMaterialIndex(Entry.Key), Material);
	}
	UStaticMesh* Joinery = nullptr;
	if (Shape == 0x04C70002 || Shape == 0x04C70003)
	{
		Joinery = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(TowerHouseRoot) +
			(Shape == 0x04C70002 ? TEXT("SM_interior_tower") : TEXT("SM_interior_wing")));
		if (!Joinery) { return; }
	}
	for (const TPair<int32, UMaterialInterface*>& Entry : Materials)
	{
		UAcHoltburgPresentationComponent::AddSurface(Source, Entry.Key, Entry.Value);
	}
	// The joinery trims a room that stays drawn and stays its Lumen proxy: no second field or cards (#4127).
	if (Joinery) { UAcHoltburgPresentationComponent::AddMesh(Source, Source, Joinery, EAcPresentationLighting::SourceProxy); }
	Source.ComponentTags.Add(TEXT("TowerHouseInterior"));
}
