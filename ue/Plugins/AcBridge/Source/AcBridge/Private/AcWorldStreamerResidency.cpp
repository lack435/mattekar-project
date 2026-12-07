// UAcWorldStreamer residency queries: which landblocks count as realized, the cached realized
// exterior set the water and biome domains share (issue #1269), and the keep-alive retention
// reset. Pure code motion out of AcWorldStreamer.cpp apart from the cache; behavior is unchanged.

#include "AcWorldStreamer.h"
#include "AcBridgeSubsystem.h"
#include "AcWorldStreamerHelpers.h"
#include "AcGroundWindow.h"
#include "AcAssetLibrary.h"
#include "AcParticleCells.h"
#include "AcPresentationFrame.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/OutputDevice.h"

bool UAcWorldStreamer::IsStreamingSettled() const
{
	const FStreamSteadyKey& Key = StreamSteadyKey;
	return Key.Matches(MakeStreamSteadyKey(Key.PlayerLandblock, Key.PlayerCellId,
		Key.bIndoors, Key.bInEnvCell, Key.bPortalBulk, Key.bTeleportActive));
}

static void RunStreamStatus(const TArray<FString>&, UWorld* World, FOutputDevice& Output)
{
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	if (!Streamer || !Bridge->IsBridgeConnected())
	{
		Output.Log(TEXT("AC_STREAM connected=0 settled=0"));
		return;
	}
	Output.Logf(TEXT("AC_STREAM connected=1 settled=%d terrain=%d scene=%d scenery=%d envcells=%d"),
		Streamer->IsStreamingSettled() ? 1 : 0, Streamer->GetTerrainActorCount(), Streamer->GetSceneActorCount(),
		Streamer->GetSceneryActorCount(), Streamer->GetEnvCellActorCount());
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GAcStreamStatusCommand(
	TEXT("ac.Stream.Status"), TEXT("Report the current world streaming settle state and realized actor counts."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunStreamStatus));

void UAcWorldStreamer::ResetStreamedResidencyRetention()
{
	// The resolver's keys were cleared, so the next tick must run a full keep-alive pass even
	// when the desired windows still match the pre-clear snapshot.
	LastTouchedSceneWindow.Reset();
	LastTouchedSceneryWindow.Reset();
	LastTouchedEnvCellWindow.Reset();
	bLastTouchPassComplete = false;
	StreamedTouchRetainedFrames = 0;
	StreamSteadyKey = {};
}

UAcWorldStreamer::FStreamSteadyKey UAcWorldStreamer::MakeStreamSteadyKey(uint32 PlayerLandblock,
	uint32 PlayerCellId, bool bIndoors, bool bInEnvCell, bool bPortalBulk, bool bTeleportActive) const
{
	FStreamSteadyKey Key;
	Key.bValid = true;
	Key.PlayerLandblock = PlayerLandblock;
	Key.PlayerCellId = PlayerCellId;
	Key.GroundRadius = AcGroundWindow::GetRadius();
	Key.bIndoors = bIndoors;
	Key.bInEnvCell = bInEnvCell;
	Key.bPortalBulk = bPortalBulk;
	Key.bTeleportActive = bTeleportActive;
	Key.SetupMeshGeneration = Assets ? Assets->GetSetupMeshGeneration() : 0;
	Key.ContextualMeshGeneration = Assets ? Assets->GetContextualMeshGeneration() : 0;
	Key.ResidencyRevision = ResidencyRevision;
	Key.TerrainNum = TerrainActors.Num();
	Key.SceneNum = SceneActors.Num();
	Key.SceneryNum = SceneryActors.Num();
	Key.EnvCellNum = EnvCellActors.Num();
	return Key;
}

bool UAcWorldStreamer::IsStreamRealizationSettled(const FStreamSteadyKey& Key,
	bool bHavePlayerLandblock, const TSet<uint32>& DesiredTerrain, const TSet<uint32>& DesiredScene,
	const TSet<uint32>& DesiredScenery, const TSet<uint32>& DesiredEnvCells) const
{
	using AcWorldStreamerPrivate::AreStreamedGenerationsCurrent;
	using AcWorldStreamerPrivate::ContainsEveryDesiredKey;
	return bHavePlayerLandblock && !Key.bPortalBulk && !Key.bTeleportActive &&
		UnresolvableTerrain.IsEmpty() && bLastTouchPassComplete &&
		PendingSceneBuilds.IsEmpty() && PendingSceneryBuilds.IsEmpty() &&
		PendingEnvCellBuilds.IsEmpty() && RetiredActors.IsEmpty() && bSceneryRetirementComplete &&
		bEnvCellRetirementComplete &&
		ContainsEveryDesiredKey(DesiredTerrain, TerrainActors) &&
		ContainsEveryDesiredKey(DesiredScene, SceneActors) &&
		ContainsEveryDesiredKey(DesiredScenery, SceneryActors) &&
		ContainsEveryDesiredKey(DesiredEnvCells, EnvCellActors) &&
		AreStreamedGenerationsCurrent(TerrainContextualMeshGenerations, Key.ContextualMeshGeneration) &&
		AreStreamedGenerationsCurrent(SceneSetupMeshGenerations, Key.SetupMeshGeneration) &&
		AreStreamedGenerationsCurrent(ScenerySetupMeshGenerations, Key.SetupMeshGeneration) &&
		AreStreamedGenerationsCurrent(EnvCellSetupMeshGenerations, Key.SetupMeshGeneration) &&
		AreStreamedGenerationsCurrent(EnvCellContextualMeshGenerations, Key.ContextualMeshGeneration);
}

bool UAcWorldStreamer::FStreamSteadyKey::Matches(const FStreamSteadyKey& Other) const
{
	return bValid && Other.bValid && PlayerLandblock == Other.PlayerLandblock &&
		PlayerCellId == Other.PlayerCellId && GroundRadius == Other.GroundRadius && bIndoors == Other.bIndoors &&
		bInEnvCell == Other.bInEnvCell && bPortalBulk == Other.bPortalBulk &&
		bTeleportActive == Other.bTeleportActive &&
		SetupMeshGeneration == Other.SetupMeshGeneration &&
		ContextualMeshGeneration == Other.ContextualMeshGeneration &&
		ResidencyRevision == Other.ResidencyRevision && TerrainNum == Other.TerrainNum &&
		SceneNum == Other.SceneNum && SceneryNum == Other.SceneryNum &&
		EnvCellNum == Other.EnvCellNum;
}

bool UAcWorldStreamer::IsLandblockRealized(uint32 LandblockWord, bool bIndoors, uint32 FullCellId) const
{
	if (bIndoors)
	{
		// Indoors the overworld is suppressed; the dungeon cell geometry is the signal.
		const TArray<TWeakObjectPtr<AActor>>* Cell = EnvCellActors.Find(FullCellId);
		return Cell != nullptr && Cell->Num() > 0;
	}
	const TWeakObjectPtr<AActor>* Terrain = TerrainActors.Find(LandblockWord);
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
	if (BlockHasSceneObjects(LandblockWord) && !SceneActors.Contains(LandblockWord))
	{
		return false;
	}
	if (BlockHasScenery(LandblockWord) && !SceneryActors.Contains(LandblockWord))
	{
		return false;
	}
	return true;
}

void UAcWorldStreamer::GetRealizedExteriorLandblocks(TSet<uint32>& OutLandblocks) const
{
	OutLandblocks.Reset();
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : TerrainActors)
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
	if (RealizedExteriorCacheRevision != ResidencyRevision ||
		RealizedExteriorCacheTerrainNum != TerrainActors.Num() ||
		RealizedExteriorCacheSceneNum != SceneActors.Num() ||
		RealizedExteriorCacheSceneryNum != SceneryActors.Num())
	{
		GetRealizedExteriorLandblocks(RealizedExteriorCache);
		RealizedExteriorCacheRevision = ResidencyRevision;
		RealizedExteriorCacheTerrainNum = TerrainActors.Num();
		RealizedExteriorCacheSceneNum = SceneActors.Num();
		RealizedExteriorCacheSceneryNum = SceneryActors.Num();
	}
	return RealizedExteriorCache;
}

AActor* UAcWorldStreamer::GetTerrainActorForBiome(uint32 LandblockWord) const
{
	const TWeakObjectPtr<AActor>* Actor = TerrainActors.Find(LandblockWord);
	return Actor ? Actor->Get() : nullptr;
}

void UAcWorldStreamer::PublishParticleCellAdmission(const FWorldPresentationContextV1& World, FAcParticleCells& OutCells) const
{
	RealizedEnvCellScratch.Reset();
	for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& Cell : EnvCellActors)
	{
		// Missing cells leave empty entries so streaming readiness can progress.
		// A room can also lose its data while its actors await deferred retirement.
		if (EnvCellsByCell.Contains(Cell.Key) && Cell.Value.ContainsByPredicate(
			[](const TWeakObjectPtr<AActor>& Actor) { return Actor.IsValid(); }))
		{
			RealizedEnvCellScratch.Add(Cell.Key);
		}
	}
	static const TSet<uint32> EmptyExterior;
	OutCells.ConsumeRealized(World.bSuppressOverworld ? EmptyExterior : GetRealizedExteriorLandblocksCached(),
		RealizedEnvCellScratch, World.SourceEpoch.BridgeEpoch, World.SourceEpoch.WorldEpoch);
}
