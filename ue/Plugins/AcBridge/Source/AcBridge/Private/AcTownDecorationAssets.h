#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Misc/PackageName.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPath.h"

struct FStreamableHandle;

/**
 * One demand-loaded set in UAcWorldStreamer::TownDecorationLoads (#4807). A set requested for a landblock
 * stays loaded while any landblock that asked for it is resident (terrain, scene, scenery or an EnvCell,
 * built or building); UAcWorldStreamer::ReleaseUnusedTownDecorationSets releases it once none has been
 * for a grace period. Held for the session instead, every culture a session visited stayed loaded: back
 * at Shoushi, Yaraq's 240 meshes (1.9 GB with their GPU memory). Live components keep the assets they
 * use, and a landblock that needs the set again re-requests it asynchronously. Dungeon rooms ask for
 * their own landblock too (#9608).
 */
struct FAcTownDecorationLoad
{
	/** Null when the asset manager refused the request: terminal, keeps the original visuals. */
	TSharedPtr<FStreamableHandle> Handle;
	TSet<uint32> Landblocks;
	/** When the last landblock stopped being resident; negative while one is. */
	double UnusedSinceSeconds = -1.0;
};

namespace AcTownDecorationAssets
{
enum class ESet : uint8 { Holtburg, GeneralStore, Tavern, TreeCrowns, CottageRoom, CottageTimber, CottageExterior, Stairs, Mage, Necklace, Sanctuary, TowerHouse, WallTorch, SharedBuildings, BronzeMonument, TraderShack, Arcanum, CanvasPavilion, SharedFortifications, FortDetails, RiverBridge, CastleWall, CastleTower,
	ChimneyFlues, SanctuarySummitTower, SanctuaryTornTower, SanctuaryAscendingTowers, SanctuaryInlandFortress, SanctuaryCourtyardPaving,
	CrownedSanctuaryShrine, SteppedSanctuaryFortress, SanctuaryDropWatchtower, LeaningSanctuaryTower, FloatingSanctuaryTower, SanctuaryEarthen, ShoSmith, ShoSmithInterior, GharundimCave, GharundimTowerHouse, AdvocateMemorial, CastleReturnWalls, CastleRaisedWall, CastleGateSurrounds, CastleDiagonalGate,
	CastleTallTower, CastleFourDoorTower, CastleWestArmTower, CastleSouthArmTower, CastlePlatform, CastleRamps, DryreachCottage, WeddingPavilion, FortGate, LogCottage, CottageLantern, CottageLanternLight, CragstoneTent, CragstoneWindmill, CragstoneHilltop, GharundimBazaar, GharundimBazaarInterior, GharundimTerrace, GharundimTerraceInterior, GharundimSmith, TradeProps, GharundimF38, GharundimTent, GharundimTentA, GharundimArcanum, EmpyreanShelter, EmpyreanTower, CoastalFortress, ShoTrader, ShoTraderInterior, ShoFletcher, ShoFletcherInterior, SanctuaryWatchtower, FurnishedChamber, ShoScribe, ShoScribeInterior, ShoGate, ShoArchmage, ShoArchmageInterior, ShoInn, ShoInnInterior, ShoFenceStraight, ShoFenceDiagonal, ShoFencePanel, ShoFenceGateway, EarthTunnel, ShoBlackSwan, ShoBlackSwanInterior, ShoJeweler, ShoJewelerInterior, ShoTower, ShoTowerInterior, ShoGrocer, ShoGrocerInterior, ShoArcanum, ShoArcanumInterior, ShoArcanumB, ShoArcanumBInterior, ShoArcanumC, ShoArcanumCInterior, ShoPagodaInterior, SanctuaryLighthouse, SanctuaryGuardian, FloatingSanctuaryLighthouse, FloatingSanctuaryDisc, FloatingSanctuaryBridges, FloatingSanctuaryPosts, SanctuaryDungeon, SanctuaryLowShrine, MossGarden, SanctuarySpire, SanctuaryFort, SandEntrance, OlthoiHive, DrudgeCitadel, TombRoom, RiverstonePassage, ShoShingledGrocer, ShoShingledGrocerInterior, CandethMarket, CandethWaylights,
	SanctuaryHeads, SanctuaryPassages };
inline constexpr const TCHAR* BuildingMasterPath = TEXT("/Game/Mattekar/RuntimeContent/M_AcHoltburgBuilding");

TArray<ESet> RequiredSets(uint32 Landblock, uint32 ModelOrShape);
TArray<FSoftObjectPath> Paths(ESet Set);
/** Whether Set draws rooms with the shared Aluvian town-interior master (/Holtburg/Town/M_Interior). */
inline bool UsesTownInteriorMaterial(ESet Set)
{
	return Set == ESet::Holtburg || Set == ESet::SharedBuildings || Set == ESet::Mage;
}

inline FSoftObjectPath ObjectPath(const FString& Path)
{
	return FSoftObjectPath(Path.Contains(TEXT(".")) ? Path : Path + TEXT(".") + FPackageName::GetShortName(Path));
}

// Attachments only consume the async-prepared set. Missing optional content keeps
// its original presentation; it must never fall back to a synchronous package load.
template <typename AssetType>
AssetType* Resolve(const FString& Path)
{
	return Cast<AssetType>(ObjectPath(Path).ResolveObject());
}
}
