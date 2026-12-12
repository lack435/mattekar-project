#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcEnvCellPortals.h"
#include "AcEnvCellRoomOverlap.h"
#include "AcLandblockObjectCells.h"
#include "AcWaterArtifacts.h"
#include "AcTownWearArtifact.h"
#include "AcWeatherExemptionAudit.h"
#include "AcWorldStreamerTypes.h"
#include "Async/Future.h"
#include "Containers/Queue.h"
#include "Templates/Atomic.h"
#include "Templates/PimplPtr.h"
#include "AcWorldStreamer.generated.h"

class UAcBridgeSubsystem;
class UAcAssetLibrary;
class FAcDatMesh;
namespace AcCore { struct FDatCellStruct; struct FDatEnvironment; struct FDatOverlayChanges; }
namespace AcOriginalView { class FTerrainTileGenerator; }
class UAcObjectMirror;
class UAcHoltburgDetailStreamer;
class UAcRoadPavingStreamer;
class UAcPresentationFrameDomain;
class UMattekarRenditionSubsystem;
class IMattekarRenditionParticipant;
class FAcTerrainWaterRenditionParticipant;
struct FWorldPresentationContextV1;
struct FAcCoherentPresentationFrameV1;
struct FAcParticleCells;
struct FAcWorldStreamerTickState; // AcWorldStreamerTick.h -- per-tick state for TickDomain's phases
struct AcBridgeFrame;
class UPointLightComponent;
namespace AcTerrainMeshRep { struct FTerrainLandblockGeometry; struct FTerrainCarveCell; }
namespace AcTownDecorationAssets { enum class ESet : uint8; }
class FAcBakedTerrainReader;
class FAcTerrainGroundCoverage;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UMeshComponent;
class UStaticMeshComponent;
class UAcDefaultAnimatedSceneryComponent;
class UStaticMesh;
class UHierarchicalInstancedStaticMeshComponent;
class UTexture2D;
struct FAcSurfaceWeatherProfile;
struct FAcShellRoom; // AcRuntimeContentCacheDomain.h -- a building's room for its shell's cards

/** What a built cell's shell draws now (ac.DungeonCoverage): its slots' materials and its visible additions. */
struct FAcEnvCellShellView
{
	struct FSlot
	{
		/** The slot's index into the cell's surfaces, and that surface. */
		int32 SurfaceIndex = INDEX_NONE;
		uint32 Surface = 0;
		/** The slot wears its native surface material (or a wrapper over it). */
		bool bNative = true;
		FString Material;
	};
	bool bShellDrawn = true;
	/** A remaster draws its own model in the shell's place. */
	bool bReplaced = false;
	TArray<FSlot> Slots;
	/** Each visible addition on the shell actor: a saved mesh's path, else its first tag or class. */
	TArray<FString> Pieces;
	/** The visible parts of the light slots placed on the shell (rule and table lights), described the same way. */
	TArray<FString> Fixtures;
	int32 Lights = 0;
	/** How much of one role of the retail shell (floor, wall or ceiling) a remaster covers, in square metres. */
	struct FCover
	{
		double Area = 0.0;
		double Covered = 0.0;
	};
	/** The shell's triangles were readable, so Floor, Wall and Ceiling hold its areas. A surface counts as covered
	 * where a visible addition (a replacement model included) on this cell or a cell it opens onto lies just in front
	 * of it, or, while the shell draws,
	 * where its slot is restyled. */
	bool bCoverRead = false;
	FCover Floor;
	FCover Wall;
	FCover Ceiling;
};

/**
 * The world-streaming domain (ADR 0010): terrain (imported-mesh + runtime-generated),
 * landblock scene objects (buildings/props), procedural scenery (HISM), dungeon/interior
 * EnvCells with PVS streaming, and the packed placement-bin plumbing. Consumes the
 * player-derived streaming inputs the inline object-mirror loop computes each in-world
 * tick (Ctx.PresentationFrame().bHavePlayerLandblock / PlayerLandblock / PlayerCellId / SeenLandblocks /
 * bIndoors); guards on Ctx.bInWorld (pre-extraction the streaming blocks sat after the
 * in-world gate, so they never ran on the stall / char-select ticks). Asset resolution
 * stays in UAcAssetLibrary, cached at Initialize (registered first, so it exists).
 */
UCLASS()
class ACBRIDGE_API UAcWorldStreamer : public UAcDomain
{
	GENERATED_BODY()

public:
	UAcWorldStreamer();

	//~ UAcDomain
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	// Retire distant scenery in a frame slice. False postpones the origin shift
	// until obsolete collision bodies are detached; destination streaming continues.
	bool PrepareForWorldOriginShift(const AcBridgeFrame& Frame);
	virtual void OnBridgeLost() override;
	void ReloadLocalWorldData();
	/** Cancels pending async asset handles and terrain mesh-rep tasks before PIE FlushAsyncLoading (#7359). */
	void CancelPendingLoadsForTeardown();

	float SampleTownWear(uint32 Word, double Xcm, double Ycm) const;
	FAcBiomeDigest GetTownWearIdentity() const;
	/** The immutable ACBW artifact, shared with the biome planner's worker; null when absent. */
	const TSharedPtr<const FAcTownWearArtifact>& GetTownWear() const { return TownWear; }

	/** The current streamer window has finished realizing its requested actors. */
	bool IsStreamingSettled() const;
	int32 GetTerrainActorCount() const { return TerrainActors.Num(); }
	/** Total spawned scene-object actors across active landblocks (the log's "scene" count). */
	int32 GetSceneActorCount() const
	{
		int32 Count = 0;
		for (const TPair<uint32, TArray<TWeakObjectPtr<AActor>>>& P : SceneActors)
		{
			Count += P.Value.Num();
		}
		return Count;
	}
	int32 GetSceneryActorCount() const { return SceneryActors.Num(); }
	int32 GetEnvCellActorCount() const { return EnvCellActors.Num(); }
	/** The spawned geometry SHELL actor of one active interior cell (not its furniture), or null
	 *  when the cell is not streamed (ac.EnvCellDepthProbe; an oven's fire finds its bed by it). */
	AActor* FindEnvCellShellActor(uint32 FullCellId) const;
	/** Every active cell's shell actor (parallel arrays; a cell whose shell is gone is skipped). */
	void GetEnvCellShellActors(TArray<uint32>& OutCells, TArray<AActor*>& OutShells) const;
	/** Whether a UE world point stands in a streamed building interior (a SeenOutside cell): within
	 *  the local bounds of the cell's shell mesh. A camera off the player can be in another cell than
	 *  the player's (#4256); a cell not streamed counts as outdoors. */
	bool IsInBuildingCell(const FVector& UeLocation) const;
	/** Diagnostics (ac.OlthoiLights world): every bin block's EnvCells with their portal and sweep
	 *  sidecars, parsed into a scratch map one block at a time; the resident set is untouched. False
	 *  when the EnvCells are not bin-backed. */
	bool VisitAllEnvCellBlocks(TFunctionRef<void(uint32 LandblockWord, const TMap<uint32, FAcEnvCell>& Cells)> Visit) const;
	/** One bin block's EnvCells with their portal sidecar, in the export's file order, for the
	 *  wide Olthoi room generator (#4432); the resident set is untouched. False when not bin-backed or
	 *  on an I/O failure; a block without interiors is an empty snapshot. */
	bool SnapshotEnvCellBlock(uint32 LandblockWord, TArray<TPair<uint32, FAcEnvCell>>& OutCells) const;
	/** Snapshot the live map's connected area. Pending DDD records defer the snapshot. */
	bool SnapshotNativeDungeonMap(uint32 LandblockWord, uint16 StartCell,
		TArray<TPair<uint32, FAcEnvCell>>& OutCells, bool& bOutPending);
	uint64 GetDatRoomGeometryRevision() const { return DatRoomGeometryRevision; }
	bool UsesDatOutdoors(uint32 LandblockWord) const;
	/** Authoring preview: retire every streamed EnvCell; the next ticks build them again, dressed afresh. */
	void RebuildEnvCells();
	/** The authored placement record of one cell (landblock-local AC metres), or null. */
	const FAcEnvCell* FindEnvCellData(uint32 FullCellId) const { return EnvCellsByCell.Find(FullCellId); }
	/** Native room whose installed presentation is missing or stale. A room may be empty. */
	const FAcDatMesh* ResolveDatRoom(uint32 FullCellId, const FAcEnvCell& Cell);
	/** The cell's realized statics of one model (furniture, or a mesh-less light or effects
	 *  holder), found where they were placed; none while the cell is still building them. */
	void FindEnvCellStaticActors(uint32 FullCellId, uint32 ModelId, TArray<AActor*>& OutActors) const;
	/** The prefab room light slots (#2927); null before Initialize. Diagnostics (ac.PrefabLights). */
	const class UAcPrefabLightService* GetPrefabLightService() const;
	/** The dungeon kits and recipes; null before Initialize. The prefab light service reads the recipes' light rules. */
	const class UAcDungeonDressing* GetDungeonDressing() const;
	/** The slot table changed (the in-PIE slot editor, #2928): regroup and re-resolve every built room. */
	void OnPrefabLightTableChanged();
	/** The process-wide slot table changed (the slot editor, a recipe reload): every streamer regroups, since each
	 *  keeps rooms by their index in it. */
	static void OnAnyPrefabLightTableChanged();
	/** While the slot editor is open, show a ghost of every slot that does not light. */
	void SetPrefabLightGhosts(bool bEnabled);
	/** Every loaded cell id of one landblock (its cells' data is parsed when the block streams). */
	void GetLandblockEnvCellIds(uint32 LandblockWord, TArray<uint32>& OutCells) const;
	/**
	 * Diagnostics (ac.DungeonCoverage): build these cells where they stand, in any landblock, through the same
	 * path as the player's own, beside them; replaces the previous set. Empty stops probing and the cells retire.
	 */
	void SetProbeEnvCells(const TSet<uint32>& Cells) { ProbeEnvCells = Cells; }
	/**
	 * Capture (ac.Cine.HoldCells): keep every cell of these landblocks built, wherever the player stands, so a
	 * free camera can fly through a whole dungeon. Replaces the previous set; empty releases them. Survives a
	 * relog or teleport, as a capture setting should.
	 */
	void SetHeldEnvCellBlocks(const TSet<uint32>& Landblocks) { HeldEnvCellBlocks = Landblocks; }
	const TSet<uint32>& GetHeldEnvCellBlocks() const { return HeldEnvCellBlocks; }
	/** Parse ac.Cine.HoldCells arguments: landblocks or cell ids in hex (a cell id names its landblock), or "off". */
	static bool ParseHeldEnvCellBlocks(const TArray<FString>& Arguments, TSet<uint32>& OutLandblocks, FString& OutError);
	/** Bumped by every bridge loss (which drops the probes with every built cell): a job built in an earlier one is void. */
	uint32 GetEnvCellSession() const { return EnvCellSession; }
	/** How many cell builds have finished this session: a progress signal, never decreasing. */
	uint64 GetEnvCellBuildCount() const { return EnvCellBuildCount; }
	/** Whether the cell's build has finished and its actors are up. */
	bool IsEnvCellRealized(uint32 FullCellId) const { return EnvCellActors.Contains(FullCellId); }
	/** What a built cell's shell draws now; false when the cell is not built. */
	bool DescribeEnvCellShell(uint32 FullCellId, FAcEnvCellShellView& OutView);

	/** True when a teleport destination is streamed enough to reveal (ADR 0012 P1 + P3
	 *  StreamingComplete accuracy): indoors, the player's current EnvCell geometry is spawned;
	 *  outdoors, the landblock's terrain heightmesh actor exists AND its scene objects + scenery
	 *  are spawned. Scene/scenery are required only when the block actually HAS them (the
	 *  manifest / bin table is the authority) -- a block with none is trivially complete, so
	 *  empty land never hangs the gate. Terrain-only was too eager: scenery streams in over
	 *  seconds (throttled 3 blocks/tick), so releasing on terrain lifted the portal-space hold
	 *  onto a still-building world (live-caught 2026-07-12). The player's own landblock is
	 *  spawned first in the scenery throttle (TickDomain) so this resolves promptly. */
	bool IsLandblockRealized(uint32 LandblockWord, bool bIndoors, uint32 FullCellId) const;
	/** True only after the destination's full terrain/scene/EnvCell window and near scenery reveal
	 *  neighborhood have realized during the current portal hold. The teleport gate uses this to keep
	 *  the existing ACK withheld while release-critical work drains; partial/pending required work is
	 *  always false. Outer scenery remains desired but is not part of this release contract. */
	bool IsPortalBulkComplete(uint32 LandblockWord) const
	{
		return LandblockWord != 0 && PortalBulkCompleteLandblock == LandblockWord;
	}
	/** Generated dungeon dressing (#3398): start building a destination landblock's dressed tiles
	 *  (idempotent). The teleport gate calls it during portal space and holds the reveal until
	 *  IsDungeonDressingReady, so a dungeon's dressing never pops in. */
	void PrefetchDungeonDressing(uint32 LandblockWord);
	bool IsDungeonDressingReady(uint32 LandblockWord);
	/** Snapshot the completely realized exterior blocks for optional downstream presentation. */
	void GetRealizedExteriorLandblocks(TSet<uint32>& OutLandblocks) const;
	/** The same set, cached: rebuilt only when the terrain / scene / scenery residency maps changed
	 *  (ResidencyRevision plus their sizes), so the per-frame consumers (water staging, biome
	 *  dressing) share one walk of the terrain actors and skip it entirely on a stationary frame
	 *  (issue #1269). */
	const TSet<uint32>& GetRealizedExteriorLandblocksCached() const;
	void PublishParticleCellAdmission(const FWorldPresentationContextV1& World, FAcParticleCells& OutCells) const;
	/** Bumped on every mutation of TerrainActors / SceneActors / SceneryActors; consumers that
	 *  derive state from realized residency (the water staging pump) key their change detection
	 *  on it. */
	uint64 GetResidencyRevision() const { return ResidencyRevision; }
	uint64 GetWaterOwnershipRevision() const { return WaterOwnershipRevision; }
	AActor* GetTerrainActorForBiome(uint32 LandblockWord) const;
	const FAcVolcanicGroundEnvelope* FindVolcanicGroundEnvelope(uint32 LandblockWord) const;
	/** Whether every static object of the landblock has spawned (an outdoor fire's kit would have). */
	bool IsLandblockSceneBuilt(uint32 LandblockWord) const { return SceneActors.Contains(LandblockWord); }
	/** Editor-proof access to the source-derived 128x128 terrain control planes. The weight
	 *  plane stores overlay blend in R and exact road coverage in G; the index plane stores
	 *  the two strongest terrain types. Shipping grass baking will consume the same payload. */
	bool ReadTerrainControlPlanesForBiomeProof(
		uint32 LandblockWord, int32& OutResolution,
		TArray<uint8>& OutIndexPlane, TArray<uint8>& OutWeightPlane);
	/** Build the exact inverse TerrainClassic state for a staged dedicated-water region. This is
	 *  preparation only: it allocates no texture/page and changes no material or visible owner. */
	bool PrepareWaterOwnershipBinding(
		const FAcWaterArtifactGroup& Artifacts, uint32 BoundLandblock,
		uint64 CandidateGeneration, FAcWaterTerrainOwnershipBindingV1& OutBinding,
		FString& OutError);
	/** A water vertex allows terrain-derived ownership where no ACWM region exists. */
	bool HasTerrainDerivedWater(uint32 LandblockWord) const;
	/** Sea on this block or a cardinal neighbour requires matching swell mesh edges. */
	bool HasSeaWater(uint32 LandblockWord) const;
	/** Issue #1164: the bilinear land weight (1 land, 0 water) and the water-weighted per-type
	 *  weight at an absolute AC position, from the 9x9 vertex types of whichever landblock contains
	 *  it. A position in a landblock without a terrain record is land with weight 0. This is the
	 *  one function both the derived coverage plane and the shore texture's B channel come from. */
	void SampleTerrainDerivedWater(double AcXcm, double AcYcm,
		float& OutLandWeight, float& OutTypeWeight) const;
	/** Issue #1164: build the exact TerrainClassic inverse for a terrain-derived water region.
	 *  Same preconditions as PrepareWaterOwnershipBinding (realized terrain, current candidate);
	 *  the coverage plane is the bilinear water weight of the 9x9 vertex types at the shipped
	 *  128 grid, validity is full, the route boundary is empty, and the shore band is the runtime
	 *  distance to land over the ACWM foam range. The binding carries the candidate's ACWM
	 *  identity so every currency/resource check stays the one the ACWM path uses. */
	bool PrepareTerrainDerivedWaterBinding(
		const FAcWaterArtifactGroup& Artifacts, uint32 BoundLandblock,
		uint64 CandidateGeneration, FAcWaterTerrainOwnershipBindingV1& OutBinding,
		FString& OutError);
	/** Issue #1164: the flat sheet a terrain-derived region renders, in absolute AC centimetres
	 *  (x, y, z). One cell is emitted per 24 m terrain cell that has at least one water-typed
	 *  corner; a water corner keeps its authored height, a land corner takes the lowest water
	 *  height among its eight neighbours (across landblock edges) so the sheet stays level under
	 *  the bank instead of climbing it, and shared vertices resolve identically in both blocks.
	 *  Triangles use the terrain's own diagonal split. False without a terrain record or when no
	 *  cell qualifies. */
	bool BuildTerrainDerivedWaterSheet(uint32 LandblockWord,
		TArray<FVector>& OutPositionsAcCm, TArray<int32>& OutTriangles) const;
	/** Issue #1581: the authored water surface height (cm, absolute AC Z == UE Z) at an absolute
	 *  AC XY, from the terrain record by the sheet rule above (a water vertex is the surface, a
	 *  land corner takes the lowest neighbouring water height), bilinear across the cell. True
	 *  only where the containing cell has a water-typed corner: this is the waterline a wading
	 *  character's body crosses. The client sinks a walker below the terrain by the cell's water
	 *  depth (0.9 m in a flooded cell, 0.45 m at a shore water vertex), so surface minus foot
	 *  height is the wading depth. Presentation only; the client stays authoritative. */
	bool GetWaterSurfaceHeightAtAcCm(double AcXcm, double AcYcm, float& OutHeightCm) const;
	/** Issue #1164: the one runtime body every terrain-derived region belongs to (all sea sheets
	 *  share one phase seed, so swell is continuous across landblock borders), and the per-landblock
	 *  region id. Both are tagged synthetic digests, never a content hash. */
	static FAcWaterDigest TerrainDerivedWaterBodyId();
	static FAcWaterDigest TerrainDerivedWaterRegionId(uint32 LandblockWord);
	/** Issue #1164: per-type wave/foam weight (0..1) the derived planes carry in the shore
	 *  texture's B channel. Deep sea is the full recipe; the shallow seas and standing fresh water
	 *  are scaled down; adjacent types ramp through the bilinear vertex blend instead of switching
	 *  recipe at a hard edge. Non-water types return 0. */
	static float TerrainDerivedWaterTypeWeight(uint8 TerrainType);
	/** Issue #1164: the derived shore band quantizes distance-to-land over this range, the same
	 *  800 cm the ACWM reader uses (AcWaterArtifacts.cpp), so a derived edge fades like an ACWM one. */
	static constexpr int32 TerrainDerivedShoreBandCm = 800;
	/** One vertex of the terrain-derived sheet (grid coordinates may run one past the block edge
	 *  into the neighbour). False when the vertex is land with no water neighbour. */
	bool ResolveWaterSheetVertexZ(int32 LbX, int32 LbY, int32 GX, int32 GY,
		float& OutSheetZcm, bool& bOutWaterVertex) const;
	/** Reject a prepared binding after stream replacement/loss or artifact/candidate change. */
	bool IsWaterOwnershipBindingCurrent(
		const FAcWaterTerrainOwnershipBindingV1& Binding,
		const FAcWaterArtifactGroup& Artifacts, uint64 CandidateGeneration) const;
	/** Allocate and retain exact coverage/validity and route-boundary textures for a current
	 *  prepared binding. Resources remain unbound from the terrain MID in P2D. */
	bool StageWaterOwnershipResources(
		const FAcWaterTerrainOwnershipBindingV1& Binding,
		const FAcWaterArtifactGroup& Artifacts, uint64 CandidateGeneration,
		FString& OutError);
	/** Atomically cut the validated ACWM water fraction out of the terrain material. The
	 *  dedicated surface must already be staged and hidden; failure leaves TerrainClassic visible. */
	bool CommitWaterOwnershipBinding(
		const FAcWaterTerrainOwnershipBindingV1& Binding,
		const FAcWaterArtifactGroup& Artifacts, uint64 CandidateGeneration,
		FString& OutError);
	/** Restore TerrainClassic before the dedicated owner is hidden or destroyed. */
	bool RestoreWaterOwnershipBinding(
		const FAcWaterTerrainOwnershipBindingV1& Binding, FString& OutError);
	bool CanRestoreWaterOwnershipBinding(
		const FAcWaterTerrainOwnershipBindingV1& Binding);
	bool IsWaterOwnershipDedicated(const FAcWaterTerrainOwnershipBindingV1& Binding) const;
	bool GetWaterOwnershipTextures(
		const FAcWaterTerrainOwnershipBindingV1& Binding,
		UTexture2D*& OutCoverageValidity, UTexture2D*& OutRouteBoundary,
		UTexture2D*& OutShoreDistance, TConstArrayView<uint8>& OutSurfProximity) const;
	/** Generation-tagged release of TerrainClassic resources. Returns false and retains state if the MID cannot be restored. */
	bool ReleaseWaterOwnershipResources(const FAcWaterTerrainOwnershipBindingV1& Binding);
	bool HasWaterOwnershipResources(const FAcWaterTerrainOwnershipBindingV1& Binding) const;
	int32 GetWaterOwnershipResourceCount() const { return WaterOwnershipResourceStates.Num(); }
	/** Runtime cardinal neighbor ownership for a bound landblock as (-X, +X, -Y, +Y), each
	 *  1.0 if that neighbor is a dedicated water owner and 0.0 otherwise (Classic/absent).
	 *  ADR 0031 P3A drives the water wave route-motion taper from these flags. */
	FLinearColor GetWaterNeighborOwners(uint32 BoundLandblock) const;
	/** Bilinear terrain height (cm) from the authored world height table at an absolute AC XY
	 *  (cm). False when the landblock's terrain record is unavailable. Game thread. ADR 0041 s5
	 *  water staging uses it to reject reconstruction artifacts that hover above the land. */
	bool GetTerrainHeightAtAcCm(double AcXcm, double AcYcm, float& OutHeightCm) const;
	/** A landblock's terrain vertex (0..8 along AC x/y): UE cm height, type; false without a record (#4719). */
	bool GetTerrainVertex(uint32 LandblockWord, int32 VertexX, int32 VertexY, float& OutHeightCm, uint8& OutType) const;
	uint32 GetOriginalViewSurfaceCode(uint32 LandblockWord, int32 X, int32 Y, int32 Step) const;
	void VisitOriginalViewPlacements(uint32 LandblockWord, TFunctionRef<void(const FAcScenePlacement&, bool)> Visit);
	const FAcDatMesh* ResolveDatOutdoorMesh(uint32 ModelId);
	/** How far visible road paving stands above the client's terrain at a world point in (or beside)
	 *  an outdoor landblock: the largest stone rise there, and the terrain's world Z under that stone.
	 *  False where no realized, visible paving reaches the point. Remastered paving stands a few
	 *  centimetres proud of the terrain, so an object resting on the road lifts onto it (#2753).
	 *  Game thread. */
	bool FindRoadPavingRise(uint32 Landblock, const FVector& WorldPoint, double& OutRiseCm,
		double& OutGroundZ) const;
	/** Water is the sole lifecycle sink. A false Unrealizing acknowledgement triggers the
	 *  streamer's already-armed owner-bit revoke before actor destruction. */
	void SetWaterLifecycleSink(
		TFunction<bool(const FAcWaterLandblockLifecycleEventV1&)> InSink);
	void ClearWaterLifecycleSink();

#if WITH_DEV_AUTOMATION_TESTS
	void SetTerrainActorForWaterTesting(
		uint32 BoundLandblock, AActor* Actor, uint64 StreamGeneration);
	void ClearTerrainActorForWaterTesting(uint32 BoundLandblock);
	static bool BuildWaterOwnershipBindingForTesting(
		const FAcWaterArtifactGroup& Artifacts, uint32 BoundLandblock,
		uint64 CandidateGeneration, uint64 StreamGeneration, uint64 OwnerEpoch,
		FAcWaterTerrainOwnershipBindingV1& OutBinding, FString& OutError);
	static bool BuildWaterOwnershipResourcePlanesForTesting(
		const FAcWaterTerrainOwnershipBindingV1& Binding,
		TArray<uint8>& OutCoverageValidity, TArray<uint8>& OutRouteBoundary,
		TArray<uint8>& OutShoreBand, FString& OutError);
	bool BuildPaddedWaterOwnershipPlanesForTesting(
		const FAcWaterTerrainOwnershipBindingV1& Binding, const FAcWaterArtifactGroup& Artifacts,
		TArray<uint8>& OutCoverageValidity, TArray<uint8>& OutRouteBoundary,
		TArray<uint8>& OutShoreBand, FString& OutError);
	/** Issue #1164: install a synthetic terrain world (height table + one 9x9 record per call) so
	 *  the terrain-derived water planes and sheet can be exercised without terrain_world.bin. */
	void SetTerrainWorldForWaterTesting(int32 VertexDim, float CellSizeM,
		const TArray<float>& HeightTableMeters);
	void SetTerrainRecordForWaterTesting(uint32 LandblockWord,
		const TArray<uint8>& HeightIndices, const TArray<uint8>& TerrainTypes);
#endif

	/** Issue #1102 / #1118: the ownership textures carry a neighbour gutter of this many texels on
	 *  every side (side GridSide + 2 * gutter). One mesh cell (16 texels at grid 128) plus one, so
	 *  the dedicated surface's trough-floor scan (+-1 cell, bilinear taps on texel boundaries) reads
	 *  real neighbour data at a tile border and both tiles classify a shared vertex identically. */
	static constexpr int32 WaterOwnershipGutterTexels = 17;
	static int32 WaterOwnershipGutter(uint32 GridSide)
	{
		return FMath::Min(WaterOwnershipGutterTexels,
			static_cast<int32>(FMath::Max<uint32>(1u, GridSide)));
	}
	/** Issue #1118: the dedicated surface's trough-floor scan assumes the shipped ownership grid
	 *  (128 texels per block = 16 per mesh cell, taps two texels apart, a full 17-texel gutter).
	 *  The parser accepts any grid up to 128, so the scan is enabled per binding through the
	 *  WaterTroughScanValid material scalar only when the grid matches; any other grid floors
	 *  every vertex (safe, troughs clipped). */
	static constexpr uint32 WaterTroughScanGridSide = 128u;
	static bool IsWaterTroughScanCompatible(uint32 GridSide)
	{
		return GridSide == WaterTroughScanGridSide &&
			WaterOwnershipGutter(GridSide) == WaterOwnershipGutterTexels;
	}

	/** Issue #1119: the shore texture is RGBA8 (R8G8 before #1164) -- R is the ACWM ShoreBand (0 =
	 *  shoreline, 255 = far), B the per-type wave/foam weight, A the impassable depth ramp, and
	 *  G is a runtime SHORE-PROXIMITY plane built from the terrain types: 255 on the terrain
	 *  waterline (the 0.5 contour of the bilinear land weight over the 9x9 vertex types), falling
	 *  linearly to 0 WaterLandProximityReachTexels away (1.5 mesh cells = 36 m at grid 128). It is
	 *  the distance the dedicated shore foam runs its wash along and the gate that keeps foam off an
	 *  edge of the dedicated mesh that ends inside a body (classic water beyond it: the #1102
	 *  fringe, a 0x10 channel inside 0x12 shallows -- no terrain waterline nearby, so G ~ 0). The
	 *  offline ShoreBand cannot serve either role: the ACWM mask is 0x10-only, so every 0x10/0x12
	 *  boundary reads as a shoreline there, and its distances saturate within a metre or two.
	 *  Authored water is the contiguous terrain type range 0x10 WaterRunning .. 0x14 WaterDeepSea
	 *  (issue #1118, M_AcTerrainSplat) plus 0x16 FauxWaterRunning, the waterfall pools (issue #1164
	 *  live inspection; 0x15 between them is forestfloor). 0x17 SeaSlime is a rock texture, not water. */
	static constexpr int32 WaterLandProximityReachTexels = 24;
	static constexpr uint8 WaterTerrainTypeFirst = 0x10;
	static constexpr uint8 WaterTerrainTypeLast = 0x14;
	static constexpr uint8 FauxWaterTerrainType = 0x16;
	static bool IsWaterTerrainType(uint8 TerrainType)
	{
		return (TerrainType >= WaterTerrainTypeFirst && TerrainType <= WaterTerrainTypeLast) ||
			TerrainType == FauxWaterTerrainType;
	}
	/** Pure: the padded (PaddedSide^2) proximity plane from shoreline sample positions given in
	 *  padded texel coordinates. Texel centres are sampled; 255 at distance 0, 0 at the reach. */
	static void BuildWaterLandProximityPlane(
		int32 PaddedSide, const TArray<FVector2f>& ShorelineTexels, TArray<uint8>& OutPlane);
	/** Issue #7686: marsh/mud water-tint affinity (0..1) for a non-water AC terrain type. */
	static float WaterMarshWeightForTerrainType(uint8 TerrainType);
	/** Issue #1102: block box -> ownership texture UV. The textures carry a WaterOwnershipGutter
	 *  neighbour gutter G (side M = GridSide + 2G), so the block maps to the padded interior
	 *  [G/M, 1 - G/M]; both the terrain cut and the dedicated surface must use this exact mapping. */
	static void ComputeWaterOwnershipUv(
		const FAcWaterTerrainOwnershipBindingV1& Binding,
		FLinearColor& OutScale, FLinearColor& OutOffset);

	/** Resolve the explicitly authored SeenOutside flag without treating missing data as enclosed. */
	bool TryGetCellSeenOutside(uint32 FullCellId, bool& bOutSeenOutside);
	/** Classify the player cell and publish this tick's world presentation context. */
	FWorldPresentationContextV1 PublishWorldPresentationContext(
		const FAcCoherentPresentationFrameV1& Presentation);

	/** Sample the nearest client-authored terrain vertex at an AC landblock-local position. */
	bool SampleTerrainType(uint32 LandblockWord, const FVector& AcLocalOrigin, uint8& OutType) const;
	/** Sample the complete raw terrain word. ADR 0025 P4 needs both the type bits (2..6) and
	 *  scene-slot bits (11..15) to select the retail ambient STB. */
	bool SampleTerrainWord(uint32 LandblockWord, const FVector& AcLocalOrigin, uint16& OutWord) const;

	/** Build the ADR 0016 snow-settling gate around CenterWord. Each output texel is snow-climate
	 *  terrain blend x baked sky exposure. The atlas is row-major in AC +Y and spans
	 *  (2*Radius+1) landblocks on each axis. Missing control data fails closed (no snow); missing
	 *  coverage or an invalid/incomplete v3 manifest fails dry. Game-thread only because the
	 *  streamed blob handles are seeked. */
	bool BuildSnowGate(uint32 CenterWord, int32 Radius, int32 TexelsPerBlock,
		float ClimateOverride, TArray<uint8>& OutGate);
	/** True when the control manifest contains this landblock. Distinguishes a nonexistent
	 *  world-edge word from a present tile whose data is temporarily unreadable. */
	bool HasSnowGateLandblock(uint32 LandblockWord) const;
	/** Build the same authored snow-climate blend without baked roof coverage. Static-object
	 *  history uses this once per landblock because its material applies ACCV coverage per pixel;
	 *  applying coverage again at the placement origin lets a building's own roof starve its
	 *  exposed roof surfaces. */
	bool BuildSnowClimateGate(uint32 CenterWord, int32 Radius, int32 TexelsPerBlock,
		float ClimateOverride, TArray<uint8>& OutGate);
	/** Resolve one landblock-local semantic sample from the authoritative control/coverage bytes.
	 *  Missing control or an expected-but-unreadable coverage record fails closed.
	 *  OutTerrainType is the dominant RegionDesc terrain-type byte (base or overlay). */
	bool TrySampleEnvironmentSurface(uint32 LandblockWord, const FVector& AcLocalOrigin,
		float ClimateOverride, float& OutSnowClimate, float& OutSkyExposure,
		float& OutRoadWeight, uint8& OutTerrainType);
	bool IsCoverageWorldValid() const;

	/** Bind the current absolute-world snow-depth window to every resident terrain MID and remember
	 *  it for landblocks streamed later. Scale/Offset map absolute UE XY centimetres to buffer UV. */
	void SetSnowAccumulationBuffer(class UTexture* Texture, const FLinearColor& Scale,
		const FLinearColor& Offset);

	/** ADR 0027 P3-A: rebind the TerrainArray parameter on every resident per-landblock terrain MID
	 *  (and the shared region MID) from the asset library's current SplatArray. Subscribed to
	 *  UAcAssetLibrary::OnTerrainSplatArrayChanged so a World Art rendition commit refreshes
	 *  already-resident terrain; blocks streamed afterwards read the new SplatArray at spawn. */
	void RefreshTerrainSplatArray();
	// Re-apply the ac.turf.* dials to every resident terrain instance (surfaces revision 18).
	void RefreshTurfDials();

	/** Keep the dense Ultra snow shell resident only in the active accumulation window. The shell
	 *  is created lazily from terrain section 0 and released when snow sleeps or quality falls. */
	void SetSnowShellWindow(bool bActive, uint32 CenterWord, int32 Radius);
	/** Change-driven P6A static-snow update. Mode 0 forces dry, 1 uses conservative fallback,
	 *  and 2 consumes History. Returns false while the placement is not streamed/bound. */
	bool SetStaticSurfaceSnowHistory(uint32 LandblockWord, uint32 PlacementId, float History, uint8 Mode);
	/** Refresh Out only when the binding revision changes; steady frames are O(1). */
	bool GetStaticSurfaceSnowPlacementChanges(uint64& InOutRevision, bool& bOutFullSnapshot,
		TArray<FAcStaticSnowPlacementSample>& OutUpserts, TArray<uint64>& OutRemovedKeys);
	/** Refreshes only when original static-snow component lifetimes change. */
	bool GetBiomeOriginalMotionBindings(uint64& InOutRevision,
		TArray<FBiomeOriginalMotionBindingV1>& OutBindings) const;
	/** Generation-tagged WorldStreamer-owned material mutation; stale bindings reject. */
	bool SetBiomeOriginalMotion(const FBiomeOriginalMotionBindingV1& Binding,
		float Strength, float Archetype);

	/** Wrap every lit material slot on a streamed/live mesh with the landblock's baked coverage binding.
	 *  The wrapper parent remains the existing shared/palette/override material, so texture and palette
	 *  overrides stay intact. Repeated calls and landblock crossings are idempotent. A slot wearing a
	 *  component-owned MID (IsComponentOwnedMaterial) is left to its owner. */
	void ApplySurfaceWeatherMaterials(UMeshComponent* Mesh, uint32 LandblockWord,
		float ResponseStrength = DefaultObjectWeatherResponseStrength, uint8 SnowBindingClass = 0,
		uint32 ContextGfxDid = 0, uint32 MaterialType = 0, uint32 MaterialFlags = 0,
		uint32 InstanceKey = 0, float BiomeMotionStrength = 0.0f,
		float BiomeMotionArchetype = 0.0f);
	/** True for a MID a presentation component made for one of its own slots (a forge's heat, a
	 *  banner's per-instance parameters). Its owner drives it every frame, so a wrapper copied from it
	 *  would freeze it; an owner that wants weather binds its MID itself (BindOwnedExteriorWeather). */
	static bool IsComponentOwnedMaterial(const UMaterialInterface* Material);
	/** Gives Owner its own copy (outer Owner) of each shared MID still on Mesh that carries the surface weather
	 *  stage, so a value written for one actor (its snow history, its indoor response) reaches no other actor
	 *  wearing the shared cached instance (#7384). A wrapper this streamer made, a component-owned MID, a dissolve
	 *  override and a MID already Owner's are left as they are. */
	void OwnSharedSurfaceWeatherMaterials(UMeshComponent& Mesh, UObject& Owner) const;
	/** True for a MID one actor's weather may be written on: Owner's own copy or a wrapper this streamer made
	 *  (keyed on the actor). A shared cached MID is not. */
	static bool IsActorSurfaceWeatherMaterial(const UMaterialInterface& Material, const UObject& Owner);
	/** Rebase a component already carrying weather wrappers to the active shader generation using
	 *  the exact stable-source metadata captured when each wrapper was created. */
	void RefreshSurfaceWeatherMaterialsForTier(UMeshComponent* Mesh);
	/** Release weather wrappers owned by one mirrored object when it despawns. */
	void ReleaseSurfaceWeatherInstance(uint32 InstanceKey);

	/** Visual-conformance offline capture (STAGE T5): generate terrain actors for a landblock
	 *  neighbourhood directly from the loaded blobs, with NO live bridge/server, so a deterministic
	 *  screenshot harness can frame a known area. Driven by the `ac.TerrainProofSpawn` console command.
	 *  Uses the same SpawnTerrainGenerated path production streaming uses (no second code path). */
	void DebugSpawnNeighborhood(uint32 CenterWord, int32 Radius);
	/** Destroy all generated terrain actors spawned above (console: `ac.TerrainProofClear`). */
	void DebugClearGeneratedTerrain();

	// --- Terrain geometry source for the meshrep precompute walker (issue #1182) ---
	/** Load the terrain blobs (terrain_world.bin, landblock_terrain_cut.bin) on an instance that
	 *  has NO subsystem, so BuildTerrainRepresentationGeometry can run in a commandlet. Returns
	 *  false when the world blob is absent. Pair with ShutdownTerrainGeometrySource. */
	bool InitializeTerrainGeometrySource();
	void ShutdownTerrainGeometrySource();
	/** Every landblock word the loaded world blob carries, ascending. */
	void GetTerrainLandblockWords(TArray<uint32>& OutWords) const;
	/** The positions/indices and carve cells SpawnTerrainGenerated hands KickTerrainMeshRepresentation
	 *  for this block -- the exact disk-cache hash input. False when the block has no terrain record
	 *  or its cells did not read. */
	bool BuildTerrainRepresentationGeometry(uint32 LandblockWord,
		TArray<FVector3f>& OutPositions, TArray<uint32>& OutIndices,
		TArray<AcTerrainMeshRep::FTerrainCarveCell>& OutCarveCells);
	/** The block's EnvCells in its terrain mesh's frame, which the terrain distance field carves
	 *  out of its closed slab (#4021). Reads the cells without changing the resident set. False when
	 *  the block's cells did not read. */
	bool GatherTerrainCarveCells(uint32 LandblockWord, TArray<AcTerrainMeshRep::FTerrainCarveCell>& OutCells) const;
	/** The rendered ground of a landblock (its terrain cut, AC-local cm), decoded once and shared by
	 *  road paving and the ground-cover cutout. Null for an uncut block. Game thread. */
	TSharedPtr<const FAcTerrainGroundCoverage> FindTerrainGround(uint32 LandblockWord);
	/** Trace the mouse cursor (camera-center fallback) and log exact terrain heights and slope gates. */
	void DebugInspectTerrainSlope();
	/** Log every nominated thermal candidate per landblock and the live nearest pool (density review). */
	void DumpVolcanicThermalLights() const;

	// --- Cold-stream profiler (ac.stream.Profile / ac.stream.DumpStats; ADR 0012 "no measured
	// stream time") --- baselines the PIE cold-entry stall: for each spawn system, the wall time in
	// its spawn loop, how much of that was blocking LoadObject (a delta on UAcAssetLibrary's
	// counters), and the actor/block count realized. TickDomain accumulates these when the CVar is
	// set; DumpStreamProfile logs the running totals (and optionally resets them).
	enum { PROF_TERRAIN = 0, PROF_SCENE, PROF_SCENERY, PROF_ENVCELL, PROF_COUNT };
	struct FAcStreamProf
	{
		double SpawnSeconds = 0.0; // wall time in this system's spawn loop (INCLUDES nested LoadObject)
		double LoadSeconds = 0.0;  // of which, blocking LoadObject (UAcAssetLibrary::ProfLoadSeconds delta)
		int32  Spawns = 0;         // actors (terrain/envcell) or blocks (scene/scenery) realized
		int32  Loads = 0;          // blocking LoadObject calls attributed to this system
	};
	/** Log cumulative per-system stream cost; reset the totals when bReset (console command does). */
	void DumpStreamProfile(bool bReset);

	/** Bind every gate-carrying slot of an authored kit's exterior parts, or of an authored prop's
	 *  parts, to the native shell's or source object's weather wrapper and enable their
	 *  AuthoredExterior response (#2770). Unbound parts stay dry: they have no landblock coverage,
	 *  and interiors share some of the finishes. Parts with no gated finish are left as they are. */
	void BindAuthoredExteriorWeather(TConstArrayView<UStaticMeshComponent*> Parts,
		UMaterialInterface* NativeWrapper, FName Identity);
	/** For an owner that draws parts over a placed object: bind the parts' gated finishes to the weather wrapper
	 *  Source (the placement's own mesh) wears, when it wears one -- a static placement. A mirrored object's own
	 *  weather pass wraps them instead, and with no streamer (an editor preview) they stay dry. */
	static void BindPlacedPartsWeather(const UMeshComponent& Source, TConstArrayView<UStaticMeshComponent*> Parts,
		FName Identity);
	/** Give a part drawn for a placed static (a split composite's part, #4476) the weather the static wears:
	 *  its wrapper's landblock coverage, response and snow class, and its placement's static snow. A mirrored
	 *  object's own weather pass wraps its parts, and a source wearing no wrapper leaves the part as it is. */
	void ShareStaticSurfaceWeather(const UMeshComponent& Source, UMeshComponent& Part);
	/** Wrap a presentation owner's replacement surface in the replaced slot's native weather when its
	 *  finish carries the AuthoredExterior gate (#2770). A generated building detail slot wears a
	 *  detail-master MID rather than the native wrapper, so the hidden shell's wrapper stands in. */
	UMaterialInstanceDynamic* BindPresentationSurfaceWeather(UMeshComponent& Visual, int32 Slot,
		UMaterialInterface* Original);
	/** Give an owner's own MID of a gate-carrying finish the native wrapper's coverage and response, and
	 *  enable its AuthoredExterior response (#2770). For a finish whose MID carries per-instance
	 *  parameters (a banner), which a weather wrapper cannot sit over. False leaves it dry. */
	bool BindOwnedExteriorWeather(UMaterialInstanceDynamic& Owned, UMaterialInterface* NativeWrapper);
	/** The key of a current weather wrapper. An owner that sets a slot's wrapper aside under its own
	 *  material keeps it, and the wrapper's source, to rebuild the wrapper after a tier change. */
	bool GetSurfaceWeatherKey(const UMaterialInterface* Wrapper, FAcWeatherMaterialKey& OutKey) const;
	/** Rebuild a set-aside wrapper (see GetSurfaceWeatherKey) at the current surface shader tier;
	 *  null when it is already current or cannot be rebuilt. */
	UMaterialInstanceDynamic* RefreshSetAsideSurfaceWeather(UMaterialInterface& Wrapper, const FAcWeatherMaterialKey& Key);
	/** The material a weather wrapper stands for, or null when Material is not one of ours. */
	UMaterialInterface* GetSurfaceWeatherSource(const UMaterialInterface* Material) const;
	/** Material is one of our wrappers built for the current surface shader tier. */
	bool IsCurrentSurfaceWeather(const UMaterialInterface* Material) const;

private:
	static constexpr float DefaultObjectWeatherResponseStrength = 0.95f;
	friend class FAcSandEntrance;
	friend class FAcTerrainWaterRenditionParticipant;
	friend class FAcWorldStreamerBindingRetirementTest;
	friend class FAcWorldStreamerWeatherPruningTest;
	friend class FAcWorldStreamerSceneryLifecycleTest;
	friend class FAcWorldStreamerSteadyStateTest;
	friend class FAcWorldStreamerOriginRetirementTest;
	friend class FAcWorldStreamerEnvCellRetirementTest;
	friend class FAcWorldTeardownSkipsRedundantDestroyTest;
	friend class FAcNativeParticleRoomAdmissionTest;
	friend class FAcWorldStreamerInteriorAmbientTest;
	friend class FAcWorldStreamerDepthNudgeTest;
	friend class FAcOriginalViewTerrainCutTest;
	friend class FAcWorldStreamerBuildingCellTest;
	friend class FAcOlthoiWholeRoomLightTest;
	friend class FAcStaticSnowBindingDeltaTest;
	friend class FAcSmithExteriorTest;
	friend class FAcAuthoredSurfaceTierTest;
	friend class FAcMirroredStaticWeatherTest;
	friend class FAcSharedStaticWeatherTest;
	friend class FAcActorWeatherOwnershipTest;
	void RegisterWaterRenditionParticipant();
	void UnregisterWaterRenditionParticipant();
	bool PublishWaterLifecycle(
		EAcWaterLandblockLifecycleV1 Kind, uint32 Landblock, uint64 StreamGeneration);
	static bool BuildWaterOwnershipBinding(
		const FAcWaterArtifactGroup& Artifacts, uint32 BoundLandblock,
		uint64 CandidateGeneration, uint64 StreamGeneration, uint64 OwnerEpoch,
		FAcWaterTerrainOwnershipBindingV1& OutBinding, FString& OutError);
	static bool BuildWaterOwnershipResourcePlanes(
		const FAcWaterTerrainOwnershipBindingV1& Binding,
		TArray<uint8>& OutCoverageValidity, TArray<uint8>& OutRouteBoundary,
		TArray<uint8>& OutShoreBand, FString& OutError);
	// Issue #1102: (GridSide + 2G)^2 planes = the exact block planes plus a G-texel gutter
	// (WaterOwnershipGutter) copied from the eight neighbour ACWM regions, so bilinear and blurred
	// reads agree across landblock joints and the #1118 trough-floor scan sees a full cell of
	// neighbour. Issue #1164: a neighbour (or the bound block itself) without an ACWM region takes
	// its TERRAIN-DERIVED planes when its record carries water, else it is land (coverage 0,
	// validity 0, shore 255). OutTypeWeight is the per-texel wave/foam weight (255 on every ACWM
	// texel, the per-type weight on derived ones).
	bool BuildPaddedWaterOwnershipPlanes(
		const FAcWaterTerrainOwnershipBindingV1& Binding, const FAcWaterArtifactGroup& Artifacts,
		TArray<uint8>& OutCoverageValidity, TArray<uint8>& OutRouteBoundary,
		TArray<uint8>& OutShoreBand, TArray<uint8>& OutTypeWeight, FString& OutError) const;
	uint64 AllocateTerrainStreamGeneration();
	uint64 AllocateWaterOwnerEpoch();
	void RemoveWaterOwnershipResources(uint32 BoundLandblock);
	struct FAcWaterOwnershipResourceState
	{
		FAcWaterDigest AcwmArtifactIdentity;
		uint64 CandidateGeneration = 0;
		uint64 StreamGeneration = 0;
		uint64 OwnerEpoch = 0;
		bool bDedicated = false;
		TArray<uint8> SurfProximity;
		TWeakObjectPtr<UMeshComponent> TerrainSurface;
	};
	UMaterialInstanceDynamic* ResolveWaterTerrainMid(uint32 BoundLandblock, FAcWaterOwnershipResourceState& State);
	/** Issue #1119: the terrain waterline of the bound landblock and its eight neighbours as
	 *  padded ownership-texel centres: every texel where the bilinear land weight (1 at a
	 *  land-typed vertex, 0 at a water-typed one) crosses 0.5 against its right or lower
	 *  neighbour. A missing bound block gives no samples (offshore). On a known block, a
	 *  missing neighbour counts as land so the boundary still forms a waterline. */
	void CollectWaterShorelineTexels(
		const FAcWaterTerrainOwnershipBindingV1& Binding, TArray<FVector2f>& OutTexels) const;
	bool WriteWaterOwnershipMaterialState(
		const FAcWaterTerrainOwnershipBindingV1& Binding,
		FAcWaterOwnershipResourceState& State, bool bDedicated, FString& OutError);
	AActor* SpawnTerrain(uint32 LandblockWord, bool* bOutDefinitiveAssetFailure = nullptr);

	// --- Terrain runtime mesh representation (issue #1015 / ADR 0041) ---
	// Generated terrain landblocks are real transient UStaticMeshes so the runtime distance-field /
	// Lumen-card generation (MattekarMeshRepresentation) can cover terrain. The embree build runs on
	// a background task (first visit; later visits load the ADR 0041 s4 disk cache); the completed
	// representation is attached on the game thread and the component's render state recreated so
	// the new proxy registers it with the Lumen scene. Inert while the default-off generation cvars
	// are off: no task is ever kicked and terrain behaves exactly as before.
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
	void KickTerrainMeshRepresentation(uint32 LandblockWord, class UStaticMeshComponent* Component,
		UStaticMesh* Mesh, TArray<FVector3f>&& Positions, TArray<uint32>&& Indices,
		TArray<AcTerrainMeshRep::FTerrainCarveCell>&& CarveCells);
	void DrainTerrainMeshRepresentation();
	uint64 GetTerrainDistanceFieldBulkBytes(const AActor& Actor) const;
	/** Re-apply ac.InteriorCellAmbient to every spawned interior EnvCell mesh when the cvar
	 *  changes (spawns read it once); cheap no-op when unchanged. */
	void ReapplyEnvCellInteriorAmbient();
	/** Light mirrored objects for where they stand (AcOccupantLighting.h): every object in a building
	 *  interior takes the room's constant ambient (ac.InteriorObjectAmbient), occupants outdoors the
	 *  night glow (ac.NightCharacterAmbient), and occupants in a dungeon their own flat ambient
	 *  (ac.CharacterDungeonAmbientScale); each is restored when they leave. Runs every tick: parts
	 *  are rebuilt as outfits and wielded items change. */
	void ReapplyMirroredOccupantLighting(const struct FAcCoherentPresentationFrameV1& Presentation);
	// Re-folds ac.EnvCellDepthNudgeMm into every resident cell shell's transform, so the shared-wall
	// separation can be tuned and A/B'd live instead of only on the next stream-in.
	void ReapplyEnvCellDepthNudge();
	/** Record a nudged shell's unshrunk spawn transform (see ShellSpawnTransforms). */
	void RecordShellSpawnTransform(AActor& Shell, const FTransform& SpawnTransform);
	/** A shell's recorded unshrunk spawn transform in the world's current coordinates; false
	 *  (OutTransform untouched) when none is recorded. */
	bool FindShellSpawnTransform(AActor& Shell, FTransform& OutTransform) const; // the map's weak key needs non-const
	// Full-world runtime-generated terrain (ADR 0003): parse the streamed blobs and build a landblock's
	// heightmesh + per-landblock control textures + splat MID on stream-in, reusing M_AcTerrainSplat.
	void LoadTerrainWorld();
	bool BuildSnowGateInternal(uint32 CenterWord, int32 Radius, int32 TexelsPerBlock,
		bool bApplyCoverage, float ClimateOverride, TArray<uint8>& OutGate);
	struct FAcEnvironmentSurfaceSemanticTile
	{
		TArray<uint8> IndexPlane;
		TArray<uint8> WeightPlane;
		TArray<uint8> CoveragePlane;
		uint64 LastUseSerial = 0;
		bool bValid = false;
		bool bCoverageRecordPresent = false;
	};
	const FAcEnvironmentSurfaceSemanticTile* ResolveEnvironmentSurfaceSemanticTile(
		uint32 LandblockWord);
	// Terrain cutout (ADR 0003): load the per-landblock land-cell cut bitmask so
	// SpawnTerrainGenerated can carve the heightmesh out under surface buildings (their own floor is the
	// visible ground, matching acclient). Absent blob -> empty map -> full heightmesh (pre-cutout).
	void LoadTerrainCutMask();
	// Baked sky-coverage SDF (ADR 0016 P1): load landblock_coverage.bin so SpawnTerrainGenerated can bind a
	// per-landblock "sky openness" texture to the terrain MID, gating the weather surface response (wet /
	// puddles) so ground under a roof/overhang stays dry. Absent blob -> empty map -> everything fully open.
	void LoadCoverageWorld();
	AActor* SpawnTerrainGenerated(uint32 LandblockWord);
	// SpawnTerrainGenerated phases, called only from it in this order: the control-plane textures
	// (uniform fast path or the neighbour-padded plane), the per-landblock splat MID, and the volcanic
	// thermal-light nomination from the unpadded planes (AcWorldStreamerVolcanicGround.cpp).
	void BuildGeneratedTerrainControlTextures(uint32 LandblockWord, int32 LbX, int32 LbY, int32 ControlPadding,
		UTexture2D*& OutIdxTex, UTexture2D*& OutWtTex, bool& bOutPadded, TArray<uint8>& OutThermalIdx,
		TArray<uint8>& OutThermalWt, int32& OutThermalControlRes, TArray<uint8>* OutPaddedIdx = nullptr);
	void BindGeneratedTerrainSplatMaterial(uint32 LandblockWord, int32 LbX, int32 LbY, AActor* Actor,
		UStaticMeshComponent* TerrainComponent, UTexture2D* IdxTex, UTexture2D* WtTex, bool bPadded,
		int32 ControlPadding);
	void NominateVolcanicThermalLightCandidates(uint32 LandblockWord, int32 LbX, int32 LbY,
		const AcTerrainMeshRep::FTerrainLandblockGeometry& Geometry, const TArray<uint8>& ThermalIdx,
		const TArray<uint8>& ThermalWt, int32 ThermalControlRes);
	/** The block's rendered geometry (grid or building-clipped) plus the full grid, with no actor or
	 *  RHI involved; SpawnTerrainGenerated and the precompute walker share it. */
	bool BuildTerrainLandblockGeometry(uint32 LandblockWord,
		AcTerrainMeshRep::FTerrainLandblockGeometry& OutGeometry);
	/** The block's clipped terrain triangles as landblock-local (x, y) metre pairs, three per
	 *  triangle, straight from landblock_terrain_cut.bin. False for an uncut block or a bad entry. */
	bool ReadTerrainCutPlan(uint32 LandblockWord, TArray<float>& OutMetres);
	void RefreshVolcanicThermalLights(const FVector& PlayerUeLocation, bool bHavePlayerPose);
	void RemoveVolcanicThermalLightCandidates(uint32 LandblockWord);
	void EnsureSnowShellForTerrain(uint32 LandblockWord, AActor* Actor);
	// Dungeon/interior EnvCell streaming (ADR 0003 P3): load the geometry map + per-cell manifest, and
	// spawn the geometry mesh for a cell on stream-in (streamed by the player's cell PVS).
	void LoadEnvCellManifest();
	void ApplyEnvCellSurfaces(UStaticMeshComponent* Mesh, uint32 ShapeKey, const TArray<uint32>& Surfaces);
	// Incremental build helpers (ADR 0014 P2b/P4): each returns true only when the block/cell is
	// COMPLETELY realized and keyed into its actor map. A zero deadline is unbounded; otherwise the
	// helper advances at least one actor and yields once the deadline is reached. Partial actors live
	// in private pending maps and therefore never satisfy IsLandblockRealized. This preserves
	// "spawned == resident" for portal release while allowing ordinary movement to obey its frame budget.
	bool AdvanceEnvCell(uint32 FullCellId, double DeadlineSeconds);
	void CancelPendingEnvCell(uint32 FullCellId);
	void LoadLandblockObjectMap();
	/** The landblock statics standing inside this EnvCell (landblock_object_cells.bin). Reads the
	 *  block's placements without caching them when its scene objects are not in the window. */
	void FindSceneObjectsInCell(uint32 FullCellId, TArray<FAcScenePlacement>& OutStatics);
	bool AdvanceSceneObjects(uint32 LandblockWord, double DeadlineSeconds);
	void CancelPendingSceneObjects(uint32 LandblockWord);
	void LoadLandblockSceneryMap();
	bool AdvanceScenery(uint32 LandblockWord, double DeadlineSeconds);
	void CancelPendingScenery(uint32 LandblockWord);
	// Kick async loads for every placement's mesh; true only when all are resident-or-absent (none still
	// loading). Gate a block's spawn on this so it appears complete, not half-built (ADR 0014 P2b).
	bool PlacementMeshesReady(uint32 LandblockWord, const TArray<FAcScenePlacement>& Placements);
	// Mark a building placement's shell before its mesh is first requested, with its rooms: the
	// cells of its landblock that share its frame (a building's cells do), in its mesh space.
	void MarkBuildingShell(uint32 LandblockWord, const FAcScenePlacement& Building);
	// False when the landblock's cells could not be read (the rooms are then unknown).
	bool GatherBuildingShellRooms(uint32 LandblockWord, const FAcScenePlacement& Building,
		TArray<FAcShellRoom>& OutRooms) const;
	/** Keep this list's models resident this frame; Cache holds the list's distinct models keyed by CacheKey. */
	void TouchPlacementMeshResidency(uint32 CacheKey, const TArray<FAcScenePlacement>& Placements,
		TMap<uint32, FAcDistinctPlacementModels>& Cache);
	static const TArray<uint32>& DistinctPlacementModels(uint32 CacheKey,
		const TArray<FAcScenePlacement>& Placements, TMap<uint32, FAcDistinctPlacementModels>& Cache);
	bool SceneryAssetsReady(const TArray<FAcScenePlacement>& Placements);
	void TouchSceneryMeshResidency(uint32 LandblockWord, const TArray<FAcScenePlacement>& Placements);
	bool EnvCellMeshesReady(uint32 FullCellId, const FAcEnvCell& Cell);
	// Retail auto-plays Setup.DefaultAnimation on every placed setup (CPartArray_InitDefaults), not
	// just scenery. True while that loop's runtime rig is still building; gate a block's spawn on it.
	bool IsDefaultAnimationPending(uint32 ModelId);
	// Draw a placed static prop through its default animation: the returned component plays the loop
	// over the hidden static mesh, which keeps camera/weather collision and stays the fallback.
	// nullptr (static mesh still drawn) when the setup has no default animation or the route declines it.
	UAcDefaultAnimatedSceneryComponent* PresentDefaultAnimation(UStaticMeshComponent& Static, uint32 ModelId);
	/** An offscreen default-animated rig turns its own tick off; turn it back on once it draws again.
	 *  Looks at one slice of AnimatedScenery per tick, so each rig is seen every few frames. */
	void WakeAnimatedScenery();
	/** Every default-animated rig this streamer created (scenery and placed objects), for the wake sweep. */
	TArray<TWeakObjectPtr<UAcDefaultAnimatedSceneryComponent>> AnimatedScenery;
	int32 AnimatedSceneryWakeCursor = 0;
	// True if this landblock has any scene objects / scenery to spawn (the JSON manifest or the
	// bin offset table is the authority). Shared by TickDomain's Desired* sets AND
	// IsLandblockRealized so the readiness gate can never drift from what actually gets spawned.
	bool BlockHasSceneObjects(uint32 LandblockWord) const
	{
		if (const FDatOutdoorBlock* Block = DatOutdoorBlocks.Find(LandblockWord))
		{
			return !Block->Placements.IsEmpty();
		}
		return LandblockScenePlacements.Contains(LandblockWord) || SceneObjectsBin.Table.Contains(LandblockWord);
	}
	bool BlockHasScenery(uint32 LandblockWord) const
	{
		return !UsesDatOutdoors(LandblockWord) &&
			(LandblockScenery.Contains(LandblockWord) || SceneryBin.Table.Contains(LandblockWord));
	}
	// True if this landblock has any SeenOutside surface-building cells (interiors the overworld
	// streams from outside). Bin mode reads the ACEC v4 has-buildings table flag (O(1), no parse, so
	// dungeon-only blocks flown over outdoors are never parsed); JSON mode consults the resident
	// per-block index. Used by TickDomain to gate outdoor interior streaming.
	bool BlockHasBuildingCells(uint32 LandblockWord) const
	{
		if (BuildingCellsByBlock.Contains(LandblockWord))
		{
			return true;
		}
		if (EnvCellsBin.IsBacked())
		{
			const FAcPlacementBin::FSpan* Span = EnvCellsBin.Table.Find(LandblockWord);
			return Span != nullptr && Span->bHasBuildings;
		}
		return false;
	}
	// Packed placement blobs (whole-world manifests; datpipe PlacementBin.cs). The offset table is
	// loaded at Initialize; per-block payloads are parsed on stream-in into the SAME maps the JSON
	// path fills (which then act as an in-window cache, evicted on stream-out).
	// bEntryHasBuildingsFlag: the offset table carries a trailing hasBuildings u8 per entry (ACEC v4);
	// ACPL tables do not. Kept a parameter so the one loader serves both blob families.
	static bool LoadPlacementBinTable(const FString& Path, const char* Magic, uint32 ExpectedVersion,
		FAcPlacementBin& Out, bool bEntryHasBuildingsFlag = false, uint32 LegacyVersion = 0);
	const TArray<FAcScenePlacement>* ResolvePlacementBlock(uint32 LandblockWord,
		const FAcPlacementBin& Bin, TMap<uint32, TArray<FAcScenePlacement>>& Cache);
	void EnsureEnvCellBlockLoaded(uint32 LandblockWord);
	void RefreshWorldDatOverlay();
	void RefreshDatRoomPortalOverlay();
	void InvalidateDatRooms();
	void RestoreWorldDatEnvCells();
	void ApplyWorldDatEnvCell(uint32 Id);
	void SetWorldDatEnvCell(uint32 Id, TOptional<FAcEnvCell> Cell);
	void RetireWorldDatEnvCellPresentation(uint32 Id);
	const FString* FindWorldDatDirectory() const;
	const FAcEnvCell* FindOrLoadNativeRoomCell(uint32 Id);
	bool RequiresDatRoom(uint32 Id, const FAcEnvCell& Cell) const;
	const AcCore::FDatCellStruct* FindDatRoomShape(uint32 ShapeKey);
	void RefreshDatOutdoorOverlay(const AcCore::FDatOverlayChanges& Changes);
	void ResetDatOutdoors();
	void ClearDatOutdoorCache();
	void PrepareDatOutdoorBlock(uint32 Word);
	bool UsesDatOutdoorTerrain(uint32 Word) const;
	bool CanRenderOutdoorTerrain(uint32 Word);
	void RetireDatOutdoorBlock(uint32 Word);
	void RetireDatOutdoorPlacements(uint32 Word);
	void InvalidateDatOutdoorMeshes();
	void RetireDatTerrain(uint32 Word);
	const TArray<FAcScenePlacement>* ResolveScenePlacements(uint32 Word);
	const FAcLandblockTerrain* FindRenderTerrain(uint32 Word) const;
	float RenderTerrainHeight(uint32 Word, int32 X, int32 Y, const FAcLandblockTerrain& Terrain) const;
	void ApplyDatTerrainMaterial(UStaticMeshComponent& Component, uint32 Word);
	/** One block's EnvCell records from the bin, keyed by cell index, without touching the resident
	 *  set. False on an I/O failure; OutDeclared is the block's record count (0: no interiors). */
	bool ReadEnvCellBlock(uint32 LandblockWord, TArray<TPair<uint16, FAcEnvCell>>& OutCells,
		uint32& OutDeclared) const;
	/** ReadEnvCellBlock keyed by full cell id, with the portal and sweep sidecars filled. */
	bool ReadEnvCellBlockWithSidecars(uint32 LandblockWord, TMap<uint32, FAcEnvCell>& OutCells) const;

	// TickDomain's four per-system streaming phases, run in order once the coherency/in-world gates
	// pass and the pass is not steady. Each derives its in-range desired window, refreshes/despawns
	// stale blocks, spawns under the shared FStreamSpawnBudget, and retires blocks that left the
	// window -- filling the FAcWorldStreamerTickState desired sets the tick epilogue reads. Split out
	// of TickDomain verbatim; see AcWorldStreamerTick.h for the threaded state.
	void TickTerrainSystem(FAcWorldStreamerTickState& Tick);
	void TickSceneSystem(FAcWorldStreamerTickState& Tick);
	void TickScenerySystem(FAcWorldStreamerTickState& Tick);
	bool RetireSceneryOutside(const TSet<uint32>& Desired, uint32 ImmediatePlayerLandblock = 0);
	/** RetireStreamedActor, and its default-animated rigs give up their cache pins at once. */
	void RetireActor(AActor& Actor);
	uint64 SceneryRetirementFrame = MAX_uint64;
	double SceneryRetirementDeadline = 0.0;
	bool bSceneryRetirementAdvanced = false;
	bool bSceneryRetirementComplete = true;
	void TickEnvCellSystem(FAcWorldStreamerTickState& Tick);
	bool RetireEnvCellsOutside(const TSet<uint32>& Desired, uint32 PlayerLandblock, double DeadlineSeconds);
	bool bEnvCellRetirementComplete = true;

	// Paving state is private; terrain actor ownership and road-presence input stay here.
	friend class UAcRoadPavingStreamer;
	UPROPERTY(Transient)
	TObjectPtr<UAcRoadPavingStreamer> RoadPaving = nullptr;
	void TickRoadPaving(bool bHavePlayerLandblock, uint32 PlayerLandblock, bool bIndoors);
	bool GetTerrainGridPositions(uint32 Word, TArray<FVector>& OutGrid) const;
	class UMaterialInstanceDynamic* FindTerrainSplatMid(uint32 Word) const;
	/** Landblock word -> whether its road control channel supports paving; recorded at terrain spawn. */
	TMap<uint32, bool> TerrainRoadPresence;

	friend class UAcHoltburgDetailStreamer;
	UPROPERTY(Transient)
	TObjectPtr<UAcHoltburgDetailStreamer> HoltburgDetail = nullptr;
	// World-owned, source-local fits survive placement stream-out without retaining actors.
	UPROPERTY(Transient)
	TObjectPtr<class UStaticMesh> SandEntranceDressing = nullptr;
	TWeakObjectPtr<const class UStaticMesh> SandEntranceShell;
	/** True when the detail arrives on a later tick; the caller then leaves the dressing that reads
	 *  it to the completion. False installs a cached detail (or none) before returning. */
	bool RequestHoltburgDetail(class UStaticMeshComponent& Source, uint32 ModelId, uint32 Landblock);
	void TickHoltburgDetail();
	void FinishHoltburgBuilding(class UStaticMeshComponent& Source, uint32 ModelId, uint32 Landblock); // dressing that reads installed detail
	/** The Holtburg building master at the player's surface shader tier; null when it is missing. */
	UMaterialInterface* ResolveHoltburgDetailMaterial() const;
	void ResetHoltburgDetail(bool bKeepCache);
	bool CanDressSharedBuilding(uint32 RecordId); // AcRetailBuildingShells: a model, setup or Environment, read once
	bool CanDressSharedRoom(uint32 ShapeKey); // a shared town room whose Environment record matches retail
	TMap<uint32, bool> SharedBuildingChecks;
	friend class FAcTownDecorationAssetsTest;
	friend class UAcDungeonDressing; // generated dungeon dressing loads its strips with the furnished chamber set
	bool EnsureTownDecorationAssets(uint32 Landblock, uint32 ModelOrShape);
	/** Request one set; true once loaded or failed. With no Landblock it stays for the session (FAcTownDecorationLoad). */
	bool EnsureTownDecorationSet(AcTownDecorationAssets::ESet Set, TOptional<uint32> Landblock = {});
	FName RiverstonePassageRole(const FAcEnvCell& Cell, uint32 FullCellId) const;
	bool EnsureDungeonCellAssets(const FAcEnvCell& Cell, uint32 FullCellId, bool bChamber);
	bool EnsureDrudgeCellAssets(const FAcEnvCell& Cell, uint32 FullCellId);
	void ResetTownDecorationAssets();
	void ReleaseUnusedTownDecorationSets(double NowSeconds); // #4807, AcTownDecorationAssets.h
	TMap<uint8, TSharedPtr<struct FAcTownDecorationLoad>> TownDecorationLoads;
	double NextTownDecorationReleaseCheckSeconds = 0.0;

	/** Owner subsystem, cached at Initialize (ADR 0010): world access. */
	UPROPERTY(Transient)
	TObjectPtr<UAcBridgeSubsystem> Subsystem;

	/** The asset-resolution domain, cached at Initialize (registered first -> non-null here). */
	UPROPERTY(Transient)
	TObjectPtr<UAcAssetLibrary> Assets;

	/** Owns WPO on authored trees and ground cover (issue #1604); registered before the streamer. */
	UPROPERTY(Transient)
	TObjectPtr<class UAcVegetationWindDomain> VegetationWind;

	/** The object-mirror domain, cached at Initialize (registered before the streamer -> non-null
	 *  here; ADR 0010 backward-only dependency): the spawn paths share its mirror services
	 *  (AttachSetupLights / AttachParticleEmitters -- they mutate mirror-owned SpawnedLights /
	 *  particle state). */
	UPROPERTY(Transient)
	TObjectPtr<UAcObjectMirror> Mirror;
	UPROPERTY(Transient)
	TObjectPtr<class UAcCharacterPresentationDomain> CharacterPresentation;
	UPROPERTY(Transient)
	TObjectPtr<class UAcEffectsDomain> Effects;

	/** Coherent frame owner; WorldStreamer publishes the derived environment context back to it. */
	UPROPERTY(Transient)
	TObjectPtr<UAcPresentationFrameDomain> PresentationFrame;

	/** Priority light slots of streamed authored prefab rooms (#2927): told of each built surface cell. */
	UPROPERTY(Transient)
	TObjectPtr<class UAcPrefabLightService> PrefabLights = nullptr;

	/** Generated dungeon dressing (#3398): dresses each built cell of a dressed tile placement. */
	UPROPERTY(Transient)
	TObjectPtr<class UAcDungeonDressing> DungeonDressing = nullptr;

	/** Read for the loading hold's budget scale (#4480). It ticks after the streamer: last frame's hold. */
	UPROPERTY(Transient)
	TObjectPtr<class UAcTeleportGate> TeleportGate = nullptr;
	/** This tick's AcHoldPacing scale (1 outside a hold): the spawn budget and retirement slices use it. */
	double HoldBudgetScale = 1.0;

	/** Active landblock word (0xXXYY) -> spawned terrain actor. */
	TMap<uint32, TWeakObjectPtr<AActor>> TerrainActors;
	/** See GetResidencyRevision. Every Add / Remove / Reset of TerrainActors, SceneActors or
	 *  SceneryActors calls MarkResidencyChanged; the cached realized set below is keyed on it. */
	uint64 ResidencyRevision = 1;
	void MarkResidencyChanged() { ++ResidencyRevision; }
	void AddTerrainActorEntry(uint32 Word, AActor* Actor)
	{
		TerrainActors.Add(Word, Actor);
		MarkResidencyChanged();
	}
	void RemoveTerrainActorEntry(uint32 Word)
	{
		TerrainActors.Remove(Word);
		MarkResidencyChanged();
	}
	void ClearTerrainActorEntries()
	{
		TerrainActors.Reset();
		MarkResidencyChanged();
	}
	template <typename TIterator>
	void RemoveResidencyEntry(TIterator& It)
	{
		It.RemoveCurrent();
		MarkResidencyChanged();
	}
	mutable TSet<uint32> RealizedExteriorCache;
	mutable uint64 RealizedExteriorCacheRevision = 0;
	mutable int32 RealizedExteriorCacheTerrainNum = -1;
	mutable int32 RealizedExteriorCacheSceneNum = -1;
	mutable int32 RealizedExteriorCacheSceneryNum = -1;
	/** Per-landblock volcanic ground envelopes discovered from WorldTerrain on LoadTerrainWorld. */
	TMap<uint32, FAcVolcanicGroundEnvelope> VolcanicGroundEnvelopes;
	TMap<uint32, FVector3f> RiverFlowField; // #7727 global downstream river flow (key -> UE DirX/Y/Speed)
	/** Deterministic hot-patch candidates in absolute AC metres (nearest-player component pool). */
	TMap<uint64, FVector> VolcanicThermalLightCandidatesAc;
	UPROPERTY(Transient)
	TObjectPtr<AActor> VolcanicThermalLightOwner;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UPointLightComponent>> VolcanicThermalLightPool;
	TArray<uint64> VolcanicThermalPoolKeys;
	// Removed from active maps immediately; hidden/non-colliding while destruction drains.
	TQueue<TWeakObjectPtr<AActor>> RetiredActors;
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
	// Issue #1181: the builds run on the shared representation pool, which abandons (and so
	// leaks) queued work when it is destroyed at module shutdown. The streamer therefore owns
	// its tasks the way the content cache does: a cancellation flag every task checks before it
	// builds, and the futures, pruned each drain and waited out in Deinitialize (queued tasks
	// return at once; only the builds already running finish).
	TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> TerrainMeshRepCancellation;
	TArray<TFuture<void>> TerrainMeshRepTasks;
	TMap<uint32, uint64> TerrainContextualMeshGenerations;
	TMap<uint32, uint64> TerrainStreamGenerations;
	uint64 NextTerrainStreamGeneration = 1;
	uint64 NextWaterOwnerEpoch = 1;
	uint64 WaterOwnershipRevision = 1;
	TFunction<bool(const FAcWaterLandblockLifecycleEventV1&)> WaterLifecycleSink;
	UPROPERTY(Transient)
	TObjectPtr<UMattekarRenditionSubsystem> RenditionSubsystem = nullptr;
	TSharedPtr<IMattekarRenditionParticipant> WaterRenditionParticipant;
	TMap<uint32, FAcWaterOwnershipResourceState> WaterOwnershipResourceStates;
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<class UTexture2D>> WaterCoverageValidityTextures;
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<class UTexture2D>> WaterRouteBoundaryTextures;
	// ADR 0031 P4B: per-landblock shore texture (RGBA8: shore band, shore proximity, type weight)
	// for the wave fade, the shore foam, and the #1164 depth ramp.
	UPROPERTY(Transient)
	TMap<uint32, TObjectPtr<class UTexture2D>> WaterShoreDistanceTextures;
	UPROPERTY(Transient)
	TObjectPtr<class UTexture> SnowAccumulationTexture;
	FLinearColor SnowAccumulationScale = FLinearColor::Black;
	FLinearColor SnowAccumulationOffset = FLinearColor::Black;
	bool bSnowShellWindowActive = false;
	uint32 SnowShellCenterWord = 0;
	int32 SnowShellWindowRadius = 0;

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
	// The reader owns byte-record indices and file handles; generated resources stay on the streamer.
	friend class FAcBakedTerrainReader;
	TPimplPtr<FAcBakedTerrainReader> BakedTerrain;
	void GetTerrainControlDimensions(int32& OutResolution, int32& OutBytesPerTexel) const;

	/** FindTerrainGround's decoded cuts by landblock word, least recently used first in the order. */
	TMap<uint32, TSharedPtr<const FAcTerrainGroundCoverage>> TerrainGroundCache;
	TArray<uint32> TerrainGroundCacheOrder;
	static constexpr int32 TerrainGroundCacheEntries = 64;

	/** Read one landblock's control planes (idx then wt, resolution^2 * bytes-per-texel
	 *  bytes each) from the world control blob, expanding v3 uniform records to full planes. Returns
	 *  false if the block has no record or the read/inflate fails. Game-thread only (seeks the shared
	 *  reader's control-file handle). */
	bool ReadControlPlanes(uint32 Word, TArray<uint8>& IdxPlane, TArray<uint8>& WtPlane);
	bool BuildPaddedSnowControlPlanes(uint32 Word, TArray<uint8>& IdxPlane,
		TArray<uint8>& WtPlane);
	float SampleBlurredSnowControlWeight(uint32 Word, float SourceX, float SourceY,
		int32 Channel);

	/** Read one landblock's coverage RGBA plane (coverage-resolution^2 * 4 bytes), expanding a uniform record to
	 *  a full plane. Returns false if the block has no entry (fully sky-open) or the read/inflate fails.
	 *  Game-thread only (seeks the shared reader's coverage-file handle). */
	bool ReadCoveragePlane(uint32 Word, TArray<uint8>& Plane);
	UTexture2D* ResolveCoverageTexture(uint32 Word);
	/** Resolve a bound slot material past any transient dissolve override, so nothing that caches
	 *  or wraps what a mesh is wearing bakes a fade material into a lasting binding. */
	UMaterialInterface* ResolveStableSurfaceSource(UMaterialInterface* Bound) const;
	UMaterialInstanceDynamic* ResolveSurfaceWeatherMID(UMaterialInterface* Source, uint32 Word,
		float ResponseStrength, uint8 SnowBindingClass,
		const FAcSurfaceWeatherProfile& Profile, uint32 InstanceKey,
		float BiomeMotionStrength, float BiomeMotionArchetype);
	/** Wrap an authored replacement's slot in a cache-owned, tier-selected weather MID that keeps the
	 *  authored material's own weather targets. The native wrapper it replaces supplies the landblock
	 *  coverage and scales the authored response strength; without one the slot stays as authored
	 *  (dry). Tier refresh and the coverage debug override then reach it like any wrapper. */
	void FinishCragstoneStructure(UMeshComponent& Source, uint32 Identity, const TArray<uint32>* CellSurfaces = nullptr);
	UMaterialInstanceDynamic* BindAuthoredSurfaceWeather(UMeshComponent& Visual, int32 Slot,
		UMaterialInterface* NativeWrapper, FName Identity, bool bExposedSurface = false);
	void BindSurfaceCoverage(UMaterialInstanceDynamic& MID, uint32 Word);
	void RegisterSurfaceWeatherWrapper(const FAcWeatherMaterialKey& Key, UMaterialInstanceDynamic& MID,
		UMaterialInterface& Source);
	/** Rebase one AcSurfaceTier::OwnedMaterialsTag slot's own MID onto the current tier MIC. */
	void RebaseOwnedSurfaceTier(UMeshComponent& Mesh, int32 Slot);
	/** OldKey's wrapper (Current, standing for Source) at the current tier; a shared one comes from the
	 *  cache. Null when the tier has no buildable parent. */
	UMaterialInstanceDynamic* RebuildSurfaceWeatherWrapper(UMaterialInterface& Current, UMaterialInterface& Source,
		const FAcWeatherMaterialKey& OldKey, bool bShared);
	void RefreshSurfaceWeatherDebugOverrides();
	void RefreshSurfaceShaderTier(uint8 Tier, uint64 Generation);
	void RefreshResidentSurfaceShaderMaterials();
	void PurgeStaleSurfaceWeatherGenerations(uint64 KeepGeneration);
	void RefreshStaticSnowBindingMaterialInstances();
	void ApplyVolcanicPillarMaterial(UMeshComponent* Mesh, uint32 LandblockWord,
		uint32 SetupId);
	void ApplyVolcanicDeadTreeMaterial(UMeshComponent* Mesh, uint32 LandblockWord,
		uint32 SetupId);
	void PruneSurfaceWeatherCaches(const TSet<uint32>& KeepWords);
	void RebuildSurfaceWeatherSourceRoots();
	TMap<uint32, UTexture2D*> CoverageTextureCache;
	/** Bounded decoded-plane cache for P2B CPU semantic queries. At the shipped 128 resolution,
	 *  64 worst-case tiles cost about 8 MiB versus about 28 MiB for the full 225-block terrain
	 *  window. P2C consumers must batch samples by landblock rather than round-robin across that
	 *  window. Source blobs are immutable for this domain lifetime, so caching any failed read as
	 *  a negative entry is fail-closed and avoids retrying I/O that cannot produce different data. */
	static constexpr int32 MaxEnvironmentSurfaceSemanticTiles = 64;
	TMap<uint32, FAcEnvironmentSurfaceSemanticTile> EnvironmentSurfaceSemanticTiles;
	uint64 EnvironmentSurfaceSemanticUseSerial = 1;
	TMap<FAcWeatherMaterialKey, UMaterialInstanceDynamic*> SurfaceWeatherMIDCache;
	int32 SurfaceDebugOpenObjectsValue = 0;
	TMap<TWeakObjectPtr<UMaterialInterface>, TWeakObjectPtr<UMaterialInterface>> SurfaceWeatherSourceByWrapper;
	TMap<TWeakObjectPtr<UMaterialInterface>, FAcWeatherMaterialKey> SurfaceWeatherKeyByWrapper;
	/** Editor-only: interior-exempt masters on any placement, and gated finishes left unbound outdoors (#4596). */
	FAcWeatherExemptionAudit WeatherExemptionAudit;
	TSet<uint32> SurfaceWeatherKeepWords;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTexture2D>> CoverageTextureRoots;
	TSharedPtr<const FAcTownWearArtifact> TownWear;
	FString WorldTierRoot;
	TMap<uint32, UTexture2D*> TownWearTextures;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTexture2D>> TownWearTextureRoots;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> TownWearZeroTexture;
	void LoadTownWear();
	void BindTownWear(UMaterialInstanceDynamic* Material, uint32 Word);
	void PruneTownWear(const TSet<uint32>& KeepWords);
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> SurfaceWeatherMIDRoots;
	/** Preserve dynamic palette/override sources while a live weather wrapper refers back to them.
	 *  Without this root, GC can collect the source after Mesh->SetMaterial replaces it, preventing
	 *  a later landblock crossing from unwrapping stale coverage parameters correctly. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInterface>> SurfaceWeatherSourceRoots;
	bool bSurfaceWeatherSourceRootsDirty = false;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> VolcanicPillarMaterial;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMesh>> VolcanicAshClutterMeshes;
	bool bVolcanicAshClutterLoaded = false;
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
		uint64 StableGroupKey = 0;
		uint64 StreamGeneration = 0;
		uint32 GroupPlacementCount = 0;
		EAcStaticSnowSpatialKindV1 SpatialKind = EAcStaticSnowSpatialKindV1::StaticComponent;
	};
	TMap<uint64, FAcStaticSnowBinding> StaticSnowBindings;
	uint64 StaticSnowBindingsRevision = 1;
	TSet<uint64> StaticSnowChangedKeys;
	TSet<uint64> StaticSnowRemovedKeys;
	uint64 StaticSnowDeltaBaseRevision = MAX_uint64;
	uint64 NextStaticSnowStreamGeneration = 1;
	static uint64 StaticSnowKey(uint32 LandblockWord, uint32 PlacementId)
	{
		return (static_cast<uint64>(LandblockWord) << 32) | PlacementId;
	}
	void BindStaticSurfaceSnow(UMeshComponent* Mesh, uint32 LandblockWord, uint32 PlacementId);
	/** Put a per-placement snow MID on each of Mesh's wrapped slots and add it to Binding. */
	void AddStaticSnowMaterials(UMeshComponent& Mesh, FAcStaticSnowBinding& Binding);
	void PopulateStaticSnowPlacement(FAcStaticSnowBinding& Binding, uint32 LandblockWord,
		const FTransform& WorldTransform) const;
	void AddStaticSnowBinding(uint32 LandblockWord, uint32 PlacementId,
		FAcStaticSnowBinding&& Binding);
	void CommitStaticSnowBindings(TMap<uint64, FAcStaticSnowBinding>& Bindings);
	void PublishStaticSnowBindingsChange();
	uint64 AllocateStaticSnowStreamGeneration();
	void RemoveStaticSnowBindings(uint32 LandblockWord,
		EAcStaticSnowSpatialKindV1 SpatialKind);
	void RemoveStaticSnowBindings(const TSet<uint32>& LandblockWords,
		EAcStaticSnowSpatialKindV1 SpatialKind);

	/** --- Dungeon/interior EnvCell streaming (ADR 0003 P3) --- */
	/** shape keys already warned about a slot map / Surfaces length mismatch (log once per shape). */
	TSet<uint32> EnvCellSlotWarned;
	/** full cell id (landblock<<16 | cellIdx) -> cell geometry/placement/PVS (landblock_envcells.json,
	 *  or parsed per landblock from landblock_envcells.bin when bin-backed). */
	TMap<uint32, FAcEnvCell> EnvCellsByCell;
	TMap<uint32, TOptional<FAcEnvCell>> OverriddenEnvCells;
	TMap<uint32, TSharedPtr<FAcDatMesh>> DatRooms;
	TMap<uint32, TSharedPtr<AcCore::FDatEnvironment>> DatRoomEnvironments;
	friend class FAcDatRoomPortalRefreshTest;
	friend class FAcDatOutdoorTerrainTest;
	uint64 WorldDatOverlayGeneration = 0;
	uint64 DatRoomPortalOverlayGeneration = 0;
	uint64 DatRoomGeometryRevision = 0;
	uint64 PendingDungeonMapGeneration = 0;
	uint32 PendingDungeonMapStart = 0;
	struct FDatOutdoorBlock
	{
		TOptional<FAcLandblockTerrain> Terrain;
		TArray<FAcScenePlacement> Placements;
	};
	TMap<uint32, FDatOutdoorBlock> DatOutdoorBlocks;
	TMap<uint32, TSharedPtr<FAcDatMesh>> DatOutdoorMeshes;
	TSet<uint32> CheckedDatOutdoorBlocks;
	TSet<uint32> LoggedDatOutdoorBlocks;
	TArray<float> DatOutdoorHeightTable;
	TSharedPtr<AcOriginalView::FTerrainTileGenerator> DatOutdoorTiles;
	/** landblock words currently parsed into EnvCellsByCell (bin mode only; bounds the resident set). */
	TSet<uint32> LoadedEnvCellBlocks;
	/** landblock word (0xXXYY) -> the SeenOutside surface-building cell indices in that block. Filled
	 *  wholesale at LoadEnvCellManifest (JSON) or per block at EnsureEnvCellBlockLoaded (bin). Lets
	 *  TickDomain enumerate a block's building cells to stream from the overworld without rescanning
	 *  EnvCellsByCell each tick. Bin-mode entries are evicted alongside their block's cells. */
	TMap<uint32, TArray<uint16>> BuildingCellsByBlock;
	/** Packed whole-world placement blobs (empty Table = that manifest is JSON-backed instead). */
	FAcPlacementBin SceneObjectsBin;   // landblock_objects.bin
	/** The scene objects standing inside a building cell (landblock_object_cells.bin): lit as interior. */
	FAcLandblockObjectCells SceneObjectCells;
	/** Every EnvCell's openings (landblock_envcell_portals.bin), copied into each parsed cell. */
	FAcEnvCellPortals EnvCellPortals;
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
	float LastEnvCellInteriorAmbient = -1.0f; // 0 is a valid value (off), so seed below it
	/** Actors carrying an occupant glow or dungeon ambient: leaving restores them; others skip the walk. */
	TSet<TWeakObjectPtr<AActor>> MirroredOccupantLightingActors;
	/** Carried item -> holder, as of the last complete attachment list plus later partial ones. */
	TMap<uint32, uint32> OccupantLightingParentById;
	float LastEnvCellDepthNudgeMm = -1.0f;    // same: 0 means off, so seed below it
	/** Cell shell actor -> its spawn transform BEFORE the depth nudge, origin-independent (survives a rebase);
	 *  recomputing from it keeps repeated live tuning from compounding, and lets 0 restore exactly. */
	TMap<TWeakObjectPtr<AActor>, FTransform> ShellSpawnTransforms;
	FAcEnvCellRoomOverlap EnvCellRoomOverlap; // built surface rooms; another building's stay out of the player's (#7837)
	struct FPendingEnvCellBuild
	{
		TArray<TWeakObjectPtr<AActor>> Actors;
		/** A surface cell's landblock statics standing inside it: room furniture for the light
		 *  slots, so their meshes join the readiness pass (#3088). */
		TArray<FAcScenePlacement> ContainedStatics;
		int32 NextStaticMeshCheckIndex = 0;
		int32 NextStaticIndex = 0;
		bool bShapeMeshChecked = false;
		bool bMeshPassSawPending = false;
		bool bMeshesReady = false;
		bool bGeometryComplete = false;
		/** The shell took the furnished-chamber kit, so its hearth may too (#3398). */
		bool bFurnishedChamber = false;
		uint64 SetupMeshGeneration = 0;
		uint64 ContextualMeshGeneration = 0;
	};
	TMap<uint32, FPendingEnvCellBuild> PendingEnvCellBuilds;
	/** One tick's EnvCell build cost by phase, filled only while ac.stream.Profile is on and
	 *  logged as [envcell-prof] (#4507: where a cell's portal slice goes). */
	struct FEnvCellBuildProfile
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
	FEnvCellBuildProfile EnvCellBuildProfile;
	/** Log and reset EnvCellBuildProfile when this tick advanced any cell. */
	void LogEnvCellBuildProfile(int32 DesiredCells);
	/** A cell's build is complete: keep its actors and tell the passes that read a finished room. */
	void FinishEnvCell(uint32 FullCellId, const FAcEnvCell& Cell, FPendingEnvCellBuild&& Completed);
	/** A finished room's landblock statics that have spawned clear its Remastered relief (#3962) and
	 *  settle onto its surfaces (#3966); run from whichever of the room and its landblock's statics
	 *  finishes last. */
	void AttachContainedStaticFits(uint32 FullCellId);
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
	static constexpr int32 StreamedTouchRetainLimit = 64;
	/** The realization pass (desired windows, generation refresh, spawn, retire, keep-alive) is a
	 *  pure function of the player's landblock and cell, the interior flags, the teleport state, the
	 *  ground window's radius (the Landscape quality, #4714), the two mesh generations and the
	 *  residency maps it maintains. After a tick that realized every
	 *  key it desired with nothing pending, in flight, retiring, unresolvable or due a refresh, the
	 *  next tick skips the pass while those inputs repeat (the stationary case), up to the
	 *  keep-alive retention bound, which forces a full pass and re-derives everything. */
	struct FStreamSteadyKey
	{
		bool bValid = false;
		uint32 PlayerLandblock = 0;
		uint32 PlayerCellId = 0;
		/** The ground window's radius (AcGroundWindow): a Landscape change re-derives every window. */
		int32 GroundRadius = 0;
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
		bool Matches(const FStreamSteadyKey& Other) const;
	};
	FStreamSteadyKey StreamSteadyKey;
	/** The pass inputs for this tick, with the residency maps as they stand now. */
	FStreamSteadyKey MakeStreamSteadyKey(uint32 PlayerLandblock, uint32 PlayerCellId,
		bool bIndoors, bool bInEnvCell, bool bPortalBulk, bool bTeleportActive) const;
	/** After a full pass: whether it left nothing to do, so the next tick may skip while the key
	 *  repeats. Every desired key of every layer realized (an unresolvable terrain block keeps
	 *  retrying, so none may be pending), no incremental build in flight, nothing retiring, every
	 *  realized block at the current generations, and the keep-alive pass complete. */
	bool IsStreamRealizationSettled(const FStreamSteadyKey& Key, bool bHavePlayerLandblock,
		const TSet<uint32>& DesiredTerrain, const TSet<uint32>& DesiredScene,
		const TSet<uint32>& DesiredScenery, const TSet<uint32>& DesiredEnvCells) const;
	/** The inputs the last volcanic thermal-light refresh ran with; an identical set leaves the
	 *  rendered pool exactly as it is. The candidate revision is bumped at every mutation of
	 *  VolcanicThermalLightCandidatesAc. */
	uint64 VolcanicThermalCandidateRevision = 1;
	uint64 LastThermalRefreshCandidateRevision = 0;
	FVector LastThermalRefreshPlayerUe = FVector::ZeroVector;
	bool bLastThermalRefreshEnabled = false;
	bool bLastThermalRefreshValid = false;
	/** Forget the retained window after the resolver's keys were cleared (bridge loss, deinit). */
	void ResetStreamedResidencyRetention();
	/** Keep every desired block's models resident; false when some desired block could not resolve. */
	bool TouchStreamedResidencyWindow(const TSet<uint32>& DesiredScene,
		const TArray<uint32>& OrderedDesiredScenery, const TSet<uint32>& DesiredEnvCells);

	/** Active landblock word (0xXXYY) -> the static scene actors spawned for it. Spawned when the
	 *  block comes in range and destroyed when it leaves, mirroring TerrainActors. */
	TMap<uint32, TArray<TWeakObjectPtr<AActor>>> SceneActors;
	struct FPendingSceneBuild
	{
		TArray<TWeakObjectPtr<AActor>> Actors;
		int32 NextMeshCheckIndex = 0;
		int32 NextPlacementIndex = 0;
		bool bMeshPassSawPending = false;
		bool bMeshesReady = false;
		uint64 SetupMeshGeneration = 0;
	};
	TMap<uint32, FPendingSceneBuild> PendingSceneBuilds;
	TMap<uint32, uint64> SceneSetupMeshGenerations;

	/** landblock word (0xXXYY) -> its procedural scenery (trees/clutter), from
	 *  Content/AcAssets/landblock_scenery.json. Ordinary static scenery remains instanced (HISM);
	 *  sparse setups with a retail default loop use skeletal components. Loaded once at Initialize. */
	TMap<uint32, TArray<FAcScenePlacement>> LandblockScenery;

	/** Active landblock word (0xXXYY) -> one actor holding the block's HISM and default-animated
	 *  skeletal components. Spawned on entering range, destroyed on leaving -- same lifecycle as
	 *  TerrainActors. */
	TMap<uint32, TWeakObjectPtr<AActor>> SceneryActors;
	struct FPendingSceneryBatch
	{
		uint32 ModelId = 0;
		bool bDefaultAnimated = false;
		TArray<FAcScenePlacement> Placements;
		TWeakObjectPtr<class UInstancedStaticMeshComponent> Component;
		int32 NextPlacementIndex = 0;
		uint32 StablePlacementCount = 0;
		uint64 StreamGeneration = 0;
	};
	struct FPendingSceneryBuild
	{
		TWeakObjectPtr<AActor> Actor;
		TArray<FPendingSceneryBatch> Batches;
		TMap<uint64, FAcStaticSnowBinding> StaticSnowBindings;
		int32 NextModelIndex = 0;
		uint64 SetupMeshGeneration = 0;
	};
	TMap<uint32, FPendingSceneryBuild> PendingSceneryBuilds;
	TMap<uint32, uint64> ScenerySetupMeshGenerations;
	int32 NextTravelSpawnSystem = 0;
	/** Destination whose complete desired terrain/scene/scenery/EnvCell window was observed realized
	 *  this tick while the protocol portal hold was active. Zero everywhere else (fail-closed). */
	uint32 PortalBulkCompleteLandblock = 0;

	/** Cold-stream profiler cumulative totals, indexed by PROF_* (ac.stream.Profile). */
	FAcStreamProf Prof[PROF_COUNT];
};
