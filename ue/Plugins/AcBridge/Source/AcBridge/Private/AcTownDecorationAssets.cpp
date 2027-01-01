#include "AcTownDecorationAssets.h"
#include "AcAssetLibrary.h"
#include "AcAuthoredPropCatalog.h"
#include "AcAuthoredPropPolicy.h"
#include "AcCandethMarket.h"
#include "AcCandethWaylights.h"
#include "AcChimneyFlues.h"
#include "AcTombRoomKit.h"
#include "AcAluvianPlaster.h"
#include "AcEarthTunnel.h"
#include "AcSandEntrance.h"
#include "AcSanctuaryDungeon.h"
#include "AcDrudgeCitadel.h"
#include "AcMossDungeon.h"
#include "AcOlthoiHive.h"
#include "AcContainedWaterComponent.h"
#include "AcCragstoneStructures.h"
#include "AcGharundimBazaar.h"
#include "AcGharundimTerrace.h"
#include "AcGharundimSmith.h"
#include "AcGharundimF38.h"
#include "AcGharundimArcanum.h"
#include "AcGharundimTowerHouse.h"
#include "AcShoSmith.h"
#include "AcShoTrader.h"
#include "AcShoArchmage.h"
#include "AcShoInn.h"
#include "AcShoBlackSwan.h"
#include "AcShoTower.h"
#include "AcShoGrocer.h"
#include "AcShoArcanum.h"
#include "AcShoArcanumB.h"
#include "AcShoArcanumC.h"
#include "AcShoJeweler.h"
#include "AcShoFletcher.h"
#include "AcShoScribe.h"
#include "AcShoGate.h"
#include "AcShoFences.h"
#include "AcGharundimTent.h"
#include "AcGharundimCave.h"
#include "AcGharundimTerraceInterior.h"
#include "AcGharundimBazaarInterior.h"
#include "AcGeneralStore.h"
#include "AcAncientSanctuary.h"
#include "AcTowerHouse.h"
#include "AcArcanum.h"
#include "AcTownWallTorches.h"
#include "AcFireComponent.h"
#include "AcHoltburgSurrounds.h"
#include "AcHoltburgInteriors.h"
#include "AcRetailBuildingShells.h"
#include "AcHoltburgBronze.h"
#include "AcTraderShack.h"
#include "AcDryreachCottage.h"
#include "AcLogCottage.h"
#include "AcCanvasPavilion.h"
#include "AcSharedFortifications.h"
#include "AcCastleFortifications.h"
#include "AcRiverBridge.h"
#include "AcHoltburgTradeProps.h"
#include "AcCottageInterior.h"
#include "AcFurnishedChamber.h"
#include "AcDungeonArch.h"
#include "AcPrefabLightSlots.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcBridgeLog.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"

TArray<AcTownDecorationAssets::ESet> AcTownDecorationAssets::RequiredSets(uint32 Landblock, uint32 ModelOrShape)
{
	TArray<ESet> Result;
	if (UAcCandethWaylights::Supports(Landblock, ModelOrShape)) { Result.Add(ESet::CandethWaylights); }
	if (AcCandethMarket::Supports(Landblock, ModelOrShape)) { Result.Add(ESet::CandethMarket); }
	if (AcChimneyFlues::Find(ModelOrShape)) { Result.Add(ESet::ChimneyFlues); }
	if (AcSandEntrance::IsEntrance(ModelOrShape)) { Result.Add(ESet::SandEntrance); }
	if (ModelOrShape == AcShoSmith::ExteriorId) { Result.Add(ESet::ShoSmith); }
	if (AcShoSmith::IsRoom(ModelOrShape)) { Result.Add(ESet::ShoSmithInterior); }
	if (ModelOrShape == AcShoTrader::ExteriorId) { Result.Add(ESet::ShoTrader); }
	if (AcShoTrader::IsRoom(ModelOrShape)) { Result.Add(ESet::ShoTraderInterior); }
	if (ModelOrShape == AcShoArchmage::ExteriorId) { Result.Add(ESet::ShoArchmage); }
	if (ModelOrShape == AcShoInn::ExteriorId) { Result.Add(ESet::ShoInn); }
	if (AcShoInn::IsRoom(ModelOrShape) || ModelOrShape == AcShoInn::StairId) { Result.Add(ESet::ShoInnInterior); }
	if (ModelOrShape == AcShoJeweler::ExteriorId) { Result.Add(ESet::ShoJeweler); }
	if (AcShoJeweler::IsRoom(ModelOrShape) || ModelOrShape == AcShoJeweler::StairId) { Result.Add(ESet::ShoJewelerInterior); }
	if (ModelOrShape == AcShoBlackSwan::ExteriorId) { Result.Add(ESet::ShoBlackSwan); }
	if (ModelOrShape == AcShoGrocer::ExteriorId) { Result.Add(ESet::ShoGrocer); }
	if (ModelOrShape == AcShoGrocer::ShingledExteriorId) { Result.Add(ESet::ShoShingledGrocer); }
	if (AcShoGrocer::IsShingledRoom(ModelOrShape)) { Result.Add(ESet::ShoShingledGrocerInterior); }
	if (ModelOrShape == AcShoArcanum::ExteriorId) { Result.Add(ESet::ShoArcanum); }
	if (ModelOrShape == AcShoArcanumB::ExteriorId) { Result.Add(ESet::ShoArcanumB); }
	if (ModelOrShape == AcShoArcanumC::ExteriorId) { Result.Add(ESet::ShoArcanumC); }
	if (AcShoArcanum::IsRoom(ModelOrShape)) { Result.Add(ESet::ShoArcanumInterior); }
	if (AcShoArcanumB::IsRoom(ModelOrShape)) { Result.Add(ESet::ShoArcanumBInterior); }
	if (AcShoArcanumC::IsRoom(ModelOrShape)) { Result.Add(ESet::ShoArcanumCInterior); }
	if (AcShoGrocer::IsRoom(ModelOrShape) || ModelOrShape == AcShoGrocer::StairId) { Result.Add(ESet::ShoGrocerInterior); }
	if (AcShoTower::IsExterior(ModelOrShape)) { Result.Add(ESet::ShoTower); }
	if (AcShoTower::IsPagodaRoom(ModelOrShape)) { Result.Add(ESet::ShoPagodaInterior); }
	else if (AcShoTower::IsRoom(ModelOrShape) || AcShoTower::IsStair(ModelOrShape)) { Result.Add(ESet::ShoTowerInterior); }
	if (AcShoBlackSwan::IsRoom(ModelOrShape) || ModelOrShape == AcShoBlackSwan::StairId) { Result.Add(ESet::ShoBlackSwanInterior); }
	if (AcShoArchmage::IsRoom(ModelOrShape)) { Result.Add(ESet::ShoArchmageInterior); }
	if (ModelOrShape == AcShoScribe::ExteriorId) { Result.Add(ESet::ShoScribe); }
	if (ModelOrShape == AcShoGate::Identity) { Result.Add(ESet::ShoGate); }
	if (ModelOrShape == AcShoFences::Straight) { Result.Add(ESet::ShoFenceStraight); }
	if (ModelOrShape == AcShoFences::Diagonal) { Result.Add(ESet::ShoFenceDiagonal); }
	if (ModelOrShape == AcShoFences::Panel) { Result.Add(ESet::ShoFencePanel); }
	if (ModelOrShape == AcShoFences::Gateway) { Result.Add(ESet::ShoFenceGateway); }
	if (AcShoScribe::IsRoom(ModelOrShape)) { Result.Add(ESet::ShoScribeInterior); }
	if (ModelOrShape == AcShoFletcher::ExteriorId) { Result.Add(ESet::ShoFletcher); }
	if (AcShoFletcher::IsRoom(ModelOrShape)) { Result.Add(ESet::ShoFletcherInterior); }
	if (AcGharundimCave::IsSupported(ModelOrShape)) { Result.Add(ESet::GharundimCave); }
	if (AcGharundimTent::IsSupported(ModelOrShape))
	{
		Result.Add(AcGharundimTent::VariantFor(ModelOrShape) == AcGharundimTent::EVariant::A
			? ESet::GharundimTentA : ESet::GharundimTent);
	}
	if (ModelOrShape == AcGharundimF38::ExteriorId || AcGharundimF38::IsRoom(ModelOrShape))
	{ Result.Add(ESet::GharundimF38); }
	if (ModelOrShape == AcGharundimArcanum::ExteriorId || AcGharundimArcanum::IsRoom(ModelOrShape))
	{ Result.Add(ESet::GharundimArcanum); }
	if (ModelOrShape == AcGharundimTowerHouse::ExteriorId || AcGharundimTowerHouse::IsRoom(ModelOrShape))
	{
		Result.Add(ESet::GharundimTowerHouse);
	}
	if (ModelOrShape == AcGharundimSmith::ExteriorId || AcGharundimSmith::IsRoom(ModelOrShape))
	{ Result.Add(ESet::GharundimSmith); }
	if (ModelOrShape == AcGharundimTerrace::ExteriorId) { Result.Add(ESet::GharundimTerrace); }
	if (AcGharundimTerraceInterior::IsRoom(ModelOrShape)) { Result.Add(ESet::GharundimTerraceInterior); }
	if (AcGharundimBazaarInterior::IsRoom(ModelOrShape)) { Result.Add(ESet::GharundimBazaarInterior); }
	if (AcGharundimBazaar::IsSupported(ModelOrShape)) { Result.Add(ESet::GharundimBazaar); }
	if (AcCragstoneStructures::UsesFloatingPartition(ModelOrShape))
	{
		Result.Add(ESet::FloatingSanctuaryTower);
	}
	switch (AcCragstoneStructures::FamilyFor(ModelOrShape))
	{
	case AcCragstoneStructures::EFamily::CourtyardPaving: Result.Add(ESet::SanctuaryCourtyardPaving); break;
	case AcCragstoneStructures::EFamily::InlandFortress: Result.Add(ESet::SanctuaryInlandFortress); break;
	case AcCragstoneStructures::EFamily::AscendingTowers: Result.Add(ESet::SanctuaryAscendingTowers); break;
	case AcCragstoneStructures::EFamily::TornTower: Result.Add(ESet::SanctuaryTornTower); break;
	case AcCragstoneStructures::EFamily::SummitTower: Result.Add(ESet::SanctuarySummitTower); break;
	case AcCragstoneStructures::EFamily::CrownedShrine: Result.Add(ESet::CrownedSanctuaryShrine); break;
	case AcCragstoneStructures::EFamily::SteppedFortress: Result.Add(ESet::SteppedSanctuaryFortress); break;
	case AcCragstoneStructures::EFamily::DropWatchtower: Result.Add(ESet::SanctuaryDropWatchtower); break;
	case AcCragstoneStructures::EFamily::Tent: Result.Add(ESet::CragstoneTent); break;
	case AcCragstoneStructures::EFamily::Windmill: Result.Add(ESet::CragstoneWindmill); break;
	case AcCragstoneStructures::EFamily::Hilltop: Result.Add(ESet::CragstoneHilltop); break;
	case AcCragstoneStructures::EFamily::Shelter: Result.Add(ESet::EmpyreanShelter); break;
	case AcCragstoneStructures::EFamily::Tower: Result.Add(ESet::EmpyreanTower); break;
	case AcCragstoneStructures::EFamily::FloatingTower: Result.Add(ESet::FloatingSanctuaryTower); break;
	case AcCragstoneStructures::EFamily::LeaningTower: Result.Add(ESet::LeaningSanctuaryTower); break;
	case AcCragstoneStructures::EFamily::Coastal: Result.Add(ESet::CoastalFortress); break;
	case AcCragstoneStructures::EFamily::Spire: Result.Add(ESet::SanctuarySpire); break;
	case AcCragstoneStructures::EFamily::Fort: Result.Add(ESet::SanctuaryFort); break;
	case AcCragstoneStructures::EFamily::Earthen: Result.Add(ESet::SanctuaryEarthen); break;
	case AcCragstoneStructures::EFamily::Watchtower: Result.Add(ESet::SanctuaryWatchtower); break;
	case AcCragstoneStructures::EFamily::Lighthouse: Result.Add(ESet::SanctuaryLighthouse); break;
	case AcCragstoneStructures::EFamily::FloatingLighthouse: Result.Add(ESet::FloatingSanctuaryLighthouse); break;
	case AcCragstoneStructures::EFamily::FloatingDisc: Result.Add(ESet::FloatingSanctuaryDisc); break;
	case AcCragstoneStructures::EFamily::FloatingBridge: Result.Add(ESet::FloatingSanctuaryBridges); break;
	case AcCragstoneStructures::EFamily::FloatingPost: Result.Add(ESet::FloatingSanctuaryPosts); break;
	case AcCragstoneStructures::EFamily::LowShrine: Result.Add(ESet::SanctuaryLowShrine); break;
	case AcCragstoneStructures::EFamily::Guardian: Result.Add(ESet::SanctuaryGuardian); break;
	default: break;
	}
	const uint32 X = Landblock >> 8, Y = Landblock & 255;
	if (X >= 0xA8 && X <= 0xAA && Y >= 0xB2 && Y <= 0xB5) { Result.Add(ESet::TreeCrowns); }
	if (Landblock == 0xA9B4) { Result.Add(ESet::Holtburg); }
	if (ModelOrShape == AcGeneralStore::ExteriorId || AcGeneralStore::IsRoom(ModelOrShape))
	{
		Result.Add(ESet::GeneralStore);
	}
	if (Landblock != 0xA9B4)
	{
		if (ModelOrShape != UAcHoltburgSurrounds::MageExteriorId && (ModelOrShape >> 16) != 0x02FA &&
			(UAcHoltburgSurrounds::SupportsExterior(ModelOrShape) || AcHoltburgInteriors::IsSharedRoom(ModelOrShape) ||
				AcRetailBuildingShells::IsSharedBuilding(ModelOrShape) || AcHoltburgInteriors::IsStructure(ModelOrShape)))
		{
			Result.Add(ESet::SharedBuildings);
		}
		if (ModelOrShape == 0x01000C17 || (ModelOrShape >= 0x034E0000 && ModelOrShape <= 0x034E0018))
		{
			Result.Add(ESet::Tavern);
		}
	}
	if (AcCottageInterior::IsRoom(ModelOrShape)) { Result.Add(ESet::CottageRoom); }
	if (ModelOrShape == 0x03480000) { Result.Append({ESet::CottageLantern, ESet::CottageLanternLight}); }
	if (AcCottageInterior::IsTimber(ModelOrShape)) { Result.Add(ESet::CottageTimber); }
	if (ModelOrShape == AcCottageInterior::ExteriorId) { Result.Add(ESet::CottageExterior); }
	if (AcGeneralStore::IsStair(ModelOrShape)) { Result.Add(ESet::Stairs); }
	if (ModelOrShape == UAcHoltburgSurrounds::MageExteriorId || (ModelOrShape >> 16) == 0x02FA) { Result.Add(ESet::Mage); }
	if (ModelOrShape == 0x020000F8) { Result.Add(ESet::Necklace); }
	// A trade prop (a dungeon's straw pile, a shop's rail) loads its set wherever it is placed.
	if (AcHoltburgTradeProps::IsTradeProp(ModelOrShape)) { Result.AddUnique(ESet::TradeProps); }
	if (AcAncientSanctuary::UsesHeadTrial(ModelOrShape)) { Result.Add(ESet::SanctuaryHeads); }
	if (AcAncientSanctuary::UsesPassageTrial(ModelOrShape)) { Result.Add(ESet::SanctuaryPassages); }
	if (AcAncientSanctuary::IsSupported(ModelOrShape) ||
		(ModelOrShape == AcAncientSanctuary::TabletId && AcAncientSanctuary::IsTrialEnabled()))
	{
		Result.Add(ESet::Sanctuary);
	}
	if (AcHoltburgBronze::IsSupported(ModelOrShape))
	{
		Result.Add(ModelOrShape == AcHoltburgBronze::MemorialId ? ESet::AdvocateMemorial : ESet::BronzeMonument);
	}
	if (AcTraderShack::IsSupported(ModelOrShape)) { Result.Add(ESet::TraderShack); }
	if (AcDryreachCottage::IsSupported(ModelOrShape)) { Result.Add(ESet::DryreachCottage); }
	if (AcLogCottage::IsSupported(ModelOrShape)) { Result.Add(ESet::LogCottage); }
	if (AcRiverBridge::IsSupported(ModelOrShape)) { Result.Add(ESet::RiverBridge); }
	if (const TOptional<ESet> CastleSet = AcCastleFortifications::RequiredSet(ModelOrShape); CastleSet.IsSet())
	{
		Result.Add(CastleSet.GetValue());
	}
	if (AcSharedFortifications::IsSupported(ModelOrShape))
	{
		Result.Add(AcSharedFortifications::IsDetail(ModelOrShape) ? ESet::FortDetails : ESet::SharedFortifications);
	}
	if (AcCanvasPavilion::IsSupported(ModelOrShape))
	{
		Result.Add(AcCanvasPavilion::IsWedding(ModelOrShape) ? ESet::WeddingPavilion : ESet::CanvasPavilion);
	}
	if (AcTownWallTorches::Supports(ModelOrShape)) { Result.Add(ESet::WallTorch); }
	// A room with light slots may light a wall torch, a rock torch included (#3259).
	if (FAcPrefabLightTable::Shipped().FindRoom(ModelOrShape)) { Result.AddUnique(ESet::WallTorch); }
	if (ModelOrShape == AcTowerHouse::ExteriorId || AcTowerHouse::IsRoom(ModelOrShape)) { Result.Add(ESet::TowerHouse); }
	if (AcArcanum::IsExterior(ModelOrShape) || AcArcanum::IsRoom(ModelOrShape)) { Result.Add(ESet::Arcanum); }
	return Result;
}

TArray<FSoftObjectPath> AcTownDecorationAssets::Paths(ESet Set)
{
	if (Set == ESet::CandethMarket) { return AcCandethMarket::AssetPaths(); }
	if (Set == ESet::CandethWaylights) { return UAcCandethWaylights::AssetPaths(); }
	if (Set == ESet::ChimneyFlues) { return AcChimneyFlues::MeshPaths(); }
	if (Set == ESet::SanctuaryCourtyardPaving) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::CourtyardPaving); }
	if (Set == ESet::SanctuaryInlandFortress) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::InlandFortress); }
	if (Set == ESet::SanctuaryAscendingTowers) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::AscendingTowers); }
	if (Set == ESet::SanctuaryTornTower) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::TornTower); }
	if (Set == ESet::SanctuarySummitTower) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::SummitTower); }
	if (Set == ESet::SandEntrance) { return AcSandEntrance::AssetPaths(); }
	if (Set == ESet::SanctuarySpire) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Spire); }
	if (Set == ESet::SanctuaryFort) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Fort); }
	if (Set == ESet::EarthTunnel) { return AcEarthTunnel::AssetPaths(); }
	if (Set == ESet::MossGarden) { return AcMossDungeon::AssetPaths(); }
	if (Set == ESet::OlthoiHive) { return AcOlthoiHive::AssetPaths(); }
	if (Set == ESet::RiverstonePassage)
	{
		TArray<FSoftObjectPath> Paths = UAcFireComponent::AssetPaths();
		Paths.Add(UAcTombRoomKit::PassagePath());
		return Paths;
	}
	if (Set == ESet::TombRoom) { return {UAcTombRoomKit::AssetPath()}; }
	if (Set == ESet::DrudgeCitadel) { return AcDrudgeCitadel::AssetPaths(); }
	if (Set == ESet::SanctuaryDungeon) { return AcSanctuaryDungeon::AssetPaths(); }
	if (Set == ESet::ShoSmith) { return AcShoSmith::AssetPaths(); }
	if (Set == ESet::ShoSmithInterior) { return AcShoSmith::InteriorAssetPaths(); }
	if (Set == ESet::ShoTrader) { return AcShoTrader::AssetPaths(); }
	if (Set == ESet::ShoTraderInterior) { return AcShoTrader::InteriorAssetPaths(); }
	if (Set == ESet::ShoArchmage) { return AcShoArchmage::AssetPaths(); }
	if (Set == ESet::ShoInn) { return AcShoInn::AssetPaths(); }
	if (Set == ESet::ShoInnInterior) { return AcShoInn::InteriorAssetPaths(); }
	if (Set == ESet::ShoJeweler) { return AcShoJeweler::AssetPaths(); }
	if (Set == ESet::ShoJewelerInterior) { return AcShoJeweler::InteriorAssetPaths(); }
	if (Set == ESet::ShoBlackSwan) { return AcShoBlackSwan::AssetPaths(); }
	if (Set == ESet::ShoGrocer) { return AcShoGrocer::AssetPaths(); }
	if (Set == ESet::ShoShingledGrocer) { return AcShoGrocer::AssetPaths(true); }
	if (Set == ESet::ShoShingledGrocerInterior) { return AcShoGrocer::InteriorAssetPaths(true); }
	if (Set == ESet::ShoArcanum) { return AcShoArcanum::AssetPaths(); }
	if (Set == ESet::ShoArcanumB) { return AcShoArcanumB::AssetPaths(); }
	if (Set == ESet::ShoArcanumC) { return AcShoArcanumC::AssetPaths(); }
	if (Set == ESet::ShoArcanumInterior) { return AcShoArcanum::InteriorAssetPaths(); }
	if (Set == ESet::ShoArcanumBInterior) { return AcShoArcanumB::InteriorAssetPaths(); }
	if (Set == ESet::ShoArcanumCInterior) { return AcShoArcanumC::InteriorAssetPaths(); }
	if (Set == ESet::ShoGrocerInterior) { return AcShoGrocer::InteriorAssetPaths(); }
	if (Set == ESet::ShoTower) { return AcShoTower::AssetPaths(); }
	if (Set == ESet::ShoTowerInterior) { return AcShoTower::InteriorAssetPaths(); }
	if (Set == ESet::ShoPagodaInterior) { return AcShoTower::PagodaInteriorAssetPaths(); }
	if (Set == ESet::ShoBlackSwanInterior) { return AcShoBlackSwan::InteriorAssetPaths(); }
	if (Set == ESet::ShoArchmageInterior) { return AcShoArchmage::InteriorAssetPaths(); }
	if (Set == ESet::ShoScribe) { return AcShoScribe::AssetPaths(); }
	if (Set == ESet::ShoGate) { return AcShoGate::AssetPaths(); }
	if (Set == ESet::ShoFenceStraight) { return AcShoFences::AssetPaths(AcShoFences::Straight); }
	if (Set == ESet::ShoFenceDiagonal) { return AcShoFences::AssetPaths(AcShoFences::Diagonal); }
	if (Set == ESet::ShoFencePanel) { return AcShoFences::AssetPaths(AcShoFences::Panel); }
	if (Set == ESet::ShoFenceGateway) { return AcShoFences::AssetPaths(AcShoFences::Gateway); }
	if (Set == ESet::ShoScribeInterior) { return AcShoScribe::InteriorAssetPaths(); }
	if (Set == ESet::ShoFletcher) { return AcShoFletcher::AssetPaths(); }
	if (Set == ESet::ShoFletcherInterior) { return AcShoFletcher::InteriorAssetPaths(); }
	if (Set == ESet::GharundimCave) { return AcGharundimCave::AssetPaths(); }
	if (Set == ESet::GharundimTent) { return AcGharundimTent::AssetPaths(AcGharundimTent::EVariant::B); }
	if (Set == ESet::GharundimTentA) { return AcGharundimTent::AssetPaths(AcGharundimTent::EVariant::A); }
	if (Set == ESet::GharundimF38) { return AcGharundimF38::AssetPaths(); }
	if (Set == ESet::GharundimArcanum) { return AcGharundimArcanum::AssetPaths(); }
	if (Set == ESet::GharundimTowerHouse) { return AcGharundimTowerHouse::AssetPaths(); }
	if (Set == ESet::GharundimSmith) { return AcGharundimSmith::AssetPaths(); }
	if (Set == ESet::GharundimTerrace) { return AcGharundimTerrace::AssetPaths(); }
	if (Set == ESet::GharundimTerraceInterior) { return AcGharundimTerraceInterior::AssetPaths(); }
	if (Set == ESet::GharundimBazaarInterior)
	{
		// The hall's fountain holds the contained-water kit's water (#4180).
		TArray<FSoftObjectPath> Result = AcGharundimBazaarInterior::AssetPaths();
		Result.Append(UAcContainedWaterComponent::AssetPaths());
		return Result;
	}
	if (Set == ESet::GharundimBazaar) { return AcGharundimBazaar::AssetPaths(); }
	if (Set == ESet::CragstoneTent) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Tent); }
	if (Set == ESet::CragstoneWindmill) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Windmill); }
	if (Set == ESet::CragstoneHilltop) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Hilltop); }
	if (Set == ESet::SanctuaryEarthen) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Earthen); }
	if (Set == ESet::EmpyreanShelter) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Shelter); }
	if (Set == ESet::EmpyreanTower) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Tower); }
	if (Set == ESet::FloatingSanctuaryTower) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::FloatingTower); }
	if (Set == ESet::LeaningSanctuaryTower) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::LeaningTower); }
	if (Set == ESet::CoastalFortress) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Coastal); }
	if (Set == ESet::SteppedSanctuaryFortress) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::SteppedFortress); }
	if (Set == ESet::CrownedSanctuaryShrine) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::CrownedShrine); }
	if (Set == ESet::SanctuaryWatchtower) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Watchtower); }
	if (Set == ESet::SanctuaryDropWatchtower) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::DropWatchtower); }
	if (Set == ESet::SanctuaryLighthouse) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Lighthouse); }
	if (Set == ESet::FloatingSanctuaryLighthouse) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::FloatingLighthouse); }
	if (Set == ESet::FloatingSanctuaryDisc) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::FloatingDisc); }
	if (Set == ESet::FloatingSanctuaryBridges) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::FloatingBridge); }
	if (Set == ESet::FloatingSanctuaryPosts) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::FloatingPost); }
	if (Set == ESet::SanctuaryLowShrine) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::LowShrine); }
	if (Set == ESet::SanctuaryGuardian) { return AcCragstoneStructures::AssetPaths(AcCragstoneStructures::EFamily::Guardian); }
	if (Set == ESet::FurnishedChamber)
	{
		TArray<FSoftObjectPath> Result = AcFurnishedChamber::AssetPaths();
		Result.Append(AcDungeonArch::AssetPaths());
		return Result;
	}
	TArray<FSoftObjectPath> Result;
	if (Set == ESet::Holtburg || Set == ESet::SharedBuildings || Set == ESet::Tavern ||
		Set == ESet::Mage || Set == ESet::GeneralStore || Set == ESet::CottageExterior || Set == ESet::TowerHouse)
	{
		Result.Append(AcAluvianPlaster::AssetPaths());
	}
	if (Set == ESet::CottageLanternLight)
	{
		Result.Add(ObjectPath(AcAuthoredPropCatalog::LightProfilePath(AcAuthoredProp::ERole::WallLantern)));
		return Result;
	}
	if (Set == ESet::CottageLantern)
	{
		for (const TCHAR* Role : {TEXT("iron"), TEXT("edge"), TEXT("fuel"), TEXT("glass"), TEXT("flame")})
		{
			Result.Add(ObjectPath(FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_wall_lantern_")) + Role));
		}
		return Result;
	}
	if (Set == ESet::DryreachCottage) { return AcDryreachCottage::AssetPaths(); }
	if (Set == ESet::LogCottage) { return AcLogCottage::AssetPaths(); }
	if (Set == ESet::FortGate)
	{
		for (const TCHAR* Name : {TEXT("leaf"), TEXT("header")})
		{
			Result.Add(ObjectPath(FString(AcSharedFortifications::AssetRoot) + TEXT("MovingGate/SM_") + Name));
		}
		return Result;
	}
	if (Set == ESet::RiverBridge) { return AcRiverBridge::AssetPaths(); }
	if (TArray<FSoftObjectPath> CastlePaths = AcCastleFortifications::AssetPaths(Set); !CastlePaths.IsEmpty())
	{
		return CastlePaths;
	}
	if (Set == ESet::SharedFortifications || Set == ESet::FortDetails)
	{
		return AcSharedFortifications::AssetPaths(Set == ESet::FortDetails);
	}
	if (Set == ESet::Arcanum) { return AcArcanum::AssetPaths(); }
	if (Set == ESet::WeddingPavilion)
	{
		for (const TCHAR* Name : {TEXT("exterior"), TEXT("left"), TEXT("right"), TEXT("entry")})
		{
			Result.Add(ObjectPath(FString(AcCanvasPavilion::WeddingAssetRoot) + TEXT("SM_") + Name));
		}
		return Result;
	}
	if (Set == ESet::CanvasPavilion)
	{
		for (const TCHAR* Name : {TEXT("exterior"), TEXT("entry"), TEXT("interior")})
		{
			Result.Add(ObjectPath(FString(AcCanvasPavilion::AssetRoot) + TEXT("SM_") + Name));
		}
		return Result;
	}
	if (Set == ESet::TreeCrowns)
	{
		for (const TCHAR* Name : {TEXT("temperate-tiered-fir"), TEXT("temperate-green-fir")})
		{
			Result.Add(ObjectPath(FString(TEXT("/Game/Mattekar/Rendition/WorldArt/TemperateCorner/"))
				+ Name + TEXT("/StaticMeshes/") + Name));
		}
		return Result;
	}
	const FString Root = TEXT("/Game/Mattekar/Rendition/Holtburg/");
	const auto Add = [&Result, &Root](const FString& Relative) { Result.Add(ObjectPath(Root + Relative)); };
	if (Set == ESet::TraderShack)
	{
		for (const TCHAR* Name : {TEXT("oak"), TEXT("deck"), TEXT("roof"), TEXT("interior")})
		{
			Result.Add(ObjectPath(FString(AcTraderShack::AssetRoot) + TEXT("SM_") + Name));
		}
		return Result;
	}
	if (Set == ESet::BronzeMonument)
	{
		Add(TEXT("Town/SM_pedestal"));
		Add(TEXT("Town/SM_basement"));
		Add(TEXT("Town/SM_bronze_door"));
		return Result;
	}
	if (Set == ESet::AdvocateMemorial)
	{
		Result.Add(ObjectPath(AcHoltburgBronze::MemorialMeshPath));
		return Result;
	}
	if (Set == ESet::WallTorch)
	{
		for (const TCHAR* Role : {TEXT("wood"), TEXT("iron"), TEXT("rock_iron"), TEXT("twine"), TEXT("flame")})
		{ Add(FString(TEXT("Tavern/WallDecor/SM_torch_")) + Role); }
		Result.Append(UAcFireComponent::AssetPaths());
		return Result;
	}
	if (Set == ESet::TowerHouse)
	{
		for (const TCHAR* Name : AcTowerHouse::ExteriorParts())
		{
			Add(FString(TEXT("Town/TowerHouse/SM_")) + Name);
		}
		for (const TCHAR* Name : {TEXT("SM_interior_tower"), TEXT("SM_interior_wing"), TEXT("M_interior_stone")})
		{
			Add(FString(TEXT("Town/TowerHouse/")) + Name);
		}
		for (const TCHAR* Name : {TEXT("Plaster"), TEXT("BasementWall"), TEXT("StoneFloor")})
		{
			Add(FString(TEXT("Town/GeneralStore/M_")) + Name);
		}
		for (const TCHAR* Name : {TEXT("Joinery"), TEXT("Planks"), TEXT("Panel_14")})
		{
			Add(FString(TEXT("Town/Remaster/M_")) + Name);
		}
		return Result;
	}
	if (Set == ESet::Necklace)
	{
		Add(TEXT("Town/Remaster/SM_necklace"));
		return Result;
	}
	if (Set == ESet::TradeProps)
	{
		for (const AcHoltburgTradeProps::FProp& Prop : AcHoltburgTradeProps::Props)
		{
			Result.Add(ObjectPath(AcHoltburgTradeProps::AssetPath(Prop.Name)));
		}
		return Result;
	}
	if (Set == ESet::SanctuaryPassages)
	{
		return AcAncientSanctuary::PassageAssetPaths();
	}
	if (Set == ESet::SanctuaryHeads)
	{
		const FString Folder = FString(AcAncientSanctuary::TrialRoot) + TEXT("Heads/");
		return { ObjectPath(Folder + TEXT("SM_Standing")), ObjectPath(Folder + TEXT("SM_Leaning")) };
	}
	if (Set == ESet::Sanctuary)
	{
		for (uint32 Model : {AcAncientSanctuary::ExteriorId, 0x03D60001u, 0x020003C7u, 0x0200040Bu,
			0x020003C8u, 0x020003C9u, 0x020003CAu})
		{
			for (const TCHAR* Name : AcAncientSanctuary::MeshNames(Model))
			{ Add(FString(TEXT("Town/Sanctuary/SM_")) + Name); }
			if (AcAncientSanctuary::IsTrialEnabled())
			{
				for (const TCHAR* Name : AcAncientSanctuary::TrialMeshNames(Model))
				{
					Result.Add(ObjectPath(FString(AcAncientSanctuary::TrialRoot) + TEXT("SM_holt_") + Name));
				}
			}
		}
		if (AcAncientSanctuary::IsTrialEnabled())
		{
			Result.Add(ObjectPath(FString(AcAncientSanctuary::TrialRoot) + TEXT("M_SanctuaryTablet")));
		}
		Add(TEXT("Town/Sanctuary/M_Interior"));
		return Result;
	}
	if (Set == ESet::Mage)
	{
		Result.Add(ObjectPath(BuildingMasterPath));
		Add(TEXT("Town/DA_Mage"));
		for (const TCHAR* Name : {TEXT("M_MageDoorStone"), TEXT("M_MageBoards"), TEXT("M_MageWalls"), TEXT("M_MageAttic"),
			TEXT("SM_MageGround"), TEXT("SM_MageMiddle"), TEXT("SM_MageAttic"), TEXT("M_Joinery"), TEXT("M_Thatch"), TEXT("M_Roof"), TEXT("M_Planks")})
		{ Add(FString(TEXT("Town/Remaster/")) + Name); }
		for (const TCHAR* Name : {TEXT("Exterior_1"), TEXT("ExteriorPlaster"), TEXT("Surface_5"), TEXT("Exterior_0"), TEXT("Surface_1")})
		{ Add(FString(TEXT("Tavern/M_")) + Name); }
		for (const TCHAR* Name : {TEXT("Plaster"), TEXT("StoneFloor"), TEXT("Rug")})
		{ Add(FString(TEXT("Town/GeneralStore/M_")) + Name); }
		for (int32 Kind : {6, 7, 8, 9, 10, 13, 14, 26, 27})
		{ Add(FString::Printf(TEXT("Town/Remaster/M_Panel_%d"), Kind)); }
		for (int32 Kind = 0; Kind <= 33; ++Kind) { Add(FString::Printf(TEXT("Town/MI_Interior_%d"), Kind)); }
		return Result;
	}
	if (Set == ESet::Stairs)
	{
		Add(TEXT("Town/GeneralStore/M_Stairs"));
		Add(TEXT("Town/Remaster/M_StraightStairs"));
		return Result;
	}
	if (Set == ESet::CottageExterior)
	{
		Result.Add(ObjectPath(BuildingMasterPath));
		Add(TEXT("Grocer/DA_Cottage"));
		return Result;
	}
	if (Set == ESet::CottageRoom)
	{
		for (const TCHAR* Name : {TEXT("M_wall"), TEXT("M_rug"), TEXT("SM_lower"), TEXT("SM_roof")})
		{ Add(FString(TEXT("Grocer/Interior/")) + Name); }
		Add(TEXT("Town/GeneralStore/M_StoneFloor"));
		Add(TEXT("Town/GeneralStore/M_Plaster"));
		return Result;
	}
	if (Set == ESet::CottageTimber)
	{
		for (const TCHAR* Name : {TEXT("M_post"), TEXT("M_truss"), TEXT("SM_post_iron"),
			TEXT("SM_post_fitting"), TEXT("SM_truss_iron"), TEXT("SM_truss_fitting")})
		{ Add(FString(TEXT("Grocer/Interior/")) + Name); }
		return Result;
	}
	if (Set == ESet::Tavern)
	{
		Add(TEXT("Tavern/DA_Tavern"));
		Add(TEXT("Tavern/WallDecor/DA_WallDecor"));
		Add(TEXT("Tavern/Interior/DA_Interior"));
		return Result;
	}
	Result.Add(ObjectPath(BuildingMasterPath));
	if (Set == ESet::Holtburg || Set == ESet::SharedBuildings)
	{
		// Hard references prepare complete surround bundles before attachment.
		Add(TEXT("Town/DA_Surrounds"));
		if (Set == ESet::Holtburg)
		{
			Result.Append(Paths(ESet::Tavern));
			Result.Append(Paths(ESet::TradeProps));
		}
		Add(TEXT("Town/Remaster/M_Roof"));
		Add(TEXT("Town/Remaster/M_Planks"));
		Add(TEXT("Town/Remaster/M_KneeBrace"));
		Add(TEXT("Town/Remaster/M_MageDoorBrace"));
		Add(TEXT("Town/Remaster/M_FletcherFloor"));
		Add(TEXT("Town/Remaster/M_FletcherDoorStone"));
		Add(TEXT("Town/Remaster/M_Joinery"));
		Add(TEXT("Town/Remaster/M_CarvedStone"));
		Add(TEXT("Town/Remaster/M_ForgeStone"));
		Add(TEXT("Town/Remaster/M_SmithWalls"));
		Add(TEXT("Town/Remaster/M_SmithBoards"));
		Add(TEXT("Town/Remaster/SM_SmithUpperMain"));
		Add(TEXT("Town/Remaster/SM_SmithUpperWing"));
		Add(TEXT("Town/Remaster/SM_FletcherUpper"));
		for (const TCHAR* Name : {TEXT("M_MageBoards"), TEXT("M_MageWalls"), TEXT("M_MageAttic"),
			TEXT("SM_MageGround"), TEXT("SM_MageMiddle"), TEXT("SM_MageAttic")})
		{
			Add(FString(TEXT("Town/Remaster/")) + Name);
		}
		for (const TCHAR* Name : {TEXT("M_TailorBoards"), TEXT("M_TailorWalls"),
			TEXT("SM_TailorGroundMain"), TEXT("SM_TailorGroundWing"), TEXT("SM_TailorUpperNorth"),
			TEXT("SM_TailorUpperSouth"), TEXT("SM_TailorWing"), TEXT("SM_TailorWingRoof")})
		{
			Add(FString(TEXT("Town/Remaster/")) + Name);
		}
		Add(TEXT("Town/Remaster/M_Thatch"));
		for (const TCHAR* Name : {TEXT("Surface_0"), TEXT("Surface_1"), TEXT("Surface_5"), TEXT("Surface_6"),
			TEXT("Exterior_0"), TEXT("Exterior_1"), TEXT("ExteriorPlaster")})
		{
			Add(FString(TEXT("Tavern/M_")) + Name);
		}
		for (const TCHAR* Name : {TEXT("Plaster"), TEXT("StoneFloor"), TEXT("Rug")})
		{
			Add(FString(TEXT("Town/GeneralStore/M_")) + Name);
		}
		for (int32 Kind : {6, 7, 8, 9, 10, 13, 14, 26, 27})
		{
			Add(FString::Printf(TEXT("Town/Remaster/M_Panel_%d"), Kind));
		}
		for (int32 Kind = 0; Kind <= 33; ++Kind)
		{
			Add(FString::Printf(TEXT("Town/MI_Interior_%d"), Kind));
		}
	}
	else if (Set == ESet::GeneralStore)
	{
		for (const TCHAR* Name : {TEXT("Exterior_1"), TEXT("Surface_0"), TEXT("ExteriorPlaster"),
			TEXT("Surface_1"), TEXT("Surface_6")})
		{
			Add(FString(TEXT("Tavern/M_")) + Name);
		}
		for (const TCHAR* Name : {TEXT("StoneFloor"), TEXT("BasementFloor"), TEXT("StoneWall"), TEXT("Plaster"), TEXT("BasementWall"), TEXT("Rug"), TEXT("Stairs"), TEXT("Opening")})
		{
			Add(FString(TEXT("Town/GeneralStore/M_")) + Name);
		}
		for (const TCHAR* Name : {TEXT("roof"), TEXT("foundation"), TEXT("timber"), TEXT("surround"),
			TEXT("StoreQuoins_0"), TEXT("StoreQuoins_1"), TEXT("StoreMortar_0"),
			TEXT("ceiling_main"), TEXT("ceiling_wing_north"), TEXT("ceiling_wing_link"),
			TEXT("ceiling_wing_south"), TEXT("basement_cap"), TEXT("upper_cross"), TEXT("upper_wing")})
		{
			Add(FString(TEXT("Town/GeneralStore/SM_")) + Name);
		}
	}
	for (const TCHAR* Role : {TEXT("wood"), TEXT("iron"), TEXT("twine"), TEXT("flame")})
	{
		Add(FString(TEXT("Tavern/WallDecor/SM_torch_")) + Role);
	}
	Result.Append(UAcFireComponent::AssetPaths());
	return Result;
}

// A set none of whose landblocks is resident is released after this long, so walking along a town's
// edge does not reload it each crossing.
static constexpr double TownDecorationGraceSeconds = 30.0;
static constexpr double TownDecorationReleaseCheckSeconds = 1.0;

bool UAcWorldStreamer::EnsureTownDecorationAssets(uint32 Landblock, uint32 ModelOrShape)
{
	bool bReady = true;
	for (const AcTownDecorationAssets::ESet Set : AcTownDecorationAssets::RequiredSets(Landblock, ModelOrShape))
	{
		bReady &= EnsureTownDecorationSet(Set, Landblock);
	}
	return bReady;
}

bool UAcWorldStreamer::EnsureTownDecorationSet(AcTownDecorationAssets::ESet Set, uint32 Landblock)
{
	if (AcTownDecorationAssets::UsesTownInteriorMaterial(Set) && Assets)
	{
		Assets->RequestTownInteriorPipelines();
	}
	TSharedPtr<FAcTownDecorationLoad>& Load = State().TownDecorationLoads.FindOrAdd(static_cast<uint8>(Set));
	if (!Load)
	{
		Load = MakeShared<FAcTownDecorationLoad>();
		Load->Handle = UAssetManager::GetStreamableManager().RequestAsyncLoad(
			AcTownDecorationAssets::Paths(Set), FStreamableDelegate());
	}
	Load->Landblocks.Add(Landblock);
	Load->UnusedSinceSeconds = -1.0;
	// A failed request is terminal too: Resolve leaves the original visuals in
	// place, and missing optional dressing must not hold the portal indefinitely.
	const TSharedPtr<FStreamableHandle>& Handle = Load->Handle;
	return !Handle.IsValid() || Handle->HasLoadCompleted() || Handle->WasCanceled();
}

void UAcWorldStreamer::ReleaseUnusedTownDecorationSets(double NowSeconds)
{
	if (NowSeconds < State().NextTownDecorationReleaseCheckSeconds)
	{
		return;
	}
	State().NextTownDecorationReleaseCheckSeconds = NowSeconds + TownDecorationReleaseCheckSeconds;
	TSet<uint32> EnvCellLandblocks;
	bool bEnvCellLandblocksGathered = false;
	for (auto It = State().TownDecorationLoads.CreateIterator(); It; ++It)
	{
		FAcTownDecorationLoad& Load = *It.Value();
		if (!bEnvCellLandblocksGathered)
		{
			for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& Pair : State().EnvCellActors) { EnvCellLandblocks.Add(Pair.Key >> 16); }
			for (const TPair<uint32, FAcPendingEnvCellBuild>& Pair : State().PendingEnvCellBuilds) { EnvCellLandblocks.Add(Pair.Key >> 16); }
			bEnvCellLandblocksGathered = true;
		}
		for (auto Landblock = Load.Landblocks.CreateIterator(); Landblock; ++Landblock)
		{
			const uint32 Word = *Landblock;
			const bool bResident = State().TerrainActors.Contains(Word) || State().SceneActors.Contains(Word) ||
				State().PendingSceneBuilds.Contains(Word) || State().SceneryActors.Contains(Word) ||
				State().PendingSceneryBuilds.Contains(Word) || EnvCellLandblocks.Contains(Word);
			if (!bResident)
			{
				Landblock.RemoveCurrent();
			}
		}
		if (!Load.Landblocks.IsEmpty())
		{
			Load.UnusedSinceSeconds = -1.0;
			continue;
		}
		if (Load.UnusedSinceSeconds < 0.0)
		{
			Load.UnusedSinceSeconds = NowSeconds;
			continue;
		}
		if (NowSeconds - Load.UnusedSinceSeconds < TownDecorationGraceSeconds)
		{
			continue;
		}
		if (It.Key() == static_cast<uint8>(AcTownDecorationAssets::ESet::SandEntrance) && SandEntranceFit)
		{
			// A bank still being fitted would be cached after the release; a later check drops both.
			continue;
		}
		if (Load.Handle)
		{
			// Drops the streamable reference only: assets live components use stay referenced by them.
			Load.Handle->CancelHandle();
		}
		if (It.Key() == static_cast<uint8>(AcTownDecorationAssets::ESet::SandEntrance))
		{
			// The fitted bank wears the set's material, so keeping it would keep the sand textures too.
			SandEntranceDressing = nullptr;
			SandEntranceShell.Reset();
		}
		UE_LOG(LogAcWorldStream, Log, TEXT("town decoration set %d released: no resident landblock needs it"),
			static_cast<int32>(It.Key()));
		It.RemoveCurrent();
	}
}

void UAcWorldStreamer::ResetTownDecorationAssets()
{
	SandEntranceDressing = nullptr;
	SandEntranceShell.Reset();
	SandEntranceFit.Reset(); // waits out a worker still reading the shell
	for (auto& Pair : State().TownDecorationLoads)
	{
		if (Pair.Value && Pair.Value->Handle) { Pair.Value->Handle->CancelHandle(); }
	}
	State().TownDecorationLoads.Reset();
	State().NextTownDecorationReleaseCheckSeconds = 0.0;
}
