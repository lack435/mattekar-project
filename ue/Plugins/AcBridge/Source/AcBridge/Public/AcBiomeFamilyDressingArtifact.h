#pragma once

#include "AcBiomeDressingArtifact.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/CriticalSection.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

struct FAcBiomeFamilyDressingKit
{
	FString Key;
	/** Dressing family the kit belongs to (family/temperate, ...); becomes the placement profile key. */
	FString Family;
	uint32 RecipeRevision = 0;
};

struct FAcBiomeFamilyDressingSpecies
{
	FString Key;
	EAcBiomeDressingLayer Layer = EAcBiomeDressingLayer::Micro;
	EAcBiomeResponseClass ResponseClass = EAcBiomeResponseClass::MicroAggregate;
	/** FAcBiomeFamilyDressingArtifact::AlignUpright or AlignSurface. */
	uint8 Alignment = 0;
	uint32 Flags = 0;
};

struct FAcBiomeFamilyDressingBlock
{
	uint32 Landblock = 0;
	int32 BaseZcm = 0;
	uint32 RecordCount = 0;
	/** FAcBiomeFamilyDressingArtifact::EntryComplete or EntryIncomplete. */
	uint32 Flags = 0;
	TArray<uint8> SurfaceFrames;
	/** RecordCount fixed-width records, verified canonical. */
	TArray<uint8> Records;
};

/**
 * ACBK v1 compact family dressing (ADR 0030 section 14): the
 * sibling of ACBC for the sparse producer's family kits. A block payload is the ACBC
 * surface frame table followed by fully resolved 12-byte records (kit, species, x, y,
 * z delta, yaw, scale). The runtime decodes those directly and derives only pitch/roll
 * (from the baked frame of the terrain triangle under a surface-following species) and the
 * placement identity (artifact identity, landblock, record index). Kit and species tables
 * travel in the artifact, so no kit rule is compiled here.
 *
 * Loading modes mirror ACBC: Parse() resident and fully verified; Open() with only the
 * tables and 64-byte-per-block directory resident and payloads read on first expansion;
 * OpenTier() over the shipped Base tier of chunk files named acbk_<origin>_<side>.acbk.
 */
class ACBRIDGE_API FAcBiomeFamilyDressingArtifact final
{
public:
	static constexpr uint32 HeaderBytes = 242;
	static constexpr uint32 EntryBytes = 64;
	static constexpr uint32 RecordBytes = 12;
	static constexpr uint32 SurfaceSplitBytes = 8;
	static constexpr uint32 SurfaceFrameBytes = SurfaceSplitBytes + 64 * 2 * 4;
	static constexpr uint32 ScaleUnit = 4096;
	static constexpr int32 TerrainCellCm = 2400;
	static constexpr int32 BlockCm = TerrainCellCm * 8;
	static constexpr uint32 WorldSide = 255;
	static constexpr uint32 EntryComplete = 1;
	static constexpr uint32 EntryIncomplete = 2;
	static constexpr uint8 AlignUpright = 0;
	static constexpr uint8 AlignSurface = 1;
	static constexpr uint32 MaximumTableBytes = 64 * 1024;
	/** Records one block may carry (12 MiB of records); bounds every per-block allocation. */
	static constexpr uint32 MaximumRecordsPerBlock = 1u << 20;
	/** The dressing families a kit may name; mirrors tools/biome/family_v1.FAMILY_TERRAIN_TYPES. */
	static const TCHAR* const KnownFamilies[5];
	static constexpr uint64 MaximumRawArtifactBytes = MAX_int32;
	static constexpr uint64 MaximumFileArtifactBytes = MAX_uint32;

	static TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe> Parse(
		TConstArrayView<uint8> Bytes, FString& OutError);
	static TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe> Open(
		const FString& Path, uint64 ExpectedBytes, FString& OutError);
	static TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe> OpenTier(
		const FString& Directory, FString& OutError);
	static bool ParseChunkFileName(const FString& Name, uint32& OutOriginWord, uint32& OutSide);
	/** The shipped tier directory under a content root. */
	static FString TierDirectory(const FString& ContentRoot);

	bool HasBlock(uint32 Landblock) const;
	uint32 GetBlockFlags(uint32 Landblock) const;
	const FAcBiomeFamilyDressingBlock* FindBlock(uint32 Landblock) const;
	/** Decode a block's records into the existing collisionless placement contract. Thread-safe. */
	bool ExpandBlock(uint32 Landblock, TArray<FAcBiomeDressingPlacement>& OutPlacements,
		FString& OutError) const;

	const TArray<FAcBiomeFamilyDressingKit>& GetKits() const { return Kits; }
	/** The kit table a landblock's records index (FAcBiomeDressingPlacement::FamilyKitIndex):
	 *  its chunk's for a tier, this artifact's otherwise; null when the chunk cannot open. */
	const TArray<FAcBiomeFamilyDressingKit>* FindKits(uint32 Landblock) const;
	const TArray<FAcBiomeFamilyDressingSpecies>& GetSpecies() const { return Species; }
	uint32 GetOriginWord() const { return OriginWord; }
	uint16 GetRegionSide() const { return RegionSide; }
	uint32 GetBlockCount() const { return Directory.Num(); }
	uint32 GetCompleteBlockCount() const { return CompleteBlockCount; }
	uint32 GetPlacementCount() const { return PlacementCount; }
	bool IsFileBacked() const { return File.IsValid(); }
	bool IsTier() const { return TierChunkSide != 0; }
	uint32 GetTierChunkSide() const { return TierChunkSide; }
	uint32 GetTierChunkCount() const { return Chunks.Num(); }
	uint32 GetOpenedChunkCount() const;
	const FAcBiomeDigest& GetArtifactIdentity() const;
	const FAcBiomeDigest& GetSourceIdentity() const { return SourceIdentity; }
	const FAcBiomeDigest& GetSceneryIdentity() const { return SceneryIdentity; }
	const FAcBiomeDigest& GetTerrainIdentity() const { return TerrainIdentity; }
	const FAcBiomeDigest& GetClassifierIdentity() const { return ClassifierIdentity; }
	const FAcBiomeDigest& GetRecipeIdentity() const { return RecipeIdentity; }

	~FAcBiomeFamilyDressingArtifact();

private:
	struct FDirectoryEntry
	{
		int32 BaseZcm = 0;
		uint32 RecordCount = 0;
		uint32 PayloadOffset = 0;
		uint32 PayloadBytes = 0;
		uint32 Flags = 0;
		FAcBiomeDigest Digest;
	};

	struct FHeader
	{
		uint32 OriginWord = 0;
		uint16 Side = 0;
		uint32 BlockCount = 0;
		uint32 TableBytes = 0;
		uint64 FileBytes = 0;
		uint64 PayloadOffset = 0;
		FAcBiomeDigest SourceDigest;
		FAcBiomeDigest SceneryDigest;
		FAcBiomeDigest TerrainDigest;
		FAcBiomeDigest ClassifierDigest;
		FAcBiomeDigest RecipeDigest;
		FAcBiomeDigest PayloadDigest;
	};

	struct FChunk
	{
		FString Path;
		uint64 Bytes = 0;
		uint32 OriginWord = 0;
		TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe> Opened;
		bool bFailed = false;
	};

	const FAcBiomeFamilyDressingArtifact* ResolveChunk(uint32 Landblock) const;
	bool EnsureArtifactIdentity(FString& OutError) const;
	static bool ReadHeader(const uint8* Data, uint64 AvailableBytes, FHeader& OutHeader, FString& OutError);
	bool ReadTable(const uint8* Data, uint32 Bytes, FString& OutError);
	bool ReadDirectory(const uint8* Directory, const FHeader& Header, FString& OutError);
	bool VerifyBlockPayload(uint32 Word, const FDirectoryEntry& Entry, const uint8* Payload,
		FAcBiomeFamilyDressingBlock& OutBlock, FString& OutError) const;
	bool LoadBlockFromFile(uint32 Word, const FDirectoryEntry& Entry,
		FAcBiomeFamilyDressingBlock& OutBlock, FString& OutError) const;
	bool ExpandLoadedBlock(uint32 Landblock, const FAcBiomeFamilyDressingBlock& Block,
		TArray<FAcBiomeDressingPlacement>& OutPlacements, FString& OutError) const;

	mutable FAcBiomeDigest ArtifactIdentity;
	mutable bool bArtifactIdentityKnown = false;
	FAcBiomeDigest SourceIdentity;
	FAcBiomeDigest SceneryIdentity;
	FAcBiomeDigest TerrainIdentity;
	FAcBiomeDigest ClassifierIdentity;
	FAcBiomeDigest RecipeIdentity;
	TArray<FAcBiomeFamilyDressingKit> Kits;
	TArray<FAcBiomeFamilyDressingSpecies> Species;
	uint32 OriginWord = 0;
	uint16 RegionSide = 0;
	uint32 PlacementCount = 0;
	uint32 CompleteBlockCount = 0;
	uint64 PayloadOffset = 0;
	uint64 FileBytes = 0;
	TMap<uint32, FDirectoryEntry> Directory;
	TMap<uint32, FAcBiomeFamilyDressingBlock> Blocks;
	mutable FCriticalSection FileLock;
	TUniquePtr<IFileHandle> File;
	uint32 TierChunkSide = 0;
	mutable TMap<uint32, FChunk> Chunks;
	mutable FCriticalSection ChunkLock;
};
