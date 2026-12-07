#include "AcGharundimBazaar.h"
#include "AcGharundimBazaarInterior.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

namespace
{
struct FBazaarSurface
{
	const TCHAR* Slot = nullptr;
	const TCHAR* Finish = nullptr;
};
}

static const FBazaarSurface BazaarSurfaces[] = {
	{TEXT("surface_0x080001C9"), TEXT("M_native_timber")},
	{TEXT("surface_0x080004BB"), TEXT("M_native_roof")},
	{TEXT("surface_0x08000604"), TEXT("M_plaster")},
	{TEXT("surface_0x0800071E"), TEXT("M_plaster")},
	{TEXT("surface_0x08000720"), TEXT("M_dome_hidden")},
	{TEXT("surface_0x08000728"), TEXT("M_plaster")},
	{TEXT("surface_0x08000729"), TEXT("M_plaster")},
	{TEXT("surface_0x0800072C"), TEXT("M_plaster")},
	{TEXT("surface_0x0800072D"), TEXT("M_terracotta")},
	{TEXT("surface_0x0800072F"), TEXT("M_plaster")},
	{TEXT("surface_0x08000733"), TEXT("M_plaster")},
};

static FString FinishPath(const TCHAR* Name)
{
	// The saved assembled shell has four open roundels, matching its interior.
	return FString(Name) == TEXT("M_plaster")
		? FString(AcGharundimBazaarInterior::AssetRoot) + TEXT("M_exterior_plaster")
		: FString(AcGharundimBazaar::AssetRoot) + Name;
}

static const TCHAR* BazaarMesh(uint32 Identity)
{
	switch (Identity)
	{
	case AcGharundimBazaar::ExteriorId: return TEXT("SM_BazaarExterior");
	case 0x0200036F: return TEXT("SM_Arcade36F");
	case 0x02000370: return TEXT("SM_Arcade370");
	case 0x02000371: return TEXT("SM_Arcade371");
	default: return nullptr;
	}
}

bool AcGharundimBazaar::IsSupported(uint32 Identity)
{
	return BazaarMesh(Identity) != nullptr;
}

TArray<FSoftObjectPath> AcGharundimBazaar::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const uint32 Identity : {ExteriorId, 0x0200036FU, 0x02000370U, 0x02000371U})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + BazaarMesh(Identity)));
	}
	for (const FBazaarSurface& Surface : BazaarSurfaces)
	{
		Result.AddUnique(AcTownDecorationAssets::ObjectPath(FinishPath(Surface.Finish)));
	}
	return Result;
}

void AcGharundimBazaar::Attach(UMeshComponent& Source, uint32 Identity)
{
	const TCHAR* MeshName = BazaarMesh(Identity);
	if (!MeshName || !Source.GetOwner() || Source.ComponentHasTag(TEXT("GharundimBazaarBound"))) { return; }
	// Verify the complete family before touching any native slot. A missing optional
	// payload leaves all native presentation available, including the open arcades.
	for (const FSoftObjectPath& Path : AssetPaths())
	{
		UObject* Asset = Path.ResolveObject();
		if (!Asset) { return; }
		if (const UStaticMesh* Part = Cast<UStaticMesh>(Asset); Part &&
			(Part->GetStaticMaterials().IsEmpty() || Part->GetStaticMaterials().ContainsByPredicate(
				[](const FStaticMaterial& Surface) { return !Surface.MaterialInterface; })))
		{
			return;
		}
	}
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AssetRoot) + MeshName);
	if (!Mesh || Mesh->GetStaticMaterials().IsEmpty() ||
		Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Surface) { return !Surface.MaterialInterface; }))
	{
		return;
	}
	TArray<int32> Slots;
	TArray<UMaterialInterface*> Finishes;
	if (Identity == ExteriorId)
	{
		for (const FBazaarSurface& Surface : BazaarSurfaces)
		{
			const int32 Slot = Source.GetMaterialIndex(Surface.Slot);
			UMaterialInterface* Finish = AcTownDecorationAssets::Resolve<UMaterialInterface>(FinishPath(Surface.Finish));
			if (Slot == INDEX_NONE || !Finish) { return; }
			Slots.Add(Slot);
			Finishes.Add(Finish);
		}
	}
	UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource);
	if (!Detail) { return; }
	Detail->ComponentTags.Add(TEXT("GharundimBazaarAuthored"));
	if (Identity == ExteriorId)
	{
		for (int32 Index = 0; Index < Slots.Num(); ++Index)
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Slots[Index], Finishes[Index]);
		}
	}
	else
	{
		// Authored bays include the shell and foundations; the native mesh remains
		// collision authority and is restored by the presentation owner in Classic.
		UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
	}
	Source.ComponentTags.Add(TEXT("GharundimBazaarBound"));
}
