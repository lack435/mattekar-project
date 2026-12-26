// Persist-once local disk cache for runtime-generated mesh representations (ADR 0041 section 4).
//
// The AcBridge runtime-content caches generate distance fields + Lumen cards per mesh at load
// (MkDistanceFieldBuilder / MkCardBuilder) and keep them only in an in-memory LRU, so the
// multi-second per-town embree cost is re-paid every launch and after every eviction. This file
// adds the disk tier: one small file per mesh under Saved/AcMeshRepCache, keyed by a hash of the
// geometry + build parameters + builder version. The files are derived data -- safe to delete
// wholesale, and orphaned (not migrated) on a builder-version bump.
//
// Shipped tier (issue #1182): the same file format in a READ-ONLY directory under the installed
// content root (Content/Mattekar/Rendition/MeshRepCache), precomputed by the AcMeshRepPrecompute
// commandlet and bound to the Base identity by the rendition_meshrep_cache.json sidecar (ADR 0028,
// ADR 0041 s4). A load tries the local tier, then the shipped one; stores, the cap, eviction, and
// stale/corrupt invalidation only ever touch the local tier -- a shipped file that cannot be read
// is a miss (logged), never a delete, and a hit there refreshes no timestamp.
//
// Footprint (ADR 0041 section 7 item 4): the payload is Oodle-compressed on disk -- terrain
// distance-field volumes are mostly repeated bricks and shrink ~13x -- and the directory is
// bounded by ac.RuntimeMeshRepDiskCacheMaxMB. When a store pushes the total over the cap, the
// least recently used files go first (recency = modification time, refreshed on every cache
// hit because NTFS does not reliably maintain last-access time) until the directory is back
// under 7/8 of the cap. Files in a previous format, or that fail their checksum, are deleted
// on sight; temp files older than an hour (a crashed write) are swept during eviction scans.
//
// Robustness: the file carries an xxhash64 checksum over its stored payload, every serialized
// count is bounded by the bytes actually remaining, and parsed data is structurally validated
// before any output is filled -- a truncated, torn, or corrupt file loads nothing and is simply
// regenerated.
//
// Threading: called from the dedicated distance-field worker pool. Loads are plain reads; stores
// take a process-wide lock, merge with any parts already on disk (so a DF-only launch never
// discards previously cached cards, and vice versa), then write to a unique temp file and rename
// over the destination. Cap enforcement runs under the same lock, and so does every
// destructive invalidation a load decides on (stale format, bad checksum): the file is
// re-checked for identity under the lock before deletion, so a store that replaced it in the
// meantime is never undone.

#include "MattekarMeshRepresentation.h"
#include "MkEmbreeScene.h" // LogMattekarMeshRep

#include "Algo/Sort.h"
#include "Compression/OodleDataCompression.h"
#include "DistanceFieldAtlas.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Hash/xxhash.h"
#include "MeshCardBuild.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PixelFormat.h" // GPixelFormats (brick byte size)
#include "Misc/ScopeLock.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

#include <atomic>

// Persist runtime-generated representations across launches. Default ON: this path only runs
// while the generation cvars (ac.RuntimeDistanceFields / ac.RuntimeLumenCards) are on, which
// they are by default.
static TAutoConsoleVariable<int32> CVarRuntimeMeshRepDiskCache(
	TEXT("ac.RuntimeMeshRepDiskCache"),
	1,
	TEXT("ADR 0041 s4. 1 = persist runtime-generated distance fields / Lumen cards to\n")
	TEXT("Saved/AcMeshRepCache so generation is paid on first visit only (default).\n")
	TEXT("0 = regenerate every launch (the pre-cache spike behavior)."),
	ECVF_Default);

// Bound the cache directory (ADR 0041 s7 item 4). Sizing from the UNCOMPRESSED v2 corpus and
// the measured ~13x zlib ratio on its terrain-scale files (892 MB -> 67 MB over the 40 largest):
// a 628.6 MB Holtburg region is ~50 MB compressed, and the 9.7 GB /
// 7.4k-file corpus the spike had accumulated by 2026-09-02 is ~750 MB, so the default holds
// tens of regions.
static TAutoConsoleVariable<int32> CVarRuntimeMeshRepDiskCacheMaxMB(
	TEXT("ac.RuntimeMeshRepDiskCacheMaxMB"),
	2048,
	TEXT("ADR 0041 s7. Byte cap for Saved/AcMeshRepCache in MB (default 2048; 0 = unbounded).\n")
	TEXT("When a store pushes the directory over the cap, the least recently used files (by\n")
	TEXT("modification time, refreshed on every cache hit) are deleted until it is back under\n")
	TEXT("7/8 of the cap. Evicted entries regenerate on the next visit."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarRuntimeMeshRepCompressInMemory(
	TEXT("ac.RuntimeMeshRepCompressInMemory"),
	1,
	TEXT("#9608. 1 = hold the streamed part of runtime distance fields compressed in memory; the renderer unpacks\n")
	TEXT("each detail level on a background task when it asks for it (default). 0 = hold it at full size.\n")
	TEXT("Applies to fields loaded or built from then on."),
	ECVF_Default);

namespace
{
	// Bump when MkDistanceFieldBuilder / MkCardBuilder output changes meaning or quality (e.g.
	// clustering-threshold fixes), so every mesh re-hashes to a fresh file and stale results are
	// orphaned rather than served. Folded into the content hash, not the file format.
	// v2: interior corpus builds as-if-two-sided
	// v3: terrain DF builds from a closed signed slab (sheet + rim skirt + bottom cap) so it
	//     composites into the global distance field; cards keep the open two-sided sheet
	// v4: the slab welds indices by position before boundary-edge classification -- v3
	//     treated the clipped (building-cut) landblocks' unindexed triangle soup as all
	//     boundary, hanging coincident opposite-wound skirt walls under every interior edge
	//     (unstable signed-field sign votes around towns); those cached fields are poisoned
	constexpr uint32 GMeshRepBuilderVersion = 4;

	// File format: bump when the serialization layout below changes. A file in any other
	// version is deleted when encountered (it can never be read again).
	// v3: the payload is Oodle-compressed and the header carries its raw size.
	constexpr uint32 GMeshRepFileMagic = 0x4D4B5250; // 'MKRP'
	constexpr uint32 GMeshRepFileVersion = 3;

	// Header: magic + version + checksum over the stored (compressed) payload + raw payload
	// size. Everything after it is the checksummed payload.
	constexpr int64 GMeshRepHeaderBytes =
		sizeof(uint32) + sizeof(uint32) + sizeof(uint64) + sizeof(int64);

	// Refuse to read a cache file, or to inflate a payload, larger than this. The largest
	// legitimate raw payload (a terrain DF volume) is under 30 MB, so 64 MB marks a damaged or
	// foreign file.
	constexpr int64 GMeshRepMaxFileBytes = 64ll * 1024ll * 1024ll;

	// Sanity ceiling for the serialized card count (our builder caps at MaxCardsPerMesh = 32).
	constexpr int32 GMeshRepMaxCards = 1024;

	// Eviction drains to this fraction of the cap so a directory sitting at the cap does not
	// rescan on every store.
	constexpr int64 GMeshRepEvictionTargetNumerator = 7;
	constexpr int64 GMeshRepEvictionTargetDenominator = 8;

	// A temp file older than this is the leftover of a crashed write.
	const FTimespan GMeshRepStaleTempAge = FTimespan::FromHours(1.0);

	// Serializes writes so concurrent stores of the same hash (the setup/envcell/particle cache
	// domains share this directory) read-merge-write atomically within this process. Also
	// guards the cap bookkeeping below.
	FCriticalSection GMeshRepStoreLock;

	// Total *.mkrep bytes on disk, maintained under GMeshRepStoreLock by the store path;
	// -1 = not scanned yet in this process (or since the directory changed). It is a hint that
	// decides when to rescan, never the eviction input itself.
	int64 GKnownCacheBytes = -1;

	// When an eviction pass could not bring the directory under the cap (deletes refused by a
	// sharing violation or permissions), enforcement backs off until this time instead of
	// rescanning and sorting the whole directory on every store. Under GMeshRepStoreLock.
	FDateTime GEvictionRetryAfter = FDateTime::MinValue();
	const FTimespan GEvictionRetryBackoff = FTimespan::FromMinutes(5.0);

	// Test seam: redirects the whole cache to another directory (empty = the real one). Its own
	// short lock keeps the lock-free load path off GMeshRepStoreLock.
	FCriticalSection GCacheDirectoryLock;
	FString GCacheDirectoryOverride;

	FString GetCacheDirectory()
	{
		{
			FScopeLock Lock(&GCacheDirectoryLock);
			if (!GCacheDirectoryOverride.IsEmpty())
			{
				return GCacheDirectoryOverride;
			}
		}
		static const FString Directory =
			FPaths::ProjectSavedDir() / TEXT("AcMeshRepCache");
		return Directory;
	}

	FString CacheFileName(uint64 GeometryHash)
	{
		return FString::Printf(TEXT("%016llx.mkrep"), GeometryHash);
	}

	FString GetCacheFilePath(uint64 GeometryHash)
	{
		return GetCacheDirectory() / CacheFileName(GeometryHash);
	}

	// The world-set selector supplies the shipped cache path. The editor's commandlet also
	// uses a standalone authoring tier under Content.
	FString GShippedCacheDirectoryOverride;

	FString GetShippedCacheDirectory()
	{
		{
			FScopeLock Lock(&GCacheDirectoryLock);
			if (!GShippedCacheDirectoryOverride.IsEmpty())
			{
				return GShippedCacheDirectoryOverride;
			}
		}
#if WITH_EDITOR
		static const FString Directory =
			FPaths::ProjectContentDir() / TEXT("Mattekar") / TEXT("Rendition") / TEXT("MeshRepCache");
		return Directory;
#else
		return FString();
#endif
	}

	FString GetShippedCacheFilePath(uint64 GeometryHash)
	{
		const FString Directory = GetShippedCacheDirectory();
		return Directory.IsEmpty() ? FString() : Directory / CacheFileName(GeometryHash);
	}

	void DeleteCacheFile(const FString& FilePath, const TCHAR* Reason)
	{
		UE_LOG(LogMattekarMeshRep, Log, TEXT("meshrep disk cache: deleting %s (%s)"),
			*FPaths::GetCleanFilename(FilePath), Reason);
		IFileManager::Get().Delete(*FilePath, /*RequireExists*/ false, /*EvenReadOnly*/ true,
			/*Quiet*/ true);
	}

	// Destructive invalidation from the lock-free load path. A concurrent store may have
	// replaced the file since the load read it, so the delete runs under the store lock and
	// only if the file on disk still has the size and header the load saw.
	void DeleteCacheFileIfUnchanged(const FString& FilePath, const TArray<uint8>& SeenBytes,
		const TCHAR* Reason)
	{
		FScopeLock Lock(&GMeshRepStoreLock);
		TUniquePtr<FArchive> Reader(
			IFileManager::Get().CreateFileReader(*FilePath, FILEREAD_Silent));
		if (!Reader || Reader->TotalSize() != SeenBytes.Num())
		{
			return;
		}
		const int64 CompareBytes = FMath::Min<int64>(GMeshRepHeaderBytes, SeenBytes.Num());
		TArray<uint8> Header;
		Header.SetNumUninitialized(CompareBytes);
		Reader->Serialize(Header.GetData(), CompareBytes);
		const bool bUnchanged = !Reader->IsError()
			&& FMemory::Memcmp(Header.GetData(), SeenBytes.GetData(), CompareBytes) == 0;
		Reader->Close();
		Reader.Reset();
		if (bUnchanged)
		{
			DeleteCacheFile(FilePath, Reason);
		}
	}

	int64 RemainingBytes(FMemoryReader& Ar)
	{
		return Ar.TotalSize() - Ar.Tell();
	}

	// Reads a count-prefixed byte array, refusing any count the remaining file cannot hold, so a
	// corrupt count can never trigger a large allocation.
	bool LoadBoundedByteArray(FMemoryReader& Ar, TArray<uint8>& Out)
	{
		int32 Count = 0;
		Ar << Count;
		if (Ar.IsError() || Count < 0 || Count > RemainingBytes(Ar))
		{
			return false;
		}
		Out.SetNumUninitialized(Count);
		if (Count > 0)
		{
			Ar.Serialize(Out.GetData(), Count);
		}
		return !Ar.IsError();
	}

	void SaveByteArray(FArchive& Ar, const TArray<uint8>& In)
	{
		int32 Count = In.Num();
		Ar << Count;
		if (Count > 0)
		{
			Ar.Serialize(const_cast<uint8*>(In.GetData()), Count);
		}
	}

	void FillStreamableMips(FDistanceFieldVolumeData& Data, const TArray<uint8>& Payload)
	{
		// Mirror the builder: the runtime path fills StreamableMips purely in memory
		// (Lock/Realloc/Unlock), never through FByteBulkData's owner/linker machinery.
		Data.StreamableMips.Lock(LOCK_READ_WRITE);
		uint8* Ptr = static_cast<uint8*>(Data.StreamableMips.Realloc(Payload.Num()));
		if (Payload.Num() > 0)
		{
			FMemory::Memcpy(Ptr, Payload.GetData(), Payload.Num());
		}
		Data.StreamableMips.Unlock();
		Data.StreamableMips.SetBulkDataFlags(BULKDATA_Force_NOT_InlinePayload);
	}

	void SaveDistanceField(FArchive& Ar, const FDistanceFieldVolumeData& Data)
	{
		FVector3f BoundsMin = Data.LocalSpaceMeshBounds.Min;
		FVector3f BoundsMax = Data.LocalSpaceMeshBounds.Max;
		Ar << BoundsMin;
		Ar << BoundsMax;
		uint8 MostlyTwoSided = Data.bMostlyTwoSided ? 1 : 0;
		Ar << MostlyTwoSided;
		for (int32 MipIndex = 0; MipIndex < DistanceField::NumMips; ++MipIndex)
		{
			// FSparseDistanceFieldMip::operator<< is symmetric; const_cast spares a copy on save.
			Ar << const_cast<FSparseDistanceFieldMip&>(Data.Mips[MipIndex]);
		}
		SaveByteArray(Ar, Data.AlwaysLoadedMip);
		TArray<uint8> StreamablePayload;
		const int64 PayloadBytes = Data.StreamableMips.GetBulkDataSize();
		if (PayloadBytes > 0)
		{
			StreamablePayload.SetNumUninitialized(PayloadBytes);
			const void* Payload = Data.StreamableMips.LockReadOnly();
			FMemory::Memcpy(StreamablePayload.GetData(), Payload, PayloadBytes);
			Data.StreamableMips.Unlock();
		}
		SaveByteArray(Ar, StreamablePayload);
	}

	bool LoadDistanceField(FMemoryReader& Ar, FDistanceFieldVolumeData& Data)
	{
		FVector3f BoundsMin = FVector3f::ZeroVector;
		FVector3f BoundsMax = FVector3f::ZeroVector;
		Ar << BoundsMin;
		Ar << BoundsMax;
		uint8 MostlyTwoSided = 0;
		Ar << MostlyTwoSided;
		if (Ar.IsError() || MostlyTwoSided > 1
			|| BoundsMin.ContainsNaN() || BoundsMax.ContainsNaN())
		{
			return false;
		}
		for (int32 MipIndex = 0; MipIndex < DistanceField::NumMips; ++MipIndex)
		{
			Ar << Data.Mips[MipIndex];
		}
		TArray<uint8> AlwaysLoadedMip;
		TArray<uint8> StreamablePayload;
		if (Ar.IsError()
			|| !LoadBoundedByteArray(Ar, AlwaysLoadedMip)
			|| !LoadBoundedByteArray(Ar, StreamablePayload))
		{
			return false;
		}
		// Exact structural validation against the builder's layout: an indirection table of
		// X*Y*Z uint32 cells followed by NumBricks fixed-size bricks, the last mip stored in
		// AlwaysLoadedMip and the others as [BulkOffset, BulkSize) ranges of the streamed
		// payload. 64-bit arithmetic throughout -- max dimensions overflow int32.
		const uint64 BrickBytes = static_cast<uint64>(DistanceField::BrickSize)
			* DistanceField::BrickSize * DistanceField::BrickSize
			* GPixelFormats[DistanceField::DistanceFieldFormat].BlockBytes;
		for (int32 MipIndex = 0; MipIndex < DistanceField::NumMips; ++MipIndex)
		{
			const FSparseDistanceFieldMip& Mip = Data.Mips[MipIndex];
			if (Mip.IndirectionDimensions.GetMin() < 1
				|| Mip.IndirectionDimensions.GetMax() > DistanceField::MaxIndirectionDimension
				|| Mip.VolumeToVirtualUVScale.ContainsNaN()
				|| Mip.VolumeToVirtualUVAdd.ContainsNaN()
				|| Mip.DistanceFieldToVolumeScaleBias.ContainsNaN())
			{
				return false;
			}
			const uint64 TableCells = static_cast<uint64>(Mip.IndirectionDimensions.X)
				* Mip.IndirectionDimensions.Y * Mip.IndirectionDimensions.Z;
			if (Mip.NumDistanceFieldBricks < 0
				|| static_cast<uint64>(Mip.NumDistanceFieldBricks) > TableCells)
			{
				return false;
			}
			const uint64 ExpectedBytes = TableCells * sizeof(uint32)
				+ static_cast<uint64>(Mip.NumDistanceFieldBricks) * BrickBytes;
			if (MipIndex == DistanceField::NumMips - 1)
			{
				if (static_cast<uint64>(AlwaysLoadedMip.Num()) != ExpectedBytes)
				{
					return false;
				}
			}
			else if (static_cast<uint64>(Mip.BulkSize) != ExpectedBytes
				|| static_cast<uint64>(Mip.BulkOffset) + Mip.BulkSize
					> static_cast<uint64>(StreamablePayload.Num()))
			{
				return false;
			}
		}
		if (BoundsMin.X > BoundsMax.X || BoundsMin.Y > BoundsMax.Y || BoundsMin.Z > BoundsMax.Z)
		{
			return false;
		}
		Data.LocalSpaceMeshBounds = FBox3f(BoundsMin, BoundsMax);
		Data.bMostlyTwoSided = MostlyTwoSided != 0;
		Data.AlwaysLoadedMip = MoveTemp(AlwaysLoadedMip);
		FillStreamableMips(Data, StreamablePayload);
		return true;
	}

	void SaveCards(FArchive& Ar, const FCardRepresentationData& Data)
	{
		const FMeshCardsBuildData& Build = Data.MeshCardsBuildData;
		FBox Bounds = Build.Bounds;
		Ar << Bounds;
		uint8 MostlyTwoSided = Build.bMostlyTwoSided ? 1 : 0;
		Ar << MostlyTwoSided;
		int32 CardCount = Build.CardBuildData.Num();
		Ar << CardCount;
		for (const FLumenCardBuildData& Card : Build.CardBuildData)
		{
			// Element-wise (matching the engine's FLumenCardBuildData::operator<<: OBB + axis
			// index; DilationMode intentionally stays default) so the load side can bound and
			// validate per element.
			Ar << const_cast<FLumenCardOBBf&>(Card.OBB);
			uint8 AxisIndex = Card.AxisAlignedDirectionIndex;
			Ar << AxisIndex;
		}
	}

	bool LoadCards(FMemoryReader& Ar, FCardRepresentationData& Data)
	{
		FMeshCardsBuildData Build;
		Ar << Build.Bounds;
		uint8 MostlyTwoSided = 0;
		Ar << MostlyTwoSided;
		int32 CardCount = 0;
		Ar << CardCount;
		constexpr int64 MinCardBytes = sizeof(FLumenCardOBBf) + sizeof(uint8);
		// The builder always writes a real box (FBox::operator<< carries the IsValid byte too).
		if (Ar.IsError() || MostlyTwoSided > 1 || CardCount < 0
			|| Build.Bounds.IsValid != 1
			|| Build.Bounds.Min.X > Build.Bounds.Max.X
			|| Build.Bounds.Min.Y > Build.Bounds.Max.Y
			|| Build.Bounds.Min.Z > Build.Bounds.Max.Z
			|| CardCount > GMeshRepMaxCards
			|| CardCount > RemainingBytes(Ar) / MinCardBytes)
		{
			return false;
		}
		Build.bMostlyTwoSided = MostlyTwoSided != 0;
		Build.CardBuildData.Reserve(CardCount);
		for (int32 CardIndex = 0; CardIndex < CardCount; ++CardIndex)
		{
			FLumenCardBuildData& Card = Build.CardBuildData.AddDefaulted_GetRef();
			Ar << Card.OBB;
			uint8 AxisIndex = 0;
			Ar << AxisIndex;
			if (Ar.IsError() || AxisIndex >= 6)
			{
				return false;
			}
			Card.AxisAlignedDirectionIndex = AxisIndex;
		}
		if (Build.ContainsNaN())
		{
			return false;
		}
		Data.MeshCardsBuildData = MoveTemp(Build);
		return true;
	}

	// Serializes the union file payload (part flags + parts). Shared by store and the load parse.
	void SavePayload(FArchive& Ar,
		const FDistanceFieldVolumeData* DistanceField,
		const FCardRepresentationData* Cards)
	{
		uint8 HasDistanceField = DistanceField != nullptr ? 1 : 0;
		uint8 HasCards = Cards != nullptr ? 1 : 0;
		Ar << HasDistanceField;
		Ar << HasCards;
		if (DistanceField != nullptr)
		{
			SaveDistanceField(Ar, *DistanceField);
		}
		if (Cards != nullptr)
		{
			SaveCards(Ar, *Cards);
		}
	}

	struct FScannedCacheFile
	{
		FString Path;
		MattekarMeshRepresentation::FMeshRepCacheFile Info;
	};

	// Lists the *.mkrep files in the cache directory (size + modification time) and sweeps
	// temp files left behind by a crashed write. Returns the total *.mkrep bytes.
	int64 ScanCacheDirectory(TArray<FScannedCacheFile>& OutFiles)
	{
		OutFiles.Reset();
		int64 TotalBytes = 0;
		IFileManager& FileManager = IFileManager::Get();
		const FDateTime Now = FDateTime::UtcNow();
		TArray<FString> StaleTempFiles;
		FileManager.IterateDirectoryStat(*GetCacheDirectory(),
			[&](const TCHAR* Path, const FFileStatData& Stat)
			{
				if (Stat.bIsDirectory)
				{
					return true;
				}
				const FString PathString(Path);
				if (PathString.EndsWith(TEXT(".mkrep")))
				{
					FScannedCacheFile& File = OutFiles.AddDefaulted_GetRef();
					File.Path = PathString;
					File.Info.Bytes = Stat.FileSize;
					File.Info.LastUsed = Stat.ModificationTime;
					TotalBytes += Stat.FileSize;
				}
				else if (PathString.EndsWith(TEXT(".tmp"))
					&& Now - Stat.ModificationTime > GMeshRepStaleTempAge)
				{
					StaleTempFiles.Add(PathString);
				}
				return true;
			});
		for (const FString& Path : StaleTempFiles)
		{
			DeleteCacheFile(Path, TEXT("stale temp file"));
		}
		return TotalBytes;
	}

	// Under GMeshRepStoreLock. Rescans only when the running total says the cap is exceeded
	// (or has never been established), then evicts least-recently-used files down to the
	// hysteresis target. Returns the number of files deleted.
	int32 EnforceCapLocked(int64 CapBytes)
	{
		if (CapBytes <= 0)
		{
			return 0;
		}
		if (GKnownCacheBytes >= 0 && GKnownCacheBytes <= CapBytes)
		{
			return 0;
		}
		const FDateTime Now = FDateTime::UtcNow();
		if (Now < GEvictionRetryAfter)
		{
			return 0;
		}
		TArray<FScannedCacheFile> Files;
		const int64 TotalBytes = ScanCacheDirectory(Files);
		GKnownCacheBytes = TotalBytes;
		if (TotalBytes <= CapBytes)
		{
			return 0;
		}
		TArray<MattekarMeshRepresentation::FMeshRepCacheFile> Infos;
		Infos.Reserve(Files.Num());
		for (const FScannedCacheFile& File : Files)
		{
			Infos.Add(File.Info);
		}
		const int64 TargetBytes =
			CapBytes / GMeshRepEvictionTargetDenominator * GMeshRepEvictionTargetNumerator;
		const TArray<int32> Evictions =
			MattekarMeshRepresentation::SelectMeshRepCacheEvictions(Infos, TargetBytes);
		IFileManager& FileManager = IFileManager::Get();
		int32 DeletedCount = 0;
		int64 DeletedBytes = 0;
		for (const int32 Index : Evictions)
		{
			if (FileManager.Delete(*Files[Index].Path, /*RequireExists*/ false,
				/*EvenReadOnly*/ true, /*Quiet*/ true))
			{
				++DeletedCount;
				DeletedBytes += Files[Index].Info.Bytes;
			}
		}
		GKnownCacheBytes = TotalBytes - DeletedBytes;
		UE_LOG(LogMattekarMeshRep, Log,
			TEXT("meshrep disk cache: evicted %d of %d files (%.1f MB); %.1f MB remain under the %.1f MB cap"),
			DeletedCount, Files.Num(), DeletedBytes / 1024.0 / 1024.0,
			GKnownCacheBytes / 1024.0 / 1024.0, CapBytes / 1024.0 / 1024.0);
		if (GKnownCacheBytes > CapBytes)
		{
			// Deletes were refused (sharing violation, permissions): back off rather than
			// rescanning the whole directory under the lock on every store.
			GEvictionRetryAfter = Now + GEvictionRetryBackoff;
			UE_LOG(LogMattekarMeshRep, Warning,
				TEXT("meshrep disk cache: still %.1f MB over the cap after eviction (%d of %d deletes refused); retrying in %.0f min"),
				(GKnownCacheBytes - CapBytes) / 1024.0 / 1024.0,
				Evictions.Num() - DeletedCount, Evictions.Num(),
				GEvictionRetryBackoff.GetTotalMinutes());
		}
		return DeletedCount;
	}
}

namespace MattekarMeshRepresentation
{
	bool IsMeshRepresentationDiskCacheEnabled()
	{
		return CVarRuntimeMeshRepDiskCache.GetValueOnAnyThread() != 0;
	}

	uint64 ComputeMeshRepresentationHash(
		const FRuntimeMeshGeometry& Geometry,
		float DistanceFieldResolutionScale)
	{
		FXxHash64Builder Builder;
		const uint32 BuilderVersion = GMeshRepBuilderVersion;
		Builder.Update(&BuilderVersion, sizeof(BuilderVersion));
		const uint8 TwoSided = Geometry.bGenerateAsIfTwoSided ? 1 : 0;
		Builder.Update(&TwoSided, sizeof(TwoSided));
		// A solid-shell field is a different build from the thin band. It only enters the hash
		// when set, so every thin-band entry (setups, terrain, particles) keeps its hash.
		if (Geometry.ClosedSlabRevision != 0)
		{
			Builder.Update(&Geometry.ClosedSlabRevision, sizeof(Geometry.ClosedSlabRevision));
		}
		// Carved boxes reshape the field; only a carving build hashes them.
		if (!Geometry.CarveBoxes.IsEmpty())
		{
			const uint32 CarveCount = static_cast<uint32>(Geometry.CarveBoxes.Num());
			Builder.Update(&CarveCount, sizeof(CarveCount));
			for (const FCarveBox& Box : Geometry.CarveBoxes)
			{
				Builder.Update(&Box.Center, sizeof(Box.Center));
				Builder.Update(&Box.HalfExtent, sizeof(Box.HalfExtent));
				Builder.Update(&Box.Rotation, sizeof(Box.Rotation));
			}
		}
		if (Geometry.SolidShellCm > 0.0f)
		{
			Builder.Update(&Geometry.SolidShellCm, sizeof(Geometry.SolidShellCm));
			const uint8 Centred = Geometry.bSolidShellCentred ? 1 : 0;
			Builder.Update(&Centred, sizeof(Centred));
			// Solid-shell build revision: 1 = slab centred on the face (superseded), 2 = slab
			// behind the front face so the traced surface coincides with the card capture,
			// 3 = cards built one-sided (depth-layered clustering) for the shell, 4 = slab in
			// front of the face and cards from the reversed winding (shells face away from the
			// room), 5 = corrected ACSM winding: slab behind the face and room cards keep
			// the input winding, 6 (centred building shells only) = each card winding traced in
			// its own scene; the one-scene build carded only the room side (#4095), and a
			// street-only shell would otherwise share its key, 7 (centred only) = room-side
			// surfels kept only where a room or open air sees them. Bump on solid-shell build
			// changes so stale entries miss.
			const uint8 SolidShellLayout = Geometry.bSolidShellCentred ? 7 : 5;
			Builder.Update(&SolidShellLayout, sizeof(SolidShellLayout));
		}
		// Cards from both windings are a different card build (#4095). Only a building shell
		// sets it, so nothing else re-keys.
		if (Geometry.bCardsFromBothWindings)
		{
			const uint8 BothWindings = 1;
			Builder.Update(&BothWindings, sizeof(BothWindings));
			if (Geometry.bCardWholeRoomSide)
			{
				const uint8 WholeRoomSide = 1;
				Builder.Update(&WholeRoomSide, sizeof(WholeRoomSide));
			}
			// The rooms decide which room-side cards are kept; only a building with rooms hashes them.
			if (!Geometry.RoomPositions.IsEmpty())
			{
				const int32 RoomPositionCount = Geometry.RoomPositions.Num();
				const int32 RoomIndexCount = Geometry.RoomIndices.Num();
				Builder.Update(&RoomPositionCount, sizeof(RoomPositionCount));
				Builder.Update(&RoomIndexCount, sizeof(RoomIndexCount));
				Builder.Update(Geometry.RoomPositions.GetData(), RoomPositionCount * sizeof(FVector3f));
				Builder.Update(Geometry.RoomIndices.GetData(), RoomIndexCount * sizeof(uint32));
			}
		}
		// The card-direction mask is a build input (issue #1177). It only enters the hash when
		// a caller restricts it, so every entry built with the full default keeps its hash and
		// nothing outside the restricted corpus (terrain) regenerates.
		if ((Geometry.CardDirectionMask & CardDirectionsAll) != CardDirectionsAll)
		{
			const uint8 DirectionMask = static_cast<uint8>(Geometry.CardDirectionMask & CardDirectionsAll);
			Builder.Update(&DirectionMask, sizeof(DirectionMask));
		}
		Builder.Update(&DistanceFieldResolutionScale, sizeof(DistanceFieldResolutionScale));
		// The builders consume the supplied local bounds (falling back to bounds computed from
		// the positions, which are hashed below), so supplied bounds are a build input.
		const uint8 BoundsValid = Geometry.LocalBounds.IsValid ? 1 : 0;
		Builder.Update(&BoundsValid, sizeof(BoundsValid));
		if (BoundsValid != 0)
		{
			Builder.Update(&Geometry.LocalBounds.Min, sizeof(Geometry.LocalBounds.Min));
			Builder.Update(&Geometry.LocalBounds.Max, sizeof(Geometry.LocalBounds.Max));
		}
		// Engine cvars the DF builder reads (MkDistanceFieldBuilder): different launches with
		// different effective settings must not share cache entries.
		int32 MaxPerMeshResolution = 0;
		float DefaultVoxelDensity = 0.0f;
		if (const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(
			TEXT("r.DistanceFields.MaxPerMeshResolution")))
		{
			MaxPerMeshResolution = Var->GetInt();
		}
		if (const IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(
			TEXT("r.DistanceFields.DefaultVoxelDensity")))
		{
			DefaultVoxelDensity = Var->GetFloat();
		}
		Builder.Update(&MaxPerMeshResolution, sizeof(MaxPerMeshResolution));
		Builder.Update(&DefaultVoxelDensity, sizeof(DefaultVoxelDensity));
		const int32 PositionCount = Geometry.Positions.Num();
		const int32 IndexCount = Geometry.Indices.Num();
		Builder.Update(&PositionCount, sizeof(PositionCount));
		Builder.Update(&IndexCount, sizeof(IndexCount));
		Builder.Update(Geometry.Positions.GetData(), PositionCount * sizeof(FVector3f));
		Builder.Update(Geometry.Indices.GetData(), IndexCount * sizeof(uint32));
		return Builder.Finalize().Hash;
	}

	// Reads and parses one cache file into locals. Returns false on a miss or on anything that
	// cannot be read (short, oversized, wrong magic, stale format, bad checksum, corrupt payload);
	// when bMayInvalidate is set a stale or corrupt file is deleted under the store lock, which is
	// right for the local tier and never done to the shipped one.
	static bool ReadCacheFile(uint64 GeometryHash, const FString& FilePath, bool bMayInvalidate,
		FDistanceFieldVolumeData& OutDistanceField, FCardRepresentationData& OutCards,
		bool& bOutHasDistanceField, bool& bOutHasCards)
	{
		bOutHasDistanceField = false;
		bOutHasCards = false;

		// One reader handle for both the size gate and the read, so a concurrent replacement
		// cannot swap a larger file in between them.
		TArray<uint8> FileBytes;
		{
			TUniquePtr<FArchive> Reader(
				IFileManager::Get().CreateFileReader(*FilePath, FILEREAD_Silent));
			if (!Reader)
			{
				return false;
			}
			const int64 FileSize = Reader->TotalSize();
			if (FileSize < GMeshRepHeaderBytes || FileSize > GMeshRepMaxFileBytes)
			{
				return false;
			}
			FileBytes.SetNumUninitialized(FileSize);
			Reader->Serialize(FileBytes.GetData(), FileSize);
			if (Reader->IsError() || !Reader->Close())
			{
				return false;
			}
		}

		uint32 Magic = 0;
		uint32 Version = 0;
		uint64 PayloadChecksum = 0;
		int64 RawBytes = 0;
		{
			FMemoryReader HeaderAr(FileBytes, /*bIsPersistent*/ true);
			HeaderAr << Magic;
			HeaderAr << Version;
			HeaderAr << PayloadChecksum;
			HeaderAr << RawBytes;
			if (HeaderAr.IsError() || Magic != GMeshRepFileMagic)
			{
				return false;
			}
		}
		if (Version != GMeshRepFileVersion)
		{
			// A previous format can never be read again: stop paying its bytes (local tier only).
			if (bMayInvalidate)
			{
				DeleteCacheFileIfUnchanged(FilePath, FileBytes, TEXT("stale format"));
			}
			else
			{
				UE_LOG(LogMattekarMeshRep, Warning,
					TEXT("meshrep disk cache: shipped %016llx.mkrep is format v%u (want v%u); ignored"),
					GeometryHash, Version, GMeshRepFileVersion);
			}
			return false;
		}
		const int64 CompressedBytes = FileBytes.Num() - GMeshRepHeaderBytes;
		const uint64 ActualChecksum = FXxHash64::HashBuffer(
			FileBytes.GetData() + GMeshRepHeaderBytes, CompressedBytes).Hash;
		if (ActualChecksum != PayloadChecksum || RawBytes <= 0 || RawBytes > GMeshRepMaxFileBytes)
		{
			UE_LOG(LogMattekarMeshRep, Warning,
				TEXT("meshrep disk cache: checksum/size mismatch in %s%016llx.mkrep"),
				bMayInvalidate ? TEXT("") : TEXT("shipped "), GeometryHash);
			if (bMayInvalidate)
			{
				DeleteCacheFileIfUnchanged(FilePath, FileBytes, TEXT("corrupt"));
			}
			return false;
		}
		TArray<uint8> RawPayload;
		RawPayload.SetNumUninitialized(RawBytes);
		if (!FOodleDataCompression::Decompress(RawPayload.GetData(), RawBytes,
			FileBytes.GetData() + GMeshRepHeaderBytes, CompressedBytes))
		{
			UE_LOG(LogMattekarMeshRep, Warning,
				TEXT("meshrep disk cache: decompression failed for %s%016llx.mkrep"),
				bMayInvalidate ? TEXT("") : TEXT("shipped "), GeometryHash);
			if (bMayInvalidate)
			{
				DeleteCacheFileIfUnchanged(FilePath, FileBytes, TEXT("corrupt"));
			}
			return false;
		}
		FileBytes.Empty();

		FMemoryReader Ar(RawPayload, /*bIsPersistent*/ true);
		uint8 HasDistanceField = 0;
		uint8 HasCards = 0;
		Ar << HasDistanceField;
		Ar << HasCards;
		if (Ar.IsError() || HasDistanceField > 1 || HasCards > 1)
		{
			return false;
		}

		// Parse into the locals first so a malformed tail never partially fills an output.
		if (HasDistanceField != 0 && !LoadDistanceField(Ar, OutDistanceField))
		{
			return false;
		}
		if (HasCards != 0 && !LoadCards(Ar, OutCards))
		{
			return false;
		}
		bOutHasDistanceField = HasDistanceField != 0;
		bOutHasCards = HasCards != 0;
		return true;
	}

	FMeshRepDiskCacheLoad LoadMeshRepresentationFromDisk(
		uint64 GeometryHash,
		FDistanceFieldVolumeData* OutDistanceField,
		FCardRepresentationData* OutCards)
	{
		FMeshRepDiskCacheLoad Result;
		if (OutDistanceField == nullptr && OutCards == nullptr)
		{
			return Result;
		}

		// Local (writable) tier first, then the read-only shipped tier (issue #1182).
		FDistanceFieldVolumeData LoadedDistanceField;
		FCardRepresentationData LoadedCards;
		bool bHasDistanceField = false;
		bool bHasCards = false;
		const FString LocalPath = GetCacheFilePath(GeometryHash);
		bool bFromShippedTier = false;
		if (!ReadCacheFile(GeometryHash, LocalPath, /*bMayInvalidate*/ true,
			LoadedDistanceField, LoadedCards, bHasDistanceField, bHasCards))
		{
			const FString ShippedPath = GetShippedCacheFilePath(GeometryHash);
			if (ShippedPath.IsEmpty() || !ReadCacheFile(GeometryHash, ShippedPath,
				/*bMayInvalidate*/ false,
				LoadedDistanceField, LoadedCards, bHasDistanceField, bHasCards))
			{
				return Result;
			}
			bFromShippedTier = true;
		}

		if (OutDistanceField != nullptr && bHasDistanceField)
		{
			OutDistanceField->LocalSpaceMeshBounds = LoadedDistanceField.LocalSpaceMeshBounds;
			OutDistanceField->bMostlyTwoSided = LoadedDistanceField.bMostlyTwoSided;
			OutDistanceField->Mips = LoadedDistanceField.Mips;
			OutDistanceField->AlwaysLoadedMip = MoveTemp(LoadedDistanceField.AlwaysLoadedMip);
			// FByteBulkData cannot be moved between instances; re-fill the output's bulk data the
			// same way the builder does.
			TArray<uint8> StreamablePayload;
			const int64 PayloadBytes = LoadedDistanceField.StreamableMips.GetBulkDataSize();
			if (PayloadBytes > 0)
			{
				StreamablePayload.SetNumUninitialized(PayloadBytes);
				const void* Payload = LoadedDistanceField.StreamableMips.LockReadOnly();
				FMemory::Memcpy(StreamablePayload.GetData(), Payload, PayloadBytes);
				LoadedDistanceField.StreamableMips.Unlock();
			}
			FillStreamableMips(*OutDistanceField, StreamablePayload);
			Result.bDistanceField = true;
		}
		if (OutCards != nullptr && bHasCards)
		{
			// Keep the output's own (process-unique) CardRepresentationDataId; only the build
			// payload is cached.
			OutCards->MeshCardsBuildData = MoveTemp(LoadedCards.MeshCardsBuildData);
			Result.bCards = true;
		}
		if (Result.bDistanceField || Result.bCards)
		{
			Result.bFromShippedTier = bFromShippedTier;
			if (!bFromShippedTier)
			{
				// A local hit refreshes the modification time: that is the recency the cap
				// eviction orders by (NTFS last-access time is not reliably maintained). The
				// shipped tier is never evicted, so it is left untouched.
				IFileManager::Get().SetTimeStamp(*LocalPath, FDateTime::UtcNow());
			}
		}
		return Result;
	}

	void CompactDistanceFieldInMemory(FDistanceFieldVolumeData& DistanceField)
	{
		if (CVarRuntimeMeshRepCompressInMemory.GetValueOnAnyThread() != 0)
		{
			DistanceField.CompressStreamableMips();
		}
	}

	bool StoreMeshRepresentationToDisk(
		uint64 GeometryHash,
		const FDistanceFieldVolumeData* DistanceField,
		const FCardRepresentationData* Cards)
	{
		if (DistanceField == nullptr && Cards == nullptr)
		{
			return false;
		}
		// The file holds the streamed mips at full size, so a field is stored before it is compacted.
		if (DistanceField != nullptr && !ensure(!DistanceField->CompressedStreamableMips.IsValid()))
		{
			return false;
		}

		// Read-merge-write under a process-wide lock: a caller that carries only one
		// representation (e.g. a DF-only launch) must not discard the other one already on disk,
		// and two cache domains storing the same hash must not interleave.
		FScopeLock Lock(&GMeshRepStoreLock);

		FDistanceFieldVolumeData ExistingDistanceField;
		FCardRepresentationData ExistingCards;
		if (DistanceField == nullptr || Cards == nullptr)
		{
			const FMeshRepDiskCacheLoad Existing = LoadMeshRepresentationFromDisk(GeometryHash,
				DistanceField == nullptr ? &ExistingDistanceField : nullptr,
				Cards == nullptr ? &ExistingCards : nullptr);
			if (Existing.bDistanceField)
			{
				DistanceField = &ExistingDistanceField;
			}
			if (Existing.bCards)
			{
				Cards = &ExistingCards;
			}
		}

		TArray<uint8> PayloadBytes;
		{
			FMemoryWriter PayloadAr(PayloadBytes, /*bIsPersistent*/ true);
			SavePayload(PayloadAr, DistanceField, Cards);
		}

		// Kraken: ~13x on terrain DF volumes, decodes at GB/s on the warm-run path; the encode
		// runs on the worker that just spent seconds in embree.
		const int64 RawBytes = PayloadBytes.Num();
		TArray<uint8> CompressedBytes;
		CompressedBytes.SetNumUninitialized(
			FOodleDataCompression::CompressedBufferSizeNeeded(RawBytes));
		const int64 CompressedSize = FOodleDataCompression::Compress(
			CompressedBytes.GetData(), CompressedBytes.Num(),
			PayloadBytes.GetData(), RawBytes,
			FOodleDataCompression::ECompressor::Kraken,
			FOodleDataCompression::ECompressionLevel::Normal);
		if (CompressedSize <= 0)
		{
			UE_LOG(LogMattekarMeshRep, Warning,
				TEXT("meshrep disk cache: compression failed for %016llx (%lld raw bytes)"),
				GeometryHash, RawBytes);
			return false;
		}
		CompressedBytes.SetNum(CompressedSize, EAllowShrinking::No);

		TArray<uint8> FileBytes;
		{
			FMemoryWriter Ar(FileBytes, /*bIsPersistent*/ true);
			uint32 Magic = GMeshRepFileMagic;
			uint32 Version = GMeshRepFileVersion;
			uint64 PayloadChecksum =
				FXxHash64::HashBuffer(CompressedBytes.GetData(), CompressedBytes.Num()).Hash;
			int64 RawBytesField = RawBytes;
			Ar << Magic;
			Ar << Version;
			Ar << PayloadChecksum;
			Ar << RawBytesField;
			Ar.Serialize(CompressedBytes.GetData(), CompressedBytes.Num());
		}

		const FString FilePath = GetCacheFilePath(GeometryHash);
		static std::atomic<uint32> TempFileCounter { 0 };
		const FString TempPath = FString::Printf(TEXT("%s.%08x.%08x.tmp"), *FilePath,
			FPlatformProcess::GetCurrentProcessId(), TempFileCounter.fetch_add(1));
		IFileManager& FileManager = IFileManager::Get();
		FileManager.MakeDirectory(*GetCacheDirectory(), /*Tree*/ true);
		if (!FFileHelper::SaveArrayToFile(FileBytes, *TempPath))
		{
			UE_LOG(LogMattekarMeshRep, Warning,
				TEXT("meshrep disk cache: failed to write %s"), *TempPath);
			return false;
		}
		const int64 PreviousBytes = FMath::Max<int64>(0, FileManager.FileSize(*FilePath));
		if (!FileManager.Move(*FilePath, *TempPath, /*Replace*/ true))
		{
			// A concurrent store from ANOTHER process can win the rename. Nothing about this
			// write is verified then: report it as not stored (the entry regenerates next
			// launch) and let the next store re-establish the byte total from a scan.
			UE_LOG(LogMattekarMeshRep, Warning,
				TEXT("meshrep disk cache: failed to replace %016llx.mkrep"), GeometryHash);
			FileManager.Delete(*TempPath, /*RequireExists*/ false, /*EvenReadOnly*/ true);
			GKnownCacheBytes = -1;
			GEvictionRetryAfter = FDateTime::MinValue();
			return false;
		}
		// The running total is only maintained once a scan has established it; the first
		// store in a cold process pays that one directory scan inside EnforceCapLocked.
		if (GKnownCacheBytes >= 0)
		{
			GKnownCacheBytes += FileBytes.Num() - PreviousBytes;
		}
		EnforceCapLocked(static_cast<int64>(CVarRuntimeMeshRepDiskCacheMaxMB.GetValueOnAnyThread())
			* 1024ll * 1024ll);
		return true;
	}

	TArray<int32> SelectMeshRepCacheEvictions(
		TConstArrayView<FMeshRepCacheFile> Files, int64 TargetBytes)
	{
		int64 TotalBytes = 0;
		TArray<int32> Order;
		Order.Reserve(Files.Num());
		for (int32 Index = 0; Index < Files.Num(); ++Index)
		{
			TotalBytes += Files[Index].Bytes;
			Order.Add(Index);
		}
		// Least recently used first; index order breaks ties so the result is deterministic.
		Algo::Sort(Order, [&Files](int32 A, int32 B)
		{
			if (Files[A].LastUsed != Files[B].LastUsed)
			{
				return Files[A].LastUsed < Files[B].LastUsed;
			}
			return A < B;
		});
		TArray<int32> Evictions;
		for (const int32 Index : Order)
		{
			if (TotalBytes <= TargetBytes)
			{
				break;
			}
			Evictions.Add(Index);
			TotalBytes -= Files[Index].Bytes;
		}
		return Evictions;
	}

	int32 EnforceMeshRepresentationDiskCacheCap(int64 CapBytes)
	{
		FScopeLock Lock(&GMeshRepStoreLock);
		return EnforceCapLocked(CapBytes);
	}

	FString GetMeshRepresentationDiskCacheFilePath(uint64 GeometryHash)
	{
		return GetCacheFilePath(GeometryHash);
	}

	void SetMeshRepresentationDiskCacheDirectoryOverride(const FString& Directory)
	{
		FScopeLock Lock(&GMeshRepStoreLock);
		{
			FScopeLock DirectoryLock(&GCacheDirectoryLock);
			GCacheDirectoryOverride = Directory;
		}
		GKnownCacheBytes = -1;
		GEvictionRetryAfter = FDateTime::MinValue();
	}

	void SetMeshRepresentationShippedCacheDirectoryOverride(const FString& Directory)
	{
		FScopeLock DirectoryLock(&GCacheDirectoryLock);
		GShippedCacheDirectoryOverride = Directory;
	}

	FString GetMeshRepresentationShippedCacheDirectory()
	{
		return GetShippedCacheDirectory();
	}

	uint32 GetMeshRepresentationBuilderVersion()
	{
		return GMeshRepBuilderVersion;
	}

	uint32 GetMeshRepresentationFileVersion()
	{
		return GMeshRepFileVersion;
	}

	FString GetMeshRepresentationDiskCacheDirectoryOverride()
	{
		FScopeLock DirectoryLock(&GCacheDirectoryLock);
		return GCacheDirectoryOverride;
	}

	FString GetMeshRepresentationShippedCacheDirectoryOverride()
	{
		FScopeLock DirectoryLock(&GCacheDirectoryLock);
		return GShippedCacheDirectoryOverride;
	}
}
