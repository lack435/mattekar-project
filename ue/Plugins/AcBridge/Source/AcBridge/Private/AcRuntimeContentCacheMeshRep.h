#pragma once

#include "CoreMinimal.h"
#include "AcRuntimeContentCacheDomain.h"

class FCardRepresentationData;
class FDistanceFieldVolumeData;
class UStaticMesh;

// Runtime mesh representations for the content cache (issues #1009 / #1181, ADR 0041).
//
// A bound static mesh's signed distance field and Lumen mesh cards are built on the cache's
// dedicated pool AFTER the decoded geometry has been handed to the commit queue, so the mesh
// draws as soon as its geometry commits and the representations attach when they arrive --
// the terrain pattern (AcWorldStreamerTerrainMeshRep). This unit holds the build (disk-cache
// tier, embree generation, store), the attach, and the game-thread drain that joins finished
// payloads to their resident meshes; the domain owns the queues and the residency accounting.
namespace AcRuntimeContentCachePrivate
{
	inline uint64 AddCharge(uint64 Left, uint64 Right)
	{
		return Left > MAX_uint64 - Right ? MAX_uint64 : Left + Right;
	}

	// One mesh's finished representations. Null parts mean the corresponding cvar
	// (ac.RuntimeDistanceFields / ac.RuntimeLumenCards) was off, the build failed, or the
	// request was cancelled mid-flight.
	struct FMeshRepPayload
	{
		FMeshRepPayload();
		~FMeshRepPayload();
		FMeshRepPayload(const FMeshRepPayload&) = delete;
		FMeshRepPayload& operator=(const FMeshRepPayload&) = delete;

		uint64 Key = 0;
		TUniquePtr<FDistanceFieldVolumeData> DistanceField;
		TUniquePtr<FCardRepresentationData> Cards;
		double BuildSeconds = 0.0;
		bool bDistanceFieldFromDisk = false;
		bool bCardsFromDisk = false;
		// The disk-cache key the build used (0 while the disk cache is off), and whether the
		// store of a freshly generated part failed. The precompute walker sizes its output by the
		// hash and fails an item on a failed store (issue #1182); the runtime reads neither (a
		// failed store just means the entry regenerates next launch).
		uint64 GeometryHash = 0;
		bool bStoreFailed = false;

		bool HasAnyRepresentation() const;
		// What the payload adds to the resident charge once attached: the same accounting the
		// mesh's own GetResourceSizeEx applies to representations attached before commit.
		uint64 ResourceBytes() const;
	};

	// Build one mesh's representations from its decoded geometry (local-space positions and a
	// triangle list): the ADR 0041 s4 disk tier first, then embree for whatever is still missing,
	// then store the union. Callable off the game thread; samples the generation cvars itself.
	// Shell.Cm > 0 builds the distance field from closed slabs instead of the thin
	// as-if-two-sided band (FRuntimeMeshGeometry::SolidShellCm) and the cards one-sided from
	// the input winding (room side), or from both windings when Shell.bCardsBothSides.
	void BuildMeshRepresentation(
		uint64 Key,
		TConstArrayView<FVector3f> Positions,
		TConstArrayView<uint32> Indices,
		const FAcMeshRepSolidShell& Shell,
		FMeshRepPayload& Out);

	// The EnvCell shape policy (ac.RuntimeEnvCellSolidShellCm; 0 = the thin band): a one-sided
	// slab behind the faces with cards from the room side. The EnvCell shape cache and the
	// precompute walker's envcell class both use it.
	FAcMeshRepSolidShell EnvCellSolidShell();
	// The building-exterior policy (ac.RuntimeBuildingSolidShellCm; 0 = the thin band): a thin
	// centred slab with cards from both windings, for the landblock building shells the streamer
	// marks on the setup cache before requesting them. The marker adds the building's rooms
	// (FAcMeshRepSolidShell::Rooms), which keep room-side cards only where they are seen (#4095).
	// The 0D4A fortress shells are a budget override with street cards only.
	FAcMeshRepSolidShell BuildingSolidShell(uint32 ModelId);

	// Hand a finished representation to the mesh's LOD0 render data. Raw owning pointers,
	// exactly as the terrain drain attaches them; a live scene proxy captured null at creation
	// and never re-reads these fields, so the game-thread write is safe whether or not a proxy
	// exists -- the caller recreates render state when one does. False when the mesh carries
	// no render data (nothing attached; the payload is untouched).
	bool AttachMeshRepresentation(UStaticMesh* Mesh, FMeshRepPayload& Payload);

	// Builds a cancelled cache, or the world streamer's terrain (#7307), no longer waits for (#5679).
	// They sit on the shared representation pool, behind every other cache's and the terrain's
	// backlog, and only check cancellation when they start; waiting on them in a teardown held the
	// game thread until that whole backlog drained. Each build captures only shared state, so it may
	// finish after its owner is gone. The module waits for them at shutdown, before this code
	// unloads; by then every owner has cancelled, and a build already running stops early because
	// the exit stopped the builds (MattekarMeshRepresentation::StopRepresentationBuildsForExit).
	void DetachMeshRepresentationBuilds(TArray<TFuture<void>>&& Builds);
	void WaitForDetachedMeshRepresentationBuilds();
}
