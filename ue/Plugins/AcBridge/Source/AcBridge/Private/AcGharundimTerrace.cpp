#include "AcGharundimTerrace.h"
#include "AcGharundimBazaar.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

namespace
{
struct FTerraceSurface
{
	const TCHAR* Slot = nullptr;
	const TCHAR* Finish = nullptr;
};
}

static const FTerraceSurface TerraceSurfaces[] = {
	{TEXT("surface_0x080001C9"), TEXT("M_native_timber")},
	{TEXT("surface_0x08000372"), TEXT("M_native_timber")},
	{TEXT("surface_0x080004BB"), TEXT("M_mortar")},
	{TEXT("surface_0x08000604"), TEXT("M_plaster")},
	{TEXT("surface_0x0800071E"), TEXT("M_plaster")},
	{TEXT("surface_0x08000727"), TEXT("M_plaster")},
	{TEXT("surface_0x08000728"), TEXT("M_plaster")},
	{TEXT("surface_0x08000729"), TEXT("M_plaster")},
	{TEXT("surface_0x0800072A"), TEXT("M_plaster")},
	{TEXT("surface_0x0800072B"), TEXT("M_plaster")},
	{TEXT("surface_0x0800072C"), TEXT("M_plaster")},
	{TEXT("surface_0x0800072D"), TEXT("M_terracotta")},
	{TEXT("surface_0x0800072F"), TEXT("M_green")},
};

static FString TerraceFinishPath(const TCHAR* Name)
{
	return FString(FString(Name) == TEXT("M_plaster") ? AcGharundimTerrace::AssetRoot
		: AcGharundimBazaar::AssetRoot) + Name;
}

TArray<FSoftObjectPath> AcGharundimTerrace::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const TCHAR* Name : {TEXT("TerraceExterior"), TEXT("Door00"), TEXT("Door01"),
		TEXT("Viga0"), TEXT("Viga1"), TEXT("Viga2"), TEXT("Viga3")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_") + Name));
	}
	for (const FTerraceSurface& Surface : TerraceSurfaces)
	{
		Result.AddUnique(AcTownDecorationAssets::ObjectPath(TerraceFinishPath(Surface.Finish)));
	}
	return Result;
}

bool AcGharundimTerrace::IsReady()
{
	for (const FSoftObjectPath& Path : AssetPaths())
	{
		UObject* Asset = Path.ResolveObject();
		if (!Asset) { return false; }
		if (const UStaticMesh* Mesh = Cast<UStaticMesh>(Asset); Mesh &&
			(Mesh->GetStaticMaterials().IsEmpty() || Mesh->GetStaticMaterials().ContainsByPredicate(
				[](const FStaticMaterial& Surface) { return !Surface.MaterialInterface; })))
		{
			return false;
		}
	}
	return true;
}

void AcGharundimTerrace::Attach(UMeshComponent& Source, uint32 Identity)
{
	if (Identity != ExteriorId || !Source.GetOwner() || Source.ComponentHasTag(TEXT("GharundimTerraceBound")) || !IsReady())
	{
		return;
	}
	TArray<int32> Slots;
	TArray<UMaterialInterface*> Finishes;
	for (const FTerraceSurface& Surface : TerraceSurfaces)
	{
		const int32 Slot = Source.GetMaterialIndex(Surface.Slot);
		UMaterialInterface* Finish = AcTownDecorationAssets::Resolve<UMaterialInterface>(TerraceFinishPath(Surface.Finish));
		if (Slot == INDEX_NONE || !Finish) { return; }
		Slots.Add(Slot);
		Finishes.Add(Finish);
	}
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AssetRoot) + TEXT("SM_TerraceExterior"));
	UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource);
	if (!Detail) { return; }
	Detail->ComponentTags.Add(TEXT("GharundimTerraceAuthored"));
	for (int32 Index = 0; Index < Slots.Num(); ++Index)
	{
		UAcHoltburgPresentationComponent::AddSurface(Source, Slots[Index], Finishes[Index]);
	}
	Source.ComponentTags.Add(TEXT("GharundimTerraceBound"));
}
