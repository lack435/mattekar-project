// ============================================================================
// World-streaming coordination: lifecycle, desired-set scheduling, frame budgets,
// readiness, profiling, and bridge-loss teardown.
// ============================================================================

#include "AcWorldStreamer.h"
#include "AcAheadAllowance.h"
#include "AcWorldStreamerState.h"
#include "AcStaticSnowBindingService.h"
#include "AcSurfaceWeatherService.h"
#include "AcWinterSpindrift.h"
#include "AcCore/AcDatOverlay.h"
#include "AcWorldSet.h"
#include "AcPrefabLightService.h"
#include "AcDomainProfile.h"
#include "AcDryGround.h"
#include "AcDungeonDressing.h"
#include "AcTombRoomKit.h"
#include "AcHoldPacing.h"
#include "AcWorldStreamerHelpers.h"
#include "AcGroundWindow.h"
#include "AcWorldStreamerTick.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcAssetLibrary.h"
#include "AcObjectMirror.h"
#include "AcCharacterPresentationDomain.h"
#include "AcEffectsDomain.h"
#include "AcPresentationFrameDomain.h"
#include "AcFrameContext.h"
#include "AcTeleportGate.h"
#include "AcTerrainMeshRepQueue.h"
#include "AcRestingPropSettleComponent.h"
#include "MattekarRenditionSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Components/MeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "HAL/PlatformTime.h"
#include "CoreGlobals.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/MiscTrace.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/UObjectGlobals.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Util/AcConsoleVariableOverride.h"
#endif

#include "AcBridgeLog.h"

using AcWorldStreamerPrivate::SurfaceDebugOpenObjects;
using AcWorldStreamerPrivate::RetireStreamedActor;
using AcWorldStreamerPrivate::DrainRetiredStreamActors;
using AcWorldStreamerPrivate::ContainsEveryDesiredKey;
using AcWorldStreamerPrivate::AreStreamedGenerationsCurrent;

namespace
{
	// Cold-stream profiler (ADR 0012 "no measured stream time"). When set, TickDomain logs the per-
	// system spawn cost each tick that realizes anything, and ac.stream.DumpStats prints cumulative
	// totals. Default off -> one CVar read per tick when disabled. Baselines the PIE cold-entry stall:
	// is it blocking LoadObject or geometry/collision build, and which spawn system dominates?
	TAutoConsoleVariable<int32> CVarStreamProfile(TEXT("ac.stream.Profile"), 0,
		TEXT("Log per-system world-stream spawn cost each tick (0=off, 1=on). See ac.stream.DumpStats."));

	// Travel shares one spawn slice across all layers. Portal holds keep their per-layer slices;
	// they hide assembly and must drain the destination window before releasing the client.
	TAutoConsoleVariable<float> CVarStreamBudgetMs(TEXT("ac.stream.BudgetMs"), 3.0f,
		TEXT("Shared per-tick travel budget (ms) for spawning world content. 0 = unbounded (spawn all)."));
	TAutoConsoleVariable<float> CVarStreamPortalBudgetMs(TEXT("ac.stream.PortalBudgetMs"), 0.5f,
		TEXT("Per-system per-tick budget (ms) while the destination is held in portal space; a system may also use what the others leave of theirs, and a long hold raises it to 2 ms. 0 = unbounded."));
	// Behind character select only the figure and the interface move, so the scene builds in a larger slice (#9476).
	TAutoConsoleVariable<float> CVarStreamSceneBudgetMs(TEXT("ac.stream.SceneBudgetMs"), 8.0f,
		TEXT("Per-tick budget (ms) for spawning the scene behind character select. 0 = unbounded."));
	// Portal exit requires scenery only in the immediately visible neighborhood. The full scenery
	// window (AcGroundWindow) remains desired and continues under the ordinary travel budget after release.
	constexpr int32 PortalSceneryReadyRadius = 3;
	constexpr uint64 TerrainDistanceFieldCollectionThreshold = 128ull * 1024 * 1024;

	// FStreamSpawnBudget lives in AcWorldStreamerTick.h (shared with TickDomain's phase methods).
	TAutoConsoleVariable<int32> CVarSurfaceDebugOpenObjects(
		TEXT("ac.weather.surface.DebugOpenObjects"), 0,
		TEXT("Diagnostic: ignore baked roof coverage on non-terrain weather wrappers."));

	bool ShouldUsePortalBulkStreaming(bool bHaveTeleport, bool bActive,
		bool bClientModeValid, bool bClientInPortalSpace, uint32 DestLandblock,
		bool bHavePlayerLandblock, uint32 PlayerLandblock)
	{
		if (!bHaveTeleport || !bHavePlayerLandblock || DestLandblock == 0 ||
			DestLandblock != PlayerLandblock)
		{
			return false;
		}
		return bActive || (bClientModeValid && bClientInPortalSpace);
	}

	bool AreDesiredTerrainEntriesComplete(
		const TSet<uint32>& Desired,
		const TMap<uint32, TWeakObjectPtr<AActor>>& Realized,
		const TSet<uint32>& DefinitivelyUnresolvable)
	{
		for (const uint32 Word : Desired)
		{
			if (!Realized.Contains(Word) && !DefinitivelyUnresolvable.Contains(Word))
			{
				return false;
			}
		}
		return true;
	}

	// The (2*Radius+1)^2 ground window (AcGroundWindow) around the player's landblock, or the seen landblocks when
	// the player is not placed; empty while the overworld is suppressed. Terrain, scene and scenery
	// share the window and differ only in which blocks they want.
	template <typename TWanted>
	void CollectLandblockWindow(bool bIndoors, bool bHavePlayerLandblock, uint32 PlayerLandblock,
		const TSet<uint32>& SeenLandblocks, TWanted&& Wanted, TSet<uint32>& Out)
	{
		if (bIndoors) { return; }
		if (!bHavePlayerLandblock)
		{
			for (const uint32 Word : SeenLandblocks)
			{
				if (Wanted(Word)) { Out.Add(Word); }
			}
			return;
		}
		AcGroundWindow::ForEachLandblock(PlayerLandblock, [&](uint32 Word, int32)
		{
			if (Wanted(Word)) { Out.Add(Word); }
		});
	}

	int32 LandblockChebyshevDistance(uint32 CenterWord, uint32 CandidateWord)
	{
		const int32 CenterX = static_cast<int32>((CenterWord >> 8) & 0xFF);
		const int32 CenterY = static_cast<int32>(CenterWord & 0xFF);
		const int32 CandidateX = static_cast<int32>((CandidateWord >> 8) & 0xFF);
		const int32 CandidateY = static_cast<int32>(CandidateWord & 0xFF);
		return FMath::Max(FMath::Abs(CandidateX - CenterX), FMath::Abs(CandidateY - CenterY));
	}


	bool IsSceneryRequiredForPortalRelease(uint32 CenterWord, uint32 CandidateWord)
	{
		return LandblockChebyshevDistance(CenterWord, CandidateWord) <= PortalSceneryReadyRadius;
	}

	bool ShouldPrioritizePortalScenery(bool bPortalBulk, uint32 PreviousCompleteLandblock,
		uint32 PlayerLandblock)
	{
		return bPortalBulk && PreviousCompleteLandblock != PlayerLandblock;
	}

}

// Surface interiors are seen only through their doors and windows, so portal exit waits for the
// building rooms in the arrival landblock and its neighbours; the rest of the seven-block window
// streams after release (#4507). Cells the player stands in, and their PVS, are always required.
static constexpr int32 PortalEnvCellReadyRadius = 1;

template <typename MapType>
static bool ContainsAnyKey(const MapType& Map, const TSet<uint32>& Keys)
{
	for (const uint32 Key : Keys)
	{
		if (Map.Contains(Key))
		{
			return true;
		}
	}
	return false;
}

int32 AcWorldStreamerPrivate::SurfaceDebugOpenObjects()
{
	return CVarSurfaceDebugOpenObjects.GetValueOnGameThread();
}

bool AcWorldStreamerPrivate::StreamProfileEnabled()
{
	return CVarStreamProfile.GetValueOnGameThread() != 0;
}

float AcWorldStreamerPrivate::StreamBudgetMs()
{
	return CVarStreamBudgetMs.GetValueOnGameThread();
}

static bool ShouldRefreshStreamedSetupBlock(uint64 AppliedGeneration, uint64 CurrentGeneration)
{
	return AppliedGeneration != CurrentGeneration;
}

uint64 UAcWorldStreamer::AllocateTerrainStreamGeneration()
{
	const uint64 Result = State().NextTerrainStreamGeneration++;
	if (State().NextTerrainStreamGeneration == 0) { State().NextTerrainStreamGeneration = 1; }
	return Result != 0 ? Result : AllocateTerrainStreamGeneration();
}

bool UAcWorldStreamer::TryGetCellSeenOutside(uint32 FullCellId, bool& bOutSeenOutside)
{
	EnsureEnvCellBlockLoaded((FullCellId >> 16) & 0xFFFF); // bin mode: parse the player's block on demand
	const FAcEnvCell* Cell = State().EnvCellsByCell.Find(FullCellId);
	bOutSeenOutside = false;
	return Cell != nullptr && Cell->TryGetSeenOutside(bOutSeenOutside);
}

bool UAcWorldStreamer::PrepareForWorldOriginShift(const AcBridgeFrame& Frame)
{
	// Use the authoritative player, not the camera anchor: a detached camera may
	// rebase without changing the player's streaming window. A missing player
	// sample cannot authorize discarding the current window.
	for (uint32 Index = 0; Index < FMath::Min(Frame.header.object_count, AC_BRIDGE_MAX_OBJECTS); ++Index)
	{
		const AcObject& Object = Frame.objects[Index];
		if (Object.object_id != Frame.header.player_object_id || Object.cell_id == 0) { continue; }
		const uint32 PlayerLandblock = Object.cell_id >> 16;
		TSet<uint32> Desired;
		CollectLandblockWindow(false, true, PlayerLandblock, {}, [](uint32) { return true; }, Desired);
		if (!RetireSceneryOutside(Desired)) { return false; }
		// TickEnvCellSystem retires its distant tail later in this frame. Check the
		// actual cell owners, not last frame's completion flag: on the first arrival
		// that flag still describes the departure window (and may be true).
		for (const auto& Pair : State().EnvCellActors)
		{
			if (!Desired.Contains(Pair.Key >> 16)) { return false; }
		}
		return true;
	}
	return true;
}

void UAcWorldStreamer::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	const FAcAheadAllowance::FSpend Spend;
	// Taken on every tick, whichever way it returns: only the tick right after a sharing one may use it (#9483).
	const FAcPortalLayerUse LastPortalUse = State().PortalLayerUse;
	State().PortalLayerUse = FAcPortalLayerUse{};
	// ac.domains.Profile also enables the stage breakdown (every tick), so the stationary
	// per-frame cost is attributable, not only the >= 20 ms cold-stream spikes.
	FAcWorldStreamerTickState Tick;
	using EStg = FAcWorldStreamerTickState;
	Tick.bDomainProfile = AcDomainProfile::IsEnabled();
	Tick.bProfile = Tick.bDomainProfile || CVarStreamProfile.GetValueOnGameThread() != 0;
	Tick.ProfileStart = Tick.bProfile ? FPlatformTime::Seconds() : 0.0;
	Tick.StageStart = Tick.ProfileStart;
	Tick.Assets = Assets;
	const FAcPlacementHold SceneObjectsHold(State().SceneObjectsBin);
	const FAcPlacementHold SceneryHold(State().SceneryBin);
	const FAcPlacementHold EnvCellsHold(State().EnvCellsBin);
	// While a loading hold covers the world, every per-frame slice below is scaled by the Frame Rate
	// Limit, so a limited frame rate does not stretch the hold (#4480).
	State().HoldBudgetScale = Ctx.bCharacterScene ? AcHoldPacing::GetSceneBudgetScale(Ctx.bStreamsCovered)
		: TeleportGate ? TeleportGate->GetHoldBudgetScale() : 1.0;
	// A loading hold destroys what was retired first, behind its cover; play does it in RunDeferrableWork.
	State().bTickStartingCoveringHold = TeleportGate && TeleportGate->WillBeginCoveringHoldThisTick(Ctx);
	ON_SCOPE_EXIT { State().bTickStartingCoveringHold = false; };
	const bool bHolding = TeleportGate && TeleportGate->IsHolding();
	if (bHolding && !State().bTickStartingCoveringHold) { DrainRetirement(Tick.bProfile); }
	{ TRACE_CPUPROFILER_EVENT_SCOPE(AcStream_WeatherRoots); SurfaceWeather->RebuildSurfaceWeatherSourceRootsIfDirty(); }
	Tick.EndStage(EStg::Retirement);
	// Maintain existing terrain DF/cards, interior overrides and animation during
	// incoherent frames too. Powder can retire then, but needs a fresh frame to spawn.
	{ TRACE_CPUPROFILER_EVENT_SCOPE(AcStream_MeshRepresentation); DrainTerrainMeshRepresentation(); UpdateGroundCards(); }
	{ TRACE_CPUPROFILER_EVENT_SCOPE(AcStream_InteriorAmbient); ReapplyEnvCellInteriorAmbient(); }
	{ TRACE_CPUPROFILER_EVENT_SCOPE(AcStream_DepthNudge); ReapplyEnvCellDepthNudge(); }
	{ TRACE_CPUPROFILER_EVENT_SCOPE(AcStream_AnimatedScenery); WakeAnimatedScenery(); }
	{ TRACE_CPUPROFILER_EVENT_SCOPE(AcStream_Spindrift); if (WinterSpindrift) { WinterSpindrift->Tick(*this, Ctx); } }
	const FAcCoherentPresentationFrameV1& Presentation = Ctx.PresentationFrame();
	if (!Presentation.bCoherent)
	{
		// These actors are already hidden and no longer active owners, so they go without a coherent frame too.
		if (!bHolding && !State().bTickStartingCoveringHold) { DrainRetirement(Tick.bProfile); }
		return;
	}
	{ TRACE_CPUPROFILER_EVENT_SCOPE(AcStream_DatOverlay); RefreshWorldDatOverlay(); }
	const FWorldPresentationContextV1 WorldContext = PublishWorldPresentationContext(Presentation);
	// World-mirroring domain: pre-extraction the streaming blocks sat after the out-of-world
	// gate in Tick, so streaming never ran on the stall / char-select ticks.
	if (!Ctx.bInWorld)
	{
		return;
	}
	if (State().WorldTierRoot != AcWorldSet::GetTierRoot())
	{
		LoadTownWear();
	}
	{ TRACE_CPUPROFILER_EVENT_SCOPE(AcStream_OccupantLighting); ReapplyMirroredOccupantLighting(Presentation); }
	// After the object mirror: the prefab light slots count the room's lit server objects.
	{ TRACE_CPUPROFILER_EVENT_SCOPE(AcStream_PrefabLights); if (PrefabLights) { PrefabLights->Tick(Presentation, FPlatformTime::Seconds()); } }
	const int32 DebugOpenObjects = SurfaceDebugOpenObjects();
	if (State().SurfaceDebugOpenObjectsValue != DebugOpenObjects)
	{
		State().SurfaceDebugOpenObjectsValue = DebugOpenObjects;
		SurfaceWeather->RefreshSurfaceWeatherDebugOverrides(*BakedTerrain);
	}
	// The object mirror ticks immediately before the streamer. Material composition/overrides are now
	// final for this frame, so re-wrap only newly changed or landblock-crossing live objects here.
	if (CharacterPresentation)
	{
		{ TRACE_CPUPROFILER_EVENT_SCOPE(AcStream_CharacterWeather); CharacterPresentation->RefreshSurfaceWeatherMaterials(*this); }
	}
	// Editor only (#4596): an interior-exempt master on a placement, or a gated finish left unbound outdoors.
	// After the mirror's pass above, so a mirrored object's new parts are already wrapped.
	{ TRACE_CPUPROFILER_EVENT_SCOPE(AcStream_ExemptionAudit); if (Ctx.World) { State().WeatherExemptionAudit.Tick(*Ctx.World, FPlatformTime::Seconds()); } }
	// bIndoors here means "overworld suppressed" (an enclosed dungeon): terrain/scene/scenery are
	// held off and every overworld actor despawned. A surface building (bInEnvCell && SeenOutside) is
	// NOT bIndoors -- its landscape stays up so you can see out the windows. bInEnvCell is the raw
	// "player is inside any EnvCell" test, used to stream the cell the player currently occupies.
	Tick.Presentation = &Presentation;
	Tick.bIndoors = WorldContext.bSuppressOverworld;
	Tick.bInEnvCell = WorldContext.bInEnvCell;
	Tick.bHavePlayerLandblock = Presentation.bHavePlayerLandblock;
	Tick.PlayerLandblock = Presentation.PlayerLandblock;
	Tick.PlayerCellId = Presentation.PlayerCellId;
	FAcTeleportState Teleport;
	const bool bHaveTeleport = Ctx.Reader != nullptr && Ctx.Reader->ReadTeleport(Teleport);
	const bool bNativeEntryPortalBulk = bHaveTeleport && !Teleport.bActive && Tick.bHavePlayerLandblock &&
		TeleportGate && TeleportGate->IsStreamingNativeWorldEntry(Teleport.NativeEpoch, Tick.PlayerLandblock);
	Tick.bPortalBulk = bNativeEntryPortalBulk || ShouldUsePortalBulkStreaming(
		bHaveTeleport, Teleport.bActive, Teleport.bClientModeValid,
		Teleport.bClientInPortalSpace, Teleport.DestLandblock,
		Tick.bHavePlayerLandblock, Tick.PlayerLandblock);
	// Generated terrain owns its resident distance-field mips until mesh destruction.
	// Start the ordinary incremental purge under the portal cover after a large retirement.
	if (State().RetiredTerrainDistanceFieldBytes >= TerrainDistanceFieldCollectionThreshold &&
		Tick.bPortalBulk && TeleportGate && TeleportGate->IsHolding() &&
		!State().IsRetirementPending() && GEngine && !IsAsyncLoading() && !IsIncrementalPurgePending())
	{
		TRACE_BOOKMARK(TEXT("Mattekar terrain GC request (%llu bytes)"), State().RetiredTerrainDistanceFieldBytes);
		GEngine->ForceGarbageCollection(false);
		State().RetiredTerrainDistanceFieldBytes = 0;
	}
	// PortalBulkCompleteLandblock is last tick's marker. Once the near release set completes, let
	// outer scenery use the remaining cosmetic collapse/reveal time instead of waiting for ACK replay.
	Tick.bPrioritizePortalRelease = ShouldPrioritizePortalScenery(
		Tick.bPortalBulk, State().PortalBulkCompleteLandblock, Tick.PlayerLandblock);
	{ TRACE_CPUPROFILER_EVENT_SCOPE(AcStream_Prefetch); PrefetchApproachingBlocks(Tick); } // ahead of the steady-state skip too: it is for the next window
	const float EffectiveBudgetMs = Ctx.bCharacterScene && !Ctx.bStreamsAhead ? CVarStreamSceneBudgetMs.GetValueOnGameThread() : Tick.bPortalBulk
		? AcWorldStreamerPrivate::PortalSpawnBudgetMs(CVarStreamPortalBudgetMs.GetValueOnGameThread(), TeleportGate ? TeleportGate->GetHoldSeconds(FPlatformTime::Seconds()) : 0.0)
		: CVarStreamBudgetMs.GetValueOnGameThread();
	// A place made ready beside the one shown takes what the frame has left for that.
	const double BudgetSec = Ctx.bStreamsAhead && FAcAheadAllowance::IsOn() ? FAcAheadAllowance::GetSecondsLeft()
		: AcHoldPacing::ScaleSeconds(FMath::Max(0.0f, EffectiveBudgetMs) / 1000.0, State().HoldBudgetScale);
	FStreamSpawnBudget SpawnBudget(BudgetSec, Tick.bPortalBulk, State().NextTravelSpawnSystem, FPlatformTime::Seconds());
	Tick.SpawnBudget = &SpawnBudget;
	if (Ctx.bStreamRests || FAcAheadAllowance::IsSpent() || State().bTickStartingCoveringHold) { SpawnBudget.Rest(); }
	// Once the destination is ready its closing animation plays, and the rest of the window fills in at the layers' own slices.
	if (Tick.bPrioritizePortalRelease) { SpawnBudget.Share(LastPortalUse); }

	// Steady state: the last full pass realized every key it desired and left nothing pending, and
	// every input the pass reads repeats (see FAcStreamSteadyKey). Re-deriving the four desired
	// windows, walking the residency maps and re-checking every generation would leave the world
	// exactly as it is, so the pass is skipped. The keep-alive is implicitly retained: neither
	// residency frame is opened, so the resolvers keep last pass's keys, and the retention counter
	// still advances so the periodic full pass runs on schedule. Everything before this point
	// (retirement drain, mesh-representation attach, the world context other domains read, the
	// surface-weather re-wrap, the teleport read) still runs every tick.
	const FAcStreamSteadyKey SteadyKey = MakeStreamSteadyKey(Tick.PlayerLandblock, Tick.PlayerCellId,
		Tick.bIndoors, Tick.bInEnvCell, Tick.bPortalBulk, bHaveTeleport && Teleport.bActive);
	// #9385: the tick of a crossing clears the strip that left the window, and later ones build the new strip. The far
	// terrain draws that ground until it is built.
	if (IsStepBetweenSettledWindows(State().StreamSteadyKey, SteadyKey)) { SpawnBudget.Rest(); }
	if (Tick.bHavePlayerLandblock && State().StreamSteadyKey.Matches(SteadyKey) &&
		State().StreamedTouchRetainedFrames < StreamedTouchRetainLimit)
	{
		++State().StreamedTouchRetainedFrames;
		// The thermal pool follows the player's pose within the landblock, so it is refreshed on
		// every tick; it has its own change detection.
		RefreshVolcanicThermalLights(
			Presentation.PlayerUeLocation, Presentation.bHavePlayerPose && !Tick.bIndoors);
		// The scene window repeats, so no shell retires this tick: a finished detail can attach.
		TRACE_CPUPROFILER_EVENT_SCOPE(AcStream_SteadyRest);
		TickPlacementDressing(Presentation.PlayerUeLocation);
		RunDeferrableWork(Tick, bHolding || Ctx.bStreamClears);
		Tick.EndStage(EStg::Setup);
		if (Tick.bDomainProfile)
		{
			UE_LOG(LogAcWorldStream, Log, TEXT("[stream-stage] steady | total %.3fms | retire %.3f | setup %.3f"),
				(Tick.StageStart - Tick.ProfileStart) * 1000.0,
				Tick.StageMs[EStg::Retirement], Tick.StageMs[EStg::Setup]);
		}
		return;
	}
	if (!State().bTickStartingCoveringHold) { Assets->BeginStreamedSetupMeshResidencyFrame(); Assets->BeginContextualMeshResidencyFrame(); }
	Tick.EndStage(EStg::Setup);

	// Mirror the four streaming systems, in the fixed order the shared spawn budget rotates through:
	// landblock terrain, static scene objects, procedural scenery, and dungeon/interior EnvCells. Each
	// fills its desired window in Tick for the keep-alive / portal-completion epilogue below.
	TickTerrainSystem(Tick);
	TickSceneSystem(Tick);
	TickScenerySystem(Tick);
	if (!State().bTickStartingCoveringHold) { TickEnvCellSystem(Tick); } else { State().bEnvCellRetirementComplete = false; }
	// Generated Holtburg building details attach after scene retirement, so a finished detail
	// for a shell that left the window this tick is dropped rather than built and then hidden.
	FAcStreamSplit FinishSplit(Tick.bProfile);
	TickPlacementDressing(Presentation.PlayerUeLocation);
	FinishSplit.Mark(TEXT("dressing"));
	// After every system has retired this frame's departures, so a set held only by them is seen as unused.
	ReleaseUnusedTownDecorationSets(FPlatformTime::Seconds());
	FinishSplit.Mark(TEXT("town sets"));

	if (!State().bTickStartingCoveringHold)
	{
		const bool bRetainStreamedTouch = KeepStreamedWindowResident(Tick); FinishSplit.Mark(TEXT("touch"));
		Assets->EndStreamedSetupMeshResidencyFrame(bRetainStreamedTouch); FinishSplit.Mark(TEXT("setup residency"));
		Assets->EndContextualMeshResidencyFrame(); FinishSplit.Mark(TEXT("contextual residency"));
	}
	RunDeferrableWork(Tick, bHolding || Tick.bPortalBulk || Ctx.bStreamClears);
	FinishSplit.Mark(TEXT("deferrable"));

	// The portal cover stays up while the required streaming window loads. Terrain and
	// scene must complete their destination window; scenery must complete the near three-block
	// neighborhood and EnvCells the building rooms within one block (plus the player's own cell and
	// its PVS), while their full seven-block windows remain desired and continue after release.
	// TeleportGate consumes this in the same frame (it ticks later) for the entry reveal or the
	// ACK-coupled travel reveal. A missing/lapped teleport read, destination mismatch, or later
	// invalidation clears the marker immediately.
	const bool bPortalWindowComplete = Tick.bPortalBulk && Tick.bHavePlayerLandblock &&
		AreDesiredTerrainEntriesComplete(Tick.DesiredTerrain, State().TerrainActors, State().UnresolvableTerrain) &&
		ContainsEveryDesiredKey(Tick.DesiredScene, State().SceneActors) &&
		ContainsEveryDesiredKey(Tick.PortalRequiredScenery, State().SceneryActors) &&
		ContainsEveryDesiredKey(Tick.PortalRequiredEnvCells, State().EnvCellActors) &&
		!ContainsAnyKey(State().PendingEnvCellBuilds, Tick.PortalRequiredEnvCells) &&
		State().PendingSceneBuilds.IsEmpty() && !State().IsRetirementPending() &&
		State().bSceneryRetirementComplete && State().bEnvCellRetirementComplete;
	State().PortalBulkCompleteLandblock = bPortalWindowComplete ? Tick.PlayerLandblock : 0;
	// Record this pass as the steady state only when it left nothing to do. The key is rebuilt
	// here because the pass may have changed the residency maps; it must describe the state the
	// next tick will see.
	State().StreamSteadyKey = MakeStreamSteadyKey(Tick.PlayerLandblock, Tick.PlayerCellId, Tick.bIndoors, Tick.bInEnvCell,
		Tick.bPortalBulk, SteadyKey.bTeleportActive);
	State().UnsettledStream = FindUnsettledStream(State().StreamSteadyKey, Tick.bHavePlayerLandblock,
		Tick.DesiredTerrain, Tick.DesiredScene, Tick.DesiredScenery, Tick.DesiredEnvCells);
	State().StreamSteadyKey.bValid = !State().UnsettledStream;
	FinishSplit.Mark(TEXT("settle"));
	if (FinishSplit.GetTotalMs() >= 1.0)
	{
		UE_LOG(LogAcWorldStream, Log, TEXT("[stream-finish] %.2fms%s"), FinishSplit.GetTotalMs(), *FinishSplit.GetParts());
	}
	Tick.EndStage(EStg::Finish);

	// Cold-stream profiler: fold this tick's per-system costs into the cumulative totals and, when any
	// system realized something, log a one-line breakdown (ms + of-which-LoadObject ms + count). The
	// cold-entry burst shows up as the first few heavy lines; ac.stream.DumpStats prints the running sum.
	if (Tick.bProfile)
	{
		const double TotalMs = (Tick.StageStart - Tick.ProfileStart) * 1000.0;
		if (TotalMs >= 20.0 || Tick.bDomainProfile)
		{
			UE_LOG(LogAcWorldStream, Log,
				TEXT("[stream-stage] total %.2fms | retire %.2f | setup %.2f | terrain prepare/spawn/cleanup %.2f/%.2f/%.2f | scene %.2f/%.2f/%.2f | scenery %.2f/%.2f/%.2f | envcell %.2f/%.2f/%.2f | finish %.2f"),
				TotalMs, Tick.StageMs[EStg::Retirement], Tick.StageMs[EStg::Setup], Tick.StageMs[EStg::TerrainPrepare], Tick.StageMs[EStg::TerrainSpawn], Tick.StageMs[EStg::TerrainCleanup],
				Tick.StageMs[EStg::ScenePrepare], Tick.StageMs[EStg::SceneSpawn], Tick.StageMs[EStg::SceneCleanup],
				Tick.StageMs[EStg::SceneryPrepare], Tick.StageMs[EStg::ScenerySpawn], Tick.StageMs[EStg::SceneryCleanup],
				Tick.StageMs[EStg::EnvPrepare], Tick.StageMs[EStg::EnvSpawn], Tick.StageMs[EStg::EnvCleanup], Tick.StageMs[EStg::Finish]);
		}
		double TickMs = 0.0; int32 TickSpawns = 0;
		for (int32 i = 0; i < PROF_COUNT; ++i)
		{
			State().Prof[i].SpawnSeconds += Tick.TickProf[i].SpawnSeconds;
			State().Prof[i].LoadSeconds  += Tick.TickProf[i].LoadSeconds;
			State().Prof[i].Spawns       += Tick.TickProf[i].Spawns;
			State().Prof[i].Loads        += Tick.TickProf[i].Loads;
			TickMs += Tick.TickProf[i].SpawnSeconds * 1000.0;
			TickSpawns += Tick.TickProf[i].Spawns;
		}
		// Incremental scene/EnvCell work may spend time without completing a block this frame.
		// Log that work too; the realized counts remain zero until readiness genuinely advances.
		if (TickSpawns > 0 || TickMs >= 0.05)
		{
			auto Ms = [](double S) { return S * 1000.0; };
			UE_LOG(LogAcWorldStream, Log,
				TEXT("[stream-prof] tick %.1fms | mode %s | terrain %d in %.1fms (load %.1fms/%d) | scene %d in %.1fms (load %.1fms/%d) | scenery %d in %.1fms (load %.1fms/%d) | envcell %d in %.1fms (load %.1fms/%d)"),
				TickMs,
				Tick.bPortalBulk ? TEXT("portal") : TEXT("travel"),
				Tick.TickProf[PROF_TERRAIN].Spawns, Ms(Tick.TickProf[PROF_TERRAIN].SpawnSeconds), Ms(Tick.TickProf[PROF_TERRAIN].LoadSeconds), Tick.TickProf[PROF_TERRAIN].Loads,
				Tick.TickProf[PROF_SCENE].Spawns,   Ms(Tick.TickProf[PROF_SCENE].SpawnSeconds),   Ms(Tick.TickProf[PROF_SCENE].LoadSeconds),   Tick.TickProf[PROF_SCENE].Loads,
				Tick.TickProf[PROF_SCENERY].Spawns, Ms(Tick.TickProf[PROF_SCENERY].SpawnSeconds), Ms(Tick.TickProf[PROF_SCENERY].LoadSeconds), Tick.TickProf[PROF_SCENERY].Loads,
				Tick.TickProf[PROF_ENVCELL].Spawns, Ms(Tick.TickProf[PROF_ENVCELL].SpawnSeconds), Ms(Tick.TickProf[PROF_ENVCELL].LoadSeconds), Tick.TickProf[PROF_ENVCELL].Loads);
		}
	}
}

// Mirror landblock terrain: the (2*Radius+1)^2 ground window (AcGroundWindow) centered on the player's landblock (falling
// back to object landblocks if the player isn't placed). Only landblocks with an imported heightmesh
// are eligible; terrain that moves out of range is despawned.
void UAcWorldStreamer::TickTerrainSystem(FAcWorldStreamerTickState& Tick)
{
	using EStg = FAcWorldStreamerTickState;
	CollectLandblockWindow(Tick.bIndoors, Tick.bHavePlayerLandblock, Tick.PlayerLandblock, Tick.Presentation->SeenLandblocks,
		[this](uint32 Word) { return AcGroundWindow::WantsLandblock(Word) && CanRenderOutdoorTerrain(Word); },
		Tick.DesiredTerrain);
	for (uint32 Word : Tick.DesiredTerrain)
	{
		if (!FindRenderTerrain(Word)) { Assets->TouchLandblockMeshResidency(Word); }
	}
	const uint64 TerrainMeshGeneration = Assets->GetContextualMeshGeneration();
	for (auto It = State().TerrainActors.CreateIterator(); It; ++It)
	{
		if (!Tick.DesiredTerrain.Contains(It.Key()) || !TakesNewTerrainMesh(It.Key(), TerrainMeshGeneration))
		{
			continue;
		}
		bool bPending = false;
		Assets->ResolveLandblockMesh(It.Key(), &bPending);
		if (bPending) { continue; }
		const uint64 StreamGeneration = State().TerrainStreamGenerations.FindRef(It.Key());
		if (!PublishWaterLifecycle(
				EAcWaterLandblockLifecycleV1::Unrealizing, It.Key(), StreamGeneration))
		{
			UE_LOG(LogAcWorldStream, Warning,
				TEXT("Water Unrealizing acknowledgement failed for 0x%08X; emergency owner revoke"),
				It.Key());
			RemoveWaterOwnershipResources(It.Key());
		}
		RemoveVolcanicThermalLightCandidates(It.Key());
		if (AActor* Actor = It.Value().Get()) { Actor->Destroy(); }
		State().TerrainContextualMeshGenerations.Remove(It.Key());
		State().TerrainStreamGenerations.Remove(It.Key());
		RemoveWaterOwnershipResources(It.Key());
		RemoveResidencyEntry(It);
	}
	Tick.EndStage(EStg::TerrainPrepare);
	PrefetchMissingTerrainControl(Tick);
	if (Tick.bHavePlayerLandblock)
	{
		FAcDryGround::UpdateWindow(*this, Tick.PlayerLandblock);
	}
	const auto TerrainSnap = Tick.ProfBegin(State().TerrainActors.Num());
	// Player destination first, then the rest of the window under the current movement/portal budget.
	{
		const double TerrainDeadline = Tick.SpawnBudget->BeginLayer(PROF_TERRAIN, FPlatformTime::Seconds());
		int32 Made = 0;
		auto TrySpawnTerrain = [&](uint32 Word)
		{
			if (State().DepartingLandblocks.Contains(Word)) { RetireWaitingDepartures(); }
			bool bDefinitiveAssetFailure = false;
			if (AActor* Terrain = SpawnTerrain(Word, &bDefinitiveAssetFailure, Tick.bHavePlayerLandblock ? static_cast<int32>(Tick.PlayerLandblock) : -1))
			{
				State().UnresolvableTerrain.Remove(Word);
				AddTerrainActorEntry(Word, Terrain);
				// Props that streamed in before their ground measure again now that it is there (#4426).
				if (const UPrimitiveComponent* Ground = Cast<UPrimitiveComponent>(Terrain->GetRootComponent()))
				{
					UAcRestingPropSettleComponent::NotifySurfaceChanged(*Ground);
				}
				State().TerrainContextualMeshGenerations.Add(Word, TerrainMeshGeneration);
				const uint64 StreamGeneration = AllocateTerrainStreamGeneration();
				State().TerrainStreamGenerations.Add(Word, StreamGeneration);
				PublishWaterLifecycle(
					EAcWaterLandblockLifecycleV1::ClassicReady, Word, StreamGeneration);
			}
			else if (bDefinitiveAssetFailure && !State().UnresolvableTerrain.Contains(Word))
			{
				State().UnresolvableTerrain.Add(Word);
				UE_LOG(LogAcWorldStream, Warning,
					TEXT("terrain mesh definitively unavailable for 0x%04X; omit from bulk ACK but keep retrying"),
					Word);
			}
		};
		if (Tick.bHavePlayerLandblock && Tick.DesiredTerrain.Contains(Tick.PlayerLandblock) &&
			!State().TerrainActors.Contains(Tick.PlayerLandblock) &&
			Tick.SpawnBudget->CanAdvance(PROF_TERRAIN, TerrainDeadline, Made, FPlatformTime::Seconds()))
		{
			TrySpawnTerrain(Tick.PlayerLandblock);
			++Made;
			Tick.SpawnBudget->RecordAdvance(PROF_TERRAIN);
		}
		for (const uint32 Word : Tick.DesiredTerrain)
		{
			if (Word == Tick.PlayerLandblock || State().TerrainActors.Contains(Word)) { continue; }
			// Behind a picture at rest the frame does not wait for a worker (#9552).
			// Nor for the picture of ground a server update changed; the far terrain draws that ground until then.
			if ((FAcAheadAllowance::IsOn() || UsesDatOutdoorTerrain(Word)) && !IsTerrainControlReady(Word)) { continue; }
			if (Made > 0 && !FAcAheadAllowance::HasRoomForStep()) { break; }
			if (!Tick.SpawnBudget->CanAdvance(PROF_TERRAIN, TerrainDeadline, Made, FPlatformTime::Seconds())) { break; }
			TrySpawnTerrain(Word);
			++Made;
			Tick.SpawnBudget->RecordAdvance(PROF_TERRAIN);
		}
	}
	Tick.SpawnBudget->EndLayer(PROF_TERRAIN, FPlatformTime::Seconds());
	Tick.ProfEnd(PROF_TERRAIN, TerrainSnap, State().TerrainActors.Num());
	Tick.EndStage(EStg::TerrainSpawn);
	const double TerrainRetireStart = Tick.bProfile ? FPlatformTime::Seconds() : 0.0;
	for (auto It = State().TerrainActors.CreateIterator(); It; ++It)
	{
		if (!Tick.DesiredTerrain.Contains(It.Key()))
		{
			const uint64 StreamGeneration = State().TerrainStreamGenerations.FindRef(It.Key());
			if (!PublishWaterLifecycle(
					EAcWaterLandblockLifecycleV1::Unrealizing, It.Key(), StreamGeneration))
			{
				UE_LOG(LogAcWorldStream, Warning,
					TEXT("Water Unrealizing acknowledgement failed for 0x%08X; emergency owner revoke"),
					It.Key());
				RemoveWaterOwnershipResources(It.Key());
			}
			RemoveVolcanicThermalLightCandidates(It.Key());
			if (AActor* Actor = It.Value().Get())
			{
				if (FindRenderTerrain(It.Key()))
				{
					State().QueuedTerrainDistanceFieldBytes += GetTerrainDistanceFieldBulkBytes(*Actor);
				}
				RetireDepartedActor(*Actor, It.Key());
			}
			State().TerrainContextualMeshGenerations.Remove(It.Key());
			State().TerrainStreamGenerations.Remove(It.Key());
			RemoveWaterOwnershipResources(It.Key());
			RemoveResidencyEntry(It);
		}
	}
	for (auto It = State().UnresolvableTerrain.CreateIterator(); It; ++It)
	{
		if (!Tick.DesiredTerrain.Contains(*It)) { It.RemoveCurrent(); }
	}
	PrunePendingTerrainBuilds(&Tick.DesiredTerrain);
	if (Tick.bHavePlayerLandblock && State().TerrainMeshRepWaiting.IsValid())
	{
		State().TerrainMeshRepWaiting->Update(Tick.PlayerLandblock,
			[this](uint32 Word) { return State().TerrainActors.Contains(Word); });
	}
	RefreshVolcanicThermalLights(
		Tick.Presentation->PlayerUeLocation, Tick.Presentation->bHavePlayerPose && !Tick.bIndoors);
	const double TerrainPruneStart = Tick.bProfile ? FPlatformTime::Seconds() : 0.0;
	PruneSurfaceWeatherCaches(Tick.DesiredTerrain);
	if (Tick.bProfile)
	{
		const double RetireMs = (TerrainPruneStart - TerrainRetireStart) * 1000.0;
		const double PruneMs = (FPlatformTime::Seconds() - TerrainPruneStart) * 1000.0;
		if (RetireMs + PruneMs >= 1.0)
		{
			UE_LOG(LogAcWorldStream, Log, TEXT("[stream-cleanup] terrain retire %.2fms | weather prune %.2fms"),
				RetireMs, PruneMs);
		}
	}
	Tick.EndStage(EStg::TerrainCleanup);
}

// Mirror static scene objects (buildings + props) using the SAME in-range landblock set as terrain: a
// landblock is desired if it's in range AND has placements. Spawn its objects once on entry; destroy
// them on exit. (Most in-range blocks have none -- only 'object' landblocks appear in the map.)
void UAcWorldStreamer::TickSceneSystem(FAcWorldStreamerTickState& Tick)
{
	using EStg = FAcWorldStreamerTickState;
	CollectLandblockWindow(Tick.bIndoors, Tick.bHavePlayerLandblock, Tick.PlayerLandblock, Tick.Presentation->SeenLandblocks,
		[&](uint32 Word) { return AcGroundWindow::WantsLandblock(Word) && BlockHasSceneObjects(Word); }, Tick.DesiredScene);
	// The residency keep-alive for the whole window runs once at the end of the tick (or is
	// retained when the window repeats); spawn-time resolves touch their own keys as they go.
	const uint64 SceneMeshGeneration = Assets->GetSetupMeshGeneration();
	for (auto It = State().SceneActors.CreateIterator(); It; ++It)
	{
		if (!Tick.DesiredScene.Contains(It.Key()) || !ShouldRefreshStreamedSetupBlock(
			State().SceneSetupMeshGenerations.FindRef(It.Key()), SceneMeshGeneration))
		{
			continue;
		}
		const TArray<FAcScenePlacement>* Placements = ResolveScenePlacements(It.Key());
		if (Placements && !PlacementMeshesReady(It.Key(), *Placements))
		{
			continue;
		}
		for (TWeakObjectPtr<AActor>& Weak : It.Value())
		{
			if (AActor* Actor = Weak.Get()) { Actor->Destroy(); }
		}
		RemoveStaticSnowBindings(It.Key(), EAcStaticSnowSpatialKindV1::StaticComponent);
		State().SceneSetupMeshGenerations.Remove(It.Key());
		RemoveResidencyEntry(It);
	}
	Tick.EndStage(EStg::ScenePrepare);
	const auto SceneSnap = Tick.ProfBegin(State().SceneActors.Num()); // Spawns = blocks realized (not actors)
	{
		const double SceneDeadline = Tick.SpawnBudget->BeginLayer(PROF_SCENE, FPlatformTime::Seconds());
		int32 Made = 0;
		if (Tick.bHavePlayerLandblock && Tick.DesiredScene.Contains(Tick.PlayerLandblock) &&
			!State().SceneActors.Contains(Tick.PlayerLandblock) &&
			Tick.SpawnBudget->CanAdvance(PROF_SCENE, SceneDeadline, Made, FPlatformTime::Seconds()))
		{
			if (State().DepartingLandblocks.Contains(Tick.PlayerLandblock)) { RetireWaitingDepartures(); }
			AdvanceSceneObjects(Tick.PlayerLandblock, SceneDeadline);
			++Made;
			Tick.SpawnBudget->RecordAdvance(PROF_SCENE);
		}
		for (const uint32 Word : Tick.DesiredScene)
		{
			if (Word == Tick.PlayerLandblock || State().SceneActors.Contains(Word)) { continue; }
			if (!Tick.SpawnBudget->CanAdvance(PROF_SCENE, SceneDeadline, Made, FPlatformTime::Seconds())) { break; }
			if (State().DepartingLandblocks.Contains(Word)) { RetireWaitingDepartures(); }
			AdvanceSceneObjects(Word, SceneDeadline);
			++Made;
			Tick.SpawnBudget->RecordAdvance(PROF_SCENE);
		}
	}
	Tick.SpawnBudget->EndLayer(PROF_SCENE, FPlatformTime::Seconds());
	Tick.ProfEnd(PROF_SCENE, SceneSnap, State().SceneActors.Num());
	Tick.EndStage(EStg::SceneSpawn);
	TSet<uint32> RetiredSceneBlocks;
	for (auto It = State().SceneActors.CreateIterator(); It; ++It)
	{
		if (!Tick.DesiredScene.Contains(It.Key()))
		{
			for (TWeakObjectPtr<AActor>& Weak : It.Value())
			{
				if (AActor* Actor = Weak.Get()) { RetireDepartedActor(*Actor, It.Key()); }
			}
			if (State().SceneObjectsBin.IsBacked())
			{
				State().LandblockScenePlacements.Remove(It.Key()); // bin mode: the map is an in-window cache
			}
			RetiredSceneBlocks.Add(It.Key());
			State().SceneSetupMeshGenerations.Remove(It.Key());
			RemoveResidencyEntry(It);
		}
	}
	// One map sweep for the outgoing window, not one full binding scan per outgoing block.
	RemoveStaticSnowBindings(RetiredSceneBlocks, EAcStaticSnowSpatialKindV1::StaticComponent);
	TArray<uint32> PendingSceneCancels;
	for (const TPair<uint32, FAcPendingSceneBuild>& Pair : State().PendingSceneBuilds)
	{
		if (!Tick.DesiredScene.Contains(Pair.Key) ||
			Pair.Value.SetupMeshGeneration != SceneMeshGeneration)
		{
			PendingSceneCancels.Add(Pair.Key);
		}
	}
	for (const uint32 Word : PendingSceneCancels)
	{
		CancelPendingSceneObjects(Word);
		if (State().SceneObjectsBin.IsBacked() && !Tick.DesiredScene.Contains(Word))
		{
			State().LandblockScenePlacements.Remove(Word);
		}
	}
	Tick.EndStage(EStg::SceneCleanup);
}

// Mirror procedural scenery (trees/clutter), same in-range gating but its own (denser) landblock set
// and one HISM-holding actor per block.
void UAcWorldStreamer::TickScenerySystem(FAcWorldStreamerTickState& Tick)
{
	using EStg = FAcWorldStreamerTickState;
	CollectLandblockWindow(Tick.bIndoors, Tick.bHavePlayerLandblock, Tick.PlayerLandblock, Tick.Presentation->SeenLandblocks,
		[&](uint32 Word) { return AcGroundWindow::WantsLandblock(Word) && BlockHasScenery(Word); }, Tick.DesiredScenery);
	Tick.OrderedDesiredScenery = Tick.DesiredScenery.Array();
	Tick.OrderedDesiredScenery.Sort([bHavePlayerLandblock = Tick.bHavePlayerLandblock, PlayerLandblock = Tick.PlayerLandblock](uint32 A, uint32 B)
	{
		if (!bHavePlayerLandblock) { return A < B; }
		const int32 DistanceA = LandblockChebyshevDistance(PlayerLandblock, A);
		const int32 DistanceB = LandblockChebyshevDistance(PlayerLandblock, B);
		return DistanceA == DistanceB ? A < B : DistanceA < DistanceB;
	});
	// Keep the release requirement continuously enforced even after the priority latch opens the
	// outer ring; a live mesh-generation refresh must be able to make readiness false again.
	if (Tick.bPortalBulk && Tick.bHavePlayerLandblock)
	{
		for (const uint32 Word : Tick.OrderedDesiredScenery)
		{
			if (IsSceneryRequiredForPortalRelease(Tick.PlayerLandblock, Word))
			{
				Tick.PortalRequiredScenery.Add(Word);
			}
		}
	}
	const uint64 SceneryMeshGeneration = Assets->GetSetupMeshGeneration();
	for (auto It = State().SceneryActors.CreateIterator(); It; ++It)
	{
		if (!Tick.DesiredScenery.Contains(It.Key()) || (!ShouldRefreshStreamedSetupBlock(
			State().ScenerySetupMeshGenerations.FindRef(It.Key()), SceneryMeshGeneration) && !HasOldClearing(It.Key())))
		{
			continue;
		}
		const TArray<FAcScenePlacement>* Placements = ResolveScenery(It.Key());
		if (Placements && !PlacementMeshesReady(It.Key(), *Placements))
		{
			continue;
		}
		RemoveStaticSnowBindings(It.Key(), EAcStaticSnowSpatialKindV1::HismGroup);
		if (AActor* Actor = It.Value().Get()) { Actor->Destroy(); }
		State().ScenerySetupMeshGenerations.Remove(It.Key());
		RemoveResidencyEntry(It);
	}
	// Scenery yields between model batches, just as scene objects yield between actors. A whole
	// landblock was an oversized indivisible item, overshooting even a sub-millisecond budget.
	Tick.EndStage(EStg::SceneryPrepare);
	const auto ScenerySnap = Tick.ProfBegin(State().SceneryActors.Num());
	{
		const double SceneryDeadline = Tick.SpawnBudget->BeginLayer(PROF_SCENERY, FPlatformTime::Seconds());
		int32 Made = 0;
		if (!Tick.bIndoors && Tick.bHavePlayerLandblock && Tick.DesiredScenery.Contains(Tick.PlayerLandblock)
			&& !State().SceneryActors.Contains(Tick.PlayerLandblock) &&
			Tick.SpawnBudget->CanAdvance(PROF_SCENERY, SceneryDeadline, Made, FPlatformTime::Seconds()))
		{
			AdvanceScenery(Tick.PlayerLandblock, SceneryDeadline);
			++Made;
			Tick.SpawnBudget->RecordAdvance(PROF_SCENERY);
		}
		for (const uint32 Word : Tick.OrderedDesiredScenery)
		{
			if (Word == Tick.PlayerLandblock || State().SceneryActors.Contains(Word)) { continue; }
			if (Tick.bPrioritizePortalRelease && !Tick.PortalRequiredScenery.Contains(Word)) { continue; }
			if (!Tick.SpawnBudget->CanAdvance(PROF_SCENERY, SceneryDeadline, Made, FPlatformTime::Seconds())) { break; }
			AdvanceScenery(Word, SceneryDeadline);
			++Made;
			Tick.SpawnBudget->RecordAdvance(PROF_SCENERY);
		}
	}
	Tick.SpawnBudget->EndLayer(PROF_SCENERY, FPlatformTime::Seconds());
	Tick.ProfEnd(PROF_SCENERY, ScenerySnap, State().SceneryActors.Num());
	Tick.EndStage(EStg::ScenerySpawn);
	// Distant outdoor blocks cannot affect the player's camera during the short
	// retirement tail. Entering an interior must still remove nearby exterior
	// scenery immediately, even though its desired set is empty.
	State().bSceneryRetirementComplete = !State().bTickStartingCoveringHold && RetireSceneryOutside(Tick.DesiredScenery,
		Tick.bIndoors && Tick.bHavePlayerLandblock ? Tick.PlayerLandblock : 0);
	TArray<uint32> PendingSceneryCancels;
	for (const TPair<uint32, FAcPendingSceneryBuild>& Pair : State().PendingSceneryBuilds)
	{
		if (!Tick.DesiredScenery.Contains(Pair.Key) || Pair.Value.SetupMeshGeneration != SceneryMeshGeneration ||
			HasOldClearing(Pair.Key))
		{
			PendingSceneryCancels.Add(Pair.Key);
		}
	}
	for (const uint32 Word : PendingSceneryCancels)
	{
		CancelPendingScenery(Word);
		if (State().SceneryBin.IsBacked() && !Tick.DesiredScenery.Contains(Word)) { State().LandblockScenery.Remove(Word); }
	}
	Tick.EndStage(EStg::SceneryCleanup);
}

void UAcWorldStreamer::RetireActor(AActor& Actor)
{
	RetireStreamedActor(&Actor, State().RetiredActors);
	// Destruction is time-sliced across ticks; a pin held until then could refuse a rig the
	// next block needs and leave it static (#3816).
	if (CharacterPresentation)
	{
		CharacterPresentation->ReleaseRetiredActorBindings(Actor);
	}
}

bool UAcWorldStreamer::RetireSceneryOutside(const TSet<uint32>& Desired, uint32 ImmediatePlayerLandblock)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(AcSceneryRetirement);
	// Origin preparation and ordinary streaming share this one slice per frame.
	// Keep unprocessed blocks owned and registered so a rapid return can retain
	// them. Every processed actor loses its render and collision state atomically.
	if (State().SceneryRetirementFrame != GFrameCounter)
	{
		State().SceneryRetirementFrame = GFrameCounter;
		State().SceneryRetirementDeadline = FPlatformTime::Seconds() + AcHoldPacing::ScaleSeconds(0.002, State().HoldBudgetScale);
		State().bSceneryRetirementAdvanced = false;
	}
	bool bComplete = true;
	TSet<uint32> RetiredSceneryBlocks;
	for (auto It = State().SceneryActors.CreateIterator(); It; ++It)
	{
		if (Desired.Contains(It.Key())) { continue; }
		const bool bImmediate = ImmediatePlayerLandblock != 0 &&
			LandblockChebyshevDistance(ImmediatePlayerLandblock, It.Key()) <= AcGroundWindow::GetRadius();
		if (!bImmediate && State().bSceneryRetirementAdvanced &&
			FPlatformTime::Seconds() >= State().SceneryRetirementDeadline)
		{
			bComplete = false;
			continue; // a later nearby block may still need immediate indoor removal
		}
		RetiredSceneryBlocks.Add(It.Key());
		if (AActor* Actor = It.Value().Get()) { RetireActor(*Actor); }
		State().bSceneryRetirementAdvanced = true;
		if (State().SceneryBin.IsBacked()) { State().LandblockScenery.Remove(It.Key()); }
		State().ScenerySetupMeshGenerations.Remove(It.Key());
		RemoveResidencyEntry(It);
	}
	RemoveStaticSnowBindings(RetiredSceneryBlocks, EAcStaticSnowSpatialKindV1::HismGroup);
	return bComplete;
}

void UAcWorldStreamer::RebuildEnvCells()
{
	// Nothing is desired and there is no player landblock, so every cell retires now, nearby or not.
	RetireEnvCellsOutside({}, 0, 0.0);
}

bool UAcWorldStreamer::RetireEnvCellsOutside(const TSet<uint32>& Desired,
	uint32 PlayerLandblock, double DeadlineSeconds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(AcEnvCellRetirement);
	int32 RetiredCells = 0;
	bool bComplete = true;
	for (auto It = State().EnvCellActors.CreateIterator(); It; ++It)
	{
		if (Desired.Contains(It.Key())) { continue; }
		// Nearby cells leaving the PVS must disappear this frame (for example,
		// basement rooms on building exit). Only distant departure geometry may wait.
		const bool bImmediate = PlayerLandblock == 0 ||
			LandblockChebyshevDistance(PlayerLandblock, It.Key() >> 16) <= AcGroundWindow::GetRadius();
		if (!bImmediate && AcWorldStreamerPrivate::ShouldYieldIncrementalBuild(
			DeadlineSeconds, FPlatformTime::Seconds(), RetiredCells))
		{
			bComplete = false;
			continue; // still visit nearby cells after an expired distant slice
		}
		// A cell is indivisible: never leave a partly retired cell keyed as realized.
		// Untouched cells retain their actors and generations for a rapid return.
		for (const TWeakObjectPtr<AActor>& Weak : It.Value())
		{
			State().ShellSpawnTransforms.Remove(Weak); // remove dead weak keys too
			if (AActor* Actor = Weak.Get()) { RetireActor(*Actor); }
		}
		State().EnvCellSetupMeshGenerations.Remove(It.Key());
		State().EnvCellContextualMeshGenerations.Remove(It.Key());
		State().EnvCellContainedStatics.Remove(It.Key());
		It.RemoveCurrent();
		++RetiredCells;
	}
	return bComplete;
}

// Mirror dungeon/interior EnvCells (ADR 0003 P3). Two sources feed the desired set:
//   (a) Surface-building interiors visible from the overworld: while the overworld is up (outdoors
//       OR standing in a surface building), stream every in-range landblock's SeenOutside cells --
//       the rooms with exterior windows/doors -- so a window/doorway shows the interior from outside.
//       NOT their PVS: expanding it drags in the building's interior-only cells (back rooms, and
//       basements/stairwells that sit BELOW the terrain), which would then render from the overworld
//       with the landscape plane slicing through them. AC only reveals a building's interior from
//       outside through its window/door portals (the SeenOutside cells); everything deeper appears
//       once you are inside (path b). Gated on the ACEC has-buildings flag so dungeon-only blocks
//       flown over are never parsed.
//   (b) The interior the player currently occupies (enclosed dungeon OR surface building): the
//       current cell + its precomputed VisibleCells PVS. This is what populates a true dungeon and,
//       for a surface building, the deeper rooms + basement once the player steps inside.
// The union bounds the whole thing to the streaming window; the blocks it touches drive eviction.
void UAcWorldStreamer::TickEnvCellSystem(FAcWorldStreamerTickState& Tick)
{
	using EStg = FAcWorldStreamerTickState;
	TSet<uint32> KeepEnvCellBlocks; // landblock words whose cells must stay resident this tick
	const bool bTrackPortalRelease = Tick.bPortalBulk && Tick.bHavePlayerLandblock;
	auto AddDesiredCell = [&](uint32 FullId, bool bRequiredForPortalRelease)
	{
		Tick.DesiredEnvCells.Add(FullId);
		if (bTrackPortalRelease && bRequiredForPortalRelease)
		{
			Tick.PortalRequiredEnvCells.Add(FullId);
		}
	};
	auto AddCellAndPvs = [&](uint32 Word, uint16 CellIdx)
	{
		const uint32 FullId = (Word << 16) | CellIdx;
		AddDesiredCell(FullId, true);
		if (const FAcEnvCell* C = FindOrLoadNativeRoomCell(FullId))
		{
			for (const int32 VisIdx : C->Visible)
			{
				AddDesiredCell((Word << 16) | (static_cast<uint32>(VisIdx) & 0xFFFF), true);
			}
		}
	};
	// (a) Surface interiors in range, when the overworld is present (same window as terrain).
	if (!Tick.bIndoors && Tick.bHavePlayerLandblock)
	{
		AcGroundWindow::ForEachLandblock(Tick.PlayerLandblock, [&](uint32 Word, int32 Distance)
		{
			if (!AcGroundWindow::WantsLandblock(Word) || !BlockHasBuildingCells(Word))
			{
				return; // no surface cells here (O(1) table flag) -- never parse dungeon-only blocks
			}
			EnsureEnvCellBlockLoaded(Word); // bin mode: parse this block's cells so we can enumerate them
			KeepEnvCellBlocks.Add(Word); // parsed + in range -> hold resident (no re-parse next tick)
			for (const uint16 CellIdx : FindRoomsSeenFromOutside(Word))
			{
				if (AcGroundWindow::IsScene())
				{
					const FAcEnvCell* Room = State().EnvCellsByCell.Find((Word << 16) | CellIdx);
					if (Room && !AcGroundWindow::WantsRoom(Word, FVector2D(Room->AcPos))) { continue; }
				}
				// The SeenOutside room only -- no PVS (see above).
				AddDesiredCell((Word << 16) | CellIdx, Distance <= PortalEnvCellReadyRadius);
			}
		});
	}
	// (b) The cell the player is standing in (enclosed dungeon or surface building) + its PVS.
	if (Tick.bInEnvCell && Tick.bHavePlayerLandblock)
	{
		EnsureEnvCellBlockLoaded(Tick.PlayerLandblock);
		KeepEnvCellBlocks.Add(Tick.PlayerLandblock);
		AddCellAndPvs(Tick.PlayerLandblock, static_cast<uint16>(Tick.PlayerCellId & 0xFFFF));
		State().EnvCellRoomOverlap.Prune((Tick.PlayerLandblock << 16) | (Tick.PlayerCellId & 0xFFFF), State().EnvCellsByCell.Find((Tick.PlayerLandblock << 16) | (Tick.PlayerCellId & 0xFFFF)), Tick.DesiredEnvCells, Tick.PortalRequiredEnvCells);
	}
	// (c) Diagnostic probe cells (ac.DungeonCoverage), wherever they stand; never part of a portal release.
	for (const uint32 FullId : State().ProbeEnvCells)
	{
		EnsureEnvCellBlockLoaded(FullId >> 16);
		KeepEnvCellBlocks.Add(FullId >> 16);
		AddDesiredCell(FullId, false);
	}
	// (d) Held landblocks (ac.Cine.HoldCells): every cell, so a free camera can leave the player's PVS.
	if (!State().HeldEnvCellBlocks.IsEmpty())
	{
		for (const uint32 Word : State().HeldEnvCellBlocks)
		{
			EnsureEnvCellBlockLoaded(Word);
			KeepEnvCellBlocks.Add(Word);
		}
		for (const TPair<uint32, FAcEnvCell>& Pair : State().EnvCellsByCell)
		{
			if (State().HeldEnvCellBlocks.Contains(Pair.Key >> 16))
			{
				AddDesiredCell(Pair.Key, false);
			}
		}
	}
	bool bNeedsStorySurvey = false;
	for (uint32 FullId : Tick.DesiredEnvCells)
	{
		// The shape keep-alive is per cell and cheap; the statics keep-alive joins the window pass.
		if (const FAcEnvCell* Cell = State().EnvCellsByCell.Find(FullId))
		{
			Assets->TouchEnvCellMeshResidency(Cell->ShapeKey);
			bNeedsStorySurvey |= UAcTombRoomKit::MayHaveStoryFit(*Cell);
		}
	}
	// The fitted room pieces use frames and portal patterns from the surveyed
	// block. Keep its metadata resident without spawning its cells or actors.
	if (bNeedsStorySurvey)
	{
		EnsureEnvCellBlockLoaded(UAcTombRoomKit::SurveyLandblock);
		KeepEnvCellBlocks.Add(UAcTombRoomKit::SurveyLandblock);
	}
	const uint64 EnvCellMeshGeneration = Assets->GetSetupMeshGeneration();
	const uint64 EnvCellContextualGeneration = Assets->GetContextualMeshGeneration();
	for (auto It = State().EnvCellActors.CreateIterator(); It; ++It)
	{
		if (!Tick.DesiredEnvCells.Contains(It.Key()) ||
			(!ShouldRefreshStreamedSetupBlock(
				State().EnvCellSetupMeshGenerations.FindRef(It.Key()), EnvCellMeshGeneration) &&
			 !ShouldRefreshStreamedSetupBlock(
				State().EnvCellContextualMeshGenerations.FindRef(It.Key()), EnvCellContextualGeneration)))
		{
			continue;
		}
		const FAcEnvCell* Cell = State().EnvCellsByCell.Find(It.Key());
		if (Cell && !EnvCellMeshesReady(It.Key(), *Cell))
		{
			continue;
		}
		for (TWeakObjectPtr<AActor>& Weak : It.Value())
		{
			// Remove by the weak key BEFORE testing it: an already-destroyed shell would otherwise
			// leave its dead key in the depth-nudge map until the next cvar sweep.
			State().ShellSpawnTransforms.Remove(Weak);
			if (AActor* Actor = Weak.Get()) { Actor->Destroy(); }
		}
		State().EnvCellSetupMeshGenerations.Remove(It.Key());
		State().EnvCellContextualMeshGenerations.Remove(It.Key());
		State().EnvCellContainedStatics.Remove(It.Key());
		It.RemoveCurrent();
	}
	Tick.EndStage(EStg::EnvPrepare);
	const auto EnvCellSnap = Tick.ProfBegin(State().EnvCellActors.Num()); // Spawns = cells realized
	{
		const auto CanStartCell = [this](uint32 Id)
		{
			return !State().EnvCellActors.Contains(Id) && (!State().WorldDatOverlayGeneration || State().EnvCellsByCell.Contains(Id) ||
				AcCore::GetWorldDatRequest(Id) != AcCore::EWorldDatRequest::Pending);
		};
		const double EnvCellDeadline = Tick.SpawnBudget->BeginLayer(PROF_ENVCELL, FPlatformTime::Seconds());
		int32 Made = 0;
		const uint32 PlayerCellFull = Tick.bInEnvCell && Tick.bHavePlayerLandblock
			? (Tick.PlayerLandblock << 16) | (Tick.PlayerCellId & 0xFFFF)
			: 0;
		if (PlayerCellFull != 0 && Tick.DesiredEnvCells.Contains(PlayerCellFull) &&
			CanStartCell(PlayerCellFull) &&
			Tick.SpawnBudget->CanAdvance(PROF_ENVCELL, EnvCellDeadline, Made, FPlatformTime::Seconds()))
		{
			AdvanceEnvCell(PlayerCellFull, EnvCellDeadline);
			++Made;
			Tick.SpawnBudget->RecordAdvance(PROF_ENVCELL);
		}
		// Until the near release set completes, the hold spends its slice and its mesh requests only on
		// the cells release waits for; the rest of the window follows once it completes.
		const TSet<uint32>& EnvCellsToAdvance = Tick.bPrioritizePortalRelease && bTrackPortalRelease
			? Tick.PortalRequiredEnvCells : Tick.DesiredEnvCells;
		for (const uint32 FullId : EnvCellsToAdvance)
		{
			if (FullId == PlayerCellFull || !CanStartCell(FullId)) { continue; }
			if (!Tick.SpawnBudget->CanAdvance(PROF_ENVCELL, EnvCellDeadline, Made, FPlatformTime::Seconds())) { break; }
			AdvanceEnvCell(FullId, EnvCellDeadline);
			++Made;
			Tick.SpawnBudget->RecordAdvance(PROF_ENVCELL);
		}
		MatchJoinedRoomGlow();
	}
	Tick.SpawnBudget->EndLayer(PROF_ENVCELL, FPlatformTime::Seconds());
	Tick.ProfEnd(PROF_ENVCELL, EnvCellSnap, State().EnvCellActors.Num());
	if (AcWorldStreamerPrivate::StreamProfileEnabled())
	{
		LogEnvCellBuildProfile(Tick.DesiredEnvCells.Num());
	}
	Tick.EndStage(EStg::EnvSpawn);
	State().NextTravelSpawnSystem = Tick.SpawnBudget->GetNextSystem();
	if (Tick.bPrioritizePortalRelease) { State().PortalLayerUse = Tick.SpawnBudget->GetUse(); }
	State().bEnvCellRetirementComplete = RetireEnvCellsOutside(Tick.DesiredEnvCells,
		Tick.bHavePlayerLandblock ? Tick.PlayerLandblock : 0, State().DepartingFrame == GFrameCounter
			? 1.0 // long past: one distant cell only
			: FPlatformTime::Seconds() + AcHoldPacing::ScaleSeconds(0.002, State().HoldBudgetScale));
	TArray<uint32> PendingEnvCellCancels;
	for (const TPair<uint32, FAcPendingEnvCellBuild>& Pair : State().PendingEnvCellBuilds)
	{
		if (!Tick.DesiredEnvCells.Contains(Pair.Key) ||
			Pair.Value.SetupMeshGeneration != EnvCellMeshGeneration ||
			Pair.Value.ContextualMeshGeneration != EnvCellContextualGeneration)
		{
			PendingEnvCellCancels.Add(Pair.Key);
		}
	}
	for (const uint32 FullId : PendingEnvCellCancels)
	{
		CancelPendingEnvCell(FullId);
	}
	if (DungeonDressing)
	{
		// Generated courses that rode a retired or canceled cell move on; dungeons left behind are released (#8590).
		DungeonDressing->Maintain(Tick.DesiredEnvCells);
	}
	// Evict cell DATA (not actors) for blocks that left the streaming window, keeping EnvCellsByCell
	// bounded to the blocks streamed this tick. Bin mode only -- JSON mode holds the whole region
	// resident and its BuildingCellsByBlock index is built once at load.
	if (State().EnvCellsBin.IsBacked())
	{
		for (auto It = State().LoadedEnvCellBlocks.CreateIterator(); It; ++It)
		{
			const uint32 Word = *It;
			if (KeepEnvCellBlocks.Contains(Word))
			{
				continue;
			}
			for (auto C = State().EnvCellsByCell.CreateIterator(); C; ++C)
			{
				if ((C.Key() >> 16) == Word)
				{
					State().DatRooms.Remove(C.Key());
					C.RemoveCurrent();
				}
			}
			for (auto C = State().OverriddenEnvCells.CreateIterator(); C; ++C)
			{
				if ((C.Key() >> 16) == Word) { C.RemoveCurrent(); }
			}
			State().BuildingCellsByBlock.Remove(Word);
			State().RoomsSeenFromOutside.Remove(Word);
			if (DungeonDressing) { DungeonDressing->ForgetPreparedBlock(Word); }
			It.RemoveCurrent();
		}
	}
	Tick.EndStage(EStg::EnvCleanup);
}

// Log cumulative per-system stream cost (wall time, of-which LoadObject, count) since the last reset.
// Driven by ac.stream.DumpStats; the split answers whether the PIE cold-entry stall is blocking asset
// loads vs geometry/collision build, and which spawn system dominates (ADR 0012 "no measured stream time").
void UAcWorldStreamer::DumpStreamProfile(bool bReset)
{
	static const TCHAR* Names[PROF_COUNT] = { TEXT("terrain"), TEXT("scene"), TEXT("scenery"), TEXT("envcell") };
	double TotSpawn = 0.0, TotLoad = 0.0; int32 TotN = 0, TotLoads = 0;
	// NOTE: streamer systems only. The object-mirror (often the single biggest LoadObject
	// contributor -- creature skeletal meshes + anims) is a separate domain and is logged per-tick
	// ([stream-prof] mirror ...), NOT summed into this TOTAL. Read both to size a whole-frame stall.
	UE_LOG(LogAcWorldStream, Log, TEXT("[stream-prof] cumulative stream cost (streamer systems only; object-mirror logged per-tick):"));
	for (int32 i = 0; i < PROF_COUNT; ++i)
	{
		const FAcStreamProf& P = State().Prof[i];
		const double Build = FMath::Max(0.0, P.SpawnSeconds - P.LoadSeconds);
		UE_LOG(LogAcWorldStream, Log,
			TEXT("  %-8s %5d realized  spawn %8.1fms = load %8.1fms (%d) + build %8.1fms"),
			Names[i], P.Spawns, P.SpawnSeconds * 1000.0, P.LoadSeconds * 1000.0, P.Loads, Build * 1000.0);
		TotSpawn += P.SpawnSeconds; TotLoad += P.LoadSeconds; TotN += P.Spawns; TotLoads += P.Loads;
	}
	UE_LOG(LogAcWorldStream, Log,
		TEXT("  TOTAL    %5d realized  spawn %8.1fms = load %8.1fms (%d) + build %8.1fms%s"),
		TotN, TotSpawn * 1000.0, TotLoad * 1000.0, TotLoads, (TotSpawn - TotLoad) * 1000.0,
		bReset ? TEXT("  [reset]") : TEXT(""));
	if (bReset)
	{
		for (int32 i = 0; i < PROF_COUNT; ++i) { State().Prof[i] = FAcStreamProf{}; }
	}
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcWorldStreamerSteadyStateTest,
	"Mattekar.Streaming.WorldStreamer.SteadyStateSettlement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldStreamerSteadyStateTest::RunTest(const FString&)
{
	// The settlement rules the streamer's steady-state skip rests on: every desired key realized,
	// every realized block at the current generation, and a key that matches only itself.
	TSet<uint32> Desired = { 0xA9B4u, 0xA9B5u };
	TMap<uint32, TWeakObjectPtr<AActor>> Realized;
	Realized.Add(0xA9B4u);
	TestFalse(TEXT("a desired block without an actor is not settled"), ContainsEveryDesiredKey(Desired, Realized));
	Realized.Add(0xA9B5u);
	TestTrue(TEXT("every desired block realized"), ContainsEveryDesiredKey(Desired, Realized));
	Realized.Add(0xA9B6u);
	TestTrue(TEXT("an extra realized block does not unsettle (the retire pass owns it)"),
		ContainsEveryDesiredKey(Desired, Realized));
	TMap<uint32, uint64> Applied;
	TestTrue(TEXT("no realized blocks means no refresh due"), AreStreamedGenerationsCurrent(Applied, 7));
	Applied.Add(0xA9B4u, 7);
	Applied.Add(0xA9B5u, 7);
	TestTrue(TEXT("blocks at the current generation"), AreStreamedGenerationsCurrent(Applied, 7));
	Applied[0xA9B5u] = 6;
	TestFalse(TEXT("one stale block leaves a refresh due"), AreStreamedGenerationsCurrent(Applied, 7));
	FAcStreamSteadyKey A;
	A.bValid = true;
	A.PlayerLandblock = 0xA9B4u;
	A.PlayerCellId = 0xA9B40004u;
	A.SetupMeshGeneration = 3;
	A.ContextualMeshGeneration = 5;
	A.ResidencyRevision = 11;
	A.TerrainNum = 225;
	FAcStreamSteadyKey B = A;
	TestTrue(TEXT("identical inputs match"), A.Matches(B));
	B.bValid = false;
	TestFalse(TEXT("an unsettled pass never matches"), A.Matches(B));
	B = A;
	B.PlayerCellId = 0xA9B40005u;
	TestFalse(TEXT("a cell change within the landblock re-derives the interior window"), A.Matches(B));
	B = A;
	B.ResidencyRevision = 12;
	TestFalse(TEXT("a residency mutation outside the pass re-derives"), A.Matches(B));
	B = A;
	B.SetupMeshGeneration = 4;
	TestFalse(TEXT("a mesh generation moves the refresh pass"), A.Matches(B));
	B = A;
	B.bTeleportActive = true;
	TestFalse(TEXT("an active teleport is never steady"), A.Matches(B));
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>();
	{
		// #4714: a Landscape change while standing still must re-derive every window.
		FAcConsoleVariableOverride Radius;
		Radius.Apply(TEXT("ac.TerrainRadius"), TEXT("5"));
		const FAcStreamSteadyKey Smaller = Streamer->MakeStreamSteadyKey(0xA9B4u, 0xA9B40004u, false, false, false, false);
		Radius.Set(TEXT("8"));
		const FAcStreamSteadyKey Larger = Streamer->MakeStreamSteadyKey(0xA9B4u, 0xA9B40004u, false, false, false, false);
		Radius.Restore();
		TestFalse(TEXT("a ground window change is never steady"), Smaller.Matches(Larger));
	}
	Streamer->State().bLastTouchPassComplete = true;
	TestTrue(TEXT("an empty completed window can settle"), Streamer->IsStreamRealizationSettled(A, true, {}, {}, {}, {}));
	Streamer->State().bSceneryRetirementComplete = false;
	TestFalse(TEXT("unfinished teardown must keep ticking even if the desired window is complete"),
		Streamer->IsStreamRealizationSettled(A, true, {}, {}, {}, {}));
	Streamer->State().bSceneryRetirementComplete = true;
	Streamer->State().bEnvCellRetirementComplete = false;
	TestFalse(TEXT("unfinished cell teardown must keep ticking even with no queued destruction"),
		Streamer->IsStreamRealizationSettled(A, true, {}, {}, {}, {}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcWorldStreamerRetirementTest,
	"Mattekar.Streaming.WorldStreamer.ActorRetirement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldStreamerRetirementTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("retirement test world"), World)) { return false; }
	AActor* First = World->SpawnActor<AActor>();
	AActor* Second = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("first actor"), First) || !TestNotNull(TEXT("second actor"), Second))
	{
		World->DestroyWorld(false);
		return false;
	}
	TQueue<TWeakObjectPtr<AActor>> Retired;
	RetireStreamedActor(First, Retired);
	RetireStreamedActor(Second, Retired);
	TestTrue(TEXT("retired geometry is hidden before destruction"), First->IsHidden());
	TestFalse(TEXT("retired camera collision is disabled immediately"), First->GetActorEnableCollision());
	TestFalse(TEXT("retirement does not destroy in the arrival frame"), First->IsActorBeingDestroyed());
	TestEqual(TEXT("an expired slice still advances exactly one actor"),
		DrainRetiredStreamActors(Retired, FPlatformTime::Seconds() - 1.0), 1);
	TestTrue(TEXT("retirement drains in FIFO order"), First->IsActorBeingDestroyed());
	TestFalse(TEXT("the next actor waits for another slice"), Second->IsActorBeingDestroyed());
	TestFalse(TEXT("pending retirement cannot satisfy the portal gate"), Retired.IsEmpty());
	Retired.Enqueue(TWeakObjectPtr<AActor>());
	TestEqual(TEXT("shutdown flush tolerates an expired weak actor and drains all entries"),
		DrainRetiredStreamActors(Retired, 0.0), 2);
	TestTrue(TEXT("shutdown flush destroys the remaining live actor"), Second->IsActorBeingDestroyed());
	TestTrue(TEXT("drained retirement allows the portal gate to advance"), Retired.IsEmpty());
	TestEqual(TEXT("repeated shutdown flush is harmless"), DrainRetiredStreamActors(Retired, 0.0), 0);
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcWorldStreamerSetupRefreshPolicyTest,
	"Mattekar.Rendition.P2.WorldStreamerSetupRefreshPolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldStreamerSetupRefreshPolicyTest::RunTest(const FString&)
{
	TestFalse(TEXT("matching generation retains a realized streamed block"),
		ShouldRefreshStreamedSetupBlock(7, 7));
	TestTrue(TEXT("candidate generation change refreshes a realized streamed block"),
		ShouldRefreshStreamedSetupBlock(7, 8));
	TestTrue(TEXT("uninitialized generation refreshes a pre-existing streamed block"),
		ShouldRefreshStreamedSetupBlock(0, 1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcWorldStreamerTravelBudgetPolicyTest,
	"Mattekar.Streaming.WorldStreamer.TravelBudgetPolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldStreamerTravelBudgetPolicyTest::RunTest(const FString&)
{
	FStreamSpawnBudget Travel(0.003, false, 0, 10.0);
	const double TravelDeadline = Travel.BeginLayer(0, 10.0);
	TestTrue(TEXT("travel admits its first work item"), Travel.CanAdvance(0, TravelDeadline, 0, 10.0));
	Travel.RecordAdvance(0);
	TestFalse(TEXT("the next layer cannot restart an exhausted travel slice"),
		Travel.CanAdvance(1, Travel.BeginLayer(1, 10.004), 0, 10.004));
	TestEqual(TEXT("the layer after the spender gets next frame's first opportunity"), Travel.GetNextSystem(), 1);
	FStreamSpawnBudget NextTravel(0.003, false, Travel.GetNextSystem(), 20.0);
	TestFalse(TEXT("terrain cannot consume the next layer's turn"),
		NextTravel.CanAdvance(0, NextTravel.BeginLayer(0, 20.0), 0, 20.0));
	TestTrue(TEXT("one global progress floor survives an expensive prepare phase"),
		NextTravel.CanAdvance(1, NextTravel.BeginLayer(1, 20.0), 0, 21.0));
	NextTravel.RecordAdvance(1);
	TestFalse(TEXT("the global progress floor is not repeated for scenery"),
		NextTravel.CanAdvance(2, NextTravel.BeginLayer(2, 21.0), 0, 21.0));
	FStreamSpawnBudget EmptyTail(0.003, false, 3, 30.0);
	TestEqual(TEXT("an idle tail wraps to service earlier layers"), EmptyTail.GetNextSystem(), 0);
	FStreamSpawnBudget Portal(0.002, true, 3, 40.0);
	Portal.RecordAdvance(0);
	TestTrue(TEXT("portal layers retain independent budgets regardless of travel rotation"),
		Portal.CanAdvance(1, Portal.BeginLayer(1, 41.0), 0, 41.0));
	TestFalse(TEXT("portal layer still yields once its own slice expires"),
		Portal.CanAdvance(1, Portal.BeginLayer(1, 41.0), 1, 42.0));
	FStreamSpawnBudget Unbounded(0.0, false, 3, 50.0);
	TestTrue(TEXT("unbounded streaming visits all layers without rotation"),
		Unbounded.CanAdvance(0, Unbounded.BeginLayer(0, 50.0), 20, 500.0));
	TestFalse(TEXT("ordinary travel uses the small budget"),
		ShouldUsePortalBulkStreaming(false, false, false, false, 0, true, 0xA8A9));
	TestFalse(TEXT("an unrelated portal destination cannot bulk the current window"),
		ShouldUsePortalBulkStreaming(true, true, true, true, 0x0F5A, true, 0xA8A9));
	TestTrue(TEXT("the active destination hold enables portal bulk streaming"),
		ShouldUsePortalBulkStreaming(true, true, true, false, 0xA8A9, true, 0xA8A9));
	TestTrue(TEXT("the client portal-space mode enables bulk work before the ACK is active"),
		ShouldUsePortalBulkStreaming(true, false, true, true, 0xA8A9, true, 0xA8A9));
	TestFalse(TEXT("an invalid client mode never trusts the portal-space flag"),
		ShouldUsePortalBulkStreaming(true, false, false, true, 0xA8A9, true, 0xA8A9));

	TSet<uint32> DesiredTerrain;
	DesiredTerrain.Add(0xA8A9);
	DesiredTerrain.Add(0xA8AA);
	TMap<uint32, TWeakObjectPtr<AActor>> RealizedTerrain;
	RealizedTerrain.Add(0xA8A9, TWeakObjectPtr<AActor>());
	TSet<uint32> UnresolvableTerrain;
	TestFalse(TEXT("an unresolved terrain request keeps the bulk window pending"),
		AreDesiredTerrainEntriesComplete(DesiredTerrain, RealizedTerrain, UnresolvableTerrain));
	UnresolvableTerrain.Add(0xA8AA);
	TestTrue(TEXT("a definitive non-destination terrain miss cannot strand the bulk ACK"),
		AreDesiredTerrainEntriesComplete(DesiredTerrain, RealizedTerrain, UnresolvableTerrain));

	TestEqual(TEXT("the destination scenery block has zero scheduling distance"),
		LandblockChebyshevDistance(0xA8A8, 0xA8A8), 0);
	TestEqual(TEXT("diagonal scenery uses Chebyshev landblock distance"),
		LandblockChebyshevDistance(0xA8A8, 0xABA5), 3);
	TestTrue(TEXT("the three-block scenery neighborhood gates portal release"),
		IsSceneryRequiredForPortalRelease(0xA8A8, 0xABA5));
	TestFalse(TEXT("outer scenery continues after portal release"),
		IsSceneryRequiredForPortalRelease(0xA8A8, 0xACA4));
	TestFalse(TEXT("an active flag without a matching portal predicate cannot suppress scenery"),
		ShouldPrioritizePortalScenery(false, 0, 0xA8A8));
	TestTrue(TEXT("an incomplete matching portal destination prioritizes the near scenery set"),
		ShouldPrioritizePortalScenery(true, 0, 0xA8A8));
	TestFalse(TEXT("the prior completion marker releases outer scenery during the cosmetic exit"),
		ShouldPrioritizePortalScenery(true, 0xA8A8, 0xA8A8));

	using AcWorldStreamerPrivate::ShouldYieldIncrementalBuild;
	TestFalse(TEXT("a builder always advances its first actor"),
		ShouldYieldIncrementalBuild(10.0, 12.0, 0));
	TestFalse(TEXT("an unbounded builder never yields"),
		ShouldYieldIncrementalBuild(0.0, 12.0, 4));
	TestFalse(TEXT("work continues before the deadline"),
		ShouldYieldIncrementalBuild(13.0, 12.0, 4));
	TestTrue(TEXT("work yields after at least one actor reaches the deadline"),
		ShouldYieldIncrementalBuild(10.0, 12.0, 1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcWorldStreamerSceneryLifecycleTest,
	"Mattekar.Streaming.WorldStreamer.SceneryLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldStreamerSceneryLifecycleTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("scenery test world"), World)) { return false; }
	UAcWorldStreamer* Streamer = NewObject<UAcWorldStreamer>(World);
	AActor* Actor = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("partial scenery actor"), Actor))
	{
		World->DestroyWorld(false);
		return false;
	}
	FAcPendingSceneryBuild& Pending = Streamer->State().PendingSceneryBuilds.Add(0xA9B3);
	Pending.Actor = Actor;
	Pending.NextModelIndex = 1;
	Pending.SetupMeshGeneration = 7;
	FAcStaticSnowBinding Binding;
	Binding.SpatialKind = EAcStaticSnowSpatialKindV1::HismGroup;
	Pending.StaticSnowBindings.Add(Streamer->StaticSnowKey(0xA9B3, 1), Binding);
	TestEqual(TEXT("partial scenery is not counted as realized"), Streamer->GetSceneryActorCount(), 0);
	TestTrue(TEXT("partial scenery bindings remain unpublished"), Streamer->StaticSnow->Bindings.IsEmpty());
	const uint64 RevisionBeforeCancel = Streamer->StaticSnow->Revision;
	Streamer->CancelPendingScenery(0xA9B3);
	TestTrue(TEXT("cancellation drops the partial build"), Streamer->State().PendingSceneryBuilds.IsEmpty());
	TestTrue(TEXT("cancellation drops the partial snow bindings"), Streamer->StaticSnow->Bindings.IsEmpty());
	TestEqual(TEXT("cancelling unpublished bindings does not refresh consumers"),
		Streamer->StaticSnow->Revision, RevisionBeforeCancel);
	TestTrue(TEXT("cancelled scenery is hidden immediately"), Actor->IsHidden());
	TestFalse(TEXT("cancelled scenery cannot collide with the camera"), Actor->GetActorEnableCollision());
	TestFalse(TEXT("cancelled scenery destruction is deferred"), Actor->IsActorBeingDestroyed());
	Streamer->CancelPendingScenery(0xA9B3);
	TestEqual(TEXT("repeated cancellation does not double-enqueue the actor"),
		DrainRetiredStreamActors(Streamer->State().RetiredActors, 0.0), 1);
	TestTrue(TEXT("draining destroys the cancelled actor"), Actor->IsActorBeingDestroyed());
	World->DestroyWorld(false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcWorldStreamerGroundWindowTest,
	"Mattekar.Streaming.WorldStreamer.GroundWindowFollowsLandscape",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWorldStreamerGroundWindowTest::RunTest(const FString&)
{
	// #4714: the streamed window is the Landscape tier's radius (ac.TerrainRadius), clamped, cut at the world's edge,
	// and empty indoors.
	const auto WindowSize = [](uint32 PlayerLandblock, bool bIndoors)
	{
		TSet<uint32> Window;
		CollectLandblockWindow(bIndoors, true, PlayerLandblock, {}, [](uint32) { return true; }, Window);
		return Window.Num();
	};
	FAcConsoleVariableOverride Radius;
	if (!TestTrue(TEXT("ac.TerrainRadius exists"), Radius.Apply(TEXT("ac.TerrainRadius"), TEXT("5"))))
	{
		return false;
	}
	TestEqual(TEXT("Low streams 11x11"), WindowSize(0x8080u, false), 121);
	Radius.Set(TEXT("7"));
	TestEqual(TEXT("High streams 15x15"), WindowSize(0x8080u, false), 225);
	TestEqual(TEXT("the world's corner cuts it"), WindowSize(0x0000u, false), 64);
	Radius.Set(TEXT("8"));
	TestEqual(TEXT("Ultra streams 17x17"), WindowSize(0x8080u, false), 289);
	Radius.Set(TEXT("40"));
	TestEqual(TEXT("a larger value is clamped to Ultra's"), WindowSize(0x8080u, false), 289);
	Radius.Set(TEXT("0"));
	TestEqual(TEXT("a smaller one to the portal neighborhood's 7x7"), WindowSize(0x8080u, false), 49);
	TestEqual(TEXT("indoors nothing outdoor streams"), WindowSize(0x8080u, true), 0);
	Radius.Restore();
	for (int32 R = AcGroundWindow::MinRadius; R <= AcGroundWindow::MaxFarRadius; ++R)
	{
		const double Ring = AcGroundWindow::HorizonRingRadiusCm(R);
		TestTrue(*FString::Printf(TEXT("radius %d: the horizon ring stands past the farthest ground"), R),
			Ring > AcGroundWindow::FarthestGroundCm(R));
		TestTrue(*FString::Printf(TEXT("radius %d: the fog cutoff reaches past the ring's lower rim"), R),
			AcGroundWindow::SkyFogCutoffCm(R) >
				FMath::Sqrt(Ring * Ring + AcGroundWindow::HorizonRingDepthCm * AcGroundWindow::HorizonRingDepthCm));
	}
	TestEqual(TEXT("ground out to High's window keeps the 2.5 km fog cutoff"), AcGroundWindow::SkyFogCutoffCm(7), 250000.0f);
	return true;
}

#endif
