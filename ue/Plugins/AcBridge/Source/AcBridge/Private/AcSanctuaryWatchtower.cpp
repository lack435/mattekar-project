#include "AcSanctuaryWatchtower.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

namespace
{
struct FWatchtowerPart
{
	uint32 Identity = 0;
	const TCHAR* Name = nullptr;
};
struct FWatchtowerVisual
{
	UStaticMesh* Mesh = nullptr;
	FTransform Transform = FTransform::Identity;
};
}

static constexpr const TCHAR* WatchtowerRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Watchtower/");
static constexpr const TCHAR* RailingRoot = TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_railing_");
static const FWatchtowerPart WatchtowerParts[] = {
	{0x01001106, TEXT("watchtower_exterior")}, {0x01001106, TEXT("watchtower_lining")},
	{0x020003EC, TEXT("stairs_tread_x")}, {0x020003EC, TEXT("stairs_tread_y")},
	{0x020003EC, TEXT("stairs_stringer_east")}, {0x020003EC, TEXT("stairs_stringer_west")},
	{0x020003EC, TEXT("stairs_stringer_north")}, {0x020003EC, TEXT("stairs_stringer_south")},
	{0x020003EC, TEXT("stairs_peg")}
};

TArray<FSoftObjectPath> AcSanctuaryWatchtower::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const FWatchtowerPart& Part : WatchtowerParts)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString(WatchtowerRoot) + TEXT("SM_") + Part.Name));
	}
	Result.Add(AcTownDecorationAssets::ObjectPath(FString(WatchtowerRoot) + TEXT("M_Coastal")));
	for (const TCHAR* Piece : {TEXT("post"), TEXT("open_rail")})
	{
		for (const TCHAR* Finish : {TEXT("oak"), TEXT("iron"), TEXT("fitting")})
		{
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(RailingRoot) + Piece + TEXT("_") + Finish));
		}
	}
	return Result;
}

TArray<UStaticMeshComponent*> AcSanctuaryWatchtower::Attach(UMeshComponent& Source, uint32 Identity)
{
	TArray<UStaticMeshComponent*> Result;
	if (!Source.GetOwner() || Source.ComponentHasTag(TEXT("SanctuaryWatchtowerBound"))) { return Result; }
	const bool bRoom = Identity == 0x03E30000 || Identity == 0x03E30001;
	UMaterialInterface* Coastal = bRoom ? AcTownDecorationAssets::Resolve<UMaterialInterface>(
		FString(WatchtowerRoot) + TEXT("M_Coastal")) : nullptr;
	if (bRoom && !Coastal) { return Result; }
	TArray<FWatchtowerVisual> Visuals;
	for (const FWatchtowerPart& Part : WatchtowerParts)
	{
		if (Part.Identity != Identity) { continue; }
		Visuals.Add({AcTownDecorationAssets::Resolve<UStaticMesh>(FString(WatchtowerRoot) + TEXT("SM_") + Part.Name)});
	}
	if (Identity == 0x020003B4 || Identity == 0x020003B5)
	{
		for (const TCHAR* Finish : {TEXT("oak"), TEXT("iron"), TEXT("fitting")})
		{
			const FVector PostOffset(Identity == 0x020003B5 ? -109 : 0, 0, 50);
			Visuals.Add({AcTownDecorationAssets::Resolve<UStaticMesh>(FString(RailingRoot) + TEXT("post_") + Finish),
				FTransform(PostOffset)});
			if (Identity == 0x020003B5)
			{
				Visuals.Add({AcTownDecorationAssets::Resolve<UStaticMesh>(FString(RailingRoot) + TEXT("open_rail_") + Finish),
					FTransform(FVector(0, 0, 50))});
			}
		}
	}
	// Resolve the whole source bundle before hiding its original presentation.
	if ((!bRoom && Visuals.IsEmpty()) || Visuals.ContainsByPredicate([](const FWatchtowerVisual& Visual)
		{ return !Visual.Mesh || Visual.Mesh->GetStaticMaterials().IsEmpty() ||
			Visual.Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Finish)
				{ return !Finish.MaterialInterface; }); })) { return Result; }
	for (const FWatchtowerVisual& Visual : Visuals)
	{
		if (UStaticMeshComponent* Piece = UAcHoltburgPresentationComponent::AddMesh(
			Source, Source, Visual.Mesh, EAcPresentationLighting::RetainSource, NAME_None, Visual.Transform))
		{
			Piece->ComponentTags.Add(TEXT("SanctuaryWatchtowerAuthored"));
			Result.Add(Piece);
		}
	}
	if (bRoom)
	{
		for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Coastal);
		}
	}
	else if (!Result.IsEmpty())
	{
		UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
	}
	Source.ComponentTags.Add(TEXT("SanctuaryWatchtowerBound"));
	return Result;
}
