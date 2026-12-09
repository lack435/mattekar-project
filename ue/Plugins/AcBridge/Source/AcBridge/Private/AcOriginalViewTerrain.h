#pragma once

#include "AcOriginalViewDatSource.h"

#include "Async/Future.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Misc/Optional.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Math/Vector.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/StrongObjectPtrTemplates.h"

class FArchive;
struct FConvexVolume;
class UTexture2D;
class UAcWorldStreamer;
class FAcOriginalViewDeveloperTerrainFallbackTest;
class FAcOriginalViewTerrainCutTest;

namespace AcOriginalView
{
	inline constexpr int32 LandscapeFullDetailRadius = 1;
	inline constexpr int32 LandscapeBlockRadius = 2;

	struct FFrame;

	struct FLandscapeCoverage
	{
		FIntRect Bounds{0, 0, 0, 0};
		int32 RequestedRadius = 0;
		bool bClippedByArchive = false;
		bool bLegacyWindow = false;
	};

	FLandscapeCoverage SelectLandscapeCoverage(const FIntPoint& CameraBlock, const FIntPoint& PlayerBlock,
		int32 RequestedRadius, const FIntRect& BakedBounds);

	// The landscape texture detail the tiles are composed at (0 Very High .. 4 Very Low).
	inline constexpr int32 TerrainDetailPreference = 0;

	// One tile's BGRA8 levels from Size down to 1x1, concatenated, rows in stored order.
	struct FTerrainTileLevels
	{
		int32 Size = 0;
		TArray<uint8> Bytes;
	};

	// The developer bake's terrain.bin (datpipe bake-original-view-terrain): the run-time tiles' parity
	// oracle, and a developer-only override. A player install never has or creates it.
	class FDeveloperTerrainTiles final
	{
	public:
		FDeveloperTerrainTiles();
		~FDeveloperTerrainTiles();
		static FString DefaultPath();
		bool Open(const FString& Path);
		bool Read(uint32 SurfaceCode, FTerrainTileLevels& OutLevels) const;
		TArray<uint32> GetCodes() const;
		const FIntRect& GetBounds() const { return Bounds; }
		bool HasCoarseTiles() const { return bHasCoarseTiles; }

	private:
		struct FTile
		{
			int64 Offset = 0;
			int32 Size = 0;
		};

		TUniquePtr<FArchive> Archive;
		TMap<uint32, FTile> Tiles;
		FIntRect Bounds{0, 0, 0, 0};
		bool bHasMipChain = false;
		bool bHasCoarseTiles = false;
	};

	// Composes tiles from the installed portal DAT's TexMerge (AcCore::ComposeOriginalViewTerrainTile).
	// Compose is safe to call from several threads at once.
	class FTerrainTileGenerator final
	{
	public:
		FTerrainTileGenerator();
		~FTerrainTileGenerator();
		FTerrainTileGenerator(const FTerrainTileGenerator&) = delete;
		FTerrainTileGenerator& operator=(const FTerrainTileGenerator&) = delete;
		bool Open(const FDatSource& Source);
		bool Compose(uint32 SurfaceCode, int32 DetailPreference, FTerrainTileLevels& OutLevels);
		bool LoadDetail(uint32 Slot, FTerrainTileLevels& OutLevels, float& OutTiling) const;

	private:
		struct FState;
		TUniquePtr<FState> State;
	};

	enum class EDetailSurface : uint8
	{
		Landscape,
		Building,
		Environment,
		Count,
	};

	class FTerrain final
	{
	public:
		explicit FTerrain(const FDatSource& InDatSource = {});
		~FTerrain();
		bool HasCoarseTiles() const;
		void SetTextureDetail(int32 Detail);
		UTexture2D* FindDetailTexture(EDetailSurface Surface, float& OutTiling);
		bool IsGenerated() const { return !Developer && Generator.IsValid(); }
		// Cells the last Append skipped because their tile is still being generated.
		uint32 GetPendingCells() const { return PendingCells; }
		int64 GetResidentBytes() const { return ResidentBytes; }
		bool Append(UAcWorldStreamer& World, const FIntPoint& CameraBlock, const FIntPoint& PlayerBlock,
			int32 RequestedRadius, const FVector& AbsoluteCamera, const FConvexVolume& VisibleFrustum,
			FFrame& OutFrame, FLandscapeCoverage& OutCoverage, uint32& OutTerrainDraws);

	private:
		friend class ::FAcOriginalViewDeveloperTerrainFallbackTest;
		friend class ::FAcOriginalViewTerrainCutTest;

		bool Open();
		bool OpenGenerator();
		void FallBackToInstalledTerrain(const TCHAR* Reason);
		bool PrepareCoverage(const FIntPoint& CameraBlock, const FIntPoint& PlayerBlock,
			int32 RequestedRadius, FLandscapeCoverage& OutCoverage);
		bool AppendBlock(UAcWorldStreamer& World, uint32 Block, const FIntPoint& LoadOffset,
			const FVector& RelativeOrigin, const FConvexVolume* VisibleFrustum, bool bAllowMissingBlock,
			FFrame& OutFrame);
		// Null while the tile is pending (bOutPending) or when it cannot be built.
		UTexture2D* FindTile(uint32 SurfaceCode, bool& bOutPending);
		UTexture2D* AddTexture(uint64 TileKey, const FTerrainTileLevels& Levels);
		void DrainGeneratedTiles();
		// Drops the least recently drawn tiles over the resident budget. A tile drawn this frame or the one
		// before stays; an earlier frame's draw is already queued ahead of the texture's release.
		void EvictTiles();

		struct FResidentTile
		{
			TStrongObjectPtr<UTexture2D> Texture;
			int64 Bytes = 0;
			uint64 LastDrawn = 0;
		};

		struct FDetailTile
		{
			TStrongObjectPtr<UTexture2D> Texture;
			float Tiling = 0.0f;
			bool bLoaded = false;
		};

		FDatSource DatSource;
		TUniquePtr<FDeveloperTerrainTiles> Developer;
		TSharedPtr<FTerrainTileGenerator, ESPMode::ThreadSafe> Generator;
		FDetailTile DetailTiles[static_cast<uint32>(EDetailSurface::Count)]{};
		TMap<uint64, TFuture<TOptional<FTerrainTileLevels>>> Generating;
		TSet<uint64> FailedTiles;
		TMap<uint64, FResidentTile> Resident;
		int64 ResidentBytes = 0;
		uint64 AppendCount = 0;
		uint32 PendingCells = 0;
		int32 TextureDetail = TerrainDetailPreference;
		bool bOpenAttempted = false;
		bool bDeveloperTileMissing = false;
	};
}
