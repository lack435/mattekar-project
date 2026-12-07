#include "AcGharundimArcanum.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

bool AcGharundimArcanum::IsRoom(uint32 Shape)
{
	return Shape >= 0x04F80000 && Shape <= 0x04F80006;
}

static FString ArcanumSurfacePath(uint32 Shape, uint32 Surface)
{
	const TCHAR* Relative = nullptr;
	const TCHAR* Root = TEXT("/Game/Mattekar/Rendition/WorldArt/Gharundim/");
	if (Shape == AcGharundimArcanum::ExteriorId)
	{
		switch (Surface)
		{
		case 0x080004BB: Relative = TEXT("Arcanum25E3/M_brick_bed"); break;
		case 0x08000722: Relative = TEXT("Arcanum25E3/M_gable_timber"); break;
		case 0x08000724: Relative = TEXT("Arcanum25E3/M_glass"); break;
		case 0x0800072D: Relative = TEXT("Bazaar/M_terracotta"); break;
		case 0x0800072F: Relative = TEXT("Arcanum25E3/M_frieze"); break;
		case 0x08000604: case 0x0800071E: case 0x08000728: case 0x0800072A: case 0x0800072C:
			Relative = TEXT("Terrace/M_plaster"); break;
		default: break;
		}
	}
	else if (AcGharundimArcanum::IsRoom(Shape))
	{
		switch (Surface)
		{
		case 0x080004BB: Relative = TEXT("Smith/M_workshop_stone"); break;
		case 0x0800071C: Relative = TEXT("Arcanum25E3/M_rough_plaster"); break;
		case 0x08000724: Relative = TEXT("Arcanum25E3/M_glass"); break;
		case 0x08000722:
			if (Shape == 0x04F80001 || Shape == 0x04F80004) { Relative = TEXT("BazaarInterior/M_dome_hidden"); }
			else if (Shape == 0x04F80002) { Relative = TEXT("Arcanum25E3/M_rough_plaster"); }
			else if (Shape == 0x04F80003)
			{
				Root = TEXT("/Game/Mattekar/Rendition/Holtburg/");
				Relative = TEXT("Arcanum/M_plaster");
			}
			else { Relative = TEXT("Arcanum25E3/M_timber"); }
			break;
		case 0x08000723:
			if (Shape == 0x04F80002 || Shape == 0x04F80003) { Relative = TEXT("Arcanum25E3/M_ceiling"); }
			else
			{
				Root = TEXT("/Game/Mattekar/Rendition/Holtburg/");
				Relative = TEXT("Town/Remaster/M_Joinery");
			}
			break;
		case 0x0800032A:
			Root = TEXT("/Game/Mattekar/Rendition/Holtburg/");
			Relative = TEXT("Arcanum/M_CragstoneFloor"); break;
		case 0x080001A5:
			Root = TEXT("/Game/Mattekar/Rendition/Holtburg/");
			Relative = TEXT("Town/GeneralStore/M_BasementWall"); break;
		case 0x08000372:
			Root = TEXT("/Game/Mattekar/Rendition/Holtburg/");
			Relative = TEXT("Town/GeneralStore/M_StoneFloor"); break;
		default: break;
		}
	}
	return Relative ? FString(Root) + Relative : FString();
}

TArray<FSoftObjectPath> AcGharundimArcanum::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const TCHAR* Name : {TEXT("exterior"), TEXT("shop"), TEXT("tower"), TEXT("passage"), TEXT("entry")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_") + Name));
	}
	for (uint32 Shape : {ExteriorId, 0x04F80000u, 0x04F80001u, 0x04F80002u, 0x04F80003u, 0x04F80004u, 0x04F80005u, 0x04F80006u})
	{
		for (uint32 Surface : {0x080004BBu, 0x08000604u, 0x08000722u, 0x08000724u, 0x0800072Du,
			0x0800072Fu, 0x0800071Cu, 0x08000723u, 0x0800032Au, 0x080001A5u, 0x08000372u})
		{
			const FString Path = ArcanumSurfacePath(Shape, Surface);
			if (!Path.IsEmpty()) { Result.AddUnique(AcTownDecorationAssets::ObjectPath(Path)); }
		}
	}
	return Result;
}

static bool IsArcanumAvailable()
{
	for (const FSoftObjectPath& Path : AcGharundimArcanum::AssetPaths())
	{
		UObject* Asset = Path.ResolveObject();
		if (!Asset) { return false; }
		if (const UStaticMesh* Mesh = Cast<UStaticMesh>(Asset); Mesh &&
			(Mesh->GetStaticMaterials().IsEmpty() || Mesh->GetStaticMaterials().ContainsByPredicate(
				[](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; })))
		{
			return false;
		}
	}
	return true;
}

static void AddArcanumPart(UMeshComponent& Source, const TCHAR* Name)
{
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcGharundimArcanum::AssetRoot) + TEXT("SM_") + Name);
	if (UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource))
	{
		Detail->ComponentTags.Add(TEXT("GharundimArcanumAuthored"));
	}
}

void AcGharundimArcanum::AttachExterior(UMeshComponent& Source, uint32 Identity)
{
	if (Identity != ExteriorId || !Source.GetOwner() || Source.ComponentHasTag(TEXT("GharundimArcanumBound")) ||
		!IsArcanumAvailable()) { return; }
	AddArcanumPart(Source, TEXT("exterior"));
	for (const FName Slot : Source.GetMaterialSlotNames())
	{
		const FString Name = Slot.ToString();
		if (!Name.StartsWith(TEXT("surface_0x"))) { continue; }
		const uint32 Surface = FCString::Strtoui64(*Name.Mid(10), nullptr, 16);
		const FString Path = ArcanumSurfacePath(Identity, Surface);
		if (!Path.IsEmpty())
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Source.GetMaterialIndex(Slot),
				AcTownDecorationAssets::Resolve<UMaterialInterface>(Path));
		}
	}
	Source.ComponentTags.Add(TEXT("GharundimArcanumBound"));
}

void AcGharundimArcanum::AttachRoom(UStaticMeshComponent& Source, uint32 Shape,
	const TMap<FName, int32>& Slots, const TArray<uint32>& Surfaces)
{
	if (!IsRoom(Shape) || !Source.GetStaticMesh() || !Source.GetOwner() ||
		Source.ComponentHasTag(TEXT("GharundimArcanumBound")) || !IsArcanumAvailable()) { return; }
	switch (Shape)
	{
	case 0x04F80001: AddArcanumPart(Source, TEXT("entry")); break;
	case 0x04F80002: AddArcanumPart(Source, TEXT("tower")); break;
	case 0x04F80003: AddArcanumPart(Source, TEXT("shop")); break;
	case 0x04F80004: AddArcanumPart(Source, TEXT("passage")); break;
	default: break;
	}
	for (const TPair<FName, int32>& Entry : Slots)
	{
		if (!Surfaces.IsValidIndex(Entry.Value)) { continue; }
		const FString Path = ArcanumSurfacePath(Shape, Surfaces[Entry.Value]);
		if (!Path.IsEmpty())
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Source.GetMaterialIndex(Entry.Key),
				AcTownDecorationAssets::Resolve<UMaterialInterface>(Path));
		}
	}
	Source.ComponentTags.Add(TEXT("GharundimArcanumBound"));
}
