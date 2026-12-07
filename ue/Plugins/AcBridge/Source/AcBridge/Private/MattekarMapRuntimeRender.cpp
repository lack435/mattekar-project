#include "MattekarMapRuntime.h"
#include "MattekarMapRuntimeShared.h"

#include "AcMapAtlas.h"
#include "Misc/ScopeLock.h"

bool FMattekarMapPack::DecodeControl(uint16 Word, TArray<uint8>& OutRaw,
	FString& OutError, const TAtomic<bool>* CancelRequested) const
{
	if (MattekarMapRuntimePrivate::IsMapCancelled(CancelRequested))
	{
		OutError = TEXT("map tile cancelled");
		return false;
	}
	const FControlEntry* Entry = ControlEntries.Find(Word);
	if (Entry == nullptr)
	{
		OutError = TEXT("control record is absent");
		return false;
	}
	OutRaw.SetNumUninitialized(MattekarMapRuntimePrivate::ControlBytes);
	if (Entry->Kind == 0)
	{
		const int32 Plane = MattekarMapRuntimePrivate::TilePixels * MattekarMapRuntimePrivate::TilePixels * 2;
		for (int32 Offset = 0; Offset < Plane; Offset += 2)
		{
			OutRaw[Offset] = Entry->Uniform[0];
			OutRaw[Offset + 1] = Entry->Uniform[1];
			OutRaw[Plane + Offset] = Entry->Uniform[2];
			OutRaw[Plane + Offset + 1] = Entry->Uniform[3];
		}
		return true;
	}
	TArray<uint8> Compressed;
	Compressed.SetNumUninitialized(Entry->CompressedBytes);
	{
		FScopeLock Lock(&FileMutex);
		if (!File || !MattekarMapRuntimePrivate::ReadAt(*File, Entry->AbsoluteOffset, Compressed.GetData(), Compressed.Num()))
		{
			OutError = FString::Printf(TEXT("ACTC read failed for 0x%04X"), Word);
			return false;
		}
	}
	if (!MattekarMapRuntimePrivate::InflateExact(Compressed.GetData(), Compressed.Num(), OutRaw.GetData(), OutRaw.Num()))
	{
		OutError = FString::Printf(TEXT("ACTC inflate failed for 0x%04X"), Word);
		return false;
	}
	return true;
}

bool FMattekarMapPack::TrySampleWorldHeight(double WorldX, double WorldY, double& OutHeight) const
{
	if (!FMath::IsFinite(WorldX) || !FMath::IsFinite(WorldY) ||
		WorldX < 0.0 || WorldX > 255.0 || WorldY < 0.0 || WorldY > 255.0)
	{
		return false;
	}
	const int32 BlockX = FMath::Min(FMath::FloorToInt(WorldX), 254);
	const int32 BlockY = FMath::Min(FMath::FloorToInt(WorldY), 254);
	const FWorldRecord* World = WorldRecords.Find(static_cast<uint16>((BlockX << 8) | BlockY));
	if (World == nullptr)
	{
		return false;
	}
	const double GridX = FMath::Clamp((WorldX - BlockX) * 8.0, 0.0, 8.0);
	const double GridY = FMath::Clamp((WorldY - BlockY) * 8.0, 0.0, 8.0);
	const int32 X0 = FMath::FloorToInt(GridX);
	const int32 Y0 = FMath::FloorToInt(GridY);
	const int32 X1 = FMath::Min(X0 + 1, 8);
	const int32 Y1 = FMath::Min(Y0 + 1, 8);
	const double Tx = GridX - X0;
	const double Ty = GridY - Y0;
	const double H00 = HeightTable[World->Heights[X0 * 9 + Y0]];
	const double H10 = HeightTable[World->Heights[X1 * 9 + Y0]];
	const double H01 = HeightTable[World->Heights[X0 * 9 + Y1]];
	const double H11 = HeightTable[World->Heights[X1 * 9 + Y1]];
	OutHeight = FMath::Lerp(FMath::Lerp(H00, H10, Tx), FMath::Lerp(H01, H11, Tx), Ty);
	return FMath::IsFinite(OutHeight);
}

FColor FMattekarMapPack::SampleCoarse(double WorldX, double WorldY) const
{
	const int32 BlockX = FMath::FloorToInt(WorldX);
	const int32 BlockY = FMath::FloorToInt(WorldY);
	if (BlockX < 0 || BlockX > 254 || BlockY < 0 || BlockY > 254)
	{
		return MattekarMapRuntimePrivate::Palette[20];
	}
	const FWorldRecord* Record = WorldRecords.Find(static_cast<uint16>((BlockX << 8) | BlockY));
	if (Record == nullptr)
	{
		return MattekarMapRuntimePrivate::Palette[20];
	}
	const double LocalX = WorldX - BlockX;
	const double LocalY = WorldY - BlockY;
	const int32 X = FMath::Clamp(FMath::RoundToInt(LocalX * 8.0), 0, 8);
	const int32 Y = FMath::Clamp(FMath::RoundToInt(LocalY * 8.0), 0, 8);
	FColor Color = CoarsePalette[MattekarMapRuntimePrivate::TerrainType(Record->Terrain[X * 9 + Y])];
	const int32 X0 = FMath::Clamp(X - 1, 0, 8);
	const int32 X1 = FMath::Clamp(X + 1, 0, 8);
	const int32 Y0 = FMath::Clamp(Y - 1, 0, 8);
	const int32 Y1 = FMath::Clamp(Y + 1, 0, 8);
	const double Hx = static_cast<double>(HeightTable[Record->Heights[X1 * 9 + Y]]) -
		static_cast<double>(HeightTable[Record->Heights[X0 * 9 + Y]]);
	const double Hy = static_cast<double>(HeightTable[Record->Heights[X * 9 + Y1]]) -
		static_cast<double>(HeightTable[Record->Heights[X * 9 + Y0]]);
	return MattekarMapRuntimePrivate::Shade(Color, static_cast<float>(FMath::Clamp(
		0.94 + (Hy - Hx) * 0.0025, 0.70, 1.12)));
}

FColor FMattekarMapPack::SampleCoarseArea(double MinWorldX, double MinWorldY,
	double MaxWorldX, double MaxWorldY) const
{
	if (MaxWorldX - MinWorldX <= 1.0 && MaxWorldY - MinWorldY <= 1.0)
	{
		return SampleCoarse((MinWorldX + MaxWorldX) * 0.5,
			(MinWorldY + MaxWorldY) * 0.5);
	}
	const int32 FirstX = FMath::FloorToInt(MinWorldX);
	const int32 FirstY = FMath::FloorToInt(MinWorldY);
	const int32 LastX = FMath::CeilToInt(MaxWorldX) - 1;
	const int32 LastY = FMath::CeilToInt(MaxWorldY) - 1;
	double Red = 0.0;
	double Green = 0.0;
	double Blue = 0.0;
	double Weight = 0.0;
	for (int32 BlockX = FirstX; BlockX <= LastX; ++BlockX)
	{
		const double WeightX = FMath::Max(0.0,
			FMath::Min(MaxWorldX, BlockX + 1.0) - FMath::Max(MinWorldX, static_cast<double>(BlockX)));
		for (int32 BlockY = FirstY; BlockY <= LastY; ++BlockY)
		{
			const double WeightY = FMath::Max(0.0,
				FMath::Min(MaxWorldY, BlockY + 1.0) - FMath::Max(MinWorldY, static_cast<double>(BlockY)));
			const double SampleWeight = WeightX * WeightY;
			const FColor Sample = SampleCoarse(BlockX + 0.5, BlockY + 0.5);
			Red += Sample.R * SampleWeight;
			Green += Sample.G * SampleWeight;
			Blue += Sample.B * SampleWeight;
			Weight += SampleWeight;
		}
	}
	if (Weight <= 0.0)
	{
		return MattekarMapRuntimePrivate::Palette[20];
	}
	return FColor(
		static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Red / Weight), 0, 255)),
		static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Green / Weight), 0, 255)),
		static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Blue / Weight), 0, 255)), 255);
}

bool FMattekarMapPack::RenderTile(const FMattekarMapTileKey& Key,
	TArray<FColor>& OutPixels, FString& OutError,
	const TAtomic<bool>* CancelRequested) const
{
	OutError.Reset();
	if (MattekarMapRuntimePrivate::IsMapCancelled(CancelRequested))
	{
		OutError = TEXT("map tile cancelled");
		return false;
	}
	if (Key.Level < 0 || Key.Level > 8)
	{
		OutError = TEXT("tile level is outside 0..8");
		return false;
	}
	const int32 Span = 1 << Key.Level;
	const int32 Count = 256 / Span;
	if (Key.X < 0 || Key.X >= Count || Key.Y < 0 || Key.Y >= Count)
	{
		OutError = TEXT("tile coordinate is outside the padded world");
		return false;
	}
	OutPixels.SetNumUninitialized(MattekarMapRuntimePrivate::TilePixels * MattekarMapRuntimePrivate::TilePixels);
	if (Key.Level == 0)
	{
		const uint16 Word = static_cast<uint16>((Key.X << 8) | Key.Y);
		if (!WorldRecords.Contains(Word))
		{
			OutPixels.Init(MattekarMapRuntimePrivate::Palette[20], MattekarMapRuntimePrivate::TilePixels * MattekarMapRuntimePrivate::TilePixels);
			return true;
		}
		TArray<FColor> Detail;
		FControlCache Cache;
		if (!RenderDetailedLandblock(Word, Cache, Detail, OutError, CancelRequested))
		{
			return false;
		}
		for (int32 Py = 0; Py < MattekarMapRuntimePrivate::TilePixels; ++Py)
		{
			FMemory::Memcpy(&OutPixels[Py * MattekarMapRuntimePrivate::TilePixels],
				&Detail[(MattekarMapRuntimePrivate::TilePixels - 1 - Py) * MattekarMapRuntimePrivate::TilePixels],
				sizeof(FColor) * MattekarMapRuntimePrivate::TilePixels);
		}
		return DrawPlacements(Word, OutPixels, OutError, CancelRequested);
	}
	if (Key.Level <= 4)
	{
		// Keep the authored control-map colors, roads, and water through the
		// medium zooms. The 9x9 landblock terrain grid is only suitable for the
		// distant overview and visibly changes both resolution and content. The
		// control maps are decoded column by column (three columns kept), so level 4
		// holds a few MiB per task, not 16 MiB.
		OutPixels.Init(MattekarMapRuntimePrivate::Palette[20], MattekarMapRuntimePrivate::TilePixels * MattekarMapRuntimePrivate::TilePixels);
		const int32 OutputPixelsPerBlock = MattekarMapRuntimePrivate::TilePixels / Span;
		// The terrain cells' staircase shows at every one of these zooms, so they draw from the smoothed landblock, as
		// level 0 does; the cache keeps the decoded neighbours of the column being drawn (a few MiB at level 4).
		FControlCache Cache;
		const int32 SampleGrid = Key.Level <= 3 ? Span : 4;
		for (int32 BlockX = 0; BlockX < Span; ++BlockX)
		{
			Cache.Trim(Key.X * Span + BlockX - 1);
			for (int32 BlockY = 0; BlockY < Span; ++BlockY)
			{
				if (MattekarMapRuntimePrivate::IsMapCancelled(CancelRequested))
				{
					OutError = TEXT("map tile cancelled");
					return false;
				}
				const int32 WorldX = Key.X * Span + BlockX;
				const int32 WorldY = Key.Y * Span + BlockY;
				const uint16 Word = static_cast<uint16>((WorldX << 8) | WorldY);
				if (WorldX > 254 || WorldY > 254 || !WorldRecords.Contains(Word))
				{
					continue;
				}
				TArray<FColor> Detail;
				// Level 4 reads 4 x 4 samples of each 16-pixel square, from their middles: only those are shaded.
				if (!RenderDetailedLandblock(Word, Cache, Detail, OutError, CancelRequested,
					SampleGrid == Span ? 1 : Span / SampleGrid))
				{
					return false;
				}
				for (int32 OutputY = 0; OutputY < OutputPixelsPerBlock; ++OutputY)
				{
					if (MattekarMapRuntimePrivate::IsMapCancelled(CancelRequested))
					{
						OutError = TEXT("map tile cancelled");
						return false;
					}
					const int32 Py = MattekarMapRuntimePrivate::TilePixels - 1 -
						(BlockY * OutputPixelsPerBlock + OutputY);
					for (int32 OutputX = 0; OutputX < OutputPixelsPerBlock; ++OutputX)
					{
						uint64 Red = 0;
						uint64 Green = 0;
						uint64 Blue = 0;
						for (int32 SampleX = 0; SampleX < SampleGrid; ++SampleX)
						{
							const int32 OffsetX = SampleGrid == Span ? SampleX :
								((SampleX * 2 + 1) * Span) / (SampleGrid * 2);
							const int32 LocalX = OutputX * Span + OffsetX;
							for (int32 SampleY = 0; SampleY < SampleGrid; ++SampleY)
							{
								const int32 OffsetY = SampleGrid == Span ? SampleY :
									((SampleY * 2 + 1) * Span) / (SampleGrid * 2);
								const int32 LocalY = OutputY * Span + OffsetY;
								const FColor Sample = Detail[LocalY * MattekarMapRuntimePrivate::TilePixels + LocalX];
								Red += Sample.R;
								Green += Sample.G;
								Blue += Sample.B;
							}
						}
						const uint64 SampleCount = static_cast<uint64>(SampleGrid * SampleGrid);
						const int32 Px = BlockX * OutputPixelsPerBlock + OutputX;
						OutPixels[Py * MattekarMapRuntimePrivate::TilePixels + Px] = FColor(
							static_cast<uint8>((Red + SampleCount / 2) / SampleCount),
							static_cast<uint8>((Green + SampleCount / 2) / SampleCount),
							static_cast<uint8>((Blue + SampleCount / 2) / SampleCount), 255);
					}
				}
			}
		}
		return true;
	}
	const double OriginX = static_cast<double>(Key.X * Span);
	const double OriginY = static_cast<double>(Key.Y * Span);
	for (int32 Py = 0; Py < MattekarMapRuntimePrivate::TilePixels; ++Py)
	{
		if (MattekarMapRuntimePrivate::IsMapCancelled(CancelRequested))
		{
			OutError = TEXT("map tile cancelled");
			return false;
		}
		const double MinWorldY = OriginY +
			(MattekarMapRuntimePrivate::TilePixels - 1 - Py) * static_cast<double>(Span) / MattekarMapRuntimePrivate::TilePixels;
		const double MaxWorldY = OriginY +
			(MattekarMapRuntimePrivate::TilePixels - Py) * static_cast<double>(Span) / MattekarMapRuntimePrivate::TilePixels;
		for (int32 Px = 0; Px < MattekarMapRuntimePrivate::TilePixels; ++Px)
		{
			const double MinWorldX = OriginX +
				Px * static_cast<double>(Span) / MattekarMapRuntimePrivate::TilePixels;
			const double MaxWorldX = OriginX +
				(Px + 1) * static_cast<double>(Span) / MattekarMapRuntimePrivate::TilePixels;
			OutPixels[Py * MattekarMapRuntimePrivate::TilePixels + Px] = SampleCoarseArea(
				MinWorldX, MinWorldY, MaxWorldX, MaxWorldY);
		}
	}
	// The far zooms' coastline (#4917 atlas look), a land pixel beside water inked. The mask carries a pixel beyond each
	// side, so a coast along a tile's edge is drawn the same from both tiles.
	constexpr int32 Tile = MattekarMapRuntimePrivate::TilePixels;
	constexpr int32 Side = Tile + 2;
	const double PixelWorld = static_cast<double>(Span) / Tile;
	TArray<bool> Water;
	Water.SetNumUninitialized(Side * Side);
	for (int32 MaskY = 0; MaskY < Side; ++MaskY)
	{
		for (int32 MaskX = 0; MaskX < Side; ++MaskX)
		{
			Water[MaskY * Side + MaskX] = IsCoarseWater(OriginX + (MaskX - 0.5) * PixelWorld,
				OriginY + (Tile - MaskY + 0.5) * PixelWorld);
		}
	}
	for (int32 Py = 0; Py < Tile; ++Py)
	{
		for (int32 Px = 0; Px < Tile; ++Px)
		{
			const int32 At = (Py + 1) * Side + Px + 1;
			if (!Water[At] && (Water[At - 1] || Water[At + 1] || Water[At - Side] || Water[At + Side]))
			{
				FColor& Pixel = OutPixels[Py * Tile + Px];
				Pixel = MattekarMapRuntimePrivate::BlendColor(Pixel, AcMapAtlas::CoastInk(), 200);
			}
		}
	}
	return true;
}

bool FMattekarMapPack::IsCoarseWater(double WorldX, double WorldY) const
{
	const int32 BlockX = FMath::FloorToInt(WorldX);
	const int32 BlockY = FMath::FloorToInt(WorldY);
	const FWorldRecord* Record = BlockX < 0 || BlockX > 254 || BlockY < 0 || BlockY > 254 ? nullptr :
		WorldRecords.Find(static_cast<uint16>((BlockX << 8) | BlockY));
	if (!Record)
	{
		return true; // beyond the world is the deep sea
	}
	const int32 X = FMath::Clamp(FMath::RoundToInt((WorldX - BlockX) * 8.0), 0, 8);
	const int32 Y = FMath::Clamp(FMath::RoundToInt((WorldY - BlockY) * 8.0), 0, 8);
	const int32 Type = MattekarMapRuntimePrivate::TerrainType(Record->Terrain[X * 9 + Y]);
	return (Type >= 16 && Type <= 20) || Type == 22;
}
