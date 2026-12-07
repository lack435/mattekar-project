#pragma once

#include "AcBiomeDressingArtifact.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/CriticalSection.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

struct FAcBiomeCompactCoverageBlock
{
	uint32 Landblock = 0;
	int32 BaseZcm = 0;
	uint32 AcceptedCount = 0;
	/** FAcBiomeCompactCoverageArtifact::EntryComplete or EntryIncomplete. */
	uint32 Flags = 0;
	TArray<uint8> AdmissionMask;
	TArray<uint8> SurfaceFrames;
	TArray<uint16> HeightDeltasCm;
};

/**
 * ACBC v3 compact coverage: any canonical square region up to the whole 255x255 world.
 *
 * Two loading modes share one directory contract. Parse() takes the whole artifact
 * resident and verifies every block up front (regional artifacts, tests). Open() keeps a
 * file handle and only the 64-byte-per-block directory resident, reading and verifying a
 * block's payload the first time ExpandBlock() needs it, the way terrain_control.bin is
 * read per landblock; a world artifact is ~641 MB on disk and must never be resident.
 *
 * Every block carries a status flag. An Incomplete block is one whose scenery footprint
 * target the exporter failed closed: it admits nothing and HasBlock() is false for it, so
 * the domain neither draws it nor treats its sparse grass as replaced.
 *
 * A third mode, OpenTier(), wraps the shipped Base tier (issue #1295): a directory of
 * regional chunk files named acbc_<origin>_<side>.acbc that tile the world at one chunk
 * side. The set routes a landblock to its chunk by origin and opens each chunk (Open mode)
 * the first time it is needed, so a whole-world tier costs a directory listing up front and
 * one chunk directory per region visited. HasBlock/ExpandBlock behave as for one artifact.
 */
class ACBRIDGE_API FAcBiomeCompactCoverageArtifact final
{
public:
	static constexpr uint32 GridSide = 128;
	static constexpr uint32 MaskBytes = GridSide * GridSide / 8;
	static constexpr uint32 SurfaceSplitBytes = 8;
	static constexpr uint32 SurfaceFrameBytes = SurfaceSplitBytes + 64 * 2 * 4;
	static constexpr uint32 RecipeRevision = 34;
	static constexpr uint32 FineCellCm = 150;
	static constexpr int32 JitterMaximumCm = 58;
	static constexpr double MinimumScale = 0.82;
	static constexpr double MaximumScale = 1.16;
	static constexpr uint32 WorldSide = 255;
	static constexpr uint32 EntryComplete = 1;
	static constexpr uint32 EntryIncomplete = 2;
	/** Parse() holds the whole artifact; the in-memory bound stays at the int32 view limit. */
	static constexpr uint64 MaximumRawArtifactBytes = MAX_int32;
	/** Open() holds only the directory; directory offsets are u32, so the file bound is 4 GiB. */
	static constexpr uint64 MaximumFileArtifactBytes = MAX_uint32;

	static TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> Parse(
		TConstArrayView<uint8> Bytes, FString& OutError);
	/**
	 * Open an accepted Local artifact for lazy per-block reads. ExpectedBytes is the
	 * accepted-set row size; the set's boot-time SHA-256 covers whole-file integrity, and
	 * each block's directory digest is verified again when its payload is read.
	 */
	static TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> Open(
		const FString& Path, uint64 ExpectedBytes, FString& OutError);
	/**
	 * Open the shipped tier directory as one lazily-routed set. Chunk names must parse
	 * (acbc_<4 hex>_<side>.acbc), share one side, align to the side grid, and not overlap;
	 * the version marker and nothing else may sit beside them. Returns null (with OutError)
	 * when the directory is absent or malformed; a set with zero chunks is not an error.
	 */
	static TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> OpenTier(
		const FString& Directory, FString& OutError);
	/** Parse a chunk file name into its region; false for anything else. */
	static bool ParseChunkFileName(const FString& Name, uint32& OutOriginWord, uint32& OutSide);
	/** The shipped tier directory under a content root. */
	static FString TierDirectory(const FString& ContentRoot);
	/** Only suppress these rows when Remastered compact coverage exists for the block. */
	static bool ReplacesSparseSpecies(const FString& SpeciesKey);
	/** True when the artifact carries a Complete block for the landblock (either mode). */
	bool HasBlock(uint32 Landblock) const;
	/** 0 when absent, otherwise the block's status flag (either mode). */
	uint32 GetBlockFlags(uint32 Landblock) const;
	/** Resident block payload; always null in Open() mode, so availability checks use HasBlock(). */
	const FAcBiomeCompactCoverageBlock* FindBlock(uint32 Landblock) const;
	/** Expand compact rows into the existing collisionless biome placement contract. Thread-safe. */
	bool ExpandBlock(uint32 Landblock, TArray<FAcBiomeDressingPlacement>& OutPlacements,
		FString& OutError) const;

	uint32 GetOriginWord() const { return OriginWord; }
	uint16 GetRegionSide() const { return RegionSide; }
	uint32 GetBlockCount() const { return Directory.Num(); }
	uint32 GetCompleteBlockCount() const { return CompleteBlockCount; }
	/** Sum of admitted rows; exact in Parse() mode, from the directory in Open() mode. */
	uint32 GetPlacementCount() const { return PlacementCount; }
	bool IsFileBacked() const { return File.IsValid(); }
	bool IsTier() const { return TierChunkSide != 0; }
	uint32 GetTierChunkSide() const { return TierChunkSide; }
	uint32 GetTierChunkCount() const { return Chunks.Num(); }
	/** Chunks opened so far (tier mode); for diagnostics and tests. */
	uint32 GetOpenedChunkCount() const;
	/** Whole-file digest; for a file-backed artifact this streams the file on first use. */
	const FAcBiomeDigest& GetArtifactIdentity() const;
	const FAcBiomeDigest& GetSourceIdentity() const { return SourceIdentity; }
	const FAcBiomeDigest& GetSceneryIdentity() const { return SceneryIdentity; }
	const FAcBiomeDigest& GetTerrainIdentity() const { return TerrainIdentity; }

	~FAcBiomeCompactCoverageArtifact();

private:
	struct FDirectoryEntry
	{
		int32 BaseZcm = 0;
		uint32 AcceptedCount = 0;
		uint32 MaskOffset = 0;
		uint32 HeightBytes = 0;
		uint32 Flags = 0;
		FAcBiomeDigest Digest;
	};

	struct FHeader
	{
		uint32 OriginWord = 0;
		uint16 Side = 0;
		uint32 BlockCount = 0;
		uint64 FileBytes = 0;
		uint64 PayloadOffset = 0;
		FAcBiomeDigest SourceDigest;
		FAcBiomeDigest SceneryDigest;
		FAcBiomeDigest TerrainDigest;
		FAcBiomeDigest PayloadDigest;
	};

	struct FChunk
	{
		FString Path;
		uint64 Bytes = 0;
		uint32 OriginWord = 0;
		TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> Opened;
		bool bFailed = false;
	};

	/** The chunk covering a landblock, opening it on first use; null when absent or failed. */
	const FAcBiomeCompactCoverageArtifact* ResolveChunk(uint32 Landblock) const;
	/** Whole-file digest for a file-backed artifact, computed on first use (placement keys bind it). */
	bool EnsureArtifactIdentity(FString& OutError) const;

	static bool ReadHeader(const uint8* Data, uint64 AvailableBytes, FHeader& OutHeader, FString& OutError);
	bool ReadDirectory(const uint8* Directory, const FHeader& Header, FString& OutError);
	static bool VerifyBlockPayload(uint32 Word, const FDirectoryEntry& Entry, const uint8* Payload,
		FAcBiomeCompactCoverageBlock& OutBlock, FString& OutError);
	bool LoadBlockFromFile(uint32 Word, const FDirectoryEntry& Entry,
		FAcBiomeCompactCoverageBlock& OutBlock, FString& OutError) const;
	bool ExpandLoadedBlock(uint32 Landblock, const FAcBiomeCompactCoverageBlock& Block,
		TArray<FAcBiomeDressingPlacement>& OutPlacements, FString& OutError) const;

	mutable FAcBiomeDigest ArtifactIdentity;
	mutable bool bArtifactIdentityKnown = false;
	FAcBiomeDigest SourceIdentity;
	FAcBiomeDigest SceneryIdentity;
	FAcBiomeDigest TerrainIdentity;
	uint32 OriginWord = 0;
	uint16 RegionSide = 0;
	uint32 PlacementCount = 0;
	uint32 CompleteBlockCount = 0;
	uint64 PayloadOffset = 0;
	uint64 FileBytes = 0;
	TMap<uint32, FDirectoryEntry> Directory;
	/** Resident payloads: every block in Parse() mode, none in Open() mode. */
	TMap<uint32, FAcBiomeCompactCoverageBlock> Blocks;
	mutable FCriticalSection FileLock;
	TUniquePtr<IFileHandle> File;
	/** Tier mode: chunk side and the chunks keyed by origin word; opened lazily under ChunkLock. */
	uint32 TierChunkSide = 0;
	mutable TMap<uint32, FChunk> Chunks;
	mutable FCriticalSection ChunkLock;
};
