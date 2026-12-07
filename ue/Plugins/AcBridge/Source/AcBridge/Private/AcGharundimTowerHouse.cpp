#include "AcGharundimTowerHouse.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

bool AcGharundimTowerHouse::IsRoom(uint32 Shape)
{
	return Shape >= 0x04F90000 && Shape <= 0x04F90006;
}

static FString TowerSurfacePath(bool bExterior, uint32 Surface)
{
	const TCHAR* Relative = nullptr;
	const TCHAR* Root = AcGharundimTowerHouse::AssetRoot;
	if (bExterior)
	{
		switch (Surface)
		{
		case 0x08000602: Relative = TEXT("M_earth_bedding"); break;
		case 0x08000719: Relative = TEXT("M_plaster"); break;
		case 0x0800072D: Relative = TEXT("M_native_roof"); break;
		case 0x080008E0: case 0x080008EB: Relative = TEXT("M_hidden"); break;
		case 0x08000753: case 0x080008EC:
			Root = TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/Bazaar/");
			Relative = TEXT("M_native_timber"); break;
		default: break;
		}
	}
	else if (Surface == 0x0800037F)
	{
		Relative = TEXT("M_ceiling");
	}
	else
	{
		Root = TEXT("/Game/Mattekar/Rendition/Holtburg/");
		switch (Surface)
		{
		case 0x0800032A: Relative = TEXT("Arcanum/M_CragstoneFloor"); break;
		case 0x08000722: case 0x080008DE: Relative = TEXT("Arcanum/M_plaster"); break;
		case 0x08000723: Relative = TEXT("Town/Remaster/M_Joinery"); break;
		case 0x080008E0: Relative = TEXT("Arcanum/M_CragstoneGlass"); break;
		case 0x080001A5: Relative = TEXT("Town/GeneralStore/M_BasementWall"); break;
		case 0x08000372: Relative = TEXT("Town/GeneralStore/M_StoneFloor"); break;
		default: break;
		}
	}
	return Relative ? FString(Root) + Relative : FString();
}

TArray<FSoftObjectPath> AcGharundimTowerHouse::AssetPaths()
{
	TArray<FSoftObjectPath> Result{AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_exterior"))};
	for (const TCHAR* Name : {TEXT("SM_04C60000_oak"), TEXT("SM_04C60003_oak")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Arcanum/")) + Name));
	}
	for (bool bExterior : {false, true})
	{
		for (uint32 Surface : {0x08000602u, 0x08000719u, 0x0800072Du, 0x08000753u,
			0x080008E0u, 0x080008EBu, 0x080008ECu, 0x0800032Au, 0x0800037Fu,
			0x08000722u, 0x080008DEu, 0x08000723u, 0x080001A5u, 0x08000372u})
		{
			const FString Path = TowerSurfacePath(bExterior, Surface);
			if (!Path.IsEmpty())
			{
				Result.AddUnique(AcTownDecorationAssets::ObjectPath(Path));
			}
		}
	}
	return Result;
}

static bool IsTowerHouseAvailable()
{
	for (const FSoftObjectPath& Path : AcGharundimTowerHouse::AssetPaths())
	{
		UObject* Asset = Path.ResolveObject();
		if (!Asset)
		{
			return false;
		}
		if (const UStaticMesh* Mesh = Cast<UStaticMesh>(Asset); Mesh &&
			(Mesh->GetStaticMaterials().IsEmpty() || Mesh->GetStaticMaterials().ContainsByPredicate(
				[](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; })))
		{
			return false;
		}
	}
	return true;
}

static void AddTowerMesh(UMeshComponent& Source, const FString& Path)
{
	if (UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source,
		AcTownDecorationAssets::Resolve<UStaticMesh>(Path), EAcPresentationLighting::RetainSource))
	{
		Detail->ComponentTags.Add(TEXT("GharundimTowerHouseAuthored"));
	}
}

void AcGharundimTowerHouse::AttachExterior(UMeshComponent& Source, uint32 Identity)
{
	if (Identity != ExteriorId || !Source.GetOwner() ||
		Source.ComponentHasTag(TEXT("GharundimTowerHouseBound")) || !IsTowerHouseAvailable())
	{
		return;
	}
	AddTowerMesh(Source, FString(AssetRoot) + TEXT("SM_exterior"));
	for (const FName Slot : Source.GetMaterialSlotNames())
	{
		const FString Name = Slot.ToString();
		if (!Name.StartsWith(TEXT("surface_0x")))
		{
			continue;
		}
		const uint32 Surface = FCString::Strtoui64(*Name.Mid(10), nullptr, 16);
		const FString Path = TowerSurfacePath(true, Surface);
		if (!Path.IsEmpty())
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Source.GetMaterialIndex(Slot),
				AcTownDecorationAssets::Resolve<UMaterialInterface>(Path));
		}
	}
	Source.ComponentTags.Add(TEXT("GharundimTowerHouseBound"));
}

void AcGharundimTowerHouse::AttachRoom(UStaticMeshComponent& Source, uint32 Shape,
	const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces)
{
	if (!IsRoom(Shape) || !Source.GetStaticMesh() || !Source.GetOwner() ||
		Source.ComponentHasTag(TEXT("GharundimTowerHouseBound")) || !IsTowerHouseAvailable())
	{
		return;
	}
	if (Shape == 0x04F90002 || Shape == 0x04F90003)
	{
		AddTowerMesh(Source, FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Arcanum/")) +
			(Shape == 0x04F90002 ? TEXT("SM_04C60000_oak") : TEXT("SM_04C60003_oak")));
	}
	for (const TPair<FName, int32>& Entry : Slots)
	{
		if (!Surfaces.IsValidIndex(Entry.Value))
		{
			continue;
		}
		const FString Path = TowerSurfacePath(false, Surfaces[Entry.Value]);
		if (!Path.IsEmpty())
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Source.GetMaterialIndex(Entry.Key),
				AcTownDecorationAssets::Resolve<UMaterialInterface>(Path));
		}
	}
	Source.ComponentTags.Add(TEXT("GharundimTowerHouseBound"));
}
