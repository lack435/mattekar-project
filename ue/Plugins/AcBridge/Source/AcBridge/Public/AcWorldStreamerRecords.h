#pragma once

#include "AcCharacterSceneClearing.h"
#include "AcWorldStreamerTypes.h"
#include "Misc/Optional.h"
#include "Templates/UniquePtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class UMeshComponent;
class UStaticMesh;
class UStaticMeshComponent;
class FDistanceFieldVolumeData;
class FCardRepresentationData;

// UAcWorldStreamer's private bookkeeping records (stream profiler totals, water ownership
// resources, terrain mesh-representation results, static snow bindings, and the pending
// EnvCell/scene/scenery builds). Invariant-free aggregates the streamer owns by value.

struct FAcStreamProf
{
	double SpawnSeconds = 0.0; // wall time in this system's spawn loop (INCLUDES nested LoadObject)
	double LoadSeconds = 0.0;  // of which, blocking LoadObject (UAcAssetLibrary::ProfLoadSeconds delta)
	int32  Spawns = 0;         // actors (terrain/envcell) or blocks (scene/scenery) realized
	int32  Loads = 0;          // blocking LoadObject calls attributed to this system
};

struct FAcWaterOwnershipResourceState
{
	FAcWaterDigest AcwmArtifactIdentity;
	uint64 CandidateGeneration = 0;
	uint64 StreamGeneration = 0;
	uint64 OwnerEpoch = 0;
	bool bDedicated = false;
	TWeakObjectPtr<UMeshComponent> TerrainSurface;
};

struct FAcTerrainMeshRepResult
{
	// Out-of-line special members (AcWorldStreamerTerrainMeshRep.cpp): the TUniquePtr members
	// hold forward-declared engine types, so the destructor must be instantiated where those
	// types are complete.
	FAcTerrainMeshRepResult();
	~FAcTerrainMeshRepResult();
	uint32 LandblockWord = 0;
	TWeakObjectPtr<class UStaticMeshComponent> Component;
	TWeakObjectPtr<UStaticMesh> Mesh;
	TUniquePtr<class FDistanceFieldVolumeData> DistanceField;
	TUniquePtr<class FCardRepresentationData> Cards;
	double BuildSeconds = 0.0;
	bool bDistanceFieldFromDisk = false;
	bool bCardsFromDisk = false;
};

struct FAcStaticSnowBinding
{
	TWeakObjectPtr<UMeshComponent> Component;
	/** Parts drawn in Component's place (a split composite) that wear the placement's snow too. */
	TArray<TWeakObjectPtr<UMeshComponent>> Followers;
	TArray<TWeakObjectPtr<UMaterialInstanceDynamic>> MaterialInstances;
	int32 InstanceIndex = INDEX_NONE;
	float History = 0.0f;
	uint8 Mode = 1;
	FVector AcLocalOrigin = FVector::ZeroVector;
	float OrientationRetention = 1.0f;
	float ResponseRetention = 1.0f;
	/** Winter cover the placement rests under in clear weather when no roof slab can be built for it
	 *  (its mesh keeps no CPU geometry): the slab's affinity, scaled by the season's winter weight. */
	float WinterRestingFloor = 0.0f;
	/** Set on a structure that stands clear of the water under it (#9285). */
	TOptional<FAcShoreSnowSite> ShoreSite;
	uint64 StableGroupKey = 0;
	uint64 StreamGeneration = 0;
	uint32 GroupPlacementCount = 0;
	EAcStaticSnowSpatialKindV1 SpatialKind = EAcStaticSnowSpatialKindV1::StaticComponent;

	/** Parts and finishes rebuilt after a World Art toggle leave their old entries behind. */
	void DropDeadInstances()
	{
		Followers.RemoveAll([](const TWeakObjectPtr<UMeshComponent>& Follower) { return !Follower.IsValid(); });
		MaterialInstances.RemoveAll([](const TWeakObjectPtr<UMaterialInstanceDynamic>& MID) { return !MID.IsValid(); });
	}
};

struct FAcDatOutdoorBlock
{
	/** Unset when the prepared ground still stands and only the objects on it changed. */
	TOptional<FAcLandblockTerrain> Terrain;
	TArray<FAcScenePlacement> Placements;
	/** The prepared ground's openings for building floors are used, but not where a building left or changed its
	 *  rooms: there (metres from the landblock's corner) the ground is whole again (#10013). */
	bool bKeepsOpenings = false;
	TArray<FBox2D> LostOpenings;
	/** On prepared ground: the ids of the objects that stand as they were prepared. */
	TSet<uint32> StandingPlacements;

	/** The same object standing in the same place, whatever the two lists call it. */
	static bool IsSameObject(const FAcScenePlacement& One, const FAcScenePlacement& Other);
	/** Give each object that did not change its prepared record, so it keeps its own dressing. */
	void KeepStandingPlacements(TConstArrayView<FAcScenePlacement> Prepared);
};

struct FAcPendingEnvCellBuild
{
	TArray<TWeakObjectPtr<AActor>> Actors;
	/** A surface cell's landblock statics standing inside it: room furniture for the light
	 *  slots, so their meshes join the readiness pass (#3088). */
	TArray<FAcScenePlacement> ContainedStatics;
	int32 NextStaticMeshCheckIndex = 0;
	void RestartMeshPass(double NextSeconds)
	{
		bShapeMeshChecked = false;
		NextStaticMeshCheckIndex = 0;
		bMeshPassSawPending = false;
		NextMeshPassSeconds = NextSeconds;
	}
	int32 NextStaticIndex = 0;
	bool bShapeMeshChecked = false;
	bool bMeshPassSawPending = false;
	/** Behind character select: its meshes are asked for, and not looked at again before this. */
	double NextMeshPassSeconds = 0.0;
	bool bMeshesReady = false;
	bool bGeometryComplete = false;
	/** The shell took the furnished-chamber kit, so its hearth may too (#3398). */
	bool bFurnishedChamber = false;
	uint64 SetupMeshGeneration = 0;
	uint64 ContextualMeshGeneration = 0;
};

/** One tick's EnvCell build cost by phase, filled only while ac.stream.Profile is on and
 *  logged as [envcell-prof] (#4507: where a cell's portal slice goes). */
struct FAcEnvCellBuildProfile
{
	int32 Calls = 0;
	int32 Completed = 0;
	int32 Yields = 0;
	int32 MeshPasses = 0;
	int32 MeshPassesPending = 0;
	int32 MeshChecks = 0;
	int32 PendingShapeMesh = 0;
	int32 PendingDungeonAssets = 0;
	int32 PendingStaticMesh = 0;
	int32 PendingAnimation = 0;
	int32 PendingDecoration = 0;
	int32 Shells = 0;
	int32 Statics = 0;
	int32 MeshlessStatics = 0;
	double MeshPassSeconds = 0.0;
	double ShellSeconds = 0.0;
	double ShellPlaceSeconds = 0.0;
	double StaticSeconds = 0.0;
	double StaticPlaceSeconds = 0.0;
	double FinishSeconds = 0.0;
	double WorstCallSeconds = 0.0;
	uint32 WorstCell = 0;
};

struct FAcStreamSteadyKey
{
	bool bValid = false;
	uint32 PlayerLandblock = 0;
	uint32 PlayerCellId = 0;
	/** The ground window's radius (AcGroundWindow): a Landscape change re-derives every window. */
	int32 GroundRadius = 0;
	/** The character scenes streamed (AcGroundWindow::GetSceneRevision). */
	uint32 SceneRevision = 0;
	bool bIndoors = false;
	bool bInEnvCell = false;
	bool bPortalBulk = false;
	bool bTeleportActive = false;
	uint64 SetupMeshGeneration = 0;
	uint64 ContextualMeshGeneration = 0;
	uint64 ResidencyRevision = 0;
	int32 TerrainNum = 0;
	int32 SceneNum = 0;
	int32 SceneryNum = 0;
	int32 EnvCellNum = 0;
	bool Matches(const FAcStreamSteadyKey& Other) const;
};

struct FAcGardenForms
{
	// Root and, for a long hedge or corner, its four outer sections.
	uint8 Pieces[5] = {};
};

struct FAcPendingSceneBuild
{
	TArray<FAcGardenForms> GardenForms;
	TArray<TWeakObjectPtr<AActor>> Actors;
	/** The block's building shells realized so far, for ShelterCeilingArt. */
	TArray<TWeakObjectPtr<UStaticMeshComponent>> BuildingShells;
	/** The objects the baked ground cover does not know, and those in the installed DATs, which it does; read once needed. */
	TArray<FAcCharacterSceneClearing> Footprints;
	TOptional<TArray<FAcScenePlacement>> InstalledObjects;
	int32 NextMeshCheckIndex = 0;
	int32 NextPlacementIndex = 0;
	bool bMeshPassSawPending = false;
	/** Behind character select: its meshes are asked for, and not looked at again before this. */
	double NextMeshPassSeconds = 0.0;
	bool bMeshesReady = false;
	uint64 SetupMeshGeneration = 0;
};

struct FAcPendingSceneryBatch
{
	uint32 ModelId = 0;
	TOptional<uint32> PlacementVariant;
	bool bDefaultAnimated = false;
	bool bLeafySplitBatch = false;
	/** Its mesh was built from the DAT record alone, without what is fitted to a prepared one. */
	bool bPlain = false;
	TArray<FAcScenePlacement> Placements;
	TWeakObjectPtr<class UInstancedStaticMeshComponent> Component;
	int32 NextPlacementIndex = 0;
	uint32 StablePlacementCount = 0;
	uint64 StreamGeneration = 0;
};

struct FAcPendingSceneryBuild
{
	TWeakObjectPtr<AActor> Actor;
	TArray<FAcPendingSceneryBatch> Batches;
	TMap<uint64, FAcStaticSnowBinding> StaticSnowBindings;
	int32 NextModelIndex = 0;
	uint64 SetupMeshGeneration = 0;
};
