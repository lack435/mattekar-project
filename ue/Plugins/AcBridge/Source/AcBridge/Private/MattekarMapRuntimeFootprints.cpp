#include "MattekarMapRuntime.h"
#include "MattekarMapRuntimeShared.h"

#include "Misc/ScopeLock.h"

// ACMP v2's building footprints (ADR 0026, docs/map/pack-format.md "ACMF v1"): each building model's convex plan outline,
// and the close zoom's buildings drawn as those shapes, turned and scaled as each is placed. A building whose model has
// no outline is drawn as the small square v1 drew.

static constexpr uint32 GMaxFootprintModels = 65535;
static constexpr int32 GMinFootprintVertices = 3;
static constexpr int32 GMaxFootprintVertices = 32;
/** A footprint's units: 1/16 m. */
static constexpr float GFootprintUnitsPerMetre = 16.0f;
static constexpr double GLandblockMetres = 192.0;
/** A placement drawn is within this of its landblock (a little past its 192 m), else it is skipped as bad data. */
static constexpr float GMaxPlacementOffsetMetres = 1024.0f;
/** Placements read per chunk while drawing (a landblock's count is not otherwise bounded). */
static constexpr uint32 GPlacementsPerChunk = 4096;

bool FMattekarMapPack::DecodeFootprintComponent(
	const TUniquePtr<IFileHandle>& PackFile, uint64 ComponentOffset, uint64 ComponentBytes,
	uint32& OutModelCount, FString& OutIdentityDigest, FString& OutError, const TAtomic<bool>* CancelRequested)
{
	using namespace MattekarMapRuntimePrivate;
	uint8 Header[12];
	if (ComponentBytes < 12 || !ReadAt(*PackFile, ComponentOffset, Header, 12))
	{
		OutError = TEXT("ACMF header read failed");
		return false;
	}
	const uint32 ModelCount = ReadValue<uint32>(Header + 8);
	if (ModelCount > GMaxFootprintModels || ComponentBytes > 12ull + ModelCount * (6ull + GMaxFootprintVertices * 4ull))
	{
		OutError = TEXT("ACMF model count or size is invalid");
		return false;
	}
	TArray<uint8> Payload;
	Payload.SetNumUninitialized(static_cast<int32>(ComponentBytes - 12));
	if (Payload.Num() > 0 && !ReadAt(*PackFile, ComponentOffset + 12, Payload.GetData(), Payload.Num()))
	{
		OutError = TEXT("ACMF payload read failed");
		return false;
	}
	FMapSha256 Hasher;
	static constexpr ANSICHAR IdentityPrefix[] = "ACMF-NORMALIZED-RECORDS-V1";
	Hasher.Update(reinterpret_cast<const uint8*>(IdentityPrefix), sizeof(IdentityPrefix));
	int64 Cursor = 0;
	uint32 PreviousModel = 0;
	for (uint32 Index = 0; Index < ModelCount; ++Index)
	{
		if (IsMapCancelled(CancelRequested))
		{
			OutError = TEXT("map load cancelled");
			return false;
		}
		if (Cursor + 6 > Payload.Num())
		{
			OutError = TEXT("ACMF record is truncated");
			return false;
		}
		const uint32 Model = ReadValue<uint32>(Payload.GetData() + Cursor);
		const uint16 VertexCount = ReadValue<uint16>(Payload.GetData() + Cursor + 4);
		const int64 RecordPayload = 2 + static_cast<int64>(VertexCount) * 4;
		if ((Index > 0 && Model <= PreviousModel) || ((Model >> 24) != 0x01 && (Model >> 24) != 0x02) ||
			VertexCount < GMinFootprintVertices || VertexCount > GMaxFootprintVertices ||
			Cursor + 4 + RecordPayload > Payload.Num())
		{
			OutError = TEXT("ACMF record is invalid");
			return false;
		}
		HashLittle32(Hasher, Model);
		HashLittle32(Hasher, static_cast<uint32>(RecordPayload));
		Hasher.Update(Payload.GetData() + Cursor + 4, static_cast<int32>(RecordPayload));
		TArray<FVector2f>& Outline = Footprints.Add(Model);
		Outline.Reserve(VertexCount);
		for (int32 Vertex = 0; Vertex < VertexCount; ++Vertex)
		{
			const uint8* At = Payload.GetData() + Cursor + 6 + Vertex * 4;
			Outline.Emplace(ReadValue<int16>(At) / GFootprintUnitsPerMetre, ReadValue<int16>(At + 2) / GFootprintUnitsPerMetre);
		}
		Cursor += 4 + RecordPayload;
		PreviousModel = Model;
	}
	if (Cursor != Payload.Num())
	{
		OutError = TEXT("ACMF component has trailing bytes");
		return false;
	}
	OutModelCount = ModelCount;
	OutIdentityDigest = FinishHex(Hasher);
	return true;
}

/** Fills a convex polygon (tile pixels) with an outline of one pixel: inside every edge, and outline where a neighbour is not. */
static void FillMapFootprint(TConstArrayView<FVector2f> Polygon, TArray<FColor>& Pixels)
{
	using namespace MattekarMapRuntimePrivate;
	const FBox2f Bounds(Polygon.GetData(), Polygon.Num());
	const int32 MinX = FMath::Max(0, FMath::FloorToInt(Bounds.Min.X) - 1);
	const int32 MaxX = FMath::Min(TilePixels - 1, FMath::CeilToInt(Bounds.Max.X) + 1);
	const int32 MinY = FMath::Max(0, FMath::FloorToInt(Bounds.Min.Y) - 1);
	const int32 MaxY = FMath::Min(TilePixels - 1, FMath::CeilToInt(Bounds.Max.Y) + 1);
	if (MinX > MaxX || MinY > MaxY)
	{
		return;
	}
	// The winding flips with the map's north-up row order, so inside is the same side of every edge, either side.
	float Area = 0.0f;
	for (int32 Index = 0; Index < Polygon.Num(); ++Index)
	{
		const FVector2f& A = Polygon[Index];
		const FVector2f& B = Polygon[(Index + 1) % Polygon.Num()];
		Area += A.X * B.Y - B.X * A.Y;
	}
	const float Sign = Area >= 0.0f ? 1.0f : -1.0f;
	const auto Inside = [&Polygon, Sign](float X, float Y)
	{
		for (int32 Index = 0; Index < Polygon.Num(); ++Index)
		{
			const FVector2f& A = Polygon[Index];
			const FVector2f& B = Polygon[(Index + 1) % Polygon.Num()];
			if (Sign * ((B.X - A.X) * (Y - A.Y) - (B.Y - A.Y) * (X - A.X)) < 0.0f)
			{
				return false;
			}
		}
		return true;
	};
	for (int32 Py = MinY; Py <= MaxY; ++Py)
	{
		for (int32 Px = MinX; Px <= MaxX; ++Px)
		{
			const float X = Px + 0.5f;
			const float Y = Py + 0.5f;
			if (!Inside(X, Y))
			{
				continue;
			}
			const bool bEdge = !Inside(X - 1.0f, Y) || !Inside(X + 1.0f, Y) || !Inside(X, Y - 1.0f) || !Inside(X, Y + 1.0f);
			Pixels[Py * TilePixels + Px] = bEdge ? BuildingOutline : BuildingFill;
		}
	}
}

bool FMattekarMapPack::DrawPlacements(uint16 Word, TArray<FColor>& Pixels,
	FString& OutError, const TAtomic<bool>* CancelRequested) const
{
	using namespace MattekarMapRuntimePrivate;
	FScopeLock Lock(&FileMutex);
	if (!File)
	{
		OutError = TEXT("map pack generation handle is unavailable");
		return false;
	}
	// The neighbours' buildings too: one standing on the landblock's edge is drawn whole on both tiles.
	const int32 BlockX = Word >> 8;
	const int32 BlockY = Word & 0xff;
	TArray<uint8> Records;
	TArray<FVector2f> Polygon;
	for (int32 DeltaX = -1; DeltaX <= 1; ++DeltaX)
	{
		for (int32 DeltaY = -1; DeltaY <= 1; ++DeltaY)
		{
			const int32 SourceX = BlockX + DeltaX;
			const int32 SourceY = BlockY + DeltaY;
			if (SourceX < 0 || SourceX > 254 || SourceY < 0 || SourceY > 254)
			{
				continue;
			}
			const uint16 Source = static_cast<uint16>((SourceX << 8) | SourceY);
			const FPlacementEntry* Entry = PlacementEntries.Find(Source);
			if (!Entry || Entry->Count == 0)
			{
				continue;
			}
			for (uint32 First = 0; First < Entry->Count; First += GPlacementsPerChunk)
			{
				if (IsMapCancelled(CancelRequested))
				{
					OutError = TEXT("map tile cancelled");
					return false;
				}
				const uint32 ChunkCount = FMath::Min(GPlacementsPerChunk, Entry->Count - First);
				Records.SetNumUninitialized(static_cast<int32>(ChunkCount * 40u));
				if (!ReadAt(*File, Entry->AbsoluteOffset + static_cast<uint64>(First) * 40ull, Records.GetData(), Records.Num()))
				{
					OutError = FString::Printf(TEXT("ACPL read failed for 0x%04X"), Source);
					return false;
				}
				for (uint32 Index = 0; Index < ChunkCount; ++Index)
				{
					const uint8* Record = Records.GetData() + Index * 40u;
					const uint32 PlacementId = ReadValue<uint32>(Record);
					const uint32 Model = ReadValue<uint32>(Record + 4);
					const float X = ReadValue<float>(Record + 8) + DeltaX * static_cast<float>(GLandblockMetres);
					const float Y = ReadValue<float>(Record + 12) + DeltaY * static_cast<float>(GLandblockMetres);
					FQuat4f Rotation(ReadValue<float>(Record + 24), ReadValue<float>(Record + 28),
						ReadValue<float>(Record + 32), ReadValue<float>(Record + 20));
					const float Scale = ReadValue<float>(Record + 36);
					if ((PlacementId >> 30) != 0)
					{
						continue; // not a building
					}
					// The pack validates finite values only: a placement far off its landblock, or a rotation that is not one,
					// is bad data and is not drawn (it could not be on this tile, and would overflow the pixel arithmetic).
					const float RotationSize = Rotation.Size();
					if (FMath::Abs(ReadValue<float>(Record + 8)) > GMaxPlacementOffsetMetres ||
						FMath::Abs(ReadValue<float>(Record + 12)) > GMaxPlacementOffsetMetres || !(RotationSize > 0.9f && RotationSize < 1.1f))
					{
						continue;
					}
					Rotation /= RotationSize;
					const float PixelsPerMetre = TilePixels / static_cast<float>(GLandblockMetres);
					if (const TArray<FVector2f>* Outline = Footprints.Find(Model))
					{
						// Model-local outline, turned and scaled as placed, into the tile's pixels (rows north-up).
						Polygon.Reset();
						for (const FVector2f& Point : *Outline)
						{
							const FVector3f Turned = Rotation.RotateVector(FVector3f(Point.X * Scale, Point.Y * Scale, 0.0f));
							Polygon.Emplace((X + Turned.X) * PixelsPerMetre, TilePixels - (Y + Turned.Y) * PixelsPerMetre);
						}
						FillMapFootprint(Polygon, Pixels);
						continue;
					}
					if (DeltaX != 0 || DeltaY != 0)
					{
						continue; // a square never reaches across the edge (v1's look)
					}
					const double SafeX = FMath::Clamp(static_cast<double>(X), 0.0, GLandblockMetres);
					const double SafeY = FMath::Clamp(static_cast<double>(Y), 0.0, GLandblockMetres);
					const int32 CenterX = FMath::Clamp(FMath::FloorToInt(SafeX / GLandblockMetres * TilePixels), 0, TilePixels - 1);
					const int32 CenterY = FMath::Clamp(TilePixels - 1 - FMath::FloorToInt(SafeY / GLandblockMetres * TilePixels), 0,
						TilePixels - 1);
					const int32 Radius = FMath::Clamp(FMath::RoundToInt(2.0f * Scale), 1, 5);
					for (int32 Py = CenterY - Radius; Py <= CenterY + Radius; ++Py)
					{
						for (int32 Px = CenterX - Radius; Px <= CenterX + Radius; ++Px)
						{
							if (Px < 0 || Px >= TilePixels || Py < 0 || Py >= TilePixels)
							{
								continue;
							}
							const bool bEdge = Px == CenterX - Radius || Px == CenterX + Radius || Py == CenterY - Radius ||
								Py == CenterY + Radius;
							Pixels[Py * TilePixels + Px] = bEdge ? BuildingOutline : BuildingFill;
						}
					}
				}
			}
		}
	}
	return true;
}
