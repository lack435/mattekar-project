// UAcWorldStreamer lifecycle: domain Initialize / Deinitialize and the bridge-loss teardown,
// moved verbatim out of AcWorldStreamer.cpp (pure code motion; behavior unchanged).

#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcStaticSnowBindingService.h"
#include "AcSurfaceWeatherService.h"
#include "AcWaterOwnershipService.h"
#include "AcBakedTerrainReader.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldTeardownHelpers.h"
#include "AcAssetLibrary.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterPresentationDomain.h"
#include "AcDungeonDressing.h"
#include "AcEffectsDomain.h"
#include "AcHoltburgDetailStreamer.h"
#include "AcWinterRoofSnow.h"
#include "AcRoadPavingStreamer.h"
#include "AcSeasonDrifts.h"
#include "AcWinterSpindrift.h"
#include "AcObjectMirror.h"
#include "AcPrefabLightService.h"
#include "AcRuntimeContentCacheMeshRep.h"
#include "UObject/UObjectIterator.h"
#include "AcPresentationFrameDomain.h"
#include "AcTeleportGate.h"
#include "AcTerrainMeshRepQueue.h"
#include "AcVegetationWindDomain.h"
#include "MattekarMeshRepresentation.h"
#include "MattekarRenditionSubsystem.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "UObject/UObjectGlobals.h"

#include "AcBridgeLog.h"

using AcWorldStreamerPrivate::SurfaceDebugOpenObjects;

UAcWorldStreamer::UAcWorldStreamer()
	: BakedTerrain(MakePimpl<FAcBakedTerrainReader>())
	, StreamerState(MakePimpl<FAcWorldStreamerState>())
{
	SurfaceWeather = CreateDefaultSubobject<UAcSurfaceWeatherService>(TEXT("SurfaceWeather"));
	WaterOwnership = CreateDefaultSubobject<UAcWaterOwnershipService>(TEXT("WaterOwnership"));
	StaticSnow = CreateDefaultSubobject<UAcStaticSnowBindingService>(TEXT("StaticSnow"));
}

void UAcWorldStreamer::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	// Registration order guarantees the asset library exists (it registers first; ADR 0010).
	Assets = Owner.GetDomain<UAcAssetLibrary>();
	VolcanicPillarMaterial = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/VolcanicGroundSurface/"
			"MI_VolcanicObsidianPillar.MI_VolcanicObsidianPillar"));
	// ADR 0027 P3-A: refresh resident terrain MIDs when a World Art rendition commit swaps the
	// terrain array. The asset library owns the array + the shared region MID but cannot reach the
	// streamer-owned per-landblock TerrainActors, so it broadcasts and we do the traversal.
	if (Assets)
	{
		Assets->OnTerrainSplatArrayChanged.RemoveAll(this);
		Assets->OnTerrainSplatArrayChanged.AddUObject(
			this, &UAcWorldStreamer::RefreshTerrainSplatArray);
		Assets->OnSurfaceShaderTierChanged.RemoveAll(this);
		Assets->OnSurfaceShaderTierChanged.AddUObject(
			this, &UAcWorldStreamer::RefreshSurfaceShaderTier);
		Assets->OnAuthoredSurfaceTierFamiliesReady.RemoveAll(this);
		Assets->OnAuthoredSurfaceTierFamiliesReady.AddUObject(
			this, &UAcWorldStreamer::RefreshAuthoredSurfaceTierFamilies);
	}
	// ...and the object mirror (registered right after the assets, before the streamer): the
	// spawn paths attach setup lights / particle emitters through its mirror services.
	Mirror = Owner.GetDomain<UAcObjectMirror>();
	CharacterPresentation = Owner.GetDomain<UAcCharacterPresentationDomain>();
	Effects = Owner.GetDomain<UAcEffectsDomain>();
	PresentationFrame = Owner.GetDomain<UAcPresentationFrameDomain>();
	VegetationWind = Owner.GetDomain<UAcVegetationWindDomain>();
	// Registered after the streamer; only read for its hold, a frame late (ADR 0010 backward read).
	TeleportGate = Owner.GetDomain<UAcTeleportGate>();
	PrefabLights = NewObject<UAcPrefabLightService>(this);
	PrefabLights->Initialize(Assets, Effects, Mirror);
	DungeonDressing = NewObject<UAcDungeonDressing>(this);
	DungeonDressing->Initialize(*this);
	HoltburgDetail = NewObject<UAcHoltburgDetailStreamer>(this);
	WinterRoofSnow = NewObject<UAcWinterRoofSnow>(this);
	RoadPaving = NewObject<UAcRoadPavingStreamer>(this);
	SeasonDrifts = NewObject<UAcSeasonDrifts>(this);
	WinterSpindrift = NewObject<UAcWinterSpindrift>(this);
	WaterOwnership->RegisterRenditionParticipant(
		Owner.GetWorld() && Owner.GetWorld()->GetGameInstance()
			? Owner.GetWorld()->GetGameInstance()->GetSubsystem<UMattekarRenditionSubsystem>()
			: nullptr);
	ReloadLocalWorldData();
	State().SurfaceDebugOpenObjectsValue = SurfaceDebugOpenObjects();
	State().TerrainMeshRepCompleted = MakeShared<
		TQueue<TUniquePtr<FAcTerrainMeshRepResult>, EQueueMode::Mpsc>, ESPMode::ThreadSafe>();
	State().TerrainMeshRepCancellation = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(false);
	State().TerrainMeshRepWaiting = MakeShared<FAcTerrainMeshRepQueue, ESPMode::ThreadSafe>();
	FCoreUObjectDelegates::GetPostGarbageCollect().AddWeakLambda(this,
		[this]() { State().RetiredTerrainDistanceFieldBytes = 0; });
	SurfaceWeather->RegisterPostGarbageCollect();
}

void UAcWorldStreamer::ReloadLocalWorldData()
{
	BakedTerrain = MakePimpl<FAcBakedTerrainReader>();
	State().WorldTerrain.Reset();
	++State().TerrainSourceRevision;
	State().WorldHeightTable.Reset();
	State().TerrainGroundCache.Reset();
	State().TerrainGroundCacheOrder.Reset();
	State().CoverageTextureCache.Reset();
	State().CoverageSeasonPending.Reset();
	CoverageTextureRoots.Reset();
	State().SceneObjectsBin = {};
	State().SceneryBin = {};
	State().EnvCellsBin = {};
	State().SceneObjectCells = {};
	State().EnvCellPortals = MakeShared<FAcEnvCellPortals, ESPMode::ThreadSafe>();
	if (DungeonDressing) { DungeonDressing->ForgetRooms(); }
	State().LandblockScenePlacements.Reset();
	State().LandblockScenery.Reset();
	ClearDatOutdoorCache();
	ResetHoltburgDetail(/*bKeepCache*/ false);
	LoadTerrainWorld();
	LoadTerrainCutMask();
	LoadCoverageWorld();
	LoadTownWear();
	LoadLandblockObjectMap();
	LoadLandblockSceneryMap();
	LoadEnvCellManifest();
}

void UAcWorldStreamer::CancelPendingLoadsForTeardown()
{
	if (State().TerrainMeshRepCancellation.IsValid())
	{
		State().TerrainMeshRepCancellation->Store(true);
	}
	ResetHoltburgDetail(/*bKeepCache*/ false);
	if (DungeonDressing)
	{
		DungeonDressing->Reset();
	}
}

void UAcWorldStreamer::Deinitialize()
{
	State().GroundStandIns.Reset();
	if (WinterSpindrift) { WinterSpindrift->Reset(); }
	if (SeasonDrifts)
	{
		SeasonDrifts->Reset();
	}
	FCoreUObjectDelegates::GetPostGarbageCollect().RemoveAll(this);
	TArray<uint32> PendingSceneryWords;
	State().PendingSceneryBuilds.GetKeys(PendingSceneryWords);
	for (const uint32 Word : PendingSceneryWords) { CancelPendingScenery(Word); }
	FlushRetirement();
	// Cancel the terrain mesh-representation tasks and hand them to the module, which waits for
	// them at shutdown (#7307), as the content cache does with its own builds (#5679). They sit
	// on the shared FIFO pool behind every cache's backlog, and those caches cancel only after
	// this domain (reverse registration order), so waiting here held world cleanup for minutes
	// at exit. A task that has not started returns at once once it runs. The tasks capture only
	// shared state: a build finishing later enqueues into the orphaned completion queue, which
	// frees with the last reference. When the process is exiting (not a PIE stop or a map change),
	// every representation build stops now, so neither the module nor the pool waits out the rest.
	if (IsEngineExitRequested())
	{
		MattekarMeshRepresentation::StopRepresentationBuildsForExit();
	}
	if (State().TerrainMeshRepCancellation.IsValid())
	{
		State().TerrainMeshRepCancellation->Store(true);
	}
	// Pending terrain fills join the tasks first: the terrain entries clear only after this.
	PrunePendingTerrainBuilds(nullptr);
	AcRuntimeContentCachePrivate::DetachMeshRepresentationBuilds(MoveTemp(State().TerrainMeshRepTasks));
	State().TerrainMeshRepTasks.Reset();
	State().TerrainMeshRepCancellation.Reset();
	State().TerrainMeshRepWaiting.Reset();
	State().TerrainMeshRepCompleted.Reset();
	ResetHoltburgDetail(/*bKeepCache*/ false);
	WaterOwnership->UnregisterRenditionParticipant();
	WaterOwnership->ClearLifecycleSink();
	if (Assets)
	{
		Assets->ClearStreamedSetupMeshResidency();
		Assets->ClearContextualMeshResidency();
	}
	ResetStreamedResidencyRetention();
	BakedTerrain->CloseRuntimeTerrainFiles();
	State().TerrainGroundCache.Empty(); // the ground decoded from it
	State().TerrainGroundCacheOrder.Empty();
	BakedTerrain->CloseCoverageWorld();
	State().CoverageTextureCache.Empty();
	State().CoverageSeasonPending.Empty();
	State().TownWear.Reset();
	State().TownWearTextures.Empty();
	TownWearTextureRoots.Empty();
	TownWearZeroTexture = nullptr;
	State().EnvironmentSurfaceSemanticTiles.Empty();
	State().EnvironmentSurfaceSemanticUseSerial = 1;
	SurfaceWeather->Reset();
	CoverageTextureRoots.Empty();
	VolcanicPillarMaterial = nullptr;
	StaticSnow->Reset();
	State().TerrainStreamGenerations.Empty();
	WaterOwnership->Reset();
	if (PrefabLights) { PrefabLights->Reset(); }
	PrefabLights = nullptr;
	if (DungeonDressing) { DungeonDressing->Reset(); }
	DungeonDressing = nullptr;
	Mirror = nullptr;
	TeleportGate = nullptr;
	State().HoldBudgetScale = 1.0;
	CharacterPresentation = nullptr;
	Effects = nullptr;
	PresentationFrame = nullptr;
	State().AnimatedScenery.Reset();
	State().AnimatedSceneryWakeCursor = 0;
	State().LastAnimatedSceneryWinterWeight = -1.0f;
	if (Assets)
	{
		Assets->OnTerrainSplatArrayChanged.RemoveAll(this);
		Assets->OnSurfaceShaderTierChanged.RemoveAll(this);
		Assets->OnAuthoredSurfaceTierFamiliesReady.RemoveAll(this);
	}
	Assets = nullptr;
	Subsystem = nullptr;
}

void UAcWorldStreamer::OnBridgeLost()
{
	if (WinterSpindrift) { WinterSpindrift->Reset(); }
	if (SeasonDrifts)
	{
		SeasonDrifts->Reset();
	}
	RestoreWorldDatEnvCells();
	State().WorldDatOverlayGeneration = 0;
	State().UnreadableTerrainGridWarned.Reset();
	State().PendingDungeonMapStart = 0;
	// On the way between the world and the character list or scene nobody sees what is left, so it goes a slice at a time
	// instead of in one long frame (#9476, #9567).
	const FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	const bool bInSlices = (TeleportGate && TeleportGate->HidesWorldLeft()) || (Reader && Reader->IsConnected() && IsUnderSceneCover());
	State().bWholeWorldDeparts = bInSlices;
	const auto LetGo = [this, bInSlices](AActor* Actor)
	{
		if (Actor && bInSlices)
		{
			RetireDepartedActor(*Actor);
		}
		else if (Actor)
		{
			AcWorldTeardown::DestroyActorUnlessTearingDown(Actor);
		}
	};
	if (!bInSlices) { FlushRetirement(); }
	State().QueuedTerrainDistanceFieldBytes = 0;
	State().RetiredTerrainDistanceFieldBytes = 0;
	State().PortalBulkCompleteLandblock = 0;
	State().UnresolvableTerrain.Reset();
	if (Assets)
	{
		Assets->ClearStreamedSetupMeshResidency();
		Assets->ClearContextualMeshResidency();
	}
	ResetStreamedResidencyRetention();
	// Terrain actors share the mirrored-actor lifecycle: drop them on stall / out-of-world / Deinit.
	for (TPair<uint32, TWeakObjectPtr<AActor>>& Pair : State().TerrainActors)
	{
		PublishWaterLifecycle(EAcWaterLandblockLifecycleV1::WorldGone, Pair.Key,
			State().TerrainStreamGenerations.FindRef(Pair.Key));
		LetGo(Pair.Value.Get());
	}
	ClearTerrainActorEntries();
	State().VolcanicThermalLightCandidatesAc.Reset();
	++State().VolcanicThermalCandidateRevision;
	State().bLastThermalRefreshValid = false;
	if (IsValid(VolcanicThermalLightOwner))
	{
		AcWorldTeardown::DestroyActorUnlessTearingDown(VolcanicThermalLightOwner);
	}
	VolcanicThermalLightOwner = nullptr;
	VolcanicThermalLightPool.Reset();
	// The pool's hysteresis memory must die with the pool, or the first refresh after a reconnect
	// would treat lights that no longer exist as current members and shadow keys.
	State().VolcanicThermalPoolKeys.Reset();
	State().TerrainContextualMeshGenerations.Reset();
	State().TerrainStreamGenerations.Reset();
	WaterOwnership->ResetResources();
	State().SceneSetupMeshGenerations.Reset();
	State().ScenerySetupMeshGenerations.Reset();
	State().EnvCellSetupMeshGenerations.Reset();
	State().EnvCellContextualMeshGenerations.Reset();

	// Static scene actors (buildings/props) share the terrain lifecycle.
	for (TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& Pair : State().SceneActors)
	{
		for (TWeakObjectPtr<AActor>& Weak : Pair.Value)
		{
			LetGo(Weak.Get());
		}
	}
	State().SceneActors.Reset();
	State().UncoveredFootprints.Reset();
	MarkResidencyChanged();
	// The shells those details were for are gone; the built meshes stay for the reconnect.
	ResetHoltburgDetail(/*bKeepCache*/ true);
	TArray<uint32> PendingSceneWords;
	State().PendingSceneBuilds.GetKeys(PendingSceneWords);
	for (const uint32 Word : PendingSceneWords) { CancelPendingSceneObjects(Word); }
	ClearDatOutdoorCache();

	// Scenery actors (one per landblock, holding HISM components) share the terrain lifecycle.
	for (TPair<uint32, TWeakObjectPtr<AActor>>& Pair : State().SceneryActors)
	{
		LetGo(Pair.Value.Get());
	}
	State().SceneryActors.Reset();
	MarkResidencyChanged();
	TArray<uint32> PendingSceneryWords;
	State().PendingSceneryBuilds.GetKeys(PendingSceneryWords);
	for (const uint32 Word : PendingSceneryWords) { CancelPendingScenery(Word); }
	if (!bInSlices) { FlushRetirement(); }
	State().NextTravelSpawnSystem = 0;
	StaticSnow->ResetSession();

	// Dungeon/interior EnvCell actors (ADR 0003 P3) share the terrain lifecycle.
	for (TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& Pair : State().EnvCellActors)
	{
		for (TWeakObjectPtr<AActor>& Weak : Pair.Value)
		{
			LetGo(Weak.Get());
		}
	}
	State().EnvCellActors.Reset();
	State().EnvCellContainedStatics.Reset();
	State().ProbeEnvCells.Reset();
	++State().EnvCellSession;
	if (PrefabLights) { PrefabLights->Reset(); }
	// The shells these recorded are destroyed above; the depth-nudge map is otherwise only swept on
	// a cvar change, so clear it with them rather than carrying a dead session into the next one.
	State().ShellSpawnTransforms.Reset();
	State().EnvCellRoomOverlap.Reset();
	// Mirrored actors are the mirror's to reap; only drop this pass's tracking of them.
	State().MirroredOccupantLightingActors.Reset();
	State().OccupantLightingParentById.Reset();
	TArray<uint32> PendingEnvCellIds;
	State().PendingEnvCellBuilds.GetKeys(PendingEnvCellIds);
	for (const uint32 FullId : PendingEnvCellIds) { CancelPendingEnvCell(FullId); }

	// Every actor using these wrappers was destroyed above or by the earlier mirror-domain
	// teardown. Drop the complete session cache so reconnecting into the same resident window
	// cannot retain per-object wrappers from the disconnected session.
	SurfaceWeather->ResetSession();
}

void UAcWorldStreamer::OnWorldPresentationResumed()
{
	if (DungeonDressing)
	{
		DungeonDressing->Wake();
	}
}

void UAcWorldStreamer::OnWorldPresentationHibernated()
{
	OnBridgeLost();
	if (State().TerrainMeshRepCancellation.IsValid())
	{
		State().TerrainMeshRepCancellation->Store(true);
	}
	PrunePendingTerrainBuilds(nullptr);
	AcRuntimeContentCachePrivate::DetachMeshRepresentationBuilds(MoveTemp(State().TerrainMeshRepTasks));
	State().TerrainMeshRepTasks.Reset();
	State().TerrainMeshRepCompleted = MakeShared<
		TQueue<TUniquePtr<FAcTerrainMeshRepResult>, EQueueMode::Mpsc>, ESPMode::ThreadSafe>();
	State().TerrainMeshRepCancellation = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(false);
	State().TerrainMeshRepWaiting = MakeShared<FAcTerrainMeshRepQueue, ESPMode::ThreadSafe>();
	PendingTerrainTextures.Reset();
	ResetHoltburgDetail(/*bKeepCache*/ false);
	ResetTownDecorationAssets();
	if (DungeonDressing)
	{
		DungeonDressing->Hibernate();
	}
	if (RoadPaving)
	{
		RoadPaving->ResetForHibernation();
	}
	State().CoverageTextureCache.Reset();
	State().CoverageSeasonPending.Reset();
	CoverageTextureRoots.Reset();
	State().TownWearTextures.Reset();
	TownWearTextureRoots.Reset();
	VolcanicAshClutterMeshes.Reset();
}

const UAcPrefabLightService* UAcWorldStreamer::GetPrefabLightService() const
{
	return PrefabLights;
}

const UAcDungeonDressing* UAcWorldStreamer::GetDungeonDressing() const
{
	return DungeonDressing;
}

void UAcWorldStreamer::OnPrefabLightTableChanged()
{
	if (PrefabLights) { PrefabLights->OnTableChanged(FPlatformTime::Seconds()); }
}

void UAcWorldStreamer::OnAnyPrefabLightTableChanged()
{
	for (TObjectIterator<UAcWorldStreamer> It; It; ++It)
	{
		if (!It->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject)) { It->OnPrefabLightTableChanged(); }
	}
}

void UAcWorldStreamer::SetPrefabLightGhosts(bool bEnabled)
{
	if (PrefabLights) { PrefabLights->SetShowUnlitSlots(bEnabled, FPlatformTime::Seconds()); }
}
