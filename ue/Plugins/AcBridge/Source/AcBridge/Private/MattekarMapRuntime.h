#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformFile.h"
#include "MattekarMapRuntimeProof.h"
#include "MattekarMapSubsystem.h"

class FJsonObject;

/** Thread-safe immutable native reader/renderer for one fully validated ACMP pair. */
class FMattekarMapPack final : public TSharedFromThis<FMattekarMapPack, ESPMode::ThreadSafe>
{
public:
	static TSharedPtr<FMattekarMapPack, ESPMode::ThreadSafe> Load(
		const FString& PackPath, const FString& IdentityPath, FString& OutError,
		bool& bOutUnsupported, const TAtomic<bool>* CancelRequested = nullptr,
		const FString& ExpectedPackDigest = FString());

	bool RenderTile(const FMattekarMapTileKey& Key, TArray<FColor>& OutPixels,
		FString& OutError, const TAtomic<bool>* CancelRequested = nullptr) const;
	int32 GetFormat() const { return Format; }
	int32 GetLandblockCount() const { return WorldRecords.Num(); }
	FString Describe() const;

private:
	struct FWorldRecord
	{
		TStaticArray<uint8, 81> Heights;
		TStaticArray<uint16, 81> Terrain;
	};
	struct FControlEntry
	{
		uint8 Kind = 0;
		TStaticArray<uint8, 4> Uniform;
		uint32 CompressedBytes = 0;
		uint64 AbsoluteOffset = 0;
	};
	struct FPlacementEntry
	{
		uint32 Count = 0;
		uint64 AbsoluteOffset = 0;
	};

	bool DecodeControl(uint16 Word, TArray<uint8>& OutRaw, FString& OutError,
		const TAtomic<bool>* CancelRequested) const;
	bool TrySampleWorldHeight(double WorldX, double WorldY, double& OutHeight) const;
	FColor SampleCoarse(double WorldX, double WorldY) const;
	/** Whether the terrain vertex nearest the point is water (beyond the world: the deep sea). */
	bool IsCoarseWater(double WorldX, double WorldY) const;
	FColor SampleCoarseArea(double MinWorldX, double MinWorldY,
		double MaxWorldX, double MaxWorldY) const;
	bool DrawPlacements(uint16 Word, TArray<FColor>& Pixels, FString& OutError,
		const TAtomic<bool>* CancelRequested) const;
	/** Decoded control maps a tile render keeps while it walks its landblocks (each is a neighbour of nine). */
	struct FControlCache
	{
		TMap<uint16, TArray<uint8>> Decoded;
		/** Forgets the columns west of KeepFromX (a tile walks its landblocks column by column). */
		void Trim(int32 KeepFromX);
	};
	/**
	 * The close zooms' landblock (MattekarMapRuntimeTerrain.cpp): its 128 x 128 colours, rows north-up as the control
	 * map's, terrain edges smoothed across its neighbours, roads sharp, shaded and contoured. ShadeStride above 1
	 * shades only the middle pixel of each ShadeStride square (all a distant zoom reads), leaving the rest unshaded.
	 */
	bool RenderDetailedLandblock(uint16 Word, FControlCache& Cache, TArray<FColor>& OutPixels, FString& OutError,
		const TAtomic<bool>* CancelRequested, int32 ShadeStride = 1) const;
	/** Hillshade (and, on land, height contours) for a control pixel of a landblock. */
	FColor ShadeTerrain(uint16 Word, int32 PixelX, int32 PixelY, const FColor& Color, bool bLand) const;

	// ACMP v1 payload decoders, split out of Load(): each validates one component against
	// the manifest, populates this pack, and returns the component's normalized-record digest.
	bool DecodeWorldComponent(
		const TUniquePtr<IFileHandle>& PackFile, uint64 ComponentOffset, uint64 ComponentBytes,
		uint32 ExpectedLandblockCount, uint32& OutWorldCount, FString& OutIdentityDigest,
		FString& OutError, const TAtomic<bool>* CancelRequested);
	bool DecodeControlComponent(
		const TUniquePtr<IFileHandle>& PackFile, uint64 ComponentOffset, uint64 ComponentBytes,
		uint32 WorldCount, uint32& OutControlCount, FString& OutIdentityDigest,
		FString& OutError, const TAtomic<bool>* CancelRequested);
	bool DecodePlacementComponent(
		const TUniquePtr<IFileHandle>& PackFile, uint64 ComponentOffset, uint64 ComponentBytes,
		uint32 ExpectedPlacementCount, uint32& OutBlockCount, uint64& OutPlacementTotal,
		FString& OutIdentityDigest, FString& OutError, const TAtomic<bool>* CancelRequested);
	/** ACMF v1 (MattekarMapRuntimeFootprints.cpp): the building models' outlines, and their normalized identity. */
	bool DecodeFootprintComponent(
		const TUniquePtr<IFileHandle>& PackFile, uint64 ComponentOffset, uint64 ComponentBytes,
		uint32& OutModelCount, FString& OutIdentityDigest, FString& OutError, const TAtomic<bool>* CancelRequested);
	static bool VerifySourceIdentity(
		const FString (&RecordDigests)[4], uint32 WorldCount, uint32 ControlCount,
		uint32 PlacementBlockCount, uint64 PlacementTotal, uint32 FootprintCount, const FString& SourceSha,
		const TSharedPtr<FJsonObject>* IdentitySource, const uint64 (&ComponentBytes)[4],
		const FString (&ComponentDigests)[4], FString& OutError);

	FString Path;
	TUniquePtr<IFileHandle> File;
	mutable FCriticalSection FileMutex;
	int32 Format = 0;
	uint64 PackBytes = 0;
	FString SourceIdentity;
	TStaticArray<float, 256> HeightTable;
	TStaticArray<FColor, 32> CoarsePalette;
	TMap<uint16, FWorldRecord> WorldRecords;
	TMap<uint16, FControlEntry> ControlEntries;
	TMap<uint16, FPlacementEntry> PlacementEntries;
	/** Each building model's convex outline, model-local metres (ACMF). */
	TMap<uint32, TArray<FVector2f>> Footprints;

	friend bool RunMattekarMapRuntimeProof(FString& OutResult);
};
