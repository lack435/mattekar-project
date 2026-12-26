#pragma once

#include "CoreMinimal.h"

class FDistanceFieldVolumeData;
class FCardRepresentationData;
class FQueuedThreadPool;

// Runtime, cooker-less mesh-representation generation (issue #1009).
//
// This is the public seam the AcBridge runtime-content cache calls into. The implementation
// hosts an un-gated copy of UE's editor-only signed-distance-field builder in a Runtime module
// that links embree directly. ADR 0041 owns the accepted runtime contract.
namespace MattekarMeshRepresentation
{
	// An oriented box removed from a distance field (FRuntimeMeshGeometry::CarveBoxes), in the
	// mesh's local space.
	struct FCarveBox
	{
		FVector3f Center = FVector3f::ZeroVector;
		FVector3f HalfExtent = FVector3f::ZeroVector;
		FQuat4f Rotation = FQuat4f::Identity;
	};

	// Signed distance from a local-space point to a carve box: negative inside, positive outside.
	MATTEKARMESHREPRESENTATION_API float CarveBoxSignedDistance(const FCarveBox& Box, const FVector3f& Point);

	// Raw, decoded triangle geometry for one runtime mesh. Positions are local-space; Indices is
	// a triangle list into Positions. This is the DAT-derived form available off the game thread
	// (from FAcRuntimeStaticMeshData) before the UStaticMesh render data is built, so the
	// expensive embree ray-cast runs in the async prepare stage, not on the game thread.
	struct FRuntimeMeshGeometry
	{
		TConstArrayView<FVector3f> Positions;
		TConstArrayView<uint32> Indices;
		// Local-space bounds. If unset (IsValid == false) the builder computes them from Positions.
		FBox3f LocalBounds = FBox3f(ForceInit);
		// AC's DAT geometry is single-sided and interior-facing (EnvCell shells enclose the
		// viewer), which degenerates a signed distance field built from outside. The runtime
		// corpus therefore sets this TRUE (AcRuntimeContentCacheDomain): the DF becomes an
		// unsigned thin band tracing from either side, and card generation switches to the
		// two-sided box projection. Defaulting false here only preserves the neutral engine
		// meaning for other callers.
		bool bGenerateAsIfTwoSided = false;
		// Which of the six axis-aligned card directions the Lumen-card builder may emit, one bit
		// per engine AxisAlignedDirectionIndex (see ECardDirection). The default keeps every
		// direction. A two-sided build emits ONE full-extent box card per direction, so a
		// heightsheet such as a terrain landblock would carry a 512-texel card facing straight
		// DOWN that no ray ever samples (the closed-slab distance field keeps every ray origin
		// above the sheet); the terrain path clears that bit (issue #1177).
		uint8 CardDirectionMask = 0x3F;
		// Distance-field input only. A surface-building EnvCell shell is a single-sided sheet of
		// wall quads: its as-if-two-sided field is a thin unsigned band that Lumen's sphere
		// traces step across, so the room reads as open ground (rays leave through the walls to
		// the terrain and sky, and the wall cards are never sampled -- Holtburg grocery cottage
		// finding). When positive, the DF is built instead from a closed solid: every triangle
		// extruded this many centimetres BEHIND its face (corrected ACSM shells face the room,
		// so that is outside it), wound outward, and traced as a normal signed
		// field, so a wall is a slab a trace stops at -- on the authored face itself, where the
		// Lumen cards captured the surface, so card samples still match. The caller builds the
		// cards from the input winding so they face the room. The value enters the cache
		// hash only when set.
		float SolidShellCm = 0.0f;
		// With SolidShellCm: put half the thickness on each side of the face instead of all of it
		// behind. For a shell seen from BOTH sides (a building exterior: its outside from the
		// street, its underside as the room's roof) neither face may move by more than the
		// surface-cache depth bias (20 cm in mesh space), so a thin centred slab keeps every
		// trace within reach of the cards on either side.
		bool bSolidShellCentred = false;
		// Card input only, for a one-sided build (bGenerateAsIfTwoSided false). A sheet seen from
		// both sides (a building exterior: its street face, and from inside the room's roof and
		// gables) gets cards from both windings. Each winding is traced as its own one-sided
		// scene and their surfels are pooled before clustering. One scene holding both would give
		// every face a coincident reversed twin, and the surfel tracer keeps whichever of the two
		// embree reports first: a face whose back twin won got no surfels, so whole street walls
		// and terrace tops went uncarded (#4095). Hashed when set.
		//
		// The reversed winding is the room side, and most of it is never seen: it sits right
		// behind the building's own room surfaces, or sealed inside the shell. Its surfels are
		// kept only where someone can see them: a hemisphere of rays from the surfel reaches
		// open air or a room surface facing it (RoomPositions / RoomIndices).
		bool bCardsFromBothWindings = false;
		// Card input only, with bCardsFromBothWindings: the building's rooms (its EnvCell shells)
		// in this mesh's local space, each triangle wound to face its room the way this mesh's
		// front faces are. Empty for a building without rooms: its room side is then kept only
		// where open air sees it (a freestanding wall's far face). Hashed when non-empty.
		TConstArrayView<FVector3f> RoomPositions;
		TConstArrayView<uint32> RoomIndices;
		// Card input only, with bCardsFromBothWindings: keep the whole reversed winding, without
		// the seen test. For a building whose rooms could not be read: carding all of its room
		// side costs atlas, while guessing it roomless could drop cards a room needs. Hashed when
		// set.
		bool bCardWholeRoomSide = false;
		// Terrain only: revision of the closed-slab derivation the DF input is built with
		// (AcWorldStreamerTerrainMeshRep BuildClosedTerrainDfArrays). Hashed when nonzero so a
		// changed slab regenerates the terrain fields without orphaning every other entry.
		// 2 = skirts and cap oriented by geometry (away from the slab) rather than by winding.
		uint8 ClosedSlabRevision = 0;
		// Distance-field input only. Boxes subtracted from the field: each voxel's distance
		// becomes max(distance, -distance to the box), so a box can only open space, never add
		// solid. Terrain carves its landblock's EnvCells out of the closed slab, which otherwise
		// fills a basement that reaches past its building's footprint (#4021). Hashed when
		// non-empty.
		TConstArrayView<FCarveBox> CarveBoxes;
	};

	// Extrude every triangle of a sheet into a closed slab of the given thickness behind
	// its face (the sheet itself stays put) and emit the slab faces wound so each outward normal follows the
	// engine's (V1-V2)x(V0-V2) face convention -- the orientation the signed-field sign vote
	// reads through FEmbreeRay::GetHitNormal. Degenerate input triangles emit nothing. Callable
	// off the game thread; used by the DF builder and covered by the module tests.
	MATTEKARMESHREPRESENTATION_API void BuildSolidShellArrays(
		TConstArrayView<FVector3f> Positions,
		TConstArrayView<uint32> Indices,
		float ThicknessCm,
		bool bCentred,
		TArray<FVector3f>& OutPositions,
		TArray<uint32>& OutIndices);

	// Bit per axis-aligned card direction, in the engine's AxisAlignedDirectionIndex order
	// (index / 2 = axis, index & 1 = positive).
	enum ECardDirection : uint8
	{
		CardDirectionNegX = 1 << 0,
		CardDirectionPosX = 1 << 1,
		CardDirectionNegY = 1 << 2,
		CardDirectionPosY = 1 << 3,
		CardDirectionNegZ = 1 << 4,
		CardDirectionPosZ = 1 << 5,
		CardDirectionsAll = 0x3F,
	};

	// Outcome + measurement payload for one generation attempt.
	struct FDistanceFieldResult
	{
		bool bGenerated = false;   // true when OutData was filled
		double BuildSeconds = 0.0; // wall-clock of the embree build (0 when skipped)
		int64 ResourceBytes = 0;   // OutData resource size (0 when skipped)
	};

	// Generate a signed distance field for one DAT-derived mesh, with no cooker and no DDC.
	// Fills OutData and returns bGenerated=true on success. A safe no-op returning
	// bGenerated=false when the feature is disabled, the geometry is degenerate, or embree is
	// unavailable. Callable off the game thread.
	MATTEKARMESHREPRESENTATION_API FDistanceFieldResult GenerateStaticMeshDistanceField(
		const FRuntimeMeshGeometry& Geometry,
		float DistanceFieldResolutionScale,
		FDistanceFieldVolumeData& OutData);

	// State of the ac.RuntimeDistanceFields cvar. The caller samples this once per prepare batch
	// so a mid-batch toggle can't split a single mesh's generate/attach across states.
	MATTEKARMESHREPRESENTATION_API bool IsRuntimeDistanceFieldGenerationEnabled();

	// Outcome + measurement payload for one Lumen mesh-card generation attempt.
	struct FMeshCardResult
	{
		bool bGenerated = false;   // true when OutData was filled
		double BuildSeconds = 0.0; // wall-clock of the surfel/clustering build (0 when skipped)
		int32 NumCards = 0;        // cards produced across all six axis directions
	};

	// Generate Lumen mesh cards for one DAT-derived static mesh, with no cooker and no DDC.
	// Cards are the surface-cache representation Lumen needs; they share the embree scene with the
	// distance-field builder but do not require the DF data. Fills OutData and returns
	// bGenerated=true on success; a safe no-op returning false when disabled/degenerate. Callable
	// off the game thread.
	MATTEKARMESHREPRESENTATION_API FMeshCardResult GenerateStaticMeshCards(
		const FRuntimeMeshGeometry& Geometry,
		FCardRepresentationData& OutData);

	// State of the ac.RuntimeLumenCards cvar (mesh-card generation), sampled once per prepare batch.
	MATTEKARMESHREPRESENTATION_API bool IsRuntimeLumenCardGenerationEnabled();

	// The one pool every representation build runs on (issue #1181): bounded to a quarter of the
	// hardware threads, below-normal priority, created on first use and destroyed with the module.
	// The engine's general thread pool is FIFO, so a first-visit burst of multi-second embree
	// builds queued there (225 terrain blocks at Holtburg) held every later job -- including the
	// content cache's own decode workers, which stage a landblock's buildings, scenery and
	// EnvCells -- behind a minutes-long backlog. Keeping the builds on their own pool means the
	// streamer never waits on them: a mesh draws as soon as its geometry commits and its
	// representations attach whenever this pool gets to them.
	MATTEKARMESHREPRESENTATION_API FQueuedThreadPool& GetRepresentationBuildPool();

	// The process is exiting (#7307): every build still queued returns at once and a build already
	// running stops at its next brick (distance field) or direction (cards), reporting nothing
	// generated, so no partial entry is stored and shutdown does not wait out a first-visit
	// backlog. One-way. Called on the game thread once an exit is under way (the engine's own exit
	// flag is a plain bool, so the pool threads read only this atomic one).
	MATTEKARMESHREPRESENTATION_API void StopRepresentationBuildsForExit();
	MATTEKARMESHREPRESENTATION_API bool AreRepresentationBuildsStoppedForExit();

	// --- Persist-once local disk cache (ADR 0041 section 4) ---
	//
	// DF/card generation costs 0.01-5.4s per mesh, hundreds per town, and the in-memory LRU
	// re-pays it every launch and on every re-stream after eviction. This cache persists the
	// generated FDistanceFieldVolumeData / FCardRepresentationData to local disk, keyed by a hash
	// of the geometry + build parameters + builder version, so generation is paid on first-ever
	// visit and every later launch/visit deserializes instead. The files are derived data: safe to
	// delete wholesale (they regenerate) and invalidated by hash when the builders or inputs
	// change. All functions are callable off the game thread.
	//
	// Two tiers (issue #1182). The LOCAL tier (Saved/AcMeshRepCache) is writable, capped, and
	// LRU-evicted. Below it sits the SHIPPED tier: a read-only directory of the same files under
	// the installed content root (Content/Mattekar/Rendition/MeshRepCache), precomputed by the
	// AcMeshRepPrecompute commandlet with the same builders and the same hash, so a fresh install
	// never pays first-visit generation for anything it holds. A load tries local first, then
	// shipped; a miss in both generates and stores LOCALLY (the shipped tier is never written,
	// evicted, or invalidated at runtime -- a stale or damaged shipped file is simply a miss).
	// The installer binds the directory to the Base identity through the
	// rendition_meshrep_cache.json sidecar (tools/rendition/meshrep_cache_v1.py): every file's
	// size and SHA-256 is validated at install time, and the runtime relies on each file's own
	// payload checksum after that.

	// Which parts a disk-cache load produced, and from which tier.
	struct FMeshRepDiskCacheLoad
	{
		bool bDistanceField = false;
		bool bCards = false;
		// True when the parts above came from the read-only shipped tier rather than the local one.
		bool bFromShippedTier = false;
	};

	// State of the ac.RuntimeMeshRepDiskCache cvar. On by default: it only matters while the
	// generation cvars are on (they ship on).
	MATTEKARMESHREPRESENTATION_API bool IsMeshRepresentationDiskCacheEnabled();

	// Hash identifying one mesh's representation build: geometry positions + indices +
	// two-sidedness + DF resolution scale + the builder version constant. Stable across launches.
	MATTEKARMESHREPRESENTATION_API uint64 ComputeMeshRepresentationHash(
		const FRuntimeMeshGeometry& Geometry,
		float DistanceFieldResolutionScale);

	// Load a cached representation. Fills whichever of OutDistanceField/OutCards are non-null AND
	// present in the cache file; the returned flags say which. A miss, a stale format, or a
	// truncated/corrupt file loads nothing (never partially fills an output).
	MATTEKARMESHREPRESENTATION_API FMeshRepDiskCacheLoad LoadMeshRepresentationFromDisk(
		uint64 GeometryHash,
		FDistanceFieldVolumeData* OutDistanceField,
		FCardRepresentationData* OutCards);

	// Store a representation, overwriting any existing file for this hash. Pass every part that
	// exists (loaded or generated) so the file always holds the union. Null parts are recorded as
	// absent. Returns false on I/O failure (the cache then simply misses next launch). A
	// successful store also enforces the ac.RuntimeMeshRepDiskCacheMaxMB cap (below).
	MATTEKARMESHREPRESENTATION_API bool StoreMeshRepresentationToDisk(
		uint64 GeometryHash,
		const FDistanceFieldVolumeData* DistanceField,
		const FCardRepresentationData* Cards);

	// --- Cache cap (ADR 0041 section 7 item 4) ---
	//
	// The directory is bounded by ac.RuntimeMeshRepDiskCacheMaxMB (0 = unbounded). Every cache
	// hit refreshes the file's modification time, and when a store pushes the total over the cap
	// the least recently used files are deleted until the total is under 7/8 of it.

	// One cache file as the eviction policy sees it.
	struct FMeshRepCacheFile
	{
		int64 Bytes = 0;
		FDateTime LastUsed;
	};

	// The pure eviction policy: indices into Files, least recently used first, until the
	// remaining total is at or under TargetBytes (ties fall back to index order). Empty when
	// the total already fits.
	MATTEKARMESHREPRESENTATION_API TArray<int32> SelectMeshRepCacheEvictions(
		TConstArrayView<FMeshRepCacheFile> Files, int64 TargetBytes);

	// Applies the policy to the cache directory against an explicit cap in bytes (the store
	// path passes the cvar). Returns the number of files deleted; 0 for a non-positive cap.
	MATTEKARMESHREPRESENTATION_API int32 EnforceMeshRepresentationDiskCacheCap(int64 CapBytes);

	// Interpolating distances fills a concave crease in, the more the wider the voxels: in the two coarser detail levels
	// the ground stood above the real one along every crease at the foot of a slope, shut the sky light out of it and
	// left a straight dark line there (#9739). Raises the voxels round each point of the given surface that reads as
	// solid until it reads as surface. Flat ground, slopes and ridges keep their values, and so does the full level.
	// Call it after StoreMeshRepresentationToDisk (the cache keeps the field as built) and before
	// CompactDistanceFieldInMemory.
	MATTEKARMESHREPRESENTATION_API void KeepCreasesOpen(
		FDistanceFieldVolumeData& DistanceField,
		TConstArrayView<FVector3f> Positions,
		TConstArrayView<uint32> Indices);

	// Holds the streamed part of a runtime field compressed in memory (ac.RuntimeMeshRepCompressInMemory, #9608). Call it
	// on the building thread, after StoreMeshRepresentationToDisk and before the renderer can see the field.
	MATTEKARMESHREPRESENTATION_API void CompactDistanceFieldInMemory(FDistanceFieldVolumeData& DistanceField);

	// The local-tier file for one hash (whether or not it exists). The precompute walker sizes its
	// output through this; the runtime never needs it.
	MATTEKARMESHREPRESENTATION_API FString GetMeshRepresentationDiskCacheFilePath(
		uint64 GeometryHash);

	// Point the LOCAL tier at another directory (empty = the real Saved/AcMeshRepCache). Used by
	// the tests and by the precompute walker, which writes a shipped-tier directory through the
	// ordinary store path.
	MATTEKARMESHREPRESENTATION_API void SetMeshRepresentationDiskCacheDirectoryOverride(
		const FString& Directory);

	// Point the read-only SHIPPED tier at another directory (empty = the installed default).
	MATTEKARMESHREPRESENTATION_API void SetMeshRepresentationShippedCacheDirectoryOverride(
		const FString& Directory);

	// The overrides as set (empty when none), so a caller that redirects the tiers for a scope
	// can put back exactly what it found.
	MATTEKARMESHREPRESENTATION_API FString GetMeshRepresentationDiskCacheDirectoryOverride();
	MATTEKARMESHREPRESENTATION_API FString GetMeshRepresentationShippedCacheDirectoryOverride();

	// The directory the shipped tier reads (the override when set, else the installed default).
	MATTEKARMESHREPRESENTATION_API FString GetMeshRepresentationShippedCacheDirectory();

	// The builder version folded into every cache hash and the on-disk file format version. The
	// precompute walker records both in the shipped tier's version marker so the staging tools
	// can refuse a tier authored by an older builder (every one of its files would miss).
	MATTEKARMESHREPRESENTATION_API uint32 GetMeshRepresentationBuilderVersion();
	MATTEKARMESHREPRESENTATION_API uint32 GetMeshRepresentationFileVersion();
}
