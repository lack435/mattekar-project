#include "AcCoastalFortress.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

namespace
{
struct FCoastalPart
{
	uint32 Identity = 0;
	const TCHAR* Name = nullptr;
};
struct FCoastalSurface
{
	uint32 Surface = 0;
	const TCHAR* Material = nullptr;
};
}

static constexpr const TCHAR* CoastalRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Coastal/");
static constexpr const TCHAR* NativeStone = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Hilltop/M_2");
static const FCoastalPart CoastalParts[] = {
	{0x01003369, TEXT("sanctuary")}, {0x01003369, TEXT("crown")}, {0x01003369, TEXT("foundation")},
	{0x0100336D, TEXT("approach")}, {0x0100336D, TEXT("rails")},
	{0x059D0000, TEXT("gallery")}, {0x059D0000, TEXT("gallery_floor")},
	{0x059D000A, TEXT("chamber")}, {0x059D000A, TEXT("plaques")}, {0x020009A1, TEXT("stairs")}
};
static const TCHAR* CoastalMaterials[] = {
	TEXT("Stone"), TEXT("Roof"), TEXT("Paving"), TEXT("Foundation"), TEXT("Iron"), TEXT("NativeIron"),
	TEXT("Plaque"), TEXT("Green"), TEXT("DarkGreen"), TEXT("Marble"), TEXT("Stair"), TEXT("StairBacking"),
	TEXT("GalleryFloor"), TEXT("HiddenRail")
};

TArray<FSoftObjectPath> AcCoastalFortress::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const FCoastalPart& Part : CoastalParts)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(CoastalRoot) + TEXT("SM_") + Part.Name));
	}
	for (const TCHAR* Material : CoastalMaterials)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(CoastalRoot) + TEXT("M_") + Material));
	}
	Result.Add(AcTownDecorationAssets::ObjectPath(NativeStone));
	return Result;
}

TArray<UStaticMeshComponent*> AcCoastalFortress::Attach(UMeshComponent& Source, uint32 Identity)
{
	TArray<UStaticMeshComponent*> Result;
	if (!Source.GetOwner() || Source.ComponentHasTag(TEXT("CoastalFortressBound"))) { return Result; }
	const bool bCell = Identity >= 0x059D0000 && Identity <= 0x059D0019;
	TArray<FCoastalSurface> Surfaces;
	if (Identity == 0x01003369)
	{
		Surfaces = {{0x080001F7, TEXT("Roof")}, {0x080006DE, TEXT("NativeIron")}};
	}
	else if (Identity == 0x0100336D)
	{
		Surfaces = {{0x080006DE, TEXT("HiddenRail")}};
	}
	else if (Identity == 0x020009A1)
	{
		Surfaces = {{0x08000ACB, TEXT("StairBacking")}, {0x08000ACC, TEXT("StairBacking")}};
	}
	else if (Identity == 0x01004127)
	{
		Surfaces = {{0x08000389, TEXT("Marble")}, {0x08000837, TEXT("DarkGreen")}, {0x08000838, TEXT("Green")}};
	}
	else if (!bCell) { return Result; }
	// Resolve every dependency before claiming a source or changing its slots.
	UMaterialInterface* Stone = AcTownDecorationAssets::Resolve<UMaterialInterface>(NativeStone);
	if (!Stone) { return Result; }
	TArray<UMaterialInterface*> Finishes;
	Finishes.Init(Stone, Source.GetNumMaterials());
	for (const FCoastalSurface& Surface : Surfaces)
	{
		const int32 Slot = Source.GetMaterialIndex(FName(*FString::Printf(TEXT("surface_0x%08X"), Surface.Surface)));
		UMaterialInterface* Finish = AcTownDecorationAssets::Resolve<UMaterialInterface>(
			FString(CoastalRoot) + TEXT("M_") + Surface.Material);
		if (!Finishes.IsValidIndex(Slot) || !Finish) { return Result; }
		Finishes[Slot] = Finish;
	}
	TArray<UStaticMesh*> Meshes;
	for (const FCoastalPart& Part : CoastalParts)
	{
		if (Part.Identity != Identity) { continue; }
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(CoastalRoot) + TEXT("SM_") + Part.Name);
		if (!Mesh || Mesh->GetStaticMaterials().IsEmpty() ||
			Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Finish) { return !Finish.MaterialInterface; }))
		{
			return Result;
		}
		Meshes.Add(Mesh);
	}
	for (UStaticMesh* Mesh : Meshes)
	{
		if (UStaticMeshComponent* Visual = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource))
		{
			Visual->ComponentTags.Add(TEXT("CoastalFortressAuthored"));
			Result.Add(Visual);
		}
	}
	for (int32 Slot = 0; Slot < Finishes.Num(); ++Slot)
	{
		UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Finishes[Slot]);
	}
	// Cladding retains the native shell, cells and stair/platform collision.
	Source.ComponentTags.Add(TEXT("CoastalFortressBound"));
	return Result;
}
