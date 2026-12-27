#pragma once

#include "AcTerrainControlPrefetch.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/CriticalSection.h"
#include "Templates/UniquePtr.h"

class UAcWorldStreamer;

struct FAcControlReadScratch
{
	TArray<uint8> Comp;
	TArray<uint8> Raw;

	void Empty()
	{
		Comp.Empty();
		Raw.Empty();
	}

	SIZE_T GetAllocatedSize() const
	{
		return Comp.GetAllocatedSize() + Raw.GetAllocatedSize();
	}
};

/** Game-thread byte readers and resident indices for the baked control, cut and coverage artifacts.
 * Render resources and terrain height data remain owned by the streamer. */
class FAcBakedTerrainReader final
{
public:
	FAcBakedTerrainReader() = default;
	FAcBakedTerrainReader(const FAcBakedTerrainReader&) = delete;
	FAcBakedTerrainReader& operator=(const FAcBakedTerrainReader&) = delete;

private:
	friend class UAcWorldStreamer;
	friend class FAcTerrainControlPrefetch; // reads control planes on workers
	friend class FAcTerrainControlPrefetchTest;
	friend class UAcSurfaceWeatherService; // the streamer's surface-weather wrappers read coverage
	friend class FAcAuthoredSurfaceTierTest;
	friend class FAcSharedStaticWeatherTest;
	friend class FAcMirroredStaticWeatherTest;
	friend class FAcActorSnowShelterTest;
	friend class FAcTranslucentActorWeatherTest;

	void LoadTerrainWorld(UAcWorldStreamer& Streamer);
	void LoadTerrainCutMask();
	void LoadCoverageWorld();
	/** Safe on any thread between loading the control blob and closing it (ControlFileLock). */
	bool ReadControlPlanes(uint32 Word, TArray<uint8>& IdxPlane, TArray<uint8>& WtPlane);
	bool ReadControlPlanes(uint32 Word, TArray<uint8>& IdxPlane, TArray<uint8>& WtPlane,
		FAcControlReadScratch& Scratch);
	bool ReadTerrainCutPlan(uint32 LandblockWord, TArray<float>& OutMetres);
	bool ReadCoveragePlane(uint32 Word, TArray<uint8>& Plane);
	void CloseRuntimeTerrainFiles();
	void CloseCoverageWorld();
	void ResetGeometrySource();
	int32 GetControlResolution() const { return WorldControlRes; }
	int32 GetControlBytesPerTexel() const { return WorldControlBytesPerTexel; }
	int32 GetCoverageResolution() const { return WorldCoverageRes; }
	bool IsCoverageWorldValid() const { return bCoverageWorldValid; }
	bool HasControlRecord(uint32 Word) const
	{
		return WorldControlV3.Num() > 0 ? WorldControlV3.Contains(Word) : WorldControlIndex.Contains(Word);
	}
	bool HasReadableControl() const
	{
		return WorldControlRes > 0 && WorldControlFile && (WorldControlRecordSize > 0 || WorldControlV3.Num() > 0);
	}
	bool HasTerrainCutRecord(uint32 Word) const { return TerrainCutFile && TerrainCutIndex.Contains(Word); }

	/** landblock word -> its record index in terrain_control.bin (same sorted order as the height blob),
	 *  so the per-landblock control is read by seeking ControlDataStart + index*ControlRecordSize. */
	TMap<uint32, int32> WorldControlIndex;
	FString WorldControlPath;       // abs path to terrain_control.bin (read per landblock; not held in RAM)
	/** Open read handle to terrain_control.bin, held for the domain's lifetime and seeked per
	 *  landblock spawn (re-opening per spawn was ~225 open/close pairs per region crossing).
	 *  Opened in Initialize (LoadTerrainWorld); closed in Deinitialize. Workers read through it too, so
	 *  each seek and read holds the lock, and ControlPrefetch is reset before it closes. */
	TUniquePtr<IFileHandle> WorldControlFile;
	FCriticalSection ControlFileLock;
	int32 WorldControlRes = 0;      // control texels/side (from the control blob header)
	int32 WorldControlBytesPerTexel = 4; // 4 = v1 RGBA blob, 2 = v2/v3 RG blob (PF_R8G8 textures)
	int64 WorldControlRecordSize = 0;    // v1/v2 fixed record stride; 0 for v3 (indexed records)
	static constexpr int64 WorldControlDataStart = 14; // ACTC header: magic(4)+ver(4)+res(2)+count(4)
	/** v3 control blob (sparse + compressed; see TerrainWorld.cs): one entry per landblock from the
	 *  blob's own index. Kind 0 = uniform block (no payload; Uniform = idxR idxG wtR wtG). Kind 1 =
	 *  zlib payload at Offset/CompLen inflating to the idx then wt RG planes. */
	struct FAcControlV3Entry
	{
		uint8 Kind = 0;
		uint8 Uniform[4] = { 0, 0, 0, 0 };
		uint32 CompLen = 0;
		int64 Offset = 0;
	};
	TMap<uint32, FAcControlV3Entry> WorldControlV3;

	/** --- Terrain cutout: exact geometric clip (ADR 0003) --- */
	/** One landblock's zlib-compressed clipped-terrain block location in landblock_terrain_cut.bin. */
	struct FAcTerrainCutEntry { int64 Offset = 0; uint32 CompLen = 0; uint32 UncompLen = 0; };
	/** landblock word (0xXXYY) -> its clipped-terrain location. Built by datpipe (ACTX v5): the block's
	 *  grass triangles = the 8x8 heightmesh MINUS the building floor footprint, as flattened 2D
	 *  landblock-local coords. SpawnTerrainGenerated streams the player's block (seek + zlib-inflate) and
	 *  renders these instead of generating the terrain, reconstructing each vertex's height/normal/UV from
	 *  the block's own heightmesh -- so the building floor fills the hole exactly coplanar (no z-fight, no
	 *  seam, any wall angle). Only the tiny offset index is resident; triangles are inflated per spawn. */
	TMap<uint32, FAcTerrainCutEntry> TerrainCutIndex;
	/** Open read handle to landblock_terrain_cut.bin, held for the domain's lifetime and seeked per
	 *  terrain spawn (game thread only). Opened in LoadTerrainCutMask; closed in Deinitialize. */
	TUniquePtr<IFileHandle> TerrainCutFile;
	/** --- Baked sky-coverage SDF (ADR 0016 P1) --- */
	/** landblock_coverage.bin (ACCV v3; see datpipe Coverage.cs). SPARSE: only roofed landblocks have an
	 *  entry. RG are the lower SDF/height and BA the upper SDF/height, sharing RoofBaseM/RangeM. */
	struct FAcCoverageEntry : FAcControlV3Entry
	{
		float RoofBaseM = 0.0f;
		float RoofRangeM = 0.1f;
		bool bHasHeight = false;
	};
	int32 WorldCoverageRes = 0;              // coverage texels/side (from the blob header; matches control res)
	bool bCoverageWorldValid = false;         // complete v3 manifest + hash + blob/index validated
	FString WorldCoveragePath;               // abs path to landblock_coverage.bin (read per landblock)
	TUniquePtr<IFileHandle> WorldCoverageFile; // open read handle, held for the domain's lifetime (game thread)
	TMap<uint32, FAcCoverageEntry> WorldCoverageV3;

	bool HasCoverageRecord(uint32 Word) const { return WorldCoverageV3.Contains(Word); }
	const FAcControlV3Entry* FindControlRecord(uint32 Word) const { return WorldControlV3.Find(Word); }
	const FAcCoverageEntry* FindCoverage(uint32 Word) const { return WorldCoverageV3.Find(Word); }

	/** Last member: destroyed first, so its workers end before the file and the indices go. */
	FAcTerrainControlPrefetch ControlPrefetch{ *this };
};
