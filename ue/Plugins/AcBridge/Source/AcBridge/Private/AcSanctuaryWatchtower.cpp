#include "AcSanctuaryWatchtower.h"
#include "AcAncientSanctuary.h"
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
static constexpr const TCHAR* WatchtowerTrialRoot = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Quarry9978/Masons/Site/");
static constexpr const TCHAR* WatchtowerHidden = TEXT("/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Coastal/M_HiddenRail");
static const TCHAR* const TrialPieces[] = {TEXT("SM_WatchExterior"), TEXT("SM_WatchLining"), TEXT("SM_WatchBlades")};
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
	if (AcAncientSanctuary::IsTrialEnabled())
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(WatchtowerHidden));
		for (const TCHAR* Piece : TrialPieces)
		{
			Result.Add(AcTownDecorationAssets::ObjectPath(FString(WatchtowerTrialRoot) + Piece));
		}
	}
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
	// The ground room has the matching shell at each site. Only mask its
	// old wall pair when the complete overlay and its materials are loaded.
	UMaterialInterface* Hidden = nullptr;
	UStaticMesh* Lining = nullptr;
	UStaticMesh* Blades = nullptr;
	if (AcAncientSanctuary::IsTrialEnabled() && (Identity == 0x01001106 ||
		(Identity == 0x03E30000 && Source.GetNumMaterials() == 4)))
	{
		TArray<FWatchtowerVisual> Trial;
		for (const TCHAR* Piece : TrialPieces)
		{
			UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(WatchtowerTrialRoot) + Piece);
			if (!Mesh || Mesh->GetNumLODs() != 4 || Mesh->GetStaticMaterials().IsEmpty() ||
				Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Finish)
					{ return !Finish.MaterialInterface; }))
			{
				break;
			}
			Trial.Add({Mesh});
		}
		if (Trial.Num() == UE_ARRAY_COUNT(TrialPieces))
		{
			Hidden = AcTownDecorationAssets::Resolve<UMaterialInterface>(WatchtowerHidden);
			if (Hidden && !bRoom)
			{
				Lining = Trial[1].Mesh;
				Blades = Trial[2].Mesh;
				Visuals = MoveTemp(Trial);
			}
		}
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
			if (Visual.Mesh == Blades)
			{
				Piece->SetCastShadow(false);
				Piece->SetCastContactShadow(false);
			}
			if (Visual.Mesh == Lining)
			{
				Piece->SetAffectDistanceFieldLighting(false);
			}
			Piece->ComponentTags.Add(TEXT("SanctuaryWatchtowerAuthored"));
			Result.Add(Piece);
		}
	}
	if (bRoom)
	{
		for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Hidden && Slot >= 2 ? Hidden : Coastal);
		}
	}
	else if (!Result.IsEmpty())
	{
		UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
	}
	Source.ComponentTags.Add(TEXT("SanctuaryWatchtowerBound"));
	return Result;
}
