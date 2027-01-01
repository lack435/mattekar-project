#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcWaterArtifacts.h"
#include "AcWorldStreamerTypes.h"
#include "Containers/StaticArray.h"
#include "Templates/PimplPtr.h"
#include <vector>
#include "AcWorldStreamer.generated.h"

namespace AcEnvCellBlock { struct FSource; }
class UAcBridgeSubsystem;
class UAcAssetLibrary;
class FAcDatGroundPrefetch;
class FAcDatMesh;
namespace AcCore { struct FDatBuilding; struct FDatCellStruct; struct FDatEnvironment; struct FDatLandBlock; struct FDatLandBlockInfo; struct FDatOverlayChanges; }
namespace AcOriginalView { class FTerrainTileGenerator; }
class UAcObjectMirror;
class UAcHoltburgDetailStreamer;
class UAcWinterRoofSnow;
class UAcRoadPavingStreamer;
class UAcSeasonDrifts;
class UAcWinterSpindrift;
namespace AcWaterBuild { struct FPlanes; struct FTerrain; }
namespace AcWinterDriftMesh { struct FPatch; }
class UAcPresentationFrameDomain;
struct FWorldPresentationContextV1;
struct FAcCoherentPresentationFrameV1;
struct FAcParticleCells;
struct FAcPlacedContentCount;
struct FAcControlReadScratch;
struct FAcDatOutdoorBlock;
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
class UStaticMesh; class UHierarchicalInstancedStaticMeshComponent;
class UTexture2D;
struct FAcSurfaceWeatherProfile;
struct FAcShellRoom; // AcRuntimeContentCacheDomain.h -- a building's room for its shell's cards
struct FAcWorldStreamerState; // AcWorldStreamerState.h -- the private state behind State()
struct FAcBiomeDigest;
class FAcTownWearArtifact;
struct FAcStaticSnowBinding;
struct FAcPendingEnvCellBuild;
struct FAcStreamSteadyKey;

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
	// Retire distant scenery in a frame slice; false postpones the origin shift while streaming continues.
	bool PrepareForWorldOriginShift(const AcBridgeFrame& Frame);
	void OnBridgeLost() override;
	bool IsWorldPresentationDomain() const override { return true; }
	bool DrawsCharacterScene() const override { return true; }
	void OnWorldPresentationHibernated() override;
	/** Status-only hibernation ended: ready the dungeon dressing before the first cell streams in again. */
	void OnWorldPresentationResumed();
	void ReloadLocalWorldData();
	/** Cancels pending async asset handles and terrain mesh-rep tasks before PIE FlushAsyncLoading (#7359). */
	void CancelPendingLoadsForTeardown();
	/** Footprints of the objects in and around landblock Word that the baked ground cover does not know. */
	void AppendUncoveredFootprints(uint32 Word, TArray<struct FAcCharacterSceneClearing>& OutClearings) const;
	float SampleTownWear(uint32 Word, double Xcm, double Ycm) const;
	FAcBiomeDigest GetTownWearIdentity() const;
	/** The immutable ACBW artifact, shared with the biome planner's worker; null when absent. */
	const TSharedPtr<const FAcTownWearArtifact>& GetTownWear() const;

	/** The current streamer window has finished realizing its requested actors. */
	bool IsStreamingSettled() const;
	/** What it waits for, for the log and ac.Stream.Status. */
	const TCHAR* GetUnsettledStream() const;
	/** Something that left the window is still being let go of. */
	bool IsRetiring() const;
	/** Anything of the world still stands, whether it streams or is being let go of. */
	bool HasWorldStanding() const;
	/** Lets go of something drawn with the world (its rigs' cache pins at once): now, or behind a cover a slice at a time. */
	void RetireDepartedActor(AActor& Actor, uint32 LandblockWord = 0);
	/** What of the generated detail, paving, drifts and roof snow of what stands is still being built; null once all is. */
	const TCHAR* FindUnsettledDressing() const;
	/** Unregisters and hides the actors still waiting for a retirement slice: before a hold uncovers the world. */
	void RetireWaitingDepartures();
	int32 GetTerrainActorCount() const;
	/** Total spawned scene-object actors across active landblocks (the log's "scene" count). */
	int32 GetSceneActorCount() const;
	int32 GetSceneryActorCount() const;
	int32 GetEnvCellActorCount() const;
	/** The spawned geometry SHELL actor of one active interior cell (not its furniture), or null
	 *  when the cell is not streamed (ac.EnvCellDepthProbe; an oven's fire finds its bed by it). */
	AActor* FindEnvCellShellActor(uint32 FullCellId) const;
	/** Every active cell's shell actor (parallel arrays; a cell whose shell is gone is skipped). */
	void GetEnvCellShellActors(TArray<uint32>& OutCells, TArray<AActor*>& OutShells) const;
	/** True when UeLocation stands inside a streamed SeenOutside building shell (#4256). */
	bool IsInBuildingCell(const FVector& UeLocation) const;
	/** EnvCell interior queries for snow exclusion: point, segment, and camera-occupied rooms (#8228). */
	bool IsInAnyEnvCell(const FVector& UeLocation) const;
	bool DoesSegmentIntersectAnyEnvCell(const FVector& StartUe, const FVector& EndUe) const;
	bool FindBuildingInteriorAt(const FVector& CameraLocation, bool bPlayerInEnvCell, uint32 PlayerCellId,
		FVector& OutBuildingOrigin, TArray<TPair<FTransform, FBox>>& OutRooms) const;
	/** Diagnostics (ac.OlthoiLights world): iterate every bin block's EnvCells into a scratch map. */
	bool VisitAllEnvCellBlocks(TFunctionRef<void(uint32 LandblockWord, const TMap<uint32, FAcEnvCell>& Cells)> Visit) const;
	/** One bin block's EnvCells in export order for the wide Olthoi room generator (#4432). */
	bool SnapshotEnvCellBlock(uint32 LandblockWord, TArray<TPair<uint32, FAcEnvCell>>& OutCells) const;
	/** What AcEnvCellBlock::Read needs to read that block on another thread; false without a bin-backed export. */
	bool FindEnvCellBlockSource(uint32 LandblockWord, AcEnvCellBlock::FSource& OutSource) const;
	/** The block's rooms the server changed since the export, by full cell id; unset for one that is gone. */
	TMap<uint32, TOptional<FAcEnvCell>> FindChangedRooms(uint32 LandblockWord) const;
	/** The Environment records (0x0D......) the server changed or added since the export: its shape tables do not fit their rooms. */
	TSet<uint32> FindChangedEnvironments() const;
	/** Snapshot the live map's connected area. Pending DDD records defer the snapshot. */
	bool SnapshotNativeDungeonMap(uint32 LandblockWord, uint16 StartCell, TArray<TPair<uint32, FAcEnvCell>>& OutCells, bool& bOutPending);
	uint64 GetDatRoomGeometryRevision() const;
	bool UsesDatOutdoors(uint32 LandblockWord) const;
	/** The landblock's trees, rocks and plants are grown from the server's current DATs, not the prepared ones. */
	bool GrowsFromDats(uint32 LandblockWord) const;
	/** Its ground too, not only objects on the prepared ground. */
	bool UsesDatOutdoorTerrain(uint32 LandblockWord) const;
	/** Read which server records the session's content (its slot's folder) was prepared from. */
	void LoadPreparedOverlay(const FString& SlotRoot, const FString& DatDirectory);
	/** Authoring preview: retire every streamed EnvCell; the next ticks build them again, dressed afresh. */
	void RebuildEnvCells();
	/** The authored placement record of one cell (landblock-local AC metres), or null. */
	const FAcEnvCell* FindEnvCellData(uint32 FullCellId) const;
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
	void SetProbeEnvCells(const TSet<uint32>& Cells);
	/** True for a room no building shows from outside, while it is not built for a viewer inside (#9343). */
	bool IsRoomUnseenFromOutside(uint32 CellId) const;
	/**
	 * Capture (ac.Cine.HoldCells): keep every cell of these landblocks built, wherever the player stands, so a
	 * free camera can fly through a whole dungeon. Replaces the previous set; empty releases them. Survives a
	 * relog or teleport, as a capture setting should.
	 */
	void SetHeldEnvCellBlocks(const TSet<uint32>& Landblocks);
	const TSet<uint32>& GetHeldEnvCellBlocks() const;
	/** Parse ac.Cine.HoldCells arguments: landblocks or cell ids in hex (a cell id names its landblock), or "off". */
	static bool ParseHeldEnvCellBlocks(const TArray<FString>& Arguments, TSet<uint32>& OutLandblocks, FString& OutError);
	/** Bumped by every bridge loss (which drops the probes with every built cell): a job built in an earlier one is void. */
	uint32 GetEnvCellSession() const;
	/** How many cell builds have finished this session: a progress signal, never decreasing. */
	uint64 GetEnvCellBuildCount() const;
	/** Whether the cell's build has finished and its actors are up. */
	bool IsEnvCellRealized(uint32 FullCellId) const;
	/** What a built cell's shell draws now; false when the cell is not built. */
	bool DescribeEnvCellShell(uint32 FullCellId, FAcEnvCellShellView& OutView);

	/** True when a teleport destination is streamed enough to reveal (ADR 0012 P1 + P3
	 *  StreamingComplete accuracy): indoors, the player's current EnvCell is built, with its geometry if it draws any;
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
	bool IsPortalBulkComplete(uint32 LandblockWord) const;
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
	/** Changes whenever streamed terrain, scene or scenery actors change residency. */
	uint64 GetResidencyRevision() const;
	uint64 GetWaterOwnershipRevision() const;
	AActor* GetTerrainActorForBiome(uint32 LandblockWord) const;
	/** Asked every frame after the blocks have their materials: no block is a hole while its pipelines compile.
	 *  bDistantReady: the distant ground can draw a block of the window. */
	void UpdateGroundStandIns(bool bDistantReady, bool bWorldHidden);
	/** False while a block is a hole that nothing can fill yet. */
	bool AreGroundHolesCovered() const;
	int32 CountGroundStandIns() const;
	/** Blocks that the distant ground draws while their own compiles, and a number that changes with them. */
	bool ShowsDistantGround(uint32 LandblockWord) const;
	uint64 GetDistantGroundRevision() const;
	const FAcVolcanicGroundEnvelope* FindVolcanicGroundEnvelope(uint32 LandblockWord) const;
	/** The material the landblock's own ground will stand with, before it is built. Null for a block of a world
	 *  with its own game files: it wears the runtime material everything of that world does. */
	UMaterialInterface* FindNativeGround(uint32 LandblockWord) const;
	/** Whether a water type shows in the landblock's ground, its neighbours' edges included. */
	bool HasGroundWater(uint32 LandblockWord) const;
	/** Whether every static object of the landblock has spawned (an outdoor fire's kit would have). */
	bool IsLandblockSceneBuilt(uint32 LandblockWord) const;
	/** Realized standalone placements of one source model in this block. Excludes instanced scenery. */
	void FindSceneActors(uint32 LandblockWord, uint32 ModelId, TArray<AActor*>& OutActors) const;
	/** Every landblock whose statics, scenery or cells stand now, and what stands in one of them (#9563). */
	void GetPlacedBlocks(TSet<uint32>& OutLandblocks) const;
	void GetPlacedActors(uint32 LandblockWord, TArray<AActor*>& OutActors) const;
	/** Adds the landblock's shared buildings, which Remastered World Art dresses in generated detail, to OutCount. */
	void CountBuildingDetails(uint32 LandblockWord, FAcPlacedContentCount& OutCount);
	/** Broadleaves eligible for autumn colour, or just the oasis orchard. Standalone trees use INDEX_NONE. */
	void VisitSeasonCrowns(uint32 Word, const FBox& Search, bool bOasisOrchard,
		TFunctionRef<void(UStaticMeshComponent&, const FTransform&, int32)> Visit) const;
	/** Every visible yaraq-apple-tree in Word eligible for Spring blossom (both instanced scenery and static 0x02000322). */
	void VisitOrchardBlossomHosts(uint32 Word,
		TFunctionRef<void(const UStaticMeshComponent&, const FTransform&, int32)> Visit) const;
	/** Remastered DarkMoss leafy mounds overlapping Search, with each placement's winter cover (0..1). */
	void VisitLeafyMounds(uint32 Word, const FBox& Search,
		TFunctionRef<void(const UStaticMeshComponent&, const FTransform&, int32, float, float)> Visit) const;
	/** Emit a small snow puff from a winter-covered leafy mound (#9844). */
	bool EmitMoundSnowPuff(UWorld& World, const FVector& AbsoluteCm, const FVector& VelocityCmPerSec,
		float Cover, float BodyRadiusCm);
	/** Visible Autumn leaf drift strength (scuff at feet, or radius litter density + turn) in rebased UE space. */
	float LeafScuffLevel(const FVector& Feet, float Visible) const;
	float LeafLitterLevel(const FVector& GroundUe, float RadiusCm, float Visible, float& OutTurn) const;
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
	/** Ocean swell reaching a global terrain vertex, independent of streamed neighbours. */
	float GetSeaExposure(int32 GridX, int32 GridY) const;
	/** Global terrain vertex flow in UE axes (XY direction, Z speed), zero off the river. */
	FVector3f GetRiverFlow(int32 GridX, int32 GridY) const;
	float GetRiverSpeed(int32 GridX, int32 GridY) const;
	void BindSeaExposure(UMaterialInstanceDynamic& Material) const;
	/** Bind the remembered snow-depth window (SetSnowAccumulationBuffer) to one terrain material. Every
	 *  terrain material created after a publish needs it: an unchanged publish rebinds nothing. */
	void BindSnowAccumulation(UMaterialInstanceDynamic& Material) const;
	/** Bilinear land and water-type weights at absolute AC cm for coverage and shore B.
	 *  Missing terrain counts as dry land. Exposure is sampled separately. */
	void SampleTerrainDerivedWater(double AcXcm, double AcYcm,
		float& OutLandWeight, float& OutTypeWeight) const;
	/** Prepare the TerrainClassic inverse with the same preconditions and ACWM identity as
	 *  PrepareWaterOwnershipBinding. AcWaterBuild::FillTerrainDerivedCoverage completes its planes. */
	bool PrepareTerrainDerivedWaterBinding(
		const FAcWaterArtifactGroup& Artifacts, uint32 BoundLandblock,
		uint64 CandidateGeneration, FAcWaterTerrainOwnershipBindingV1& OutBinding,
		FString& OutError);
	/** Issue #1581: the authored water surface height (cm, absolute AC Z == UE Z) at an absolute
	 *  AC XY, from the terrain record by the sheet rule of AcWaterBuild::BuildTerrainDerivedSheet (a water vertex is the surface, a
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
	/** Reject a prepared binding after stream replacement/loss or artifact/candidate change. */
	bool IsWaterOwnershipBindingCurrent(
		const FAcWaterTerrainOwnershipBindingV1& Binding,
		const FAcWaterArtifactGroup& Artifacts, uint64 CandidateGeneration) const;
	/** Copy the terrain that shapes one block's water, for AcWaterBuild on a worker. A binding made
	 *  beside it stops being current when that terrain is replaced. */
	AcWaterBuild::FTerrain CaptureWaterTerrain(uint32 Landblock) const;
	/** Make and retain the textures of AcWaterBuild::BuildPlanes for a current prepared binding.
	 *  Resources remain unbound from the terrain MID in P2D. */
	bool InstallWaterOwnershipPlanes(
		const FAcWaterTerrainOwnershipBindingV1& Binding, const AcWaterBuild::FPlanes& Planes,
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
		UTexture2D*& OutShoreDistance) const;
	/** Generation-tagged release of TerrainClassic resources. Returns false and retains state if the MID cannot be restored. */
	bool ReleaseWaterOwnershipResources(const FAcWaterTerrainOwnershipBindingV1& Binding);
	bool HasWaterOwnershipResources(const FAcWaterTerrainOwnershipBindingV1& Binding) const;
	int32 GetWaterOwnershipResourceCount() const;
	/** Runtime cardinal neighbor ownership for a bound landblock as (-X, +X, -Y, +Y), each
	 *  1.0 if that neighbor is a dedicated water owner and 0.0 otherwise (Classic/absent).
	 *  ADR 0031 P3A drives the water wave route-motion taper from these flags. */
	FLinearColor GetWaterNeighborOwners(uint32 BoundLandblock) const;
	/** Terrain height (cm) at an absolute AC XY (cm) on the split-cell triangles the terrain mesh draws.
	 *  False when the landblock's terrain record is unavailable. Game thread. ADR 0041 s5 water staging
	 *  uses it to reject reconstruction artifacts that hover above the land; placements use it as ground. */
	bool GetTerrainHeightAtAcCm(double AcXcm, double AcYcm, float& OutHeightCm) const;
	/** A landblock's terrain vertex (0..8 along AC x/y): UE cm height, type; false without a record (#4719). */
	bool GetTerrainVertex(uint32 LandblockWord, int32 VertexX, int32 VertexY, float& OutHeightCm, uint8& OutType) const;
	/** Same vertex with its full 16-bit AC terrain word (road bits 0..1, type bits 2..6, scenery bits 11..15) (#8816). */
	bool GetTerrainVertexWord(uint32 LandblockWord, int32 VertexX, int32 VertexY, float& OutHeightCm, uint16& OutWord) const;
	/** True while the streamed full-detail terrain actor for LandblockWord is realized in the world (#8816). */
	bool HasRealizedTerrainBlock(uint32 LandblockWord) const;
	/** Adds the ground of every streamed landblock more than Radius landblocks from Landblock. */
	void AppendTerrainBeyond(uint32 Landblock, int32 Radius, TArray<TWeakObjectPtr<UPrimitiveComponent>>& Out) const;
	/** Which terrain GetTerrainVertex reads for a landblock: changes when a world DAT overlay's record replaces the
	 *  installed world's, or that overlay goes. Consumers that cache per-block terrain rebuild on a change. */
	uint64 GetTerrainSourceStamp(uint32 LandblockWord) const;
	/** Changes whenever any landblock's terrain record does, for a cache that reads many blocks at once. */
	uint64 GetTerrainSourceRevision() const;
	uint32 GetOriginalViewSurfaceCode(uint32 LandblockWord, int32 X, int32 Y, int32 Step) const;
	void VisitOriginalViewPlacements(uint32 LandblockWord, TFunctionRef<void(const FAcScenePlacement&, bool)> Visit);
	const FAcDatMesh* ResolveDatOutdoorMesh(uint32 ModelId);
	/** The prepared mesh is of an earlier state: the model, or a part of it, changed since. */
	bool IsChangedModel(uint32 ModelId);
	/** How far visible road paving stands above the client's terrain at a world point in (or beside)
	 *  an outdoor landblock: the largest stone rise there, and the terrain's world Z under that stone.
	 *  False where no realized, visible paving reaches the point. Remastered paving stands a few
	 *  centimetres proud of the terrain, so an object resting on the road lifts onto it (#2753).
	 *  A point within ReachCm of a stone counts as on it: with the usual reach one in a joint reads the
	 *  stones either side. Game thread. */
	bool FindRoadPavingRise(uint32 Landblock, const FVector& WorldPoint, double& OutRiseCm,
		double& OutGroundZ, double ReachCm = 10.0) const;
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
		TArray<uint8>& OutShoreBand, FString& OutError, TArray<uint8>* OutTypeWeight = nullptr);
	/** Issue #1164: install a synthetic terrain world (height table + one 9x9 record per call) so
	 *  the terrain-derived water planes and sheet can be exercised without terrain_world.bin. */
	void SetTerrainWorldForWaterTesting(int32 VertexDim, float CellSizeM,
		const TArray<float>& HeightTableMeters);
	void SetTerrainRecordForWaterTesting(uint32 LandblockWord,
		const TArray<uint8>& HeightIndices, const TArray<uint8>& TerrainTypes);
	void BuildRiverFlowForWaterTesting();
#endif

	/** Resolve the explicitly authored SeenOutside flag without treating missing data as enclosed. */
	bool TryGetCellSeenOutside(uint32 FullCellId, bool& bOutSeenOutside);
	/** Classify the player cell and publish this tick's world presentation context. */
	FWorldPresentationContextV1 PublishWorldPresentationContext(
		const FAcCoherentPresentationFrameV1& Presentation);

	/** Sample the nearest client-authored terrain vertex at an AC landblock-local position. */
	bool SampleTerrainType(uint32 LandblockWord, const FVector& AcLocalOrigin, uint8& OutType) const;
	/** The complete raw terrain word: ADR 0025 P4 selects the retail ambient STB from its type (2..6) and slot (11..15) bits. */
	bool SampleTerrainWord(uint32 LandblockWord, const FVector& AcLocalOrigin, uint16& OutWord) const;
	/** Autumn grass uses the same woodland and wetland neighbourhood as the terrain, in local AC metres. */
	float SampleAutumnWoodland(uint32 LandblockWord, const FVector& AcLocalOrigin) const;
	/** Grass within arid land, at a plant root in local AC metres. Never opens the weather climate. */
	float SampleOasisGrass(uint32 LandblockWord, const FVector& AcLocalOrigin, float Aridity) const;
	bool IsOasisRoot(uint32 LandblockWord, const FVector& AcLocalOrigin) const;
	/** Site load at an AC landblock-local position, before season weight. Can exceed one. Zero on unknown terrain. */
	float SampleWinterLoad(uint32 LandblockWord, const FVector& AcLocalOrigin) const;
	float SampleWinterCover(uint32 LandblockWord, const FVector& AcLocalOrigin) const; // The load capped at full cover.
	/** Winter cover the ground itself draws: none on a server's own terrain, whose plain material has no season (#10025). */
	float SampleWinterGroundCover(uint32 LandblockWord, const FVector& AcLocalOrigin) const;
	float SampleSpringAridity(double AcXM, double AcYM) const; // #8111: 0..1 at absolute AC metres (AcSpringAridity.h).
	float SampleWinterShelter(double AcXM, double AcYM) const; // #8155: 0..1 at absolute AC metres (AcWinterShelter.h).
	/** One landblock's value of each field, which the samples above blend. */
	float SpringAridityBlock(int32 BlockX, int32 BlockY) const;
	float WinterShelterBlock(int32 BlockX, int32 BlockY) const;
	bool IsWinterClimateProtected(uint32 LandblockWord) const; // A protected landblock, or a sheltered block centre.

	/** Build the ADR 0016 snow-settling gate around CenterWord. Each output texel is snow-climate
	 *  terrain blend x baked sky exposure. The atlas is row-major in AC +Y and spans
	 *  (2*Radius+1) landblocks on each axis. Missing control data fails closed (no snow); missing
	 *  coverage or an invalid/incomplete v3 manifest fails dry. Game-thread only because the
	 *  streamed blob handles are seeked. */
	bool BuildSnowGate(uint32 CenterWord, int32 Radius, int32 TexelsPerBlock,
		float ClimateOverride, TArray<uint8>& OutGate);
	/** BuildSnowGate under Season (an EAcSeason value), whatever the season now: the #7913 history fences. */
	bool BuildSeasonSnowGate(uint32 CenterWord, int32 Radius, int32 TexelsPerBlock, uint8 Season, float ClimateOverride, TArray<uint8>& OutGate);
	/** True when the control manifest contains this landblock. Distinguishes a nonexistent
	 *  world-edge word from a present tile whose data is temporarily unreadable. */
	bool HasSnowGateLandblock(uint32 LandblockWord) const;
	/** Build the same authored snow-climate blend without baked roof coverage (static-object history). */
	bool BuildSnowClimateGate(uint32 CenterWord, int32 Radius, int32 TexelsPerBlock, float ClimateOverride, TArray<uint8>& OutGate);
	/** Resolve one landblock-local semantic sample from the control/coverage bytes (fails closed). */
	bool TrySampleEnvironmentSurface(uint32 LandblockWord, const FVector& AcLocalOrigin, float ClimateOverride,
		float& OutSnowClimate, float& OutVisibleSnowCover, float& OutSkyExposure, float& OutRoadWeight, uint8& OutTerrainType);
	/** Whether the terrain material shows water at the point, by the ground blend it draws. RoadWeight as sampled above. */
	bool IsWaterPaintedOnTerrain(uint32 LandblockWord, const FVector& AcLocalOrigin, float RoadWeight);
	/** Height-aware ACCV v3 sky exposure for a dynamic actor (#8432); fails closed if unreadable. */
	bool TrySampleActorSkyExposure(uint32 LandblockWord, const FVector& AcLocalOrigin, float& OutSkyExposure);
	/** True when LandblockWord carries height-enabled ACCV coverage and DebugOpenObjects is off. */
	bool HasSurfaceCoverageHeight(uint32 LandblockWord) const;
	/** Copy the primary type and road weight for the off-thread flower pass. */
	int32 CopyFlowerTerrain(uint32 LandblockWord, TArray<uint8>& OutTerrain);
	bool IsCoverageWorldValid() const;

	/** Bind the current absolute-world snow-depth window to every resident terrain MID and remember
	 *  it for landblocks streamed later. Scale/Offset map absolute UE XY centimetres to buffer UV.
	 *  Does nothing when the binding is unchanged. */
	void SetSnowAccumulationBuffer(class UTexture* Texture, const FLinearColor& Scale,
		const FLinearColor& Offset);

	/** ADR 0027 P3-A: rebind the TerrainArray parameter on every resident per-landblock terrain MID
	 *  (and the shared region MID) from the asset library's current SplatArray. Subscribed to
	 *  UAcAssetLibrary::OnTerrainSplatArrayChanged so a World Art rendition commit refreshes
	 *  already-resident terrain; blocks streamed afterwards read the new SplatArray at spawn. */
	void RefreshTerrainSplatArray();
	// Re-apply the ac.turf.* dials to every resident terrain instance (surfaces revision 18).
	void RefreshTurfDials();

	/** Change-driven P6A static-snow update. Mode 0 forces dry, 1 uses conservative fallback,
	 *  and 2 consumes History. Returns false while the placement is not streamed/bound. */
	bool SetStaticSurfaceSnowHistory(uint32 LandblockWord, uint32 PlacementId, float History, uint8 Mode);
	/** The static placement drawn by Mesh rests under Floor of winter cover in clear weather: the
	 *  winter roof slab could not read its geometry, so its material snow carries the season (#8931). */
	void SetStaticSurfaceSnowRestingFloor(const UMeshComponent& Mesh, float Floor);
	/** Whether Finish is one the static placement drawn by Mesh feeds its own snow, sampled yet or not. */
	bool FollowsPlacementSnow(const UMeshComponent& Mesh, const UMaterialInterface& Finish) const;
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
	bool IsRefreshingAuthoredTierFamilies() const;
	void RefreshAuthoredSurfaceTierFamilies(const TSet<const UMaterialInterface*>& LoadedBases);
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
	/** The block's EnvCells and open sea in its terrain mesh's frame, which the terrain distance field
	 *  carves out of its closed slab (#4021, #9489). Reads the cells without changing the resident set.
	 *  False when the block's cells did not read; the sea is there all the same. */
	bool GatherTerrainCarveCells(uint32 LandblockWord, TArray<AcTerrainMeshRep::FTerrainCarveCell>& OutCells) const;
	/** The rendered ground of a landblock (its terrain cut, AC-local cm), decoded once and cached.
	 *  Null for an uncut block. Game thread. */
	TSharedPtr<const FAcTerrainGroundCoverage> FindTerrainGround(uint32 LandblockWord);
	/** The ground that what grows or lies on it may use: the rendered ground without the parts under a
	 *  building floor standing just above them, where a plant would come up through the floor (#9369).
	 *  Ground cover, regional scenery, road paving and the seasonal drifts follow it. Null where it is the
	 *  whole block. */
	TSharedPtr<const FAcTerrainGroundCoverage> FindOpenGround(uint32 LandblockWord);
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
	/** Log cumulative per-system stream cost; reset the totals when bReset (console command does). */
	void DumpStreamProfile(bool bReset);

	/** Bind every gate-carrying slot of an authored kit's exterior parts, or of an authored prop's
	 *  parts, to the native shell's or source object's weather wrapper and enable their
	 *  AuthoredExterior response (#2770). Unbound parts stay dry: they have no landblock coverage,
	 *  and interiors share some of the finishes. Parts with no gated finish are left as they are. */
	void BindAuthoredExteriorWeather(TConstArrayView<UStaticMeshComponent*> Parts,
		UMaterialInterface* NativeWrapper, FName Identity);
	/** Write an outdoor placement's or sign's winter cap affinity into its primitive data and return it
	 *  (AcWorldStreamerWinterCaps.cpp); 0 when nothing was written. */
	float BindWinterCapAffinity(UStaticMeshComponent& Mesh, float ShoreLoad = 0.0f);
	/** A server-mirrored well or forge has no static placement to register its winter cap. */
	static void RegisterWinterFixture(UStaticMeshComponent& Part);
	/** For an owner that draws parts over a placed object: bind the parts' gated finishes to the weather wrapper
	 *  Source (the placement's own mesh) wears, when it wears one -- a static placement -- and join them to that
	 *  placement's snow. A mirrored object's own weather pass wraps them instead, and with no streamer (an editor
	 *  preview) they stay dry. */
	static void BindPlacedPartsWeather(const UMeshComponent& Source, TConstArrayView<UStaticMeshComponent*> Parts,
		FName Identity);
	/** Give a part drawn for a placed static (a split composite's part, #4476) the weather the static wears:
	 *  its wrapper's landblock coverage, response and snow class, and its placement's static snow. A mirrored
	 *  object's own weather pass wraps its parts, and a source wearing no wrapper leaves the part as it is. */
	void ShareStaticSurfaceWeather(const UMeshComponent& Source, UMeshComponent& Part);
	/** Wrap a presentation owner's replacement surface in the replaced slot's native weather when its
	 *  finish carries the AuthoredExterior gate (#2770). A generated building detail slot wears a
	 *  detail-master MID rather than the native wrapper, so the hidden shell's wrapper stands in. A placed
	 *  static's slot keeps its placement's own snow (#9199). Returns what the slot now wears. */
	UMaterialInstanceDynamic* BindPresentationSurfaceWeather(UMeshComponent& Visual, int32 Slot,
		UMaterialInterface* Original);
	/** Give an owner's own MID of a gate-carrying finish the native wrapper's coverage and response, and
	 *  enable its AuthoredExterior response (#2770). For a finish whose MID carries per-instance
	 *  parameters (a banner), which a weather wrapper cannot sit over. False leaves it dry. */
	bool BindOwnedExteriorWeather(UMaterialInstanceDynamic& Owned, UMaterialInterface* NativeWrapper);
	/** The key of a current weather wrapper. An owner that sets a slot's wrapper aside under its own
	 *  material keeps it, and the wrapper's source, to rebuild the wrapper after a tier change. */
	bool GetSurfaceWeatherKey(const UMaterialInterface* Wrapper, FAcWeatherMaterialKey& OutKey) const;
	/** Rebuild a set-aside wrapper (GetSurfaceWeatherKey) at the current tier; null if current or unbuildable. */
	UMaterialInstanceDynamic* RefreshSetAsideSurfaceWeather(UMaterialInterface& Wrapper, const FAcWeatherMaterialKey& Key);
	/** The material a weather wrapper stands for, or null when Material is not one of ours. */
	UMaterialInterface* GetSurfaceWeatherSource(const UMaterialInterface* Material) const;
	/** Material is one of our wrappers built for the current surface shader tier. */
	bool IsCurrentSurfaceWeather(const UMaterialInterface* Material) const;

private:
	// New private state that needs no GC rooting goes in FAcWorldStreamerState (AcWorldStreamerState.h), and a helper that needs
	// no private member of this class there or in a .cpp: about 65 s to rebuild, against 151 s for an edit here (#9570).
	static constexpr float DefaultObjectWeatherResponseStrength = 0.95f;
	friend class UAcSurfaceWeatherService;
	friend class UAcWaterOwnershipService;
	friend class UAcStaticSnowBindingService;
	friend class FAcSandEntrance;
	friend class FAcCharacterSceneOtherGroundTest;
	friend class FAcWorldStreamerBindingRetirementTest;
	friend class FAcWorldStreamerWeatherPruningTest;
	friend class FAcWorldStreamerSceneryLifecycleTest;
	friend class FAcWorldStreamerSteadyStateTest;
	friend class FAcWorldStreamerOriginRetirementTest;
	friend class FAcWorldStreamerEnvCellRetirementTest;
	friend class FAcWorldStreamerHeldDepartureTest;
	friend class FAcTeleportHoldStartPredicateTest;
	friend class FAcNativeLogoutWorldSourceSyncTest;
	friend class FAcPreparedOverlayTest;
	friend class FAcPreparedOpeningsTest;
	friend class FAcWorldTeardownSkipsRedundantDestroyTest;
	friend class FAcNativeParticleRoomAdmissionTest;
	friend class FAcWorldStreamerInteriorAmbientTest;
	friend class FAcWorldStreamerInteriorAmbientDriftTest;
	friend class FAcDungeonVolumeLightingTest;
	friend class FAcWorldStreamerDepthNudgeTest;
	friend class FAcOriginalViewTerrainCutTest;
	friend class FAcWorldStreamerBuildingCellTest;
	friend class FAcOlthoiWholeRoomLightTest;
	friend class FAcStaticSnowBindingDeltaTest;
	friend class FAcStaticSnowRestingFloorDeltaTest;
	friend class FAcShoreSnowSiteTest;
	friend class FAcWinterFinishCoverTest;
	friend class FAcSmithExteriorTest;
	friend class FAcCeilingArtTest;
	friend class FAcFloatingTowerRoomRetryTest;
	friend class FAcDungeonBlockSourceTest;
	friend class FAcDungeonTestLandblock;
	friend class FAcWorldHibernationDungeonTest;
	friend class FAcAuthoredSurfaceTierTest;
	friend class FAcFindSceneActorsTest;
	friend class FAcPlacedContentFestiveTest;
	friend class FAcAuthoredSurfaceTierAsyncTest;
	friend class FAcMirroredStaticWeatherTest;
	friend class FAcSharedStaticWeatherTest;
	friend class FAcActorWeatherOwnershipTest;
	friend class FAcActorSnowShelterTest;
	friend class FAcTranslucentActorWeatherTest;
	friend class FAcTerrainTierRefreshTest;
	friend class FAcGroundShadowWaterCutTest;
	friend class FAcGroundTestBlock;
	friend class FAcSceneryAmbientReceiverTest;
	bool PublishWaterLifecycle(EAcWaterLandblockLifecycleV1 Kind, uint32 Landblock, uint64 StreamGeneration);
	static bool BuildWaterOwnershipBinding(const FAcWaterArtifactGroup& Artifacts, uint32 BoundLandblock,
		uint64 CandidateGeneration, uint64 StreamGeneration, uint64 OwnerEpoch,
		FAcWaterTerrainOwnershipBindingV1& OutBinding, FString& OutError);
	uint64 AllocateTerrainStreamGeneration();
	uint64 AllocateWaterOwnerEpoch();
	void RemoveWaterOwnershipResources(uint32 BoundLandblock);
	AActor* SpawnTerrain(uint32 LandblockWord, bool* bOutDefinitiveAssetFailure = nullptr,
		int32 PlayerLandblock = -1);

	// --- Terrain runtime mesh representation (issue #1015 / ADR 0041) ---
	// Generated terrain landblocks are real transient UStaticMeshes so the runtime distance-field /
	// Lumen-card generation (MattekarMeshRepresentation) can cover terrain. The embree build runs on
	// a background task (first visit; later visits load the ADR 0041 s4 disk cache); the completed
	// representation is attached on the game thread and the component's render state recreated so
	// the new proxy registers it with the Lumen scene. Inert while the default-off generation cvars
	// are off: no task is ever kicked and terrain behaves exactly as before.
	void KickTerrainMeshRepresentation(uint32 LandblockWord, class UStaticMeshComponent* Component,
		UStaticMesh* Mesh, TArray<FVector3f>&& Positions, TArray<uint32>&& Indices,
		TArray<AcTerrainMeshRep::FTerrainCarveCell>&& CarveCells);
	void DrainTerrainMeshRepresentation();
	/** Lets near landblocks join Lumen's bounced light (FAcGroundCards). */
	void UpdateGroundCards();
	/** The terrain types that show in the landblock's ground: its own, and one vertex over each edge. */
	TArray<uint8> FindGroundTypes(uint32 LandblockWord) const;
	uint64 GetTerrainDistanceFieldBulkBytes(const AActor& Actor) const;
	/** Re-apply ac.InteriorCellAmbient to every spawned interior EnvCell mesh when the cvar
	 *  changes (spawns read it once); cheap no-op when unchanged. */
	void ReapplyEnvCellInteriorAmbient();
	/** Give the building of each room that joined this tick the glow it was spawned with, so its rooms match. */
	void MatchJoinedRoomGlow();
	/** Write the glow to a built or building cell's meshes; returns how many. A dungeon cell takes none. */
	int32 WriteRoomGlow(uint32 FullCellId, float Ambient);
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
		bool bApplyCoverage, uint8 Season, float ClimateOverride, TArray<uint8>& OutGate);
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
	AActor* SpawnTerrainGenerated(uint32 LandblockWord, bool* bOutPending = nullptr); // #8357: see the .cpp
	void PrunePendingTerrainBuilds(const TSet<uint32>* Keep); // null drops every pending build
	// #9385: a generated block's control data is prepared on workers (FAcTerrainControlPrefetch) before it spawns:
	// for the blocks the player is about to bring into range, and for the desired ones still missing.
	bool UsesTerrainControl(uint32 LandblockWord) const;
	int32 GetTerrainControlPadding(uint32 LandblockWord) const;
	void RequestTerrainControl(uint32 LandblockWord, bool bHeld = false);
	int32 GetPrefetchedTerrainCount() const;
	void PrefetchApproachingBlocks(const FAcWorldStreamerTickState& Tick);
	void WarmPlacementBlocks(const TSet<uint32>& Approaching);
	void PrefetchMissingTerrainControl(const FAcWorldStreamerTickState& Tick);
	/** Spawning the block's terrain waits for no worker and prepares nothing itself. */
	bool IsTerrainControlReady(uint32 LandblockWord) const;
	// SpawnTerrainGenerated phases, called only from it in this order: the per-landblock splat MID, and the
	// volcanic thermal-light nomination from the unpadded planes (AcWorldStreamerVolcanicGround.cpp).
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
	/** Cache a decoded ground as the most recently used one. */
	void KeepTerrainGround(uint32 CacheKey, const TSharedPtr<const FAcTerrainGroundCoverage>& Ground);
	/** The plan outlines (AC-local cm) of the block's floors standing just above its terrain (AcRaisedFloors).
	 *  Reads the cells without changing the resident set. False when they did not read. */
	bool GatherRaisedFloors(uint32 LandblockWord, TArray<TArray<FVector2D, TInlineAllocator<16>>>& OutFloors);
	/** Drops the block's cached FindOpenGround: its rooms or buildings changed. */
	void ForgetOpenGround(uint32 LandblockWord);
	void RefreshVolcanicThermalLights(const FVector& PlayerUeLocation, bool bHavePlayerPose);
	void RemoveVolcanicThermalLightCandidates(uint32 LandblockWord);
	/** True for a room whose data is known to hold no geometry. False while its data or shape was not read, or it is due to be built again. */
	bool DrawsNothing(uint32 FullCellId) const;
	// Dungeon/interior EnvCell streaming (ADR 0003 P3): load the geometry map + per-cell manifest, and
	// spawn the geometry mesh for a cell on stream-in (streamed by the player's cell PVS).
	void LoadEnvCellManifest();
	void ApplyEnvCellSurfaces(UStaticMeshComponent* Mesh, uint32 ShapeKey, const TArray<uint32>& Surfaces, uint32 CellId = 0);
	// Incremental build helpers (ADR 0014 P2b/P4): each returns true only when the block/cell is
	// COMPLETELY realized and keyed into its actor map. A zero deadline is unbounded; otherwise the
	// helper advances at least one actor and yields once the deadline is reached. Partial actors live
	// in private pending maps and therefore never satisfy IsLandblockRealized. This preserves
	// "spawned == resident" for portal release while allowing ordinary movement to obey its frame budget.
	bool AdvanceEnvCell(uint32 FullCellId, double DeadlineSeconds);
	void ApplyCellStaticMaterials(UStaticMeshComponent& Mesh, const FAcEnvCell& Cell, uint32 FullCellId);
	bool IsDungeonRoom(const FAcEnvCell& Cell, uint32 FullCellId) const;
	/** True while the dungeon finish this static wears in the cell is loading; it asks for it first. */
	bool IsDungeonFinishPending(const UStaticMesh* Mesh, const FAcEnvCell& Cell, uint32 FullCellId);
	void CancelPendingEnvCell(uint32 FullCellId);
	void LoadLandblockObjectMap();
	/** The landblock statics standing inside this EnvCell (landblock_object_cells.bin). Reads the
	 *  block's placements without caching them when its scene objects are not in the window. */
	void FindSceneObjectsInCell(uint32 FullCellId, TArray<FAcScenePlacement>& OutStatics);
	bool AdvanceSceneObjects(uint32 LandblockWord, double DeadlineSeconds);
	void CancelPendingSceneObjects(uint32 LandblockWord);
	/** Records a building's shell; takes world art hung from one of those shells' ceilings out of the wind (#9010). */
	void ShelterCeilingArt(struct FAcPendingSceneBuild& Pending, uint32 LandblockWord,
		const FAcScenePlacement& Placement, UStaticMeshComponent& Mesh) const;
	void LoadLandblockSceneryMap();
	bool AdvanceScenery(uint32 LandblockWord, double DeadlineSeconds);
	void CancelPendingScenery(uint32 LandblockWord);
	/** Whether a scenery block, built or being built, has plants where a character scene now wants none, or the reverse. */
	bool HasOldClearing(uint32 LandblockWord);
	// Kick async loads for every placement's mesh; true only when all are resident-or-absent (none still
	// loading). Gate a block's spawn on this so it appears complete, not half-built (ADR 0014 P2b).
	bool PlacementMeshesReady(uint32 LandblockWord, const TArray<FAcScenePlacement>& Placements);
	TOptional<uint32> PlacementVariant(uint32 LandblockWord, const FAcScenePlacement& Placement,
		const struct FAcGardenForms* Forms = nullptr) const;
	void RefreshGardenTrial();
	void PrepareGarden(const TArray<FAcScenePlacement>& Placements,
		TArray<struct FAcGardenForms>* OutForms, bool& bAnyPending);
	void AttachHedgeSections(UStaticMeshComponent& Root, const FAcScenePlacement& Placement,
		const FAcGardenForms* Forms, uint32 LandblockWord, bool bDatPlacement);
	// Mark a building placement's shell before its mesh is first requested, with its rooms: the
	// cells of its landblock that share its frame (a building's cells do), in its mesh space.
	void MarkBuildingShell(uint32 LandblockWord, const FAcScenePlacement& Building);
	static void AddUncoveredFootprint(struct FAcPendingSceneBuild& Pending, const FAcScenePlacement& Placement,
		const class UStaticMesh& Mesh);
	// False when the landblock's cells could not be read (the rooms are then unknown).
	bool GatherBuildingShellRooms(uint32 LandblockWord, const FAcScenePlacement& Building,
		TArray<FAcShellRoom>& OutRooms) const;
	/** Keep this list's models resident this frame; Cache holds the list's distinct models keyed by CacheKey. */
	void TouchPlacementMeshResidency(uint32 CacheKey, const TArray<FAcScenePlacement>& Placements,
		TMap<uint32, FAcDistinctPlacementModels>& Cache);
	static const TArray<uint32>& DistinctPlacementModels(uint32 CacheKey,
		const TArray<FAcScenePlacement>& Placements, TMap<uint32, FAcDistinctPlacementModels>& Cache);
	bool SceneryAssetsReady(const TArray<FAcScenePlacement>& Placements, TSet<uint32>& OutAnimatedModels);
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
	// True if this landblock has any scene objects / scenery to spawn (the JSON manifest or the
	// bin offset table is the authority). Shared by TickDomain's Desired* sets AND
	// IsLandblockRealized so the readiness gate can never drift from what actually gets spawned.
	bool BlockHasSceneObjects(uint32 LandblockWord) const;
	bool BlockHasScenery(uint32 LandblockWord) const;
	// True if this landblock has any SeenOutside surface-building cells (interiors the overworld
	// streams from outside). Bin mode reads the ACEC v4 has-buildings table flag (O(1), no parse, so
	// dungeon-only blocks flown over outdoors are never parsed); JSON mode consults the resident
	// per-block index. Used by TickDomain to gate outdoor interior streaming.
	bool BlockHasBuildingCells(uint32 LandblockWord) const;
	/** The same for rooms a server added that the export does not have. */
	bool HasServerBuildingCells(uint32 LandblockWord) const;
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
	/** The room as the server has it now, unset when there is none; false when that is not known. */
	bool ReadServerRoom(uint32 Id, TOptional<FAcEnvCell>& OutRoom) const;
	/** Puts the server's cell records over the block's exported ones, without changing the resident set. */
	void OverlayWorldDatEnvCells(uint32 LandblockWord, TMap<uint32, FAcEnvCell>& InOutCells) const;
	void SetWorldDatEnvCell(uint32 Id, TOptional<FAcEnvCell> Cell);
	void RetireWorldDatEnvCellPresentation(uint32 Id);
	const FString* FindWorldDatDirectory() const;
	/**
	 * A landblock's SeenOutside rooms that a viewer outside them can see. Retail makes a room for such a viewer
	 * only when an entrance of one of the block's buildings lists it (CBldPortal::add_to_stablist), so a room
	 * whose building was removed is not there. Every SeenOutside room when the DATs cannot say.
	 */
	const TArray<uint16>& FindRoomsSeenFromOutside(uint32 LandblockWord);
	/** The same for any of a block's SeenOutside rooms, resident or not: read from the DATs on every call. */
	TArray<uint16> ReadRoomsSeenFromOutside(uint32 LandblockWord, TConstArrayView<uint16> SeenOutsideRooms) const;
	static void CollectRoomsSeenFromOutside(TConstArrayView<uint16> SeenOutsideRooms,
		const std::vector<AcCore::FDatBuilding>& Buildings, TArray<uint16>& OutRooms);
	void ForgetRoomsSeenFromOutside(uint32 LandblockWord);
	const FAcEnvCell* FindOrLoadNativeRoomCell(uint32 Id);
	bool RequiresDatRoom(uint32 Id, const FAcEnvCell& Cell) const;
	const AcCore::FDatCellStruct* FindDatRoomShape(uint32 ShapeKey);
	void RefreshDatOutdoorOverlay(const AcCore::FDatOverlayChanges& Changes);
	void ResetDatOutdoors();
	/** Generated trees, rocks and plants drawn from the server's current DATs. AcWorldStreamerDatScenery.cpp */
	void GrowDatScenery(uint32 Word, const AcCore::FDatLandBlock* Land, const AcCore::FDatLandBlockInfo& Info);
	void RetireDatScenery(uint32 Word);
	void RetireScenery(uint32 Word);
	void RetireSceneryOf(TFunctionRef<bool(uint32 ModelId)> IsAffected);
	bool IsDatMesh(uint32 ModelId, const class UStaticMesh& Mesh) const;
	bool HaveScenesChanged() const;
	const TArray<FAcScenePlacement>* ResolveScenery(uint32 Word);
	class UStaticMesh* ResolveSceneryMesh(uint32 ModelId, bool* bOutPending = nullptr);
	class UStaticMesh* ResolveSceneryMesh(uint32 ModelId, TOptional<uint32> PlacementVariant, bool* bOutPending = nullptr);
	void ClearDatOutdoorCache();
	void PrepareDatOutdoorBlock(uint32 Word);
	/** The landblock's objects in the installed DATs, before the server's patches. */
	TArray<FAcScenePlacement> ReadInstalledObjects(uint32 Word) const;
	void FindChangedModels();
	/** After the server's portal records changed: what is built from a model that changed, or changed back, builds again. */
	void RefreshChangedModels(const AcCore::FDatOverlayChanges& Changes);
	bool HasChangedRoomShape(uint32 Word) const;
	/** Which openings the prepared ground keeps under the block's current buildings. AcWorldStreamerPreparedOverlay.cpp */
	void FindLostOpenings(uint32 Word, FAcDatOutdoorBlock& Block);
	/** The object is drawn from the DAT record alone, without what preparation fitted to it. */
	bool IsPlacedFromDats(uint32 Word, const FAcScenePlacement& Placement) const;
	void FillLostOpenings(const FAcDatOutdoorBlock& Block, uint32 Word, TArray<float>& InOutCut) const;
	/** The prepared ground's openings are in force, all or in part. */
	bool UsesPreparedOpenings(uint32 Word) const;
	/** The mesh a landblock or room places: the prepared one, or a changed model's from the server's current DATs. */
	class UStaticMesh* ResolvePlacedMesh(uint32 ModelId, bool* bOutPending = nullptr);
	class UStaticMesh* ResolvePlacedMesh(uint32 ModelId, TOptional<uint32> PlacementVariant, bool* bOutPending = nullptr);
	bool CanRenderOutdoorTerrain(uint32 Word);
	void RetireDatOutdoorBlock(uint32 Word);
	void RetireDatOutdoorPlacements(uint32 Word);
	void InvalidateDatOutdoorMeshes();
	void RetireDatTerrain(uint32 Word);
	const TArray<FAcScenePlacement>* ResolveScenePlacements(uint32 Word);
	const FAcLandblockTerrain* FindRenderTerrain(uint32 Word) const;
	/** Standing ground needs the catalog's new mesh. Ground built from the world's own data never does: it is marked current. */
	bool TakesNewTerrainMesh(uint32 Word, uint64 MeshGeneration);
	/** Cover at the ground height under a placement, independent of the roof, plant or probe's own Z. */
	float WinterPlacementLoad(float TerrainAffinity, double AcXM, double AcYM) const;
	float RenderTerrainHeight(uint32 Word, int32 X, int32 Y, const FAcLandblockTerrain& Terrain) const;
	void ApplyDatTerrainMaterial(UStaticMeshComponent& Component, uint32 Word);
	/** The painter of changed ground; null while no DAT directory is known. */
	FAcDatGroundPrefetch* FindDatGround();
	TStaticArray<uint32, 64> GetDatGroundCodes(uint32 Word) const;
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
	/** Destroys retired actors for one slice, and at least one of them. */
	void DrainRetirement(bool bProfile);
	/** The character scene's last picture covers the world until portal space does (#9476). */
	bool IsUnderSceneCover() const;
	/** Nothing of the world can be seen, so what departs waits for DrainRetirement's slice. */
	bool IsWorldCovered() const;
	/** Destroys everything that is still retiring now (bridge loss and shutdown). */
	void FlushRetirement();
	/** What a tick that spawned something leaves for the next one that does not: destroying retired actors, and paving
	 *  roads too far away to show their stones. */
	void RunDeferrableWork(FAcWorldStreamerTickState& Tick, bool bHolding);
	void TickEnvCellSystem(FAcWorldStreamerTickState& Tick);
	bool RetireEnvCellsOutside(const TSet<uint32>& Desired, uint32 PlayerLandblock, double DeadlineSeconds);
	// Paving state is private; terrain actor ownership and road-presence input stay here.
	friend class UAcRoadPavingStreamer;
	friend class UAcSeasonDrifts;
	friend class UAcWinterSpindrift;
	UPROPERTY(Transient) TObjectPtr<UAcWinterSpindrift> WinterSpindrift = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcSeasonDrifts> SeasonDrifts = nullptr;
	UPROPERTY(Transient) TObjectPtr<UAcRoadPavingStreamer> RoadPaving = nullptr;
	void TickRoadPaving(bool bHavePlayerLandblock, uint32 PlayerLandblock, bool bIndoors, bool bDeferUnseen);
	bool GetTerrainGridPositions(uint32 Word, TArray<FVector>& OutGrid) const;
	class UMeshComponent* FindTerrainSplatSurface(uint32 Word) const;

	friend class UAcHoltburgDetailStreamer;
	UPROPERTY(Transient) TObjectPtr<UAcHoltburgDetailStreamer> HoltburgDetail = nullptr;
	/** Winter's lying snow slabs on outdoor placements' tops (#7940). */
	UPROPERTY(Transient) TObjectPtr<UAcWinterRoofSnow> WinterRoofSnow = nullptr;
	/** The generated dressing that finishes over later ticks: Holtburg building detail, generated dungeon pieces, then winter roof snow. */
	void TickPlacementDressing(const FVector& PlayerLocation);
	// World-owned, source-local fits survive placement stream-out without retaining actors; SandEntranceFit is one a worker fits (#8623).
	UPROPERTY(Transient) TObjectPtr<class UStaticMesh> SandEntranceDressing = nullptr;
	TWeakObjectPtr<const class UStaticMesh> SandEntranceShell;
	TSharedPtr<struct FAcSandEntranceFit> SandEntranceFit;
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
	friend class FAcRetailBuildingShellsTest;
	friend class FAcTownDecorationAssetsTest;
	friend class UAcDungeonDressing; // generated dungeon dressing loads its strips with the furnished chamber set
	bool EnsureTownDecorationAssets(uint32 Landblock, uint32 ModelOrShape);
	/** Request one set for a landblock; true once loaded or failed. It stays while that landblock is resident (FAcTownDecorationLoad). */
	bool EnsureTownDecorationSet(AcTownDecorationAssets::ESet Set, uint32 Landblock);
	FName RiverstonePassageRole(const FAcEnvCell& Cell, uint32 FullCellId) const;
	bool EnsureDungeonCellAssets(const FAcEnvCell& Cell, uint32 FullCellId, bool bChamber);
	bool EnsureDrudgeCellAssets(const FAcEnvCell& Cell, uint32 FullCellId);
	void ResetTownDecorationAssets();
	void ReleaseUnusedTownDecorationSets(double NowSeconds); // #4807, AcTownDecorationAssets.h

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

	/** Every Add / Remove / Reset of the terrain, scene or scenery actor maps marks a residency change
	 *  (GetResidencyRevision). Bodies in AcWorldStreamerState.h. */
	void MarkResidencyChanged();
	void AddTerrainActorEntry(uint32 Word, AActor* Actor);
	void RemoveTerrainActorEntry(uint32 Word);
	void ClearTerrainActorEntries();
	template <typename TIterator>
	void RemoveResidencyEntry(TIterator& It);
	void BuildSeaExposure();
	UPROPERTY(Transient)
	TObjectPtr<class UTexture2D> SeaExposureTexture = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<AActor> VolcanicThermalLightOwner;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UPointLightComponent>> VolcanicThermalLightPool;
	UPROPERTY(Transient) TSet<TObjectPtr<UTexture2D>> PendingTerrainTextures; // pending builds' control textures
	// Terrain-water ownership resources, revision, lifecycle sink and rendition participant.
	UPROPERTY(Transient)
	TObjectPtr<class UAcWaterOwnershipService> WaterOwnership = nullptr;
	UPROPERTY(Transient)
	TObjectPtr<class UTexture> SnowAccumulationTexture;
	// The reader owns byte-record indices and file handles; generated resources stay on the streamer.
	friend class FAcBakedTerrainReader;
	TPimplPtr<FAcBakedTerrainReader> BakedTerrain;
	/** The private state that needs no GC rooting (AcWorldStreamerState.h); never null. */
	TPimplPtr<FAcWorldStreamerState> StreamerState;
	FAcWorldStreamerState& State() { return *StreamerState; }
	const FAcWorldStreamerState& State() const { return *StreamerState; }
	void GetTerrainControlDimensions(int32& OutResolution, int32& OutBytesPerTexel) const;

	/** Room for a dressing window's rendered and open grounds. */
	static constexpr int32 TerrainGroundCacheEntries = 192;

	/** Read one landblock's control planes (idx then wt, resolution^2 * bytes-per-texel
	 *  bytes each) from the world control blob, expanding v3 uniform records to full planes. Returns
	 *  false if the block has no record or the read/inflate fails. Game-thread only (seeks the shared
	 *  reader's control-file handle). */
	bool ReadControlPlanes(uint32 Word, TArray<uint8>& IdxPlane, TArray<uint8>& WtPlane);
	bool ReadControlPlanes(uint32 Word, TArray<uint8>& IdxPlane, TArray<uint8>& WtPlane,
		FAcControlReadScratch& Scratch);
	bool BuildPaddedSnowControlPlanes(uint32 Word, TArray<uint8>& IdxPlane,
		TArray<uint8>& WtPlane);
	/** One control texel, X and Y at most one block outside Word; an unreadable neighbour clamps to Word's edge.
	 *  The next resolve may move the tile, so read it at once. */
	const FAcEnvironmentSurfaceSemanticTile* ResolveControlTexel(uint32 Word, int32 X, int32 Y, int64& OutIndex);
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
	void FinishCragstoneStructure(UMeshComponent& Source, uint32 Identity, const TArray<uint32>* CellSurfaces = nullptr,
		uint32 FullCellId = 0, TConstArrayView<FVector> Furniture = {});
	/** Where the statics of a landblock's rooms of one shape stand, in the source's own frame. False
	 *  when the landblock's rooms could not be read this tick. */
	bool FindRoomFurniture(const UMeshComponent& Source, uint32 Landblock, uint32 ShapeKey, TArray<FVector>& OutFurniture);
	/** Finish the floating towers whose rooms could not be read when they streamed in. */
	void TickWaitingTowers();
	void BindSurfaceCoverage(UMaterialInstanceDynamic& MID, uint32 Word);
	void RefreshSurfaceShaderTier(uint8 Tier, uint64 Generation);
	void RefreshResidentSurfaceShaderMaterials();
	void PurgeStaleSurfaceWeatherGenerations(uint64 KeepGeneration);
	void RefreshStaticSnowBindingMaterialInstances();
	void ApplyVolcanicPillarMaterial(UMeshComponent* Mesh, uint32 LandblockWord,
		uint32 SetupId);
	void ApplyVolcanicDeadTreeMaterial(UMeshComponent* Mesh, uint32 LandblockWord,
		uint32 SetupId);
	void PruneSurfaceWeatherCaches(const TSet<uint32>& KeepWords);
	/** Winter gives bare branches light shelter and evergreen skirts graded shelter. Default uses the bake. */
	bool ReadSeasonCoveragePlane(uint32 Word, bool bWinter, TArray<uint8>& Plane);
	void ReleaseWinterCrownShelter(uint32 Word, TArray<uint8>& Plane);
	bool SetWinterDriftShelter(uint32 Word, int32 CellX, int32 CellY, AcWinterDriftMesh::FPatch& Patch);
	/** Re-upload resident crown coverage textures in place as Winter starts or ends, a few a tick (#8049). */
	void SyncCoverageSeason();
	static constexpr int32 MaxEnvironmentSurfaceSemanticTiles = 64;
	/** The surface-weather wrappers, their cache and roots (AcSurfaceWeatherService.h). A default subobject,
	 *  so a bare streamer (tests, the meshrep commandlet) has one too. */
	UPROPERTY(Transient)
	TObjectPtr<class UAcSurfaceWeatherService> SurfaceWeather = nullptr;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTexture2D>> CoverageTextureRoots;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTexture2D>> TownWearTextureRoots;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> TownWearZeroTexture;
	void LoadTownWear();
	void BindTownWear(UMaterialInstanceDynamic* Material, uint32 Word);
	void PruneTownWear(const TSet<uint32>& KeepWords);
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> VolcanicPillarMaterial;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMesh>> VolcanicAshClutterMeshes;
	/** The static-snow bindings and their delta stream (AcStaticSnowBindingService.h). */
	UPROPERTY(Transient)
	TObjectPtr<class UAcStaticSnowBindingService> StaticSnow = nullptr;
	static uint64 StaticSnowKey(uint32 LandblockWord, uint32 PlacementId)
	{
		return (static_cast<uint64>(LandblockWord) << 32) | PlacementId;
	}
	void BindStaticSurfaceSnow(UMeshComponent* Mesh, uint32 LandblockWord, uint32 PlacementId,
		const TOptional<FAcShoreSnowSite>& ShoreSite = {});
	/** The nearest land to a posed structure whose top clears the water under it (#9285). Unset over land, below the
	 *  water, for plants and rocks that belong in the water, and with no land within a landblock's width. */
	TOptional<FAcShoreSnowSite> FindShoreSnowSite(const UStaticMeshComponent& Mesh, uint32 ModelId) const;
	/** Put a per-placement snow MID on each of Mesh's slots (bWrappedOnly: those wearing a weather wrapper) and add
	 *  it to Binding. */
	void AddStaticSnowMaterials(UMeshComponent& Mesh, FAcStaticSnowBinding& Binding, bool bWrappedOnly = false);
	/** One slot of AddStaticSnowMaterials. Returns the slot's new MID, or null when the slot is left as it is. */
	UMaterialInstanceDynamic* AddStaticSnowMaterial(UMeshComponent& Mesh, int32 Slot, FAcStaticSnowBinding& Binding,
		bool bWrappedOnly);
	/** BindPlacedPartsWeather for this streamer. */
	void BindPartsToPlacement(const UMeshComponent& Source, TConstArrayView<UStaticMeshComponent*> Parts, FName Identity);
	/** Part is drawn in Source's place: it wears the snow of Source's placement, or of each of its instances (#9199). */
	void JoinPlacementSnow(const UMeshComponent& Source, UMeshComponent& Part, bool bWrappedOnly);
	void PopulateStaticSnowPlacement(FAcStaticSnowBinding& Binding, uint32 LandblockWord,
		const FTransform& WorldTransform) const;
	void AddStaticSnowBinding(uint32 LandblockWord, uint32 PlacementId,
		FAcStaticSnowBinding&& Binding);
	void CommitStaticSnowBindings(TMap<uint64, FAcStaticSnowBinding>& Bindings);
	uint64 AllocateStaticSnowStreamGeneration();
	void RemoveStaticSnowBindings(uint32 LandblockWord,
		EAcStaticSnowSpatialKindV1 SpatialKind);
	void RemoveStaticSnowBindings(const TSet<uint32>& LandblockWords,
		EAcStaticSnowSpatialKindV1 SpatialKind);

	friend class FAcDatRoomPortalRefreshTest;
	friend class FAcRoomsSeenFromOutsideTest;
	friend class FAcEmptyRoomReadyTest;
	friend class FAcObjectsInUnseenRoomsTest;
	friend class FAcDatOutdoorTerrainTest;
	friend class FAcDatOutdoorSceneryTest;
	friend class FAcDatOutdoorWinterGroundTest;
	friend class FAcTerrainNewCatalogTest;
	friend class FAcTerrainHeightSampleMatchesMeshTest;
	/** Log and reset EnvCellBuildProfile when this tick advanced any cell. */
	void LogEnvCellBuildProfile(int32 DesiredCells);
	/** A cell's build is complete: keep its actors and tell the passes that read a finished room. */
	void FinishEnvCell(uint32 FullCellId, const FAcEnvCell& Cell, FAcPendingEnvCellBuild&& Completed);
	/** A finished room's landblock statics that have spawned clear its Remastered relief (#3962) and
	 *  settle onto its surfaces (#3966); run from whichever of the room and its landblock's statics
	 *  finishes last. */
	void AttachContainedStaticFits(uint32 FullCellId);

	static constexpr int32 StreamedTouchRetainLimit = 64;
	/** The pass inputs for this tick, with the residency maps as they stand now. */
	FAcStreamSteadyKey MakeStreamSteadyKey(uint32 PlayerLandblock, uint32 PlayerCellId,
		bool bIndoors, bool bInEnvCell, bool bPortalBulk, bool bTeleportActive) const;
	/** After a full pass: whether it left nothing to do, so the next tick may skip while the key
	 *  repeats. Every desired key of every layer realized (an unresolvable terrain block keeps
	 *  retrying, so none may be pending), no incremental build in flight, nothing retiring, every
	 *  realized block at the current generations, and the keep-alive pass complete. */
	bool IsStreamRealizationSettled(const FAcStreamSteadyKey& Key, bool bHavePlayerLandblock,
		const TSet<uint32>& DesiredTerrain, const TSet<uint32>& DesiredScene,
		const TSet<uint32>& DesiredScenery, const TSet<uint32>& DesiredEnvCells) const;
	/** What such a pass still waits for, as ac.Stream.Status names it; null when nothing. */
	const TCHAR* FindUnsettledStream(const FAcStreamSteadyKey& Key, bool bHavePlayerLandblock,
		const TSet<uint32>& DesiredTerrain, const TSet<uint32>& DesiredScene,
		const TSet<uint32>& DesiredScenery, const TSet<uint32>& DesiredEnvCells) const;
	/** Forget the retained window after the resolver's keys were cleared (bridge loss, deinit). */
	void ResetStreamedResidencyRetention();
	/** The streamed-mesh keep-alive: true while the desired windows repeat (the resolver then retains the last
	 *  pass's keys), otherwise it touches every desired block's distinct models. */
	bool KeepStreamedWindowResident(const FAcWorldStreamerTickState& Tick);
	/** Keep every desired block's models resident; false when some desired block could not resolve. */
	bool TouchStreamedResidencyWindow(const TSet<uint32>& DesiredScene,
		const TArray<uint32>& OrderedDesiredScenery, const TSet<uint32>& DesiredEnvCells);

};
