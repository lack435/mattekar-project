#include "AcItemReplacement.h"

#include "AcItemRecolor.h"

#include "Containers/BitArray.h"
#include "Containers/Queue.h"

// Per-surface looks of a Remastered item: the surface swaps (#3254), which payload surfaces a weenie's texture
// overrides move onto each other and the pixel remap that draws them, and an alias's surface tints (#3291). The
// recoloured materials that apply them live in AcItemReplacementRecolor.cpp.

namespace
{
// One Classic triangle for the texel search: its positions and UVs.
struct FAcUvTriangle
{
	FVector A{FVector::ZeroVector};
	FVector B{FVector::ZeroVector};
	FVector C{FVector::ZeroVector};
	FVector2f UvA{FVector2f::ZeroVector};
	FVector2f UvB{FVector2f::ZeroVector};
	FVector2f UvC{FVector2f::ZeroVector};
};

// Where a point lies on the Classic triangle nearest it: the Classic UV there (wrapped into [0, 1)) and the squared
// distance.
struct FAcClassicHit
{
	FVector2f Uv{FVector2f::ZeroVector};
	float DistanceSquared = 0.0f;
};
}

// A Classic section's surface as the payload's tags name it: an alias's own surface stands for its base's.
static uint32 AcTaggedSurface(uint32 SurfaceId, const TMap<uint32, uint32>* SurfaceMap)
{
	const uint32* Base = SurfaceMap ? SurfaceMap->Find(SurfaceId) : nullptr;
	return Base ? *Base : SurfaceId;
}

TMap<uint32, uint32> AcItemReplacement::FindSurfaceSwaps(const FAcRuntimeStaticMeshData& Classic,
	TConstArrayView<uint32> SectionTextures, const TMap<uint32, uint32>& Retarget, const TMap<uint32, uint32>* SurfaceMap)
{
	TMap<uint32, uint32> Swaps;
	if (Retarget.IsEmpty() || SectionTextures.Num() != Classic.Sections.Num())
	{
		return Swaps;
	}
	// The surface that owns each texture by default; 0 when sections of two surfaces share it (no one look to take).
	TMap<uint32, uint32> Owners;
	for (int32 Section = 0; Section < Classic.Sections.Num(); ++Section)
	{
		const uint32 Surface = AcTaggedSurface(Classic.Sections[Section].SurfaceId, SurfaceMap);
		if (SectionTextures[Section] == 0 || Surface == 0)
		{
			continue;
		}
		if (uint32* Owner = Owners.Find(SectionTextures[Section]))
		{
			*Owner = *Owner == Surface ? Surface : 0;
		}
		else
		{
			Owners.Add(SectionTextures[Section], Surface);
		}
	}
	// Per surface the one other surface every section of it now shows; 0 when any section shows something else.
	TMap<uint32, uint32> Targets;
	for (int32 Section = 0; Section < Classic.Sections.Num(); ++Section)
	{
		const uint32 Surface = AcTaggedSurface(Classic.Sections[Section].SurfaceId, SurfaceMap);
		if (Surface == 0)
		{
			continue;
		}
		const uint32* Shown = Retarget.Find(SectionTextures[Section]);
		const uint32* Owner = Shown ? Owners.Find(*Shown) : nullptr;
		const uint32 Target = Owner && *Owner != Surface ? *Owner : 0;
		if (uint32* Existing = Targets.Find(Surface))
		{
			*Existing = *Existing == Target ? Target : 0;
		}
		else
		{
			Targets.Add(Surface, Target);
		}
	}
	for (const TPair<uint32, uint32>& Target : Targets)
	{
		if (Target.Value != 0)
		{
			Swaps.Add(Target.Key, Target.Value);
		}
	}
	return Swaps;
}

// Where Point lies on the nearest of Triangles; false when there are none.
static bool AcNearestClassicHit(const FVector& Point, TConstArrayView<FAcUvTriangle> Triangles, FAcClassicHit& OutHit)
{
	double Best = TNumericLimits<double>::Max();
	const FAcUvTriangle* Nearest = nullptr;
	FVector Closest = FVector::ZeroVector;
	for (const FAcUvTriangle& Triangle : Triangles)
	{
		const FVector Candidate = FMath::ClosestPointOnTriangleToPoint(Point, Triangle.A, Triangle.B, Triangle.C);
		const double Distance = FVector::DistSquared(Candidate, Point);
		if (Distance < Best)
		{
			Best = Distance;
			Nearest = &Triangle;
			Closest = Candidate;
		}
	}
	if (!Nearest)
	{
		return false;
	}
	const FVector Weights = FMath::ComputeBaryCentric2D(Closest, Nearest->A, Nearest->B, Nearest->C);
	const FVector2f Uv = Nearest->UvA * Weights.X + Nearest->UvB * Weights.Y + Nearest->UvC * Weights.Z;
	OutHit.Uv = FVector2f(Uv.X - FMath::FloorToFloat(Uv.X), Uv.Y - FMath::FloorToFloat(Uv.Y));
	OutHit.DistanceSquared = static_cast<float>(Best);
	return true;
}

// The cell of a Size x Size atlas over the wrapped Classic UV square.
static int32 AcAtlasCell(const FVector2f& Uv, int32 Size)
{
	const int32 X = FMath::Clamp(FMath::FloorToInt32(Uv.X * Size), 0, Size - 1);
	const int32 Y = FMath::Clamp(FMath::FloorToInt32(Uv.Y * Size), 0, Size - 1);
	return Y * Size + X;
}

// Visit every pixel of a Width x Height map whose centre the payload triangle at Corner covers in its UV space, with
// the triangle's 3D point there.
template <typename VisitorType>
static void AcRasterizePayloadTriangle(const FAcRuntimeStaticMeshData& Payload, int32 Corner, int32 Width, int32 Height,
	VisitorType&& Visit)
{
	const FAcRuntimeStaticMeshVertex& A = Payload.Vertices[Payload.Indices[Corner]];
	const FAcRuntimeStaticMeshVertex& B = Payload.Vertices[Payload.Indices[Corner + 1]];
	const FAcRuntimeStaticMeshVertex& C = Payload.Vertices[Payload.Indices[Corner + 2]];
	const FVector2f Scale(static_cast<float>(Width), static_cast<float>(Height));
	const FVector2f Ta = A.Uv * Scale;
	const FVector2f Tb = B.Uv * Scale;
	const FVector2f Tc = C.Uv * Scale;
	const float Area = (Tb.X - Ta.X) * (Tc.Y - Ta.Y) - (Tc.X - Ta.X) * (Tb.Y - Ta.Y);
	if (FMath::Abs(Area) < 1.0e-8f)
	{
		return;
	}
	const int32 MinX = FMath::Clamp(FMath::FloorToInt32(FMath::Min3(Ta.X, Tb.X, Tc.X)), 0, Width - 1);
	const int32 MaxX = FMath::Clamp(FMath::CeilToInt32(FMath::Max3(Ta.X, Tb.X, Tc.X)), 0, Width - 1);
	const int32 MinY = FMath::Clamp(FMath::FloorToInt32(FMath::Min3(Ta.Y, Tb.Y, Tc.Y)), 0, Height - 1);
	const int32 MaxY = FMath::Clamp(FMath::CeilToInt32(FMath::Max3(Ta.Y, Tb.Y, Tc.Y)), 0, Height - 1);
	for (int32 Y = MinY; Y <= MaxY; ++Y)
	{
		for (int32 X = MinX; X <= MaxX; ++X)
		{
			const FVector2f P(X + 0.5f, Y + 0.5f);
			const float W0 = ((Tb.X - P.X) * (Tc.Y - P.Y) - (Tc.X - P.X) * (Tb.Y - P.Y)) / Area;
			const float W1 = ((Tc.X - P.X) * (Ta.Y - P.Y) - (Ta.X - P.X) * (Tc.Y - P.Y)) / Area;
			const float W2 = 1.0f - W0 - W1;
			if (W0 < -1.0e-4f || W1 < -1.0e-4f || W2 < -1.0e-4f)
			{
				continue;
			}
			Visit(Y * Width + X, FVector(A.Position) * W0 + FVector(B.Position) * W1 + FVector(C.Position) * W2);
		}
	}
}

// Fill every empty cell (INDEX_NONE) of a Size x Size atlas with its nearest filled cell's value, wrapping as the UVs
// do: the payload covers the Classic texture more sparsely in some places than the atlas samples it.
static void AcFillAtlas(TArray<int32>& Atlas, int32 Size)
{
	TQueue<int32> Frontier;
	for (int32 Cell = 0; Cell < Atlas.Num(); ++Cell)
	{
		if (Atlas[Cell] != INDEX_NONE)
		{
			Frontier.Enqueue(Cell);
		}
	}
	int32 Cell = 0;
	while (Frontier.Dequeue(Cell))
	{
		const int32 X = Cell % Size;
		const int32 Y = Cell / Size;
		for (const FIntPoint Step : {FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1)})
		{
			const int32 Neighbour = ((Y + Step.Y + Size) % Size) * Size + (X + Step.X + Size) % Size;
			if (Atlas[Neighbour] == INDEX_NONE)
			{
				Atlas[Neighbour] = Atlas[Cell];
				Frontier.Enqueue(Neighbour);
			}
		}
	}
}

bool AcItemReplacement::BuildSurfaceSwap(const FAcRuntimeStaticMeshData& Payload, TConstArrayView<uint32> TriangleSurfaces,
	const FAcRuntimeStaticMeshData& Classic, const TMap<uint32, uint32>& Swaps, int32 Width, int32 Height,
	TArray<int32>& OutSource, const TMap<uint32, uint32>* SurfaceMap)
{
	OutSource.Reset();
	const int32 TriangleCount = Payload.Indices.Num() / 3;
	if (Swaps.IsEmpty() || Width <= 0 || Height <= 0 || TriangleSurfaces.Num() != TriangleCount)
	{
		return false;
	}
	for (const uint32 Index : Payload.Indices)
	{
		if (Index >= static_cast<uint32>(Payload.Vertices.Num()))
		{
			return false;
		}
	}
	// The surfaces the swaps move between, and their Classic triangles.
	TSet<uint32> Involved;
	for (const TPair<uint32, uint32>& Swap : Swaps)
	{
		Involved.Add(Swap.Key);
		Involved.Add(Swap.Value);
	}
	TMap<uint32, TArray<FAcUvTriangle>> ClassicTriangles;
	for (const FAcRuntimeStaticMeshSection& Range : Classic.Sections)
	{
		const uint32 Surface = AcTaggedSurface(Range.SurfaceId, SurfaceMap);
		if (!Involved.Contains(Surface))
		{
			continue;
		}
		for (uint32 Offset = 0; Offset + 2 < Range.IndexCount; Offset += 3)
		{
			const uint32 First = Range.FirstIndex + Offset;
			if (First + 2 >= static_cast<uint32>(Classic.Indices.Num()) ||
				FMath::Max3(Classic.Indices[First], Classic.Indices[First + 1], Classic.Indices[First + 2]) >=
					static_cast<uint32>(Classic.Vertices.Num()))
			{
				return false;
			}
			const FAcRuntimeStaticMeshVertex& A = Classic.Vertices[Classic.Indices[First]];
			const FAcRuntimeStaticMeshVertex& B = Classic.Vertices[Classic.Indices[First + 1]];
			const FAcRuntimeStaticMeshVertex& C = Classic.Vertices[Classic.Indices[First + 2]];
			ClassicTriangles.FindOrAdd(Surface).Add(
				{FVector(A.Position), FVector(B.Position), FVector(C.Position), A.Uv, B.Uv, C.Uv});
		}
	}
	// A texel stands for its triangle's tagged surface and finds its Classic texel on that surface alone: an
	// authored part need not share retail's proportions (the Buadren's totems are stacked taller than retail's), so
	// the nearest Classic surface can be a neighbour's.
	// Per target surface, an atlas over its Classic texture: in each cell, the target's texel lying nearest the
	// Classic surface where it shows that texel. Half the map's resolution, so the target's islands mostly fill it
	// before the gaps are grown.
	const int32 AtlasSize = FMath::Clamp(FMath::Max(Width, Height) / 2, 16, 1024);
	TMap<uint32, TArray<int32>> Atlases;
	TMap<uint32, TArray<float>> AtlasDistances;
	for (const TPair<uint32, uint32>& Swap : Swaps)
	{
		if (ClassicTriangles.Contains(Swap.Key) && ClassicTriangles.Contains(Swap.Value) && !Atlases.Contains(Swap.Value))
		{
			Atlases.Add(Swap.Value).Init(INDEX_NONE, AtlasSize * AtlasSize);
			AtlasDistances.Add(Swap.Value).Init(TNumericLimits<float>::Max(), AtlasSize * AtlasSize);
		}
	}
	for (int32 Triangle = 0; Triangle < TriangleCount && !Atlases.IsEmpty(); ++Triangle)
	{
		const uint32 Surface = TriangleSurfaces[Triangle];
		TArray<int32>* Atlas = Atlases.Find(Surface);
		if (!Atlas)
		{
			continue;
		}
		TArray<float>& Distances = AtlasDistances[Surface];
		const TArray<FAcUvTriangle>& Own = ClassicTriangles[Surface];
		AcRasterizePayloadTriangle(Payload, Triangle * 3, Width, Height, [&](int32 Pixel, const FVector& Point)
		{
			FAcClassicHit Hit;
			if (!AcNearestClassicHit(Point, Own, Hit))
			{
				return;
			}
			const int32 Cell = AcAtlasCell(Hit.Uv, AtlasSize);
			if (Hit.DistanceSquared < Distances[Cell])
			{
				Distances[Cell] = Hit.DistanceSquared;
				(*Atlas)[Cell] = Pixel;
			}
		});
	}
	for (auto It = Atlases.CreateIterator(); It; ++It)
	{
		if (!It.Value().ContainsByPredicate([](int32 Pixel) { return Pixel != INDEX_NONE; }))
		{
			It.RemoveCurrent();
			continue;
		}
		AcFillAtlas(It.Value(), AtlasSize);
	}
	if (Atlases.IsEmpty())
	{
		return false;
	}
	// Each texel standing for a swapped surface takes its target's texel for the Classic texel it shows.
	TArray<int32> Source;
	Source.SetNumUninitialized(Width * Height);
	for (int32 Pixel = 0; Pixel < Source.Num(); ++Pixel)
	{
		Source[Pixel] = Pixel;
	}
	TBitArray<> Covered(false, Width * Height);
	TBitArray<> Swapped(false, Width * Height);
	for (int32 Triangle = 0; Triangle < TriangleCount; ++Triangle)
	{
		const uint32* Target = Swaps.Find(TriangleSurfaces[Triangle]);
		const TArray<int32>* Atlas = Target ? Atlases.Find(*Target) : nullptr;
		const TArray<FAcUvTriangle>* Own = Atlas ? ClassicTriangles.Find(TriangleSurfaces[Triangle]) : nullptr;
		AcRasterizePayloadTriangle(Payload, Triangle * 3, Width, Height, [&](int32 Pixel, const FVector& Point)
		{
			Covered[Pixel] = true;
			FAcClassicHit Hit;
			if (Own && AcNearestClassicHit(Point, *Own, Hit))
			{
				Source[Pixel] = (*Atlas)[AcAtlasCell(Hit.Uv, AtlasSize)];
				Swapped[Pixel] = true;
			}
		});
	}
	if (Swapped.Find(true) == INDEX_NONE)
	{
		return false;
	}
	// Grow the swapped islands into the UV gutters beside them, so filtering at their edges finds the new look.
	for (int32 Pass = 0; Pass < 4; ++Pass)
	{
		TArray<int32> Grown = Source;
		TBitArray<> GrownSwapped = Swapped;
		for (int32 Y = 0; Y < Height; ++Y)
		{
			for (int32 X = 0; X < Width; ++X)
			{
				const int32 Pixel = Y * Width + X;
				if (Covered[Pixel] || Swapped[Pixel])
				{
					continue;
				}
				for (const FIntPoint Step : {FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1)})
				{
					const int32 NeighbourX = X + Step.X;
					const int32 NeighbourY = Y + Step.Y;
					if (NeighbourX >= 0 && NeighbourY >= 0 && NeighbourX < Width && NeighbourY < Height &&
						Swapped[NeighbourY * Width + NeighbourX])
					{
						Grown[Pixel] = Source[NeighbourY * Width + NeighbourX];
						GrownSwapped[Pixel] = true;
						break;
					}
				}
			}
		}
		Source = MoveTemp(Grown);
		Swapped = MoveTemp(GrownSwapped);
	}
	OutSource = MoveTemp(Source);
	return true;
}

// How saturated (HSV over sRGB, weighted as FindDominantHue weighs it) a texture must be to have a hue to shift: the
// Assault grip's greys fall below it, its crystals above. tools/items/retail_mesh.py uses the same.
static constexpr float AcClearHueSaturation = 0.15f;

// A colour as HSV over its sRGB values: hue in degrees (R), saturation (G) and value (B), 0..1.
static FLinearColor AcSrgbHsv(const FColor& Color)
{
	return FLinearColor(Color.R / 255.0f, Color.G / 255.0f, Color.B / 255.0f, 1.0f).LinearRGBToHSV();
}

bool AcItemReplacement::FindDominantHue(TConstArrayView<FColor> Texels, float& OutHue)
{
	OutHue = 0.0f;
	double Weights = 0.0;
	double Saturation = 0.0;
	double X = 0.0;
	double Y = 0.0;
	for (const FColor& Texel : Texels)
	{
		const FLinearColor Hsv = AcSrgbHsv(Texel);
		// A dark or transparent texel's hue is noise; a pale one's counts for less through its saturation.
		const double Weight = Texel.A / 255.0 * Hsv.B;
		const double Radians = FMath::DegreesToRadians(static_cast<double>(Hsv.R));
		Weights += Weight;
		Saturation += Weight * Hsv.G;
		X += Weight * Hsv.G * FMath::Cos(Radians);
		Y += Weight * Hsv.G * FMath::Sin(Radians);
	}
	if (Weights <= UE_KINDA_SMALL_NUMBER || Saturation / Weights < AcClearHueSaturation ||
		FMath::Sqrt(X * X + Y * Y) <= UE_KINDA_SMALL_NUMBER)
	{
		return false;
	}
	OutHue = static_cast<float>(FMath::Fmod(FMath::RadiansToDegrees(FMath::Atan2(Y, X)) + 360.0, 360.0));
	return true;
}

bool AcItemReplacement::BuildSurfaceTintMap(const FAcRuntimeStaticMeshData& Payload,
	TConstArrayView<uint32> TriangleSurfaces, const TMap<uint32, FSurfaceTint>& Tints, int32 Width, int32 Height,
	TArray<uint8>& OutEntries, TArray<FSurfaceTint>& OutTable)
{
	OutEntries.Reset();
	OutTable.Reset();
	const int32 TriangleCount = Payload.Indices.Num() / 3;
	if (Tints.IsEmpty() || Tints.Num() >= 255 || Width <= 0 || Height <= 0 || TriangleSurfaces.Num() != TriangleCount)
	{
		return false;
	}
	for (const uint32 Index : Payload.Indices)
	{
		if (Index >= static_cast<uint32>(Payload.Vertices.Num()))
		{
			return false;
		}
	}
	TArray<uint32> Surfaces;
	Tints.GenerateKeyArray(Surfaces);
	Surfaces.Sort();
	// Per pixel, 1 + the tint of the surface its triangle stands for; 0 for an untinted triangle's pixel.
	TArray<uint8> Tinted;
	Tinted.Init(0, Width * Height);
	TBitArray<> Covered(false, Width * Height);
	bool bAny = false;
	for (int32 Triangle = 0; Triangle < TriangleCount; ++Triangle)
	{
		const uint8 Entry = static_cast<uint8>(Surfaces.IndexOfByKey(TriangleSurfaces[Triangle]) + 1);
		AcRasterizePayloadTriangle(Payload, Triangle * 3, Width, Height, [&](int32 Pixel, const FVector&)
		{
			if (!Covered[Pixel])
			{
				Covered[Pixel] = true;
				Tinted[Pixel] = Entry;
				bAny |= Entry != 0;
			}
		});
	}
	if (!bAny)
	{
		return false;
	}
	// Grow the tinted islands into the UV gutters beside them, so filtering at their edges finds the new look.
	for (int32 Pass = 0; Pass < 4; ++Pass)
	{
		TArray<uint8> Grown = Tinted;
		TBitArray<> GrownCovered = Covered;
		for (int32 Y = 0; Y < Height; ++Y)
		{
			for (int32 X = 0; X < Width; ++X)
			{
				if (Covered[Y * Width + X])
				{
					continue;
				}
				for (const FIntPoint Step : {FIntPoint(1, 0), FIntPoint(-1, 0), FIntPoint(0, 1), FIntPoint(0, -1)})
				{
					const int32 NeighbourX = X + Step.X;
					const int32 NeighbourY = Y + Step.Y;
					if (NeighbourX >= 0 && NeighbourY >= 0 && NeighbourX < Width && NeighbourY < Height &&
						Tinted[NeighbourY * Width + NeighbourX] != 0)
					{
						Grown[Y * Width + X] = Tinted[NeighbourY * Width + NeighbourX];
						GrownCovered[Y * Width + X] = true;
						break;
					}
				}
			}
		}
		Tinted = MoveTemp(Grown);
		Covered = MoveTemp(GrownCovered);
	}
	for (const uint32 Surface : Surfaces)
	{
		OutTable.Add(Tints[Surface]);
	}
	OutEntries = MoveTemp(Tinted);
	return true;
}

bool AcItemReplacement::TintSurfaces(TArrayView<FColor> BaseColor, int32 Width, int32 Height,
	const FAcRuntimeStaticMeshData& Payload, TConstArrayView<uint32> TriangleSurfaces, const TMap<uint32, FSurfaceTint>& Tints)
{
	TArray<uint8> Entries;
	TArray<FSurfaceTint> Table;
	if (BaseColor.Num() != Width * Height ||
		!BuildSurfaceTintMap(Payload, TriangleSurfaces, Tints, Width, Height, Entries, Table))
	{
		return false;
	}
	for (int32 Pixel = 0; Pixel < BaseColor.Num(); ++Pixel)
	{
		if (Entries[Pixel] != 0)
		{
			AcItemRecolor::ShiftHue(BaseColor[Pixel], Table[Entries[Pixel] - 1]);
		}
	}
	return true;
}
