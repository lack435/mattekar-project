#pragma once

#include "AcCharacterSceneClearing.h"
#include "AcCore/AcDatLandScenery.h"
#include "AcDatGroundPrefetch.h"
#include "AcEnvCellPortals.h"
#include "AcEnvCellRoomOverlap.h"
#include "AcGroundStandIns.h"
#include "AcLandblockObjectCells.h"
#include "AcPreparedOverlay.h"
#include "AcRetailBuildingShells.h"
#include "AcTownWearArtifact.h"
#include "AcWeatherExemptionAudit.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerRecords.h"
#include "AcWorldStreamerTick.h"
#include "Async/Future.h"
#include "Containers/Queue.h"
#include "Templates/Atomic.h"
#include "Util/AcPresentationAssetLoad.h"

/** The rooms' constant glow following the exposure, a few buildings a tick (ReapplyEnvCellInteriorAmbient). */
struct FAcRoomAmbientPass
{
	/** The buildings this pass has yet to write, each as its built cells; the next one is last. */
	TArray<TArray<uint32>> Buildings;
	/** Cells that spawned a room mesh this tick, at the value then (MatchJoinedRoomGlow). */
	TSet<uint32> Joined;
	/** The value when this pass began. */
	float Start = -1.0f;
	/** No room holds a value older than this. 0 is a valid value (off), so seed below it. */
	float Oldest = -1.0f;
	/** Whether the value stood still through the pass, so that every room holds Start. */
	bool bSteady = false;
};

/**
 * UAcWorldStreamer's private state that needs no GC rooting (its UPROPERTYs stay on the class). It
 * lives here, out of the public header, so a change to it rebuilds only the streamer's own units.
 * The streamer owns one (TPimplPtr, made in its constructor) and reads it through State().
 */
struct FAcWorldStreamerState
{
	/** Every default-animated rig this streamer created (scenery and placed objects), for the wake sweep. */
	TArray<TWeakObjectPtr<UAcDefaultAnimatedSceneryComponent>> AnimatedScenery;
	int32 AnimatedSceneryWakeCursor = 0;
	float LastAnimatedSceneryWinterWeight = -1.0f;
	uint64 SceneryRetirementFrame = MAX_uint64;
	double SceneryRetirementDeadline = 0.0;
	bool bSceneryRetirementAdvanced = false;
	bool bSceneryRetirementComplete = true;
	bool bEnvCellRetirementComplete = true;
	mutable TSet<uint32> UnreadableTerrainGridWarned; // present blocks with unreadable heights, warned once each
	/** Landblock word -> whether its road control channel supports paving; recorded at terrain spawn. */
	TMap<uint32, bool> TerrainRoadPresence;
	/** Landblock word -> whether its ground can show the obsidian plains surface; recorded at terrain spawn. */
	TMap<uint32, bool> TerrainObsidianPresence;
	AcRetailBuildingShells::FRecordChecks SharedBuildingChecks;
	/** A floating tower left undressed until its landblock's rooms can be read (#9132). */
	struct FWaitingTower
	{
		TWeakObjectPtr<UStaticMeshComponent> Source;
		uint32 Landblock = 0;
		int32 Ticks = 0;
	};
	TArray<FWaitingTower> WaitingTowers;
	TMap<uint8, TSharedPtr<struct FAcTownDecorationLoad>> TownDecorationLoads;
	double NextTownDecorationReleaseCheckSeconds = 0.0;
	/** This tick's AcHoldPacing scale (1 outside a hold): the spawn budget and retirement slices use it. */
	double HoldBudgetScale = 1.0;
	/** Active landblock word (0xXXYY) -> spawned terrain actor. */
	TMap<uint32, TWeakObjectPtr<AActor>> TerrainActors;
	/** See GetResidencyRevision. Every Add / Remove / Reset of TerrainActors, SceneActors or
	 *  SceneryActors calls MarkResidencyChanged; the cached realized set below is keyed on it. */
	uint64 ResidencyRevision = 1;
	/** See GetTerrainSourceRevision. */
	uint64 TerrainSourceRevision = 1;
	mutable TSet<uint32> RealizedExteriorCache;
	mutable uint64 RealizedExteriorCacheRevision = 0;
	mutable int32 RealizedExteriorCacheTerrainNum = -1;
	mutable int32 RealizedExteriorCacheSceneNum = -1;
	mutable int32 RealizedExteriorCacheSceneryNum = -1;
	/** Per-landblock volcanic ground envelopes discovered from WorldTerrain on LoadTerrainWorld. */
	TMap<uint32, FAcVolcanicGroundEnvelope> VolcanicGroundEnvelopes;
	TMap<uint32, FVector3f> RiverFlowField; // #7727 global downstream river flow (key -> UE DirX/Y/Speed)
	TArray<uint8> SeaExposure;
	/** Deterministic hot-patch candidates in absolute AC metres (nearest-player component pool). */
	TMap<uint64, FVector> VolcanicThermalLightCandidatesAc;
	TArray<uint64> VolcanicThermalPoolKeys;
	// Removed from active maps immediately; hidden/non-colliding while destruction drains.
	TQueue<TWeakObjectPtr<AActor>> RetiredActors;
	/** Actors that left the window behind a loading hold's cover, still registered: DrainRetirement retires them a slice
	 *  at a time (#9462). No streaming key owns them, and the hold does not release while any is left. */
	TArray<TWeakObjectPtr<AActor>> DepartingActors;
	/** Landblocks that still have registered actors waiting in DepartingActors, so a rapid return flushes before respawn. */
	TSet<uint32> DepartingLandblocks;
	/** True only for the duration of TickDomain on Tick 0 when TeleportGate will begin a covering hold (#9947). */
	bool bTickStartingCoveringHold = false;
	/** Those are a whole world left behind, until the last is gone. */
	bool bWholeWorldDeparts = false;
	/** The frame the last one was added: a window leaving is a long frame already, so other slices wait it out. */
	uint64 DepartingFrame = MAX_uint64;
	bool IsRetirementPending() const { return !RetiredActors.IsEmpty() || !DepartingActors.IsEmpty(); }
	/** Since when RunDeferrableWork has been putting work off (0 = it is not). */
	double WorkDeferredSince = 0.0;
	uint64 QueuedTerrainDistanceFieldBytes = 0;
	uint64 RetiredTerrainDistanceFieldBytes = 0;
	/** Desired imported-terrain blocks whose mesh resolution finished definitively absent. They do
	 *  not block the full-window portal ACK, but remain retryable and never satisfy destination
	 *  IsLandblockRealized (which still requires a real terrain actor). */
	TSet<uint32> UnresolvableTerrain;
	// Completed terrain mesh-representation builds, produced by background tasks and drained by
	// TickDomain. Shared-pointer queue (like the runtime content cache's async state) so a task
	// finishing after the streamer deinitializes enqueues into an orphaned queue instead of a
	// dead member. Null until Initialize.
	TSharedPtr<TQueue<TUniquePtr<FAcTerrainMeshRepResult>, EQueueMode::Mpsc>, ESPMode::ThreadSafe>
		TerrainMeshRepCompleted;
	// Issue #1181: the shared pool abandons queued work at module shutdown, so the streamer owns
	// its tasks (and pending terrain fills it dropped): a cancellation flag every build checks, and
	// the futures, pruned each drain and handed to the module in Deinitialize (#7307).
	TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> TerrainMeshRepCancellation;
	/** Builds no pool task has started. Replaced together with the cancellation flag. */
	TSharedPtr<class FAcTerrainMeshRepQueue, ESPMode::ThreadSafe> TerrainMeshRepWaiting;
	TArray<TFuture<void>> TerrainMeshRepTasks;
	TMap<uint32, TSharedPtr<struct FAcPendingTerrainBuild>> PendingTerrainBuilds;
	TMap<uint32, uint64> TerrainContextualMeshGenerations;
	TMap<uint32, uint64> TerrainStreamGenerations;
	uint64 NextTerrainStreamGeneration = 1;
	FAcGroundStandIns GroundStandIns;
	FLinearColor SnowAccumulationScale = FLinearColor::Black;
	FLinearColor SnowAccumulationOffset = FLinearColor::Black;

	/** --- Full-world runtime-generated terrain (ADR 0003) --- */
	/** landblock word -> per-vertex surface data (from terrain_world.bin; ~30 MB for all 65k, held). */
	TMap<uint32, FAcLandblockTerrain> WorldTerrain;
	/** height-table index -> world Z (metres); from the terrain_world.bin header. */
	TArray<float> WorldHeightTable;
	/** Landblock records the terrain_world.bin header declares. A truncated blob loads fewer
	 *  (LoadTerrainWorld stops at the first short record and the streamer serves what it has);
	 *  the precompute walker refuses such a blob so a shipped cache is never authored short. */
	int32 WorldTerrainDeclaredCount = 0;
	int32 WorldVertexDim = 0;       // 9
	float WorldCellSizeM = 0.0f;    // 24
	/** The decoded grounds by landblock word, least recently used first in the order: FindTerrainGround's
	 *  under the word itself, FindOpenGround's under the word with OpenGroundCacheFlag
	 *  (null when the whole block is open). */
	static constexpr uint32 OpenGroundCacheFlag = 0x10000;
	TMap<uint32, TSharedPtr<const FAcTerrainGroundCoverage>> TerrainGroundCache;
	TArray<uint32> TerrainGroundCacheOrder;
	TMap<uint32, UTexture2D*> CoverageTextureCache;
	/** The season coverage textures should carry; resident ones in CoverageSeasonPending are still on their way. */
	bool bCoverageWinter = false;
	TArray<uint32> CoverageSeasonPending;
	/** Bounded decoded-plane cache for P2B CPU semantic queries. At the shipped 128 resolution,
	 *  64 worst-case tiles cost about 8 MiB versus about 28 MiB for the full 225-block terrain
	 *  window. P2C consumers must batch samples by landblock rather than round-robin across that
	 *  window. Source blobs are immutable for this domain lifetime, so caching any failed read as
	 *  a negative entry is fail-closed and avoids retrying I/O that cannot produce different data. */
	TMap<uint32, FAcEnvironmentSurfaceSemanticTile> EnvironmentSurfaceSemanticTiles;
	uint64 EnvironmentSurfaceSemanticUseSerial = 1;
	int32 SurfaceDebugOpenObjectsValue = 0;
	/** Editor-only: interior-exempt masters on any placement, and gated finishes left unbound outdoors (#4596). */
	FAcWeatherExemptionAudit WeatherExemptionAudit;
	TSharedPtr<const FAcTownWearArtifact> TownWear;
	FString WorldTierRoot;
	TMap<uint32, UTexture2D*> TownWearTextures;
	mutable TArray<float> SpringAridityBlocks; // #8111: lazy per-block values, negative until computed.
	mutable TArray<float> WinterShelterBlocks; // #8155: the same, for the Winter shelter.
	mutable TArray<FVector3f> SpringGroundBlocks; // #8576: each block's (sand, land, sedimentary) shares, X < 0 uncounted.
	bool bVolcanicAshClutterLoaded = false;
	/** --- Dungeon/interior EnvCell streaming (ADR 0003 P3) --- */
	/** shape keys already warned about a slot map / Surfaces length mismatch (log once per shape). */
	TSet<uint32> EnvCellSlotWarned;
	/** full cell id (landblock<<16 | cellIdx) -> cell geometry/placement/PVS (landblock_envcells.json,
	 *  or parsed per landblock from landblock_envcells.bin when bin-backed). */
	TMap<uint32, FAcEnvCell> EnvCellsByCell;
	TMap<uint32, TOptional<FAcEnvCell>> OverriddenEnvCells;
	TMap<uint32, TSharedPtr<FAcDatMesh>> DatRooms;
	TMap<uint32, TSharedPtr<AcCore::FDatEnvironment>> DatRoomEnvironments;
	uint64 WorldDatOverlayGeneration = 0;
	/** AcEnvCellEnclosure::IsSkyOutOfSight for the player's enclosed cell, and the cell and overlay it was found for. */
	TPair<uint32, uint64> SkySightKey{0u, 0u};
	bool bSkyOutOfSight = false;
	mutable TMap<uint32, bool> ServerBuildingBlocks; // whether the server's own rooms in a block show outside, as asked
	FAcPreparedOverlay PreparedOverlay;
	FString PreparedDatDirectory;
	/** Portal records the prepared content holds in an earlier state, and the models asked about them so far. */
	TSet<uint32> ChangedPortalRecords;
	TSet<uint32> NewEnvironments;
	TMap<uint32, bool> ChangedModels;
	uint64 DatRoomPortalOverlayGeneration = 0;
	uint64 DatRoomGeometryRevision = 0;
	uint64 PendingDungeonMapGeneration = 0;
	uint32 PendingDungeonMapStart = 0;
	TMap<uint32, FAcDatOutdoorBlock> DatOutdoorBlocks;
	TMap<uint32, TSharedPtr<FAcDatMesh>> DatOutdoorMeshes;
	TSet<uint32> CheckedDatOutdoorBlocks;
	TSet<uint32> LoggedDatOutdoorBlocks;
	TArray<float> DatOutdoorHeightTable;
	TSharedPtr<FAcDatGroundPrefetch> DatGround;
	/** The trees, rocks and plants of landblocks whose prepared ones may not match what stops the player (#10075). */
	TMap<uint32, TArray<FAcScenePlacement>> DatScenery;
	TSharedPtr<AcCore::FDatLandScenery> DatSceneryGenerator;
	/** landblock words currently parsed into EnvCellsByCell (bin mode only; bounds the resident set). */
	TSet<uint32> LoadedEnvCellBlocks;
	/** landblock word (0xXXYY) -> the SeenOutside surface-building cell indices in that block. Filled
	 *  wholesale at LoadEnvCellManifest (JSON) or per block at EnsureEnvCellBlockLoaded (bin). Lets
	 *  TickDomain enumerate a block's building cells to stream from the overworld without rescanning
	 *  EnvCellsByCell each tick. Bin-mode entries are evicted alongside their block's cells. */
	TMap<uint32, TArray<uint16>> BuildingCellsByBlock;
	/** landblock word -> those of BuildingCellsByBlock that a building's entrances list; filled on demand (#9343). */
	TMap<uint32, TArray<uint16>> RoomsSeenFromOutside;
	/** Packed whole-world placement blobs (empty Table = that manifest is JSON-backed instead). */
	FAcPlacementBin SceneObjectsBin;   // landblock_objects.bin
	/** The scene objects standing inside a building cell (landblock_object_cells.bin): lit as interior. */
	FAcLandblockObjectCells SceneObjectCells;
	/** Every EnvCell's openings (landblock_envcell_portals.bin), copied into each parsed cell. */
	TSharedRef<const FAcEnvCellPortals, ESPMode::ThreadSafe> EnvCellPortals = MakeShared<FAcEnvCellPortals, ESPMode::ThreadSafe>();
	FAcPlacementBin SceneryBin;        // landblock_scenery.bin
	FAcPlacementBin EnvCellsBin;       // landblock_envcells.bin
	/** active spawned interior cells, by full cell id -> the cell's geometry actor + its static actors. */
	TMap<uint32, TArray<TWeakObjectPtr<AActor>>> EnvCellActors;
	mutable TSet<uint32> RealizedEnvCellScratch;
	/** Cells built for diagnostics wherever they stand (SetProbeEnvCells). */
	TSet<uint32> ProbeEnvCells;
	/** Landblock words whose every cell stays built (SetHeldEnvCellBlocks). */
	TSet<uint32> HeldEnvCellBlocks;
	uint64 EnvCellBuildCount = 0;
	uint32 EnvCellSession = 0;
	FAcRoomAmbientPass RoomAmbient;
	/** Actors carrying an occupant glow or dungeon ambient: leaving restores them; others skip the walk. */
	TSet<TWeakObjectPtr<AActor>> MirroredOccupantLightingActors;
	/** Carried item -> holder, as of the last complete attachment list plus later partial ones. */
	TMap<uint32, uint32> OccupantLightingParentById;
	float LastEnvCellDepthNudgeMm = -1.0f;    // same: 0 means off, so seed below it
	/** Cell shell actor -> its spawn transform BEFORE the depth nudge, origin-independent (survives a rebase);
	 *  recomputing from it keeps repeated live tuning from compounding, and lets 0 restore exactly. */
	TMap<TWeakObjectPtr<AActor>, FTransform> ShellSpawnTransforms;
	FAcEnvCellRoomOverlap EnvCellRoomOverlap; // built surface rooms; another building's stay out of the player's (#7837)
	TMap<uint32, FAcPendingEnvCellBuild> PendingEnvCellBuilds;
	/** The dungeon finishes asked for so far, held for the session (IsDungeonFinishPending). */
	TMap<FSoftObjectPath, TUniquePtr<FAcPresentationAssetLoad>> DungeonFinishLoads;
	FAcEnvCellBuildProfile EnvCellBuildProfile;
	/** A built surface cell's ContainedStatics, kept while the cell is so its refresh check need
	 *  not read them again; retired with the cell. */
	TMap<uint32, TArray<FAcScenePlacement>> EnvCellContainedStatics;
	TMap<uint32, uint64> EnvCellSetupMeshGenerations;
	TMap<uint32, uint64> EnvCellContextualMeshGenerations;
	/** landblock word (0xXXYY) -> its static scene objects (buildings + props), from
	 *  Content/AcAssets/landblock_objects.json. Loaded once at Initialize. */
	TMap<uint32, TArray<FAcScenePlacement>> LandblockScenePlacements;
	/** Distinct models per scene block / scenery block / interior cell, for the residency keep-alive. */
	TMap<uint32, FAcDistinctPlacementModels> SceneDistinctModels;
	TMap<uint32, FAcDistinctPlacementModels> SceneryDistinctModels;
	TMap<uint32, FAcDistinctPlacementModels> EnvCellDistinctModels;
	/** The streamed-mesh keep-alive is a pure function of the desired scene/scenery/envcell windows
	 *  (placement lists are immutable), so while those repeat the pass is skipped and the resolver
	 *  retains its keys. A full pass runs again when any window moves, when the last pass could not
	 *  resolve every block, and periodically as a bound on anything the inputs do not capture. */
	TSet<uint32> LastTouchedSceneWindow;
	TSet<uint32> LastTouchedSceneryWindow;
	TSet<uint32> LastTouchedEnvCellWindow;
	bool bLastTouchPassComplete = false;
	int32 StreamedTouchRetainedFrames = 0;
	/** The realization pass (desired windows, generation refresh, spawn, retire, keep-alive) is a
	 *  pure function of the player's landblock and cell, the interior flags, the teleport state, the
	 *  ground window's radius (the Landscape quality, #4714), the two mesh generations and the
	 *  residency maps it maintains. After a tick that realized every
	 *  key it desired with nothing pending, in flight, retiring, unresolvable or due a refresh, the
	 *  next tick skips the pass while those inputs repeat (the stationary case), up to the
	 *  keep-alive retention bound, which forces a full pass and re-derives everything. */
	FAcStreamSteadyKey StreamSteadyKey;
	/** What the last full pass still waited for (FindUnsettledStream). */
	const TCHAR* UnsettledStream = nullptr;
	/** The inputs the last volcanic thermal-light refresh ran with; an identical set leaves the
	 *  rendered pool exactly as it is. The candidate revision is bumped at every mutation of
	 *  VolcanicThermalLightCandidatesAc. */
	uint64 VolcanicThermalCandidateRevision = 1;
	uint64 LastThermalRefreshCandidateRevision = 0;
	FVector LastThermalRefreshPlayerUe = FVector::ZeroVector;
	bool bLastThermalRefreshEnabled = false;
	bool bLastThermalRefreshValid = false;
	/** Active landblock word (0xXXYY) -> the static scene actors spawned for it. Spawned when the
	 *  block comes in range and destroyed when it leaves, mirroring TerrainActors. */
	TMap<uint32, TArray<TWeakObjectPtr<AActor>>> SceneActors;
	/** FindSceneActors' answers, (landblock << 32 | model) -> the actors stamped with it, kept while the residency and
	 *  source-model revisions repeat: a seasonal piece whose host is missing asks again every tick (#9386). */
	mutable TMap<uint64, TArray<TWeakObjectPtr<AActor>>> SceneActorsByModel;
	mutable uint64 SceneActorsByModelResidency = 0;
	mutable uint32 SceneActorsByModelSource = 0;
	TMap<uint32, FAcPendingSceneBuild> PendingSceneBuilds;
	TMap<uint32, uint64> SceneSetupMeshGenerations;
	bool bWeddingGardenTrial = false;

	/** landblock word (0xXXYY) -> its procedural scenery (trees/clutter), from
	 *  Content/AcAssets/landblock_scenery.json. Ordinary static scenery remains instanced (HISM);
	 *  sparse setups with a retail default loop use skeletal components. Loaded once at Initialize. */
	TMap<uint32, TArray<FAcScenePlacement>> LandblockScenery;
	/** The approaching blocks whose placements a worker has read, or is reading, into the file cache (#9385). */
	TSet<uint32> WarmedPlacementBlocks;

	/** Active landblock word (0xXXYY) -> one actor holding the block's HISM and default-animated
	 *  skeletal components; same lifecycle as TerrainActors. */
	TMap<uint32, TWeakObjectPtr<AActor>> SceneryActors;
	TMap<uint32, FAcPendingSceneryBuild> PendingSceneryBuilds;
	TMap<uint32, uint64> ScenerySetupMeshGenerations;
	/** The ground each scenery block was built with kept free of plants, behind character select; none in the world. */
	TMap<uint32, TArray<FAcCharacterSceneClearing>> SceneryClearings;
	/** Objects the baked ground cover does not know, from their landblock's corner (#10013). */
	TMap<uint32, TArray<FAcCharacterSceneClearing>> UncoveredFootprints;
	int32 NextTravelSpawnSystem = 0;
	FAcPortalLayerUse PortalLayerUse;
	/** Destination whose complete desired terrain/scene/scenery/EnvCell window was observed realized
	 *  this tick while the protocol portal hold was active. Zero everywhere else (fail-closed). */
	uint32 PortalBulkCompleteLandblock = 0;

	/** Cold-stream profiler cumulative totals, indexed by PROF_* (ac.stream.Profile). */
	FAcStreamProf Prof[UAcWorldStreamer::PROF_COUNT];
};

// The streamer's private inline helpers over its state.
inline bool UAcWorldStreamer::BlockHasSceneObjects(uint32 LandblockWord) const
{
	if (const FAcDatOutdoorBlock* Block = State().DatOutdoorBlocks.Find(LandblockWord))
	{
		return !Block->Placements.IsEmpty();
	}
	return State().LandblockScenePlacements.Contains(LandblockWord) || State().SceneObjectsBin.Table.Contains(LandblockWord);
}

inline bool UAcWorldStreamer::BlockHasScenery(uint32 LandblockWord) const
{
	if (const TArray<FAcScenePlacement>* Grown = State().DatScenery.Find(LandblockWord))
	{
		return !Grown->IsEmpty();
	}
	return !UsesDatOutdoorTerrain(LandblockWord) &&
		(State().LandblockScenery.Contains(LandblockWord) || State().SceneryBin.Table.Contains(LandblockWord));
}

inline bool UAcWorldStreamer::BlockHasBuildingCells(uint32 LandblockWord) const
{
	if (State().BuildingCellsByBlock.Contains(LandblockWord))
	{
		return true;
	}
	if (State().EnvCellsBin.IsBacked())
	{
		const FAcPlacementBin::FSpan* Span = State().EnvCellsBin.Table.Find(LandblockWord);
		if (Span && Span->bHasBuildings)
		{
			return true;
		}
	}
	return HasServerBuildingCells(LandblockWord);
}

inline void UAcWorldStreamer::MarkResidencyChanged()
{
	++State().ResidencyRevision;
}

inline void UAcWorldStreamer::AddTerrainActorEntry(uint32 Word, AActor* Actor)
{
	State().TerrainActors.Add(Word, Actor);
	MarkResidencyChanged();
}

inline void UAcWorldStreamer::RemoveTerrainActorEntry(uint32 Word)
{
	State().TerrainActors.Remove(Word);
	MarkResidencyChanged();
}

inline void UAcWorldStreamer::ClearTerrainActorEntries()
{
	State().TerrainActors.Reset();
	PrunePendingTerrainBuilds(nullptr);
	MarkResidencyChanged();
}

template <typename TIterator>
void UAcWorldStreamer::RemoveResidencyEntry(TIterator& It)
{
	It.RemoveCurrent();
	MarkResidencyChanged();
}
