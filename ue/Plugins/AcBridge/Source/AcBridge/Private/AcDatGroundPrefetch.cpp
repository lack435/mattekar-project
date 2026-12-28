#include "AcDatGroundPrefetch.h"

#include "AcOriginalViewTerrain.h"
#include "HAL/CriticalSection.h"
#include "Math/Color.h"
#include "Misc/ScopeLock.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

/** Opened by the first worker that needs it: reading the portal DAT's tile list takes the game thread too long. */
struct FAcDatGroundPrefetch::FTiles
{
	explicit FTiles(const AcOriginalView::FDatSource& InSource) : Source(InSource) {}

	bool Compose(uint32 Code, AcOriginalView::FTerrainTileLevels& OutTile)
	{
		{
			FScopeLock Lock(&OpenLock);
			if (!bOpened)
			{
				bOpened = true;
				Generator.Open(Source);
			}
		}
		return Generator.Compose(Code, 2, OutTile);
	}

private:
	AcOriginalView::FDatSource Source;
	FCriticalSection OpenLock;
	bool bOpened = false;
	AcOriginalView::FTerrainTileGenerator Generator;
};

FAcDatGroundPrefetch::FAcDatGroundPrefetch(const AcOriginalView::FDatSource& Source)
	: Tiles(MakeShared<FTiles>(Source))
{
}

void FAcDatGroundPrefetch::Request(uint32 LandblockWord, const FCodes& Codes)
{
	const FPicture* const Known = Pictures.Find(LandblockWord);
	if (Known && Known->Codes == Codes)
	{
		return;
	}
	FPicture& Picture = Pictures.Add(LandblockWord);
	Picture.Codes = Codes;
	Picture.Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Tiles = Tiles, Codes]() { return Prepare(*Tiles, Codes); },
		UE::Tasks::ETaskPriority::BackgroundNormal);
}

FAcRuntimeTextureUpload FAcDatGroundPrefetch::Take(uint32 LandblockWord, const FCodes& Codes)
{
	FPicture Picture;
	if (Pictures.RemoveAndCopyValue(LandblockWord, Picture) && Picture.Codes == Codes)
	{
		return MoveTemp(Picture.Task.GetResult());
	}
	return Prepare(*Tiles, Codes);
}

bool FAcDatGroundPrefetch::IsReady(uint32 LandblockWord) const
{
	const FPicture* const Picture = Pictures.Find(LandblockWord);
	return Picture && Picture->Task.IsCompleted();
}

void FAcDatGroundPrefetch::Prune(TFunctionRef<bool(uint32 LandblockWord)> Keep)
{
	for (auto It = Pictures.CreateIterator(); It; ++It)
	{
		if (!Keep(It.Key()))
		{
			It.RemoveCurrent();
		}
	}
}

FAcRuntimeTextureUpload FAcDatGroundPrefetch::Prepare(FTiles& Tiles, const FCodes& Codes)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(AcDatGroundPicture);
	FAcRuntimeTextureData Data;
	FAcRuntimeTextureUpload Upload;
	FString Error;
	if (Paint(Codes, [&Tiles](uint32 Code, AcOriginalView::FTerrainTileLevels& OutTile) { return Tiles.Compose(Code, OutTile); }, Data))
	{
		FAcRuntimeTexture::PrepareUpload(Data, /*bUserInterface*/ false, Upload, Error);
	}
	return Upload;
}

bool FAcDatGroundPrefetch::Paint(const FCodes& Codes, FComposeTile ComposeTile, FAcRuntimeTextureData& Out)
{
	constexpr int32 TileSize = 64;
	constexpr int32 AtlasSize = Cells * TileSize;
	Out = FAcRuntimeTextureData();
	Out.Width = AtlasSize;
	Out.Height = AtlasSize;
	Out.bSrgb = true;
	Out.bClampAddress = true;
	FAcRuntimeTextureMipData& Mip = Out.Mips.AddDefaulted_GetRef();
	Mip.Width = AtlasSize;
	Mip.Height = AtlasSize;
	Mip.Bytes.SetNumUninitialized(AtlasSize * AtlasSize * static_cast<int32>(sizeof(FColor)));
	FColor* const Pixels = reinterpret_cast<FColor*>(Mip.Bytes.GetData());
	for (int32 Pixel = 0; Pixel < AtlasSize * AtlasSize; ++Pixel)
	{
		Pixels[Pixel] = PlainGround;
	}
	bool bHasTile = false;
	TMap<uint32, AcOriginalView::FTerrainTileLevels> Composed;
	for (int32 X = 0; X < Cells; ++X)
	{
		for (int32 Y = 0; Y < Cells; ++Y)
		{
			const uint32 Code = Codes[X * Cells + Y];
			AcOriginalView::FTerrainTileLevels* Tile = Composed.Find(Code);
			if (!Tile)
			{
				Tile = &Composed.Add(Code);
				ComposeTile(Code, *Tile);
			}
			if (Tile->Size <= 0 || Tile->Bytes.Num() < Tile->Size * Tile->Size * static_cast<int32>(sizeof(FColor)))
			{
				continue;
			}
			bHasTile = true;
			const FColor* const Source = reinterpret_cast<const FColor*>(Tile->Bytes.GetData());
			// Terrain UVs run south to north; the runtime material flips V for the atlas.
			for (int32 Row = 0; Row < TileSize; ++Row)
			{
				const int32 Dest = ((Cells - 1 - Y) * TileSize + Row) * AtlasSize + X * TileSize;
				const int32 SourceRow = Row * Tile->Size / TileSize * Tile->Size;
				for (int32 Column = 0; Column < TileSize; ++Column)
				{
					Pixels[Dest + Column] = Source[SourceRow + Column * Tile->Size / TileSize];
				}
			}
		}
	}
	return bHasTile;
}
