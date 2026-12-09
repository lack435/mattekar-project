#include "AcOriginalViewTerrain.h"

#include "AcBridgeLog.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcOriginalViewTerrain.h"
#include "AcOriginalViewRaster.h"
#include "AcOriginalViewUiLayout.h"
#include "AcRuntimeTexture.h"
#include "AcTerrainGroundCoverage.h"
#include "AcWorldStreamer.h"
#include "Async/Async.h"
#include "Containers/StaticArray.h"
#include "ConvexVolume.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/QueuedThreadPool.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Serialization/Archive.h"
#include "TextureResource.h"
#include "Util/AcFrameMath.h"
#include "Util/AcTerrainMath.h"
#include <filesystem>

static constexpr int32 OriginalViewCellsPerBlock = 8;
static constexpr int32 OriginalViewVerticesPerBlockSide = OriginalViewCellsPerBlock + 1;
static constexpr int32 OriginalViewVerticesPerBlock = OriginalViewVerticesPerBlockSide * OriginalViewVerticesPerBlockSide;
static constexpr float OriginalViewCellCentimeters = 2400.0f;
static constexpr float OriginalViewLandLoweringCentimeters = 1.0f;
static constexpr uint32 OriginalViewMixedTileVersion = 3;
static constexpr uint32 OriginalViewTerrainExtentVersion = 4;
static constexpr int64 OriginalViewTerrainHeaderBytes = 16;

static int64 OriginalViewTileBytes(int32 Size, bool bHasMipChain)
{
	int64 Bytes = 0;
	for (int32 Side = Size; Side > 0; Side = bHasMipChain ? Side / 2 : 0)
	{
		Bytes += static_cast<int64>(Side) * Side * 4;
	}
	return Bytes;
}

static int32 OriginalViewTerrainStep(const FIntPoint& Offset)
{
	const int32 Distance = FMath::Max(FMath::Abs(Offset.X), FMath::Abs(Offset.Y));
	if (Distance <= AcOriginalView::LandscapeFullDetailRadius)
	{
		return 1;
	}
	if (Distance == 2)
	{
		return 2;
	}
	return Distance <= 4 ? 4 : 8;
}

static void AdjustOriginalViewTerrainEdge(TStaticArray<FVector3f, OriginalViewVerticesPerBlock>& Positions,
	int32 Start, int32 Stride, int32 Step)
{
	for (int32 Along = Step; Along < OriginalViewCellsPerBlock; Along += 2 * Step)
	{
		const int32 Index = Start + Along * Stride;
		Positions[Index].Z = (Positions[Index - Step * Stride].Z + Positions[Index + Step * Stride].Z) * 0.5f;
	}
}

static void AdjustOriginalViewTerrainSeams(TStaticArray<FVector3f, OriginalViewVerticesPerBlock>& Positions,
	const FIntPoint& Offset, int32 Step)
{
	const bool bAdjustX = FMath::Abs(Offset.X) == Step;
	const bool bAdjustY = FMath::Abs(Offset.Y) == Step;
	const int32 Grid = OriginalViewVerticesPerBlockSide;
	const int32 End = OriginalViewCellsPerBlock;
	if (Step == 1 || Step == OriginalViewCellsPerBlock)
	{
		return;
	}
	if (bAdjustX)
	{
		AdjustOriginalViewTerrainEdge(Positions, Offset.X > 0 ? End * Grid : 0, 1, Step);
	}
	if (bAdjustY)
	{
		AdjustOriginalViewTerrainEdge(Positions, Offset.Y > 0 ? End : 0, Grid, Step);
	}
	if (Step != 2 || bAdjustX == bAdjustY)
	{
		return;
	}

	// At the fine-facing edge, match the two slopes from the intervening source samples.
	const int32 Start = bAdjustX ? (Offset.X > 0 ? 0 : End * Grid) : (Offset.Y > 0 ? 0 : End);
	const int32 Stride = bAdjustX ? 1 : Grid;
	for (int32 Along = Step; Along < End; Along += 2 * Step)
	{
		const int32 Index = Start + Along * Stride;
		const float Before = 2.0f * Positions[Index - Stride].Z - Positions[Index - 2 * Stride].Z;
		const float After = 2.0f * Positions[Index + Stride].Z - Positions[Index + 2 * Stride].Z;
		Positions[Index].Z = FMath::Min3(Positions[Index].Z, Before, After);
	}
}

static FIntRect OriginalViewLandblockWindow(const FIntPoint& Center, int32 Radius)
{
	return FIntRect(FMath::Max(0, Center.X - Radius), FMath::Max(0, Center.Y - Radius),
		FMath::Min(255, Center.X + Radius + 1), FMath::Min(255, Center.Y + Radius + 1));
}

AcOriginalView::FDeveloperTerrainTiles::FDeveloperTerrainTiles() = default;
AcOriginalView::FDeveloperTerrainTiles::~FDeveloperTerrainTiles() = default;

FString AcOriginalView::FDeveloperTerrainTiles::DefaultPath()
{
	return FPaths::ProjectSavedDir() / TEXT("OriginalViewProof/terrain.bin");
}

bool AcOriginalView::FDeveloperTerrainTiles::Open(const FString& Path)
{
	TUniquePtr<FArchive> Source(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent));
	if (!Source || Source->TotalSize() < OriginalViewTerrainHeaderBytes)
	{
		return false;
	}
	char Magic[4]{};
	uint32 Version = 0;
	int32 Size = 0;
	int32 Count = 0;
	Source->Serialize(Magic, sizeof(Magic));
	*Source << Version << Size << Count;
	if (FMemory::Memcmp(Magic, "ACOV", sizeof(Magic)) != 0 || Version < 1 || Version > OriginalViewTerrainExtentVersion ||
		Size < 8 || Size > 1024 || !FMath::IsPowerOfTwo(Size) || Count <= 0)
	{
		return false;
	}
	const bool bMipChain = Version > 1;
	const bool bMixedTiles = Version >= OriginalViewMixedTileVersion;
	FIntRect TileBounds{0, 0, 0, 0};
	if (Version >= OriginalViewTerrainExtentVersion)
	{
		uint32 Center = 0;
		int32 Radius = 0;
		*Source << Center << Radius;
		const int32 X = static_cast<int32>(Center >> 8);
		const int32 Y = static_cast<int32>(Center & 255u);
		if (Source->IsError() || X > 254 || Y > 254 || Radius < 0 || Radius > 254)
		{
			return false;
		}
		TileBounds = OriginalViewLandblockWindow(FIntPoint(X, Y), Radius);
	}
	const int64 FullBytes = OriginalViewTileBytes(Size, bMipChain);
	const int32 CoarseSize = FMath::Max(8, Size / 4);
	const int64 CoarseBytes = OriginalViewTileBytes(CoarseSize, bMipChain);
	const int64 TotalSize = Source->TotalSize();
	const int64 MinimumRowBytes = sizeof(uint32) + (bMixedTiles ? CoarseBytes : FullBytes);
	if (Count > (TotalSize - Source->Tell()) / MinimumRowBytes)
	{
		return false;
	}
	TMap<uint32, FTile> TileIndex;
	TileIndex.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		uint32 Code = 0;
		*Source << Code;
		const uint32 Divisor = Code >> 28;
		if (Source->IsError() || TileIndex.Contains(Code) || (bMixedTiles && Divisor != 1 && Divisor != 4))
		{
			return false;
		}
		const int64 Offset = Source->Tell();
		const bool bCoarse = bMixedTiles && Divisor == 4;
		const int64 TileBytes = bCoarse ? CoarseBytes : FullBytes;
		if (Offset > TotalSize - TileBytes)
		{
			return false;
		}
		TileIndex.Add(Code, FTile{Offset, bCoarse ? CoarseSize : Size});
		Source->Seek(Offset + TileBytes);
	}
	if (Source->IsError() || Source->Tell() != TotalSize)
	{
		return false;
	}
	Tiles = MoveTemp(TileIndex);
	Bounds = TileBounds;
	bHasMipChain = bMipChain;
	bHasCoarseTiles = bMixedTiles;
	Archive = MoveTemp(Source);
	return true;
}

bool AcOriginalView::FDeveloperTerrainTiles::Read(uint32 SurfaceCode, FTerrainTileLevels& OutLevels) const
{
	const FTile* Tile = Tiles.Find(SurfaceCode);
	if (!Tile || !Archive)
	{
		return false;
	}
	OutLevels.Size = Tile->Size;
	OutLevels.Bytes.SetNumUninitialized(OriginalViewTileBytes(Tile->Size, bHasMipChain));
	Archive->Seek(Tile->Offset);
	Archive->Serialize(OutLevels.Bytes.GetData(), OutLevels.Bytes.Num());
	return !Archive->IsError();
}

TArray<uint32> AcOriginalView::FDeveloperTerrainTiles::GetCodes() const
{
	TArray<uint32> Codes;
	Tiles.GetKeys(Codes);
	return Codes;
}

struct AcOriginalView::FTerrainTileGenerator::FState
{
	AcCore::FDatContainer Portal;
	AcCore::FDatTexMerge Merge;
	TUniquePtr<AcCore::FTerrainTextures> Textures;
};

AcOriginalView::FTerrainTileGenerator::FTerrainTileGenerator() = default;
AcOriginalView::FTerrainTileGenerator::~FTerrainTileGenerator() = default;

bool AcOriginalView::FTerrainTileGenerator::Open(const FString& DatDirectory)
{
	TUniquePtr<FState> Opened = MakeUnique<FState>();
	if (DatDirectory.IsEmpty() ||
		!Opened->Portal.Open(std::filesystem::path(*DatDirectory) / "client_portal.dat") ||
		!AcCore::LoadDatTexMerge(Opened->Portal, Opened->Merge))
	{
		return false;
	}
	Opened->Textures = MakeUnique<AcCore::FTerrainTextures>(&Opened->Portal);
	State = MoveTemp(Opened);
	return true;
}

bool AcOriginalView::FTerrainTileGenerator::Compose(uint32 SurfaceCode, int32 DetailPreference,
	FTerrainTileLevels& OutLevels)
{
	if (!State)
	{
		return false;
	}
	const int32 Size = AcCore::OriginalViewTerrainTileSize(State->Merge, DetailPreference, SurfaceCode);
	std::vector<uint8_t> Levels;
	if (Size <= 0 || !AcCore::ComposeOriginalViewTerrainTile(State->Merge, *State->Textures, SurfaceCode, Size, Levels))
	{
		return false;
	}
	OutLevels.Size = Size;
	OutLevels.Bytes = TArray<uint8>(Levels.data(), static_cast<int32>(Levels.size()));
	return true;
}

bool AcOriginalView::FTerrainTileGenerator::LoadDetail(uint32 Slot, FTerrainTileLevels& OutLevels, float& OutTiling) const
{
	if (!State || Slot >= State->Merge.Textures.size())
	{
		return false;
	}
	const AcCore::FDatTerrainTexture& Detail = State->Merge.Textures[Slot];
	std::vector<uint8_t> Levels;
	if (!Detail.DetailTiling ||
		!AcCore::LoadDatTerrainDetailTexture(State->Portal, Detail.DetailTexGid, OutLevels.Size, Levels))
	{
		return false;
	}
	OutLevels.Bytes = TArray<uint8>(Levels.data(), static_cast<int32>(Levels.size()));
	OutTiling = static_cast<float>(Detail.DetailTiling);
	return true;
}

AcOriginalView::FTerrain::FTerrain() = default;

AcOriginalView::FTerrain::~FTerrain()
{
	// The in-flight count is capped, so this waits for at most a few tiles.
	for (TPair<uint64, TFuture<TOptional<FTerrainTileLevels>>>& Entry : Generating)
	{
		Entry.Value.Wait();
	}
}

bool AcOriginalView::FTerrain::Open()
{
	if (Developer || Generator)
	{
		return true;
	}
	if (bOpenAttempted)
	{
		return false;
	}
	bOpenAttempted = true;
	TUniquePtr<FDeveloperTerrainTiles> Tiles = MakeUnique<FDeveloperTerrainTiles>();
	if (Tiles->Open(FDeveloperTerrainTiles::DefaultPath()))
	{
		UE_LOG(LogAcBridge, Log, TEXT("Original View terrain: developer tiles from '%s'."),
			*FDeveloperTerrainTiles::DefaultPath());
		Developer = MoveTemp(Tiles);
		return true;
	}
	return OpenGenerator();
}

bool AcOriginalView::FTerrain::OpenGenerator()
{
	if (Generator)
	{
		return true;
	}
	const FString Directory = FindOriginalViewDatDirectory(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
	TSharedPtr<FTerrainTileGenerator, ESPMode::ThreadSafe> Opened = MakeShared<FTerrainTileGenerator, ESPMode::ThreadSafe>();
	if (!Opened->Open(Directory))
	{
		UE_LOG(LogAcBridge, Warning, TEXT("Original View terrain unavailable: no region TexMerge in the portal DAT in '%s'."),
			*Directory);
		return false;
	}
	Generator = MoveTemp(Opened);
	return true;
}

void AcOriginalView::FTerrain::FallBackToInstalledTerrain(const TCHAR* Reason)
{
	UE_LOG(LogAcBridge, Display, TEXT("Original View terrain: developer tiles from '%s' %s. Falling back to installed-DAT generation."),
		*FDeveloperTerrainTiles::DefaultPath(), Reason);
	Developer.Reset();
	// Developer tiles can have a different texture detail. Keep the sources' resident tiles separate.
	Resident.Reset();
	ResidentBytes = 0;
	bDeveloperTileMissing = false;
	OpenGenerator();
}

bool AcOriginalView::FTerrain::HasCoarseTiles() const
{
	return Developer ? Developer->HasCoarseTiles() : Generator.IsValid();
}

void AcOriginalView::FTerrain::SetTextureDetail(int32 Detail)
{
	// High and Very High compose the same landscape texture.
	TextureDetail = Detail == 1 ? 0 : Detail;
}

static UTexture2D* CreateOriginalViewTerrainTexture(const AcOriginalView::FTerrainTileLevels& Levels)
{
	FAcRuntimeTextureData Data;
	Data.Width = Levels.Size;
	Data.Height = Levels.Size;
	int64 Offset = 0;
	for (int32 Side = Levels.Size; Side > 0 && Offset < Levels.Bytes.Num(); Side /= 2)
	{
		const int64 LevelBytes = static_cast<int64>(Side) * Side * 4;
		if (Offset + LevelBytes > Levels.Bytes.Num())
		{
			return nullptr;
		}
		FAcRuntimeTextureMipData& Mip = Data.Mips.AddDefaulted_GetRef();
		Mip.Width = Side;
		Mip.Height = Side;
		Mip.Bytes = TArray<uint8>(Levels.Bytes.GetData() + Offset, static_cast<int32>(LevelBytes));
		Offset += LevelBytes;
	}
	FString Error;
	return FAcRuntimeTexture::CreateTransient(Data, Error);
}

UTexture2D* AcOriginalView::FTerrain::FindDetailTexture(EDetailSurface Surface, float& OutTiling)
{
	const uint32 Slot = static_cast<uint32>(Surface);
	FDetailTile& Detail = DetailTiles[Slot];
	if (!Detail.bLoaded)
	{
		Detail.bLoaded = true;
		FTerrainTileLevels Levels;
		if (OpenGenerator() && Generator->LoadDetail(Slot, Levels, Detail.Tiling))
		{
			Detail.Texture.Reset(CreateOriginalViewTerrainTexture(Levels));
		}
	}
	OutTiling = Detail.Tiling;
	return Detail.Texture.Get();
}

UTexture2D* AcOriginalView::FTerrain::AddTexture(uint64 TileKey, const FTerrainTileLevels& Levels)
{
	UTexture2D* Texture = CreateOriginalViewTerrainTexture(Levels);
	if (Texture)
	{
		Resident.Emplace(TileKey, FResidentTile{TStrongObjectPtr<UTexture2D>(Texture), Levels.Bytes.Num(), AppendCount});
		ResidentBytes += Levels.Bytes.Num();
	}
	return Texture;
}

void AcOriginalView::FTerrain::DrainGeneratedTiles()
{
	for (auto It = Generating.CreateIterator(); It; ++It)
	{
		if (!It->Value.IsReady())
		{
			continue;
		}
		const uint64 TileKey = It->Key;
		const TOptional<FTerrainTileLevels> Levels = It->Value.Consume();
		It.RemoveCurrent();
		if (!Levels || !AddTexture(TileKey, *Levels))
		{
			UE_LOG(LogAcBridge, Warning, TEXT("Original View terrain: cannot build the tile for surface code 0x%08X."),
				static_cast<uint32>(TileKey));
			FailedTiles.Add(TileKey);
		}
	}
}

void AcOriginalView::FTerrain::EvictTiles()
{
	// About 180 full-detail tiles at Very High; the cells in view always stay, whatever the budget.
	constexpr int64 ResidentBudgetBytes = 1024ll * 1024 * 1024;
	if (ResidentBytes <= ResidentBudgetBytes)
	{
		return;
	}
	TArray<TPair<uint64, uint64>> Candidates;
	for (const TPair<uint64, FResidentTile>& Entry : Resident)
	{
		if (Entry.Value.LastDrawn + 1 < AppendCount)
		{
			Candidates.Emplace(Entry.Value.LastDrawn, Entry.Key);
		}
	}
	Candidates.Sort([](const TPair<uint64, uint64>& Left, const TPair<uint64, uint64>& Right)
	{
		return Left.Key < Right.Key;
	});
	for (const TPair<uint64, uint64>& Candidate : Candidates)
	{
		if (ResidentBytes <= ResidentBudgetBytes)
		{
			break;
		}
		ResidentBytes -= Resident.FindChecked(Candidate.Value).Bytes;
		Resident.Remove(Candidate.Value);
	}
}

UTexture2D* AcOriginalView::FTerrain::FindTile(uint32 SurfaceCode, bool& bOutPending)
{
	bOutPending = false;
	const uint64 TileKey = (static_cast<uint64>(TextureDetail) << 32) | SurfaceCode;
	if (FResidentTile* Existing = Resident.Find(TileKey))
	{
		Existing->LastDrawn = AppendCount;
		return Existing->Texture.Get();
	}
	if (Developer)
	{
		FTerrainTileLevels Levels;
		if (!Developer->Read(SurfaceCode, Levels))
		{
			bDeveloperTileMissing = true;
			return nullptr;
		}
		return AddTexture(TileKey, Levels);
	}
	if (!Generator || FailedTiles.Contains(TileKey))
	{
		return nullptr;
	}
	bOutPending = true;
	// Half the pool, so the streaming and representation work that shares it keeps moving.
	const int32 MaximumGenerating = FMath::Max(1, GThreadPool ? GThreadPool->GetNumThreads() / 2 : 1);
	if (!Generating.Contains(TileKey) && Generating.Num() < MaximumGenerating)
	{
		Generating.Add(TileKey, Async(EAsyncExecution::ThreadPool,
			[Source = Generator, SurfaceCode, Detail = TextureDetail]() -> TOptional<FTerrainTileLevels>
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(AcOriginalViewTerrainCompose);
				FTerrainTileLevels Levels;
				if (!Source->Compose(SurfaceCode, Detail, Levels))
				{
					return {};
				}
				return Levels;
			}));
	}
	return nullptr;
}

AcOriginalView::FLandscapeCoverage AcOriginalView::SelectLandscapeCoverage(const FIntPoint& CameraBlock,
	const FIntPoint& PlayerBlock, int32 RequestedRadius, const FIntRect& BakedBounds)
{
	if (BakedBounds.Width() <= 0)
	{
		return {OriginalViewLandblockWindow(CameraBlock, LandscapeBlockRadius), RequestedRadius, false, true};
	}
	const FIntRect Requested = OriginalViewLandblockWindow(PlayerBlock, RequestedRadius);
	const FIntRect Intersection(
		FMath::Max(Requested.Min.X, BakedBounds.Min.X), FMath::Max(Requested.Min.Y, BakedBounds.Min.Y),
		FMath::Min(Requested.Max.X, BakedBounds.Max.X), FMath::Min(Requested.Max.Y, BakedBounds.Max.Y));
	const FIntRect Effective = Intersection.Width() > 0 && Intersection.Height() > 0
		? Intersection : FIntRect(0, 0, 0, 0);
	return {Effective, RequestedRadius, Intersection != Requested, false};
}

bool AcOriginalView::FTerrain::PrepareCoverage(const FIntPoint& CameraBlock, const FIntPoint& PlayerBlock,
	int32 RequestedRadius, FLandscapeCoverage& OutCoverage)
{
	if (!Open())
	{
		return false;
	}
	if (Developer)
	{
		const FIntRect& Bounds = Developer->GetBounds();
		if (TextureDetail != TerrainDetailPreference)
		{
			FallBackToInstalledTerrain(TEXT("cannot supply the requested texture detail"));
		}
		else if (Bounds.Width() > 0 && !Bounds.Contains(PlayerBlock))
		{
			FallBackToInstalledTerrain(TEXT("do not cover the player's landblock"));
		}
	}
	if (!Developer && !Generator)
	{
		return false;
	}
	// Generated tiles have no bake extent. The streamer's blocks determine coverage.
	const FIntRect TileBounds = Developer ? Developer->GetBounds() : FIntRect(0, 0, 255, 255);
	OutCoverage = SelectLandscapeCoverage(CameraBlock, PlayerBlock, RequestedRadius, TileBounds);
	return true;
}

bool AcOriginalView::FTerrain::Append(UAcWorldStreamer& World, const FIntPoint& CameraBlock,
	const FIntPoint& PlayerBlock, int32 RequestedRadius, const FVector& AbsoluteCamera,
	const FConvexVolume& VisibleFrustum, FFrame& OutFrame, FLandscapeCoverage& OutCoverage, uint32& OutTerrainDraws)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(AcOriginalViewTerrain);
	constexpr double BlockSize = AcUtil::AcLandblockMeters * AcUtil::AcToUe;
	++AppendCount;
	DrainGeneratedTiles();
	PendingCells = 0;
	if (!PrepareCoverage(CameraBlock, PlayerBlock, RequestedRadius, OutCoverage))
	{
		return false;
	}
	const FIntRect& Blocks = OutCoverage.Bounds;
	const bool bHasBakedExtent = !OutCoverage.bLegacyWindow;
	const int32 FirstDraw = OutFrame.Draws.Num();
	bool bAllTerrain = true;
	for (int32 X = Blocks.Max.X - 1; X >= Blocks.Min.X; --X)
	{
		for (int32 Y = Blocks.Max.Y - 1; Y >= Blocks.Min.Y; --Y)
		{
			const FIntPoint Offset = FIntPoint(X, Y) - PlayerBlock;
			const FVector Origin = FVector(X * BlockSize, -Y * BlockSize, 0.0) - AbsoluteCamera;
			const uint32 Block = static_cast<uint32>((X << 8) | Y);
			const bool bCull = bHasBakedExtent && FMath::Max(FMath::Abs(Offset.X), FMath::Abs(Offset.Y)) > 2;
			bAllTerrain &= AppendBlock(World, Block, Offset, Origin, bCull ? &VisibleFrustum : nullptr,
				bHasBakedExtent, OutFrame);
		}
	}
	if (bDeveloperTileMissing)
	{
		// The scene discards this incomplete frame. The next update draws with the installed source.
		FallBackToInstalledTerrain(TEXT("are missing a required surface code"));
		return false;
	}
	OutTerrainDraws = static_cast<uint32>(OutFrame.Draws.Num() - FirstDraw);
	EvictTiles();
	// A cell whose tile is still generating is skipped; it does not fail the frame.
	return bAllTerrain && (OutTerrainDraws > 0 || PendingCells > 0);
}

bool AcOriginalView::FTerrain::AppendBlock(UAcWorldStreamer& World, uint32 Block,
	const FIntPoint& LoadOffset, const FVector& RelativeOrigin, const FConvexVolume* VisibleFrustum,
	bool bAllowMissingBlock, FFrame& OutFrame)
{
	const int32 BlockX = static_cast<int32>((Block >> 8) & 0xffu);
	const int32 BlockY = static_cast<int32>(Block & 0xffu);
	const int32 Step = HasCoarseTiles() ? OriginalViewTerrainStep(LoadOffset) : 1;
	const int32 PositionStep = Step >= 4 ? Step : 1;
	TStaticArray<FVector3f, OriginalViewVerticesPerBlock> Positions(InPlace, FVector3f::ZeroVector);
	float MinimumHeight = TNumericLimits<float>::Max();
	float MaximumHeight = TNumericLimits<float>::Lowest();
	for (int32 X = 0; X <= OriginalViewCellsPerBlock; X += PositionStep)
	{
		for (int32 Y = 0; Y <= OriginalViewCellsPerBlock; Y += PositionStep)
		{
			float Height = 0.0f;
			uint8 Type = 0;
			if (!World.GetTerrainVertex(Block, X, Y, Height, Type))
			{
				return bAllowMissingBlock && X == 0 && Y == 0;
			}
			Positions[X * OriginalViewVerticesPerBlockSide + Y] =
				FVector3f(OriginalViewCellCentimeters * X, -OriginalViewCellCentimeters * Y, Height);
			MinimumHeight = FMath::Min(MinimumHeight, Height);
			MaximumHeight = FMath::Max(MaximumHeight, Height);
		}
	}
	if (VisibleFrustum)
	{
		constexpr double HalfBlock = OriginalViewCellsPerBlock * OriginalViewCellCentimeters * 0.5;
		const FVector Center(HalfBlock, -HalfBlock,
			(MinimumHeight + MaximumHeight) * 0.5 - OriginalViewLandLoweringCentimeters);
		const FVector HalfSize(HalfBlock, HalfBlock, (MaximumHeight - MinimumHeight) * 0.5);
		if (!VisibleFrustum->IntersectBox(RelativeOrigin + Center, HalfSize))
		{
			return true;
		}
	}
	const int32 CellCount = OriginalViewCellsPerBlock / Step;
	AdjustOriginalViewTerrainSeams(Positions, LoadOffset, Step);

	TStaticArray<FVector3f, OriginalViewVerticesPerBlock> Normals(InPlace, FVector3f::ZeroVector);
	TStaticArray<int32, OriginalViewCellsPerBlock * OriginalViewCellsPerBlock * 6> Indices(InPlace, 0);
	for (int32 X = 0; X < CellCount; ++X)
	{
		for (int32 Y = 0; Y < CellCount; ++Y)
		{
			const int32 SouthWest = (X * OriginalViewVerticesPerBlockSide + Y) * Step;
			const int32 SouthEast = SouthWest + OriginalViewVerticesPerBlockSide * Step;
			int32 Cell[6]{};
			AcTerrainMath::AcCellTriangles(AcTerrainMath::AcSplitDir(BlockX, BlockY, X, Y),
				SouthWest, SouthEast, SouthWest + Step, SouthEast + Step, Cell);
			const int32 Offset = (X * CellCount + Y) * 6;
			for (int32 Index = 0; Index < 6; ++Index)
			{
				Indices[Offset + Index] = Cell[Index];
			}
			for (int32 Triangle = 0; Triangle < 6; Triangle += 3)
			{
				const FVector3f& First = Positions[Cell[Triangle]];
				FVector3f Normal = FVector3f::CrossProduct(Positions[Cell[Triangle + 1]] - First,
					Positions[Cell[Triangle + 2]] - First).GetSafeNormal();
				if (Normal.Z < 0.0f)
				{
					Normal = -Normal;
				}
				Normals[Cell[Triangle]] += Normal;
				Normals[Cell[Triangle + 1]] += Normal;
				Normals[Cell[Triangle + 2]] += Normal;
			}
		}
	}
	for (int32 X = 0; X <= OriginalViewCellsPerBlock; X += Step)
	{
		for (int32 Y = 0; Y <= OriginalViewCellsPerBlock; Y += Step)
		{
			FVector3f& Normal = Normals[X * OriginalViewVerticesPerBlockSide + Y];
			Normal = Normal.GetSafeNormal(FMath::Square(0.0002f), FVector3f::UpVector);
		}
	}

	bool bAllSurfaces = true;
	const int32 FirstDraw = OutFrame.Draws.Num();
	const auto AppendDetail = [&]
	{
		if (Step != 1 || !OutFrame.LandscapeDetail.Texture)
		{
			return;
		}
		const int32 DrawEnd = OutFrame.Draws.Num();
		for (int32 Index = FirstDraw; Index < DrawEnd; ++Index)
		{
			FDraw Detail = OutFrame.Draws[Index];
			Detail.Texture = OutFrame.LandscapeDetail.Texture;
			const float Tiling = OutFrame.LandscapeDetail.Tiling;
			Detail.TextureScale = FVector2f(Tiling, Tiling);
			Detail.Blend = EBlend::LandscapeDetail;
			Detail.bTerrainWrap = true;
			OutFrame.Draws.Add(Detail);
		}
	};
	// Full-detail buildings can descend through the land (for example the Holtburg
	// statue entrance). Share Remastered's retained terrain instead of sealing the
	// passage with a complete quad. Coarse blocks do not instantiate those buildings.
	if (const TSharedPtr<const FAcTerrainGroundCoverage> Ground = Step == 1 ? World.FindTerrainGround(Block) : nullptr)
	{
		int32 PreviousCell = INDEX_NONE;
		int32 DrawIndex = INDEX_NONE;
		Ground->VisitTriangles([&](const FVector2D& A, const FVector2D& B, const FVector2D& C)
		{
			// ACTX clips each source split-triangle independently, so all three
			// corners belong to the centroid's cell and its planar height surface.
			const FVector2D Center = (A + B + C) / (3.0 * OriginalViewCellCentimeters);
			const int32 X = FMath::Clamp(FMath::FloorToInt(Center.X), 0, OriginalViewCellsPerBlock - 1);
			const int32 Y = FMath::Clamp(FMath::FloorToInt(Center.Y), 0, OriginalViewCellsPerBlock - 1);
			const int32 Cell = X * OriginalViewCellsPerBlock + Y;
			if (Cell != PreviousCell)
			{
				PreviousCell = Cell;
				DrawIndex = INDEX_NONE;
				const uint32 SurfaceCode = World.GetOriginalViewSurfaceCode(Block, X, Y, 1);
				bool bPending = false;
				UTexture2D* Texture = FindTile(SurfaceCode, bPending);
				if (bPending)
				{
					++PendingCells;
				}
				else if (!Texture || !Texture->GetResource())
				{
					bAllSurfaces = false;
				}
				else
				{
					DrawIndex = OutFrame.Draws.Num();
					FDraw& Draw = OutFrame.Draws.AddDefaulted_GetRef();
					Draw.Texture = &Texture->TextureReference;
					Draw.FirstVertex = static_cast<uint32>(OutFrame.Vertices.Num());
					Draw.bTerrain = true;
					const uint32 Roads = (SurfaceCode >> 20) & 0xffu;
					const uint32 TerrainTypes = SurfaceCode & 0xfffffu;
					Draw.bTerrainWrap = Roads == (Roads & 3u) * 0x55u &&
						(Roads != 0u || TerrainTypes == (TerrainTypes & 31u) * 0x8421u);
				}
			}
			if (DrawIndex == INDEX_NONE)
			{
				return;
			}
			++OutFrame.Draws[DrawIndex].TriangleCount;
			const int32 SouthWest = X * OriginalViewVerticesPerBlockSide + Y;
			const int32 SouthEast = SouthWest + OriginalViewVerticesPerBlockSide;
			for (const FVector2D& Point : {A, B, C})
			{
				const float U = static_cast<float>(Point.X / OriginalViewCellCentimeters - X);
				const float V = static_cast<float>(Point.Y / OriginalViewCellCentimeters - Y);
				const float Height = AcTerrainMath::AcTriangleInterpolate(AcTerrainMath::AcSplitDir(BlockX, BlockY, X, Y),
					U, V, Positions[SouthWest].Z, Positions[SouthEast].Z,
					Positions[SouthWest + 1].Z, Positions[SouthEast + 1].Z);
				FVertex& Vertex = OutFrame.Vertices.AddDefaulted_GetRef();
				Vertex.CameraRelativePosition = FVector3f(RelativeOrigin) +
					FVector3f(Point.X, -Point.Y, Height - OriginalViewLandLoweringCentimeters);
				Vertex.Normal = ((1 - U) * (1 - V) * Normals[SouthWest] + U * (1 - V) * Normals[SouthEast] +
					(1 - U) * V * Normals[SouthWest + 1] + U * V * Normals[SouthEast + 1]).GetSafeNormal();
				Vertex.TextureCoordinate = FVector2f(U, 1 - V);
			}
		});
		AppendDetail();
		return bAllSurfaces;
	}
	for (int32 X = 0; X < CellCount; ++X)
	{
		for (int32 Y = 0; Y < CellCount; ++Y)
		{
			const uint32 SurfaceCode = World.GetOriginalViewSurfaceCode(Block, X * Step, Y * Step, Step);
			bool bPending = false;
			UTexture2D* Texture = FindTile(SurfaceCode, bPending);
			if (bPending)
			{
				++PendingCells;
				continue;
			}
			if (!Texture || !Texture->GetResource())
			{
				bAllSurfaces = false;
				continue;
			}
			FDraw& Draw = OutFrame.Draws.AddDefaulted_GetRef();
			Draw.Texture = &Texture->TextureReference;
			Draw.FirstVertex = static_cast<uint32>(OutFrame.Vertices.Num());
			Draw.TriangleCount = 2;
			Draw.bTerrain = true;
			const uint32 Roads = (SurfaceCode >> 20) & 0xffu;
			const uint32 TerrainTypes = SurfaceCode & 0xfffffu;
			const bool bUniformRoads = Roads == (Roads & 3u) * 0x55u;
			const bool bUniformTerrain = TerrainTypes == (TerrainTypes & 31u) * 0x8421u;
			Draw.bTerrainWrap = bUniformRoads && (Roads != 0u || bUniformTerrain);
			const int32 Offset = (X * CellCount + Y) * 6;
			for (int32 Corner = 0; Corner < 6; ++Corner)
			{
				const int32 Index = Indices[Offset + Corner];
				FVertex& Vertex = OutFrame.Vertices.AddDefaulted_GetRef();
				Vertex.CameraRelativePosition = FVector3f(RelativeOrigin) + Positions[Index];
				// Retail lowers the submitted land vertices after computing their lighting.
				Vertex.CameraRelativePosition.Z -= OriginalViewLandLoweringCentimeters;
				Vertex.Normal = Normals[Index];
				Vertex.TextureCoordinate = FVector2f(Index / OriginalViewVerticesPerBlockSide / Step - X,
					1 - (Index % OriginalViewVerticesPerBlockSide / Step - Y));
			}
		}
	}
	AppendDetail();
	return bAllSurfaces;
}
