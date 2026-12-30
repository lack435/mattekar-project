// UAcWorldStreamer residency queries: which landblocks count as realized, the cached realized
// exterior set the water and biome domains share (issue #1269), and the keep-alive retention
// reset. Pure code motion out of AcWorldStreamer.cpp apart from the cache; behavior is unchanged.

#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcAheadAllowance.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterSceneDomain.h"
#include "AcCompositePartArt.h"
#include "AcDatMesh.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldStreamerTick.h"
#include "AcGroundWindow.h"
#include "AcHoldPacing.h"
#include "AcAssetLibrary.h"
#include "AcParticleCells.h"
#include "AcPresentationFrame.h"
#include "AcTeleportGate.h"

#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/OutputDevice.h"

bool UAcWorldStreamer::IsStreamingSettled() const
{
	const FAcStreamSteadyKey& Key = State().StreamSteadyKey;
	return Key.Matches(MakeStreamSteadyKey(Key.PlayerLandblock, Key.PlayerCellId,
		Key.bIndoors, Key.bInEnvCell, Key.bPortalBulk, Key.bTeleportActive));
}

const TCHAR* UAcWorldStreamer::GetUnsettledStream() const
{
	return IsStreamingSettled() ? TEXT("nothing") : State().UnsettledStream ? State().UnsettledStream : TEXT("a_pass");
}

bool UAcWorldStreamer::IsRetiring() const
{
	return State().IsRetirementPending();
}

bool UAcWorldStreamer::HasWorldStanding() const
{
	return IsRetiring() || !State().TerrainActors.IsEmpty() || !State().EnvCellActors.IsEmpty();
}

void UAcWorldStreamer::DrainRetirement(bool bProfile)
{
	using namespace AcWorldStreamerPrivate;
	// One shared slice, not one per streamed layer: 2 ms in play, 6 ms behind portal cover or whole-world teardown
	// so old-town actors clear in 2-3 tunnel ticks instead of overlapping new-town allocations (#9947).
	const double Start = FPlatformTime::Seconds();
	const bool bCovered = IsWorldCovered();
	const double Slice = (State().bWholeWorldDeparts || bCovered) ? 0.006 : 0.002;
	const double Deadline = Start + AcHoldPacing::ScaleSeconds(Slice, State().HoldBudgetScale);
	TArray<TWeakObjectPtr<AActor>>& Departing = State().DepartingActors;
	if (!bCovered) { RetireWaitingDepartures(); }
	for (int32 Unregistered = 0; !Departing.IsEmpty() &&
		!ShouldYieldIncrementalBuild(Deadline, FPlatformTime::Seconds(), Unregistered); ++Unregistered)
	{
		if (AActor* Actor = Departing.Pop(EAllowShrinking::No).Get()) { RetireActor(*Actor); }
	}
	if (Departing.IsEmpty()) { State().DepartingLandblocks.Reset(); }
	const int32 Drained = DrainRetiredStreamActors(State().RetiredActors, Deadline);
	State().bWholeWorldDeparts &= State().IsRetirementPending();
	if (State().QueuedTerrainDistanceFieldBytes > 0 && !State().IsRetirementPending())
	{
		State().RetiredTerrainDistanceFieldBytes += State().QueuedTerrainDistanceFieldBytes;
		State().QueuedTerrainDistanceFieldBytes = 0;
	}
	if (bProfile && Drained > 0)
	{
		UE_LOG(LogAcWorldStream, Log, TEXT("[stream-retire] destroy %.1fms / %d actors | pending %d"),
			(FPlatformTime::Seconds() - Start) * 1000.0, Drained, State().IsRetirementPending());
	}
}

bool UAcWorldStreamer::IsUnderSceneCover() const
{
	const UAcCharacterSceneDomain* Scene = Subsystem ? Subsystem->GetDomain<UAcCharacterSceneDomain>() : nullptr;
	return Scene && Scene->CoversEntry();
}

bool UAcWorldStreamer::IsWorldCovered() const
{
	return (TeleportGate && (TeleportGate->HidesWorld() || TeleportGate->HidesWorldLeft()))
		|| State().bTickStartingCoveringHold || IsUnderSceneCover();
}

void UAcWorldStreamer::RetireDepartedActor(AActor& Actor, uint32 LandblockWord)
{
	// A rig gives up its cache pin at once, for the next block to use, so it must unregister at once too.
	if (IsWorldCovered() && !Actor.FindComponentByClass<USkeletalMeshComponent>())
	{
		State().DepartingActors.Add(&Actor);
		if (LandblockWord != 0) { State().DepartingLandblocks.Add(LandblockWord); }
		State().DepartingFrame = GFrameCounter;
		return;
	}
	RetireActor(Actor);
}

void UAcWorldStreamer::RetireWaitingDepartures()
{
	for (const TWeakObjectPtr<AActor>& Departed : State().DepartingActors)
	{
		if (AActor* Actor = Departed.Get()) { RetireActor(*Actor); }
	}
	State().DepartingActors.Reset();
	State().DepartingLandblocks.Reset();
}

void UAcWorldStreamer::FlushRetirement()
{
	for (const TWeakObjectPtr<AActor>& Actor : State().DepartingActors) { State().RetiredActors.Enqueue(Actor); }
	State().DepartingActors.Reset();
	State().DepartingLandblocks.Reset();
	AcWorldStreamerPrivate::DrainRetiredStreamActors(State().RetiredActors, 0.0);
}

void UAcWorldStreamer::RunDeferrableWork(FAcWorldStreamerTickState& Tick, bool bHolding)
{
	const bool bDefer = AcWorldStreamerPrivate::ShouldDeferWork(Tick.SpawnBudget->IsBusy(), bHolding,
		FPlatformTime::Seconds(), State().WorkDeferredSince);
	const bool bStartingCover = State().bTickStartingCoveringHold;
	// A hold has drained its slice at the start of the tick.
	// Departed actors a hold left behind are still drawn, so they never wait.
	if ((!bDefer || !State().DepartingActors.IsEmpty()) && !(TeleportGate && TeleportGate->IsHolding()) && !bStartingCover)
	{
		DrainRetirement(Tick.bProfile);
	}
	if (bStartingCover || (TeleportGate && TeleportGate->GetCoveringHoldTickCount() == 1u))
	{
		return;
	}
	// Road paving follows the player inside the resident terrain and time-slices its own builds, so it runs in the
	// streamer's steady state too (a stationary player still needs its in-flight blocks to finish) and outside the
	// shared spawn budget. Paving nobody can see waits for the destruction as well, so that one tick does not do both.
	TRACE_CPUPROFILER_EVENT_SCOPE(AcStream_Paving);
	TickRoadPaving(Tick.bHavePlayerLandblock, Tick.PlayerLandblock, Tick.bIndoors,
		bDefer || FAcAheadAllowance::IsSpent() || (!bHolding && State().IsRetirementPending()));
}

static void RunStreamStatus(const TArray<FString>&, UWorld* World, FOutputDevice& Output)
{
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	if (!Streamer)
	{
		Output.Log(TEXT("AC_STREAM connected=0 settled=0"));
		return;
	}
	// The character screens' scene streams with no bridge connected.
	Output.Logf(TEXT("AC_STREAM connected=%d settled=%d terrain=%d scene=%d scenery=%d envcells=%d waits=%s"),
		Bridge->IsBridgeConnected() ? 1 : 0, Streamer->IsStreamingSettled() ? 1 : 0, Streamer->GetTerrainActorCount(),
		Streamer->GetSceneActorCount(), Streamer->GetSceneryActorCount(), Streamer->GetEnvCellActorCount(), Streamer->GetUnsettledStream());
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcStreamStatusCommand(
	TEXT("ac.Stream.Status"), TEXT("Report the current world streaming settle state and realized actor counts."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunStreamStatus));

void UAcWorldStreamer::ResetStreamedResidencyRetention()
{
	// The resolver's keys were cleared, so the next tick must run a full keep-alive pass even
	// when the desired windows still match the pre-clear snapshot.
	State().LastTouchedSceneWindow.Reset();
	State().LastTouchedSceneryWindow.Reset();
	State().LastTouchedEnvCellWindow.Reset();
	State().bLastTouchPassComplete = false;
	State().StreamedTouchRetainedFrames = 0;
	State().StreamSteadyKey = {};
}

bool UAcWorldStreamer::TakesNewTerrainMesh(uint32 Word, uint64 MeshGeneration)
{
	uint64* Applied = State().TerrainContextualMeshGenerations.Find(Word);
	if (Applied && *Applied == MeshGeneration)
	{
		return false;
	}
	if (!FindRenderTerrain(Word))
	{
		return true;
	}
	// Built from the world's own data, it wears no catalog mesh and stands as it is. Left behind, it would keep
	// streaming from ever settling (#9989).
	if (Applied)
	{
		*Applied = MeshGeneration;
	}
	return false;
}

FAcStreamSteadyKey UAcWorldStreamer::MakeStreamSteadyKey(uint32 PlayerLandblock,
	uint32 PlayerCellId, bool bIndoors, bool bInEnvCell, bool bPortalBulk, bool bTeleportActive) const
{
	FAcStreamSteadyKey Key;
	Key.bValid = true;
	Key.PlayerLandblock = PlayerLandblock;
	Key.PlayerCellId = PlayerCellId;
	Key.GroundRadius = AcGroundWindow::GetRadius();
	Key.SceneRevision = AcGroundWindow::GetSceneRevision();
	Key.bIndoors = bIndoors;
	Key.bInEnvCell = bInEnvCell;
	Key.bPortalBulk = bPortalBulk;
	Key.bTeleportActive = bTeleportActive;
	Key.SetupMeshGeneration = Assets ? Assets->GetSetupMeshGeneration() : 0;
	Key.ContextualMeshGeneration = Assets ? Assets->GetContextualMeshGeneration() : 0;
	Key.ResidencyRevision = State().ResidencyRevision;
	Key.TerrainNum = State().TerrainActors.Num();
	Key.SceneNum = State().SceneActors.Num();
	Key.SceneryNum = State().SceneryActors.Num();
	Key.EnvCellNum = State().EnvCellActors.Num();
	return Key;
}

bool UAcWorldStreamer::IsStreamRealizationSettled(const FAcStreamSteadyKey& Key,
	bool bHavePlayerLandblock, const TSet<uint32>& DesiredTerrain, const TSet<uint32>& DesiredScene,
	const TSet<uint32>& DesiredScenery, const TSet<uint32>& DesiredEnvCells) const
{
	return !FindUnsettledStream(Key, bHavePlayerLandblock, DesiredTerrain, DesiredScene, DesiredScenery, DesiredEnvCells);
}

const TCHAR* UAcWorldStreamer::FindUnsettledStream(const FAcStreamSteadyKey& Key,
	bool bHavePlayerLandblock, const TSet<uint32>& DesiredTerrain, const TSet<uint32>& DesiredScene,
	const TSet<uint32>& DesiredScenery, const TSet<uint32>& DesiredEnvCells) const
{
	using AcWorldStreamerPrivate::AreStreamedGenerationsCurrent;
	using AcWorldStreamerPrivate::ContainsEveryDesiredKey;
	const FAcWorldStreamerState& Now = State();
	return !bHavePlayerLandblock || Key.bPortalBulk || Key.bTeleportActive ? TEXT("travel")
		: !Now.UnresolvableTerrain.IsEmpty() ? TEXT("unresolvable_terrain")
		: !Now.bLastTouchPassComplete ? TEXT("residency_touch")
		: !Now.PendingSceneBuilds.IsEmpty() ? TEXT("scene_builds")
		: !Now.PendingSceneryBuilds.IsEmpty() ? TEXT("scenery_builds")
		: !Now.PendingEnvCellBuilds.IsEmpty() ? TEXT("room_builds")
		: Now.IsRetirementPending() || !Now.bSceneryRetirementComplete || !Now.bEnvCellRetirementComplete ? TEXT("retirement")
		: !ContainsEveryDesiredKey(DesiredTerrain, Now.TerrainActors) ? TEXT("terrain")
		: !ContainsEveryDesiredKey(DesiredScene, Now.SceneActors) ? TEXT("scene")
		: !ContainsEveryDesiredKey(DesiredScenery, Now.SceneryActors) ? TEXT("scenery")
		: !ContainsEveryDesiredKey(DesiredEnvCells, Now.EnvCellActors) ? TEXT("rooms")
		: !AreStreamedGenerationsCurrent(Now.TerrainContextualMeshGenerations, Key.ContextualMeshGeneration) ? TEXT("terrain_meshes")
		: !AreStreamedGenerationsCurrent(Now.SceneSetupMeshGenerations, Key.SetupMeshGeneration) ? TEXT("scene_meshes")
		: !AreStreamedGenerationsCurrent(Now.ScenerySetupMeshGenerations, Key.SetupMeshGeneration) ? TEXT("scenery_meshes")
		: !AreStreamedGenerationsCurrent(Now.EnvCellSetupMeshGenerations, Key.SetupMeshGeneration) ||
			!AreStreamedGenerationsCurrent(Now.EnvCellContextualMeshGenerations, Key.ContextualMeshGeneration) ? TEXT("room_meshes")
		: nullptr;
}

bool FAcStreamSteadyKey::Matches(const FAcStreamSteadyKey& Other) const
{
	return bValid && Other.bValid && PlayerLandblock == Other.PlayerLandblock &&
		PlayerCellId == Other.PlayerCellId && GroundRadius == Other.GroundRadius &&
		SceneRevision == Other.SceneRevision && bIndoors == Other.bIndoors &&
		bInEnvCell == Other.bInEnvCell && bPortalBulk == Other.bPortalBulk &&
		bTeleportActive == Other.bTeleportActive &&
		SetupMeshGeneration == Other.SetupMeshGeneration &&
		ContextualMeshGeneration == Other.ContextualMeshGeneration &&
		ResidencyRevision == Other.ResidencyRevision && TerrainNum == Other.TerrainNum &&
		SceneNum == Other.SceneNum && SceneryNum == Other.SceneryNum &&
		EnvCellNum == Other.EnvCellNum;
}

bool UAcWorldStreamer::DrawsNothing(uint32 FullCellId) const
{
	const FAcEnvCell* Cell = State().EnvCellsByCell.Find(FullCellId);
	// Built before its meshes last changed: it is built again, maybe with something to draw.
	if (!Cell || !Assets ||
		State().EnvCellSetupMeshGenerations.FindRef(FullCellId) != Assets->GetSetupMeshGeneration() ||
		State().EnvCellContextualMeshGenerations.FindRef(FullCellId) != Assets->GetContextualMeshGeneration())
	{
		return false;
	}
	if (const TSharedPtr<FAcDatMesh>* Room = State().DatRooms.Find(FullCellId))
	{
		return *Room && (*Room)->DrawsNothing();
	}
	return !Assets->EnvCellShapeSlots.Contains(Cell->ShapeKey);
}

bool UAcWorldStreamer::IsLandblockRealized(uint32 LandblockWord, bool bIndoors, uint32 FullCellId) const
{
	if (bIndoors)
	{
		// Indoors the overworld is suppressed; the player's own room is the signal. It is listed once it is built.
		// An open shaft or pit is built without one actor and is ready too: waiting for one held portal space for
		// its whole 40 s limit.
		const TArray<TWeakObjectPtr<AActor>>* Cell = State().EnvCellActors.Find(FullCellId);
		return Cell && (!Cell->IsEmpty() || DrawsNothing(FullCellId));
	}
	const TWeakObjectPtr<AActor>* Terrain = State().TerrainActors.Find(LandblockWord);
	if (Terrain == nullptr || !Terrain->IsValid())
	{
		return false;
	}
	// StreamingComplete accuracy (ADR 0012 P3): terrain alone releases the load handshake far
	// too early -- it spawns in a tick while scenery (throttled 3 blocks/tick) is still popping
	// in for seconds, so the portal-space hold lifted onto a still-building world (live-caught
	// 2026-07-12: a recall released at ~15 ms with hundreds of scene/scenery actors still to
	// come). Require this block's scene objects AND scenery to be spawned too -- but only when it
	// HAS them (the manifest/bin table is the authority): a block with no buildings/scenery is
	// trivially complete, so empty land never hangs the gate. The player's own landblock is
	// spawned first in the throttle (TickDomain) so this resolves promptly instead of waiting
	// behind arbitrary in-range blocks.
	// SceneActors / SceneryActors carry a key only once the block is complete (or resolves empty).
	// Incremental scene actors remain in PendingSceneBuilds, so "has content but no key yet" means
	// "not streamed yet" and the portal gate cannot reveal a partially built destination.
	if (BlockHasSceneObjects(LandblockWord) && !State().SceneActors.Contains(LandblockWord))
	{
		return false;
	}
	if (BlockHasScenery(LandblockWord) && !State().SceneryActors.Contains(LandblockWord))
	{
		return false;
	}
	return true;
}

void UAcWorldStreamer::GetRealizedExteriorLandblocks(TSet<uint32>& OutLandblocks) const
{
	OutLandblocks.Reset();
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : State().TerrainActors)
	{
		if (Pair.Value.IsValid() && IsLandblockRealized(Pair.Key, false, 0))
		{
			OutLandblocks.Add(Pair.Key);
		}
	}
}

const TSet<uint32>& UAcWorldStreamer::GetRealizedExteriorLandblocksCached() const
{
	// IsLandblockRealized is a pure function of the three residency maps (plus the static
	// placement tables), so the revision bumped at their mutation sites is the exact rebuild key.
	// The map sizes ride along as a belt-and-braces check against a missed site.
	if (State().RealizedExteriorCacheRevision != State().ResidencyRevision ||
		State().RealizedExteriorCacheTerrainNum != State().TerrainActors.Num() ||
		State().RealizedExteriorCacheSceneNum != State().SceneActors.Num() ||
		State().RealizedExteriorCacheSceneryNum != State().SceneryActors.Num())
	{
		GetRealizedExteriorLandblocks(State().RealizedExteriorCache);
		State().RealizedExteriorCacheRevision = State().ResidencyRevision;
		State().RealizedExteriorCacheTerrainNum = State().TerrainActors.Num();
		State().RealizedExteriorCacheSceneNum = State().SceneActors.Num();
		State().RealizedExteriorCacheSceneryNum = State().SceneryActors.Num();
	}
	return State().RealizedExteriorCache;
}

static TAutoConsoleVariable<bool> CVarGroundStandIn(TEXT("ac.Terrain.GroundStandIn"), true,
	TEXT("While the pipelines of a block's own ground compile, draw the block with a shared ground, not with nothing (#9798)."));

void UAcWorldStreamer::UpdateGroundStandIns(bool bDistantReady, bool bWorldHidden)
{
	if (!CVarGroundStandIn.GetValueOnGameThread())
	{
		State().GroundStandIns.Reset();
		return;
	}
	// Much of the land round a volcano belongs to it but shows none of its ground, as at Mhoire Castle.
	const auto IsVolcanic = [this](uint32 LandblockWord)
	{
		constexpr int32 Side = 9;
		TArray<uint8, TInlineAllocator<Side * Side>> Types;
		for (int32 Index = 0; Index < Side * Side && FindVolcanicGroundEnvelope(LandblockWord); ++Index)
		{
			float HeightCm = 0.0f;
			uint8 Type = 0;
			if (GetTerrainVertex(LandblockWord, Index / Side, Index % Side, HeightCm, Type))
			{
				Types.Add(Type);
			}
		}
		return FAcGroundStandIns::IsMostlyVolcanic(Types);
	};
	State().GroundStandIns.Update(State().TerrainActors, {Assets ? Assets->GetReadyPlainGround() : nullptr, bDistantReady, IsVolcanic},
		bWorldHidden, FPlatformTime::Seconds());
}

bool UAcWorldStreamer::AreGroundHolesCovered() const
{
	return State().GroundStandIns.CoversHoles();
}

int32 UAcWorldStreamer::CountGroundStandIns() const
{
	return State().GroundStandIns.Num();
}

bool UAcWorldStreamer::ShowsDistantGround(uint32 LandblockWord) const
{
	return State().GroundStandIns.Find(LandblockWord) == FAcGroundStandIns::EKind::Distant;
}

uint64 UAcWorldStreamer::GetDistantGroundRevision() const
{
	return State().GroundStandIns.GetDistantRevision();
}

AActor* UAcWorldStreamer::GetTerrainActorForBiome(uint32 LandblockWord) const
{
	const TWeakObjectPtr<AActor>* Actor = State().TerrainActors.Find(LandblockWord);
	return Actor ? Actor->Get() : nullptr;
}

void UAcWorldStreamer::PublishParticleCellAdmission(const FWorldPresentationContextV1& World, FAcParticleCells& OutCells) const
{
	State().RealizedEnvCellScratch.Reset();
	for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& Cell : State().EnvCellActors)
	{
		// Missing cells leave empty entries so streaming readiness can progress.
		// A room can also lose its data while its actors await deferred retirement.
		if (State().EnvCellsByCell.Contains(Cell.Key) && Cell.Value.ContainsByPredicate(
			[](const TWeakObjectPtr<AActor>& Actor) { return Actor.IsValid(); }))
		{
			State().RealizedEnvCellScratch.Add(Cell.Key);
		}
	}
	static const TSet<uint32> EmptyExterior;
	OutCells.ConsumeRealized(World.bSuppressOverworld ? EmptyExterior : GetRealizedExteriorLandblocksCached(),
		State().RealizedEnvCellScratch, World.SourceEpoch.BridgeEpoch, World.SourceEpoch.WorldEpoch);
}

const TArray<uint32>& UAcWorldStreamer::DistinctPlacementModels(uint32 CacheKey,
	const TArray<FAcScenePlacement>& Placements, TMap<uint32, FAcDistinctPlacementModels>& Cache)
{
	FAcDistinctPlacementModels* Entry = Cache.Find(CacheKey);
	if (Entry != nullptr && Entry->PlacementCount == Placements.Num())
	{
		return Entry->Models;
	}
	// Entries are a few words each; bound the map so a long wander cannot grow it without limit
	// (a rebuild is one pass over the block's placements).
	if (Entry == nullptr && Cache.Num() >= 4096) { Cache.Reset(); }
	Entry = &Cache.FindOrAdd(CacheKey);
	Entry->PlacementCount = Placements.Num();
	Entry->Models.Reset();
	TSet<uint32> Seen;
	for (const FAcScenePlacement& Placement : Placements)
	{
		AcCompositePartArt::AddModels(Placement.ModelId, Seen, Entry->Models);
	}
	return Entry->Models;
}

void UAcWorldStreamer::TouchPlacementMeshResidency(uint32 CacheKey,
	const TArray<FAcScenePlacement>& Placements, TMap<uint32, FAcDistinctPlacementModels>& Cache)
{
	for (const uint32 ModelId : DistinctPlacementModels(CacheKey, Placements, Cache))
	{
		Assets->TouchStreamedSetupMeshResidency(ModelId);
	}
}

bool UAcWorldStreamer::TouchStreamedResidencyWindow(const TSet<uint32>& DesiredScene,
	const TArray<uint32>& OrderedDesiredScenery, const TSet<uint32>& DesiredEnvCells)
{
	bool bComplete = true;
	for (const uint32 Word : DesiredScene)
	{
		if (const TArray<FAcScenePlacement>* Placements = ResolveScenePlacements(Word))
		{
			TouchPlacementMeshResidency(Word, *Placements, State().SceneDistinctModels);
		}
		else { bComplete = false; }
	}
	for (const uint32 Word : OrderedDesiredScenery)
	{
		if (const TArray<FAcScenePlacement>* Placements = ResolveScenery(Word))
		{
			// A model with a default rig may be using its authored static mesh this generation.
			TouchPlacementMeshResidency(Word, *Placements, State().SceneryDistinctModels);
		}
		else { bComplete = false; }
	}
	// A desired cell absent from the table (a PVS index with no record) has nothing to keep.
	for (const uint32 FullId : DesiredEnvCells)
	{
		if (const FAcEnvCell* Cell = State().EnvCellsByCell.Find(FullId))
		{
			TouchPlacementMeshResidency(FullId, Cell->Statics, State().EnvCellDistinctModels);
		}
	}
	return bComplete;
}

static bool AreLandblockSetsEqual(const TSet<uint32>& A, const TSet<uint32>& B)
{
	if (A.Num() != B.Num()) { return false; }
	for (const uint32 Word : A)
	{
		if (!B.Contains(Word)) { return false; }
	}
	return true;
}

bool UAcWorldStreamer::KeepStreamedWindowResident(const FAcWorldStreamerTickState& Tick)
{
	if (State().bLastTouchPassComplete &&
		State().StreamedTouchRetainedFrames < StreamedTouchRetainLimit &&
		AreLandblockSetsEqual(Tick.DesiredScene, State().LastTouchedSceneWindow) &&
		AreLandblockSetsEqual(Tick.DesiredScenery, State().LastTouchedSceneryWindow) &&
		AreLandblockSetsEqual(Tick.DesiredEnvCells, State().LastTouchedEnvCellWindow))
	{
		++State().StreamedTouchRetainedFrames;
		return true;
	}
	State().StreamedTouchRetainedFrames = 0;
	State().bLastTouchPassComplete = TouchStreamedResidencyWindow(
		Tick.DesiredScene, Tick.OrderedDesiredScenery, Tick.DesiredEnvCells);
	State().LastTouchedSceneWindow = Tick.DesiredScene;
	State().LastTouchedSceneryWindow = Tick.DesiredScenery;
	State().LastTouchedEnvCellWindow = Tick.DesiredEnvCells;
	return false;
}
