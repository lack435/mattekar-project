#include "AcCandethMarket.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Util/AcMeshCollision.h"

static constexpr uint32 TreeSetup = 0x02000F8E;
static constexpr uint32 DeckModel = 0x01002C94;
static constexpr const TCHAR* TreePath = TEXT("/Game/Mattekar/Rendition/WorldArt/CandethKeep/ThreeMakersTree/StaticMeshes/ThreeMakersTree");
static constexpr const TCHAR* DeckPath = TEXT("/Game/Mattekar/Rendition/WorldArt/CandethKeep/MarketDeck/StaticMeshes/ThreeMakersDeck");
static constexpr const TCHAR* HoopsPath = TEXT("/Game/Mattekar/Rendition/WorldArt/CandethKeep/MarketDeck/StaticMeshes/ThreeMakersHoops");
static constexpr const TCHAR* GharundimRug = TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_gharundim_rug_gharundim_rug");
static constexpr const TCHAR* OchreRug = TEXT("/Game/Mattekar/Rendition/WorldArt/Dungeons/AcademyRug/academy-ochre-rug/StaticMeshes/academy-ochre-rug");
static constexpr const TCHAR* HiddenPath = TEXT("/Game/Mattekar/Rendition/WorldArt/Sho/Smith/M_hidden");

bool AcCandethMarket::Supports(uint32 Landblock, uint32 Identity)
{
	return Landblock == 0x2B12 && (Identity == TreeSetup || Identity == DeckModel);
}

TArray<FSoftObjectPath> AcCandethMarket::AssetPaths()
{
	using AcTownDecorationAssets::ObjectPath;
	return {ObjectPath(TreePath), ObjectPath(DeckPath), ObjectPath(HoopsPath), ObjectPath(GharundimRug), ObjectPath(OchreRug), ObjectPath(HiddenPath)};
}

static UStaticMeshComponent* AddMarketMesh(UStaticMeshComponent& Source, UStaticMesh* Mesh, const FTransform& Mount)
{
	UStaticMeshComponent* Part = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh,
		EAcPresentationLighting::RetainSource, NAME_None, Mount);
	if (Part) { AcUtil::OptOutOfCameraCollision(*Part); }
	return Part;
}

void AcCandethMarket::Attach(UStaticMeshComponent& Source, uint32 Identity)
{
	const bool bTree = Identity == TreeSetup;
	const FVector Anchor(834000., -346800., bTree ? 4800.5 : 7293.11);
	if (!(Source.GetComponentLocation() + FVector(Source.GetWorld()->OriginLocation)).Equals(Anchor, 1.)) { return; }
	using AcTownDecorationAssets::Resolve;
	UStaticMesh* Mesh = Resolve<UStaticMesh>(bTree ? TreePath : DeckPath);
	UStaticMesh* Hoops = bTree ? nullptr : Resolve<UStaticMesh>(HoopsPath);
	UMaterialInterface* Hidden = Resolve<UMaterialInterface>(HiddenPath);
	if (!Mesh || (!bTree && !Hoops) || !Hidden) { return; }
	UStaticMeshComponent* MarketMesh = AddMarketMesh(Source, Mesh, FTransform::Identity);
	if (!MarketMesh) { return; }
	for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
	{
		UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Hidden);
	}
	if (!bTree)
	{
		// At grazing sun angles the screen-space contact trace hits the walking boards themselves.
		MarketMesh->SetCastContactShadow(false);
		AddMarketMesh(Source, Hoops, FTransform::Identity);
		AddMarketMesh(Source, Resolve<UStaticMesh>(GharundimRug),
			FTransform(FRotator(0., -31.6, 0.), FVector(850., -523., 2.1), FVector(1.05, 1.05, .65)));
		AddMarketMesh(Source, Resolve<UStaticMesh>(OchreRug),
			FTransform(FRotator(0., 135.4, 0.), FVector(-716., 708., 1.5), FVector(.49, .49, 1.)));
	}
}
