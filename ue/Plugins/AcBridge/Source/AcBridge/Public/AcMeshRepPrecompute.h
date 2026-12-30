#pragma once

#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

// Precompute walker for the shipped mesh-representation cache (issue #1182, ADR 0041 s4).
//
// The runtime generates every static mesh's distance field and Lumen cards on first visit and
// keeps them in a persist-once local cache. This walker produces that cache ahead of time: it
// visits every static-mesh record in the loose runtime corpora (setup / EnvCell / particle) and
// every terrain landblock in the world blob, and drives the SAME build functions the runtime
// does (AcRuntimeContentCachePrivate::BuildMeshRepresentation, AcTerrainMeshRep::
// BuildTerrainRepresentation), so each file lands under the hash a player's client will look up.
// The output directory is a complete shipped tier: the commandlet writes it to the directory
// the runtime reads (Content/Mattekar/Rendition/MeshRepCache), the staging tools mirror it into
// the packaged build, and the installer binds it to the Base identity
// (tools/rendition/meshrep_cache_v1.py). Every entry it holds is a first-visit hit.
//
// A successful SHIPPABLE run (IsShippableTier: the three prop corpora, no terrain, no item cap)
// also writes GetShippedTierVersionFileName() into the output directory: three ASCII lines,
// "builder=<GMeshRepBuilderVersion>", "file=<format version>" and "tier=props", which the
// staging tools require and compare against the source constants, so a tier authored before a
// builder bump -- or a smoke / projection run -- is refused instead of shipped. Any run first
// removes an existing marker, so a failed or partial re-run leaves nothing stageable behind.
//
// File names are content hashes, so any geometry or build-parameter change leaves the previous
// entry behind under its old name (issue #1671). Before writing the marker, a passing shippable
// run therefore deletes every .mkrep in the output directory it did not visit, plus leftover
// store temporaries: the marked directory holds exactly the entries the corpora look up.
// Any other run leaves existing files alone.
//
// It needs no RHI and no world: geometry comes straight from the archives and the terrain blobs.
namespace AcMeshRepPrecompute
{
	// Name of the version marker a passing shippable run leaves in its output directory.
	ACBRIDGE_API const TCHAR* GetShippedTierVersionFileName();

	// Whether a passing shippable run deletes this file from its output directory (issue #1671):
	// a cache entry ("<16 hex>.mkrep") whose name the run did not visit, or a crashed store's
	// temporary ("<16 hex>.mkrep.<8 hex>.<8 hex>.tmp"). Any other name is never touched, since
	// -Out may name a directory that holds other files.
	ACBRIDGE_API bool IsPrunableOutputFile(const FString& Name, const TSet<FString>& VisitedNames);

	struct FAcMeshRepPrecomputeOptions;

	// True when Options describe the tier that ships (ADR 0041 s4): every prop corpus, no terrain,
	// no per-class item cap. Only such a run writes the version marker; the commandlet refuses to
	// aim any other selection at the runtime's shipped directory.
	ACBRIDGE_API bool IsShippableTier(const FAcMeshRepPrecomputeOptions& Options);

	enum class EAcMeshRepPrecomputeClass : uint8
	{
		Terrain,
		Setup,
		EnvCell,
		Particle,
		Count,
	};

	ACBRIDGE_API const TCHAR* GetClassName(EAcMeshRepPrecomputeClass Class);

	struct FAcMeshRepPrecomputeOptions
	{
		// Where the .mkrep files go. Written through the ordinary local-tier store path with the
		// cap disabled; existing entries are hits. Only a passing shippable run prunes entries
		// it did not visit.
		FString OutputDirectory;
		// Where the three prop corpora are; empty for the installed Local set the runtime reads. A world
		// set's bake names its own export of the DATs it bakes (tools/rendition/world_set_props_v1.py).
		FString SourceDirectory;
		bool bTerrain = true;
		bool bSetup = true;
		bool bEnvCell = true;
		bool bParticle = true;
		// Visit every Nth terrain landblock (1 = all). A stride samples the world for a size
		// projection without building all 65k blocks.
		int32 TerrainStride = 1;
		// Walk only these landblocks (empty = by stride), one at a time, and log each one's build
		// time: for measuring the builder, or comparing the files of two builds of it.
		TArray<uint32> TerrainBlocks;
		// Stop each class after this many items (0 = no limit). For a quick smoke run.
		int32 MaxItemsPerClass = 0;
	};

	struct FAcMeshRepPrecomputeClassStats
	{
		int32 Items = 0;      // records visited
		int32 Hits = 0;       // both representations already on disk
		int32 Generated = 0;  // at least one representation built by embree
		int32 Failed = 0;     // decode failed, a representation is missing, or its store failed
		int64 Bytes = 0;      // on-disk bytes of the files this class produced or found
		double BuildSeconds = 0.0;    // summed per-item wall time (parallel; not elapsed)
		double MaxBuildSeconds = 0.0; // slowest single item
	};

	struct ACBRIDGE_API FAcMeshRepPrecomputeReport
	{
		FAcMeshRepPrecomputeClassStats Classes[static_cast<int32>(EAcMeshRepPrecomputeClass::Count)];
		// Landblocks the world blob carries, so a strided terrain run can be projected.
		int32 TerrainBlocksInWorld = 0;
		double WallSeconds = 0.0;
		// Unvisited entries (and stale store temporaries) a passing shippable run deleted.
		int32 PrunedFiles = 0;
		int64 PrunedBytes = 0;

		const FAcMeshRepPrecomputeClassStats& Get(EAcMeshRepPrecomputeClass Class) const
		{
			return Classes[static_cast<int32>(Class)];
		}
		int64 TotalBytes() const;
		int32 TotalFailed() const;
	};

	// Runs the walk on the calling (game) thread, fanning the builds out over the task graph.
	// False with OutError set when the output directory cannot be created, the generation cvars
	// are off (the output would be partial), or ANY selected class could not open its source
	// data, or a passing shippable run cannot delete an unvisited entry (no marker is written);
	// the report still carries whatever the other classes walked. An item counts as failed
	// unless both of its representations exist on disk at the end.
	ACBRIDGE_API bool Run(const FAcMeshRepPrecomputeOptions& Options,
		FAcMeshRepPrecomputeReport& OutReport, FString& OutError);
}
