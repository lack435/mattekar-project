// The mesh half of AcWaterBuild: dedicated water sections from ACWT tiles or a terrain-derived sheet.
// Worker-safe: nothing here touches a UObject.

#include "AcWaterBuild.h"

#include "AcSeaSurfaceMesh.h"
#include "AcWaterDomainInternal.h"

static uint32 ReadWaterU32(const uint8* Bytes)
{
	uint32 Value = 0;
	FMemory::Memcpy(&Value, Bytes, sizeof(Value));
	return Value;
}

static int32 ReadWaterI32(const uint8* Bytes)
{
	int32 Value = 0;
	FMemory::Memcpy(&Value, Bytes, sizeof(Value));
	return Value;
}

static int16 ReadWaterI16(const uint8* Bytes)
{
	int16 Value = 0;
	FMemory::Memcpy(&Value, Bytes, sizeof(Value));
	return Value;
}

static FVector DecodeWaterNormal(int16 OctX, int16 OctY)
{
	const float X = static_cast<float>(OctX) / 32767.0f;
	const float Y = static_cast<float>(OctY) / 32767.0f;
	FVector Normal(X, -Y, 1.0f - FMath::Abs(X) - FMath::Abs(Y));
	if (Normal.Z < 0.0f)
	{
		const float OldX = Normal.X;
		Normal.X = (1.0f - FMath::Abs(Normal.Y)) * FMath::Sign(OldX);
		Normal.Y = (1.0f - FMath::Abs(OldX)) * FMath::Sign(Normal.Y);
	}
	return Normal.GetSafeNormal(SMALL_NUMBER, FVector::UpVector);
}

// Filters one ACWT tile's triangles through the cascade-bridge and hover guards, emitting the
// kept triangles tile-local and marking the vertices they reference. Returns false (with
// OutError) when a triangle escapes the validated tile span.
static bool FilterAcWaterDedicatedTileTriangles(
	const FAcWaterTilePayload& Tile, const uint8* TriangleRows, const TArray<FVector>& Positions,
	TConstArrayView<bool> HoverVertices, TFunctionRef<bool(const FVector&)> IsRuntimeSea,
	TArray<int32>& OutTriangles, TArray<bool>& OutKeptVertices,
	int32& OutDroppedSteepTriangles, int32& OutSeaTriangles, FString& OutError)
{
	for (uint32 TriangleIndex = 0; TriangleIndex < Tile.TriangleCount; ++TriangleIndex)
	{
		const uint8* Row = TriangleRows + static_cast<uint64>(TriangleIndex) * 16ull;
		const uint32 A = ReadWaterU32(Row);
		const uint32 B = ReadWaterU32(Row + 4);
		const uint32 C = ReadWaterU32(Row + 8);
		if (A < Tile.FirstVertex || B < Tile.FirstVertex || C < Tile.FirstVertex ||
			A >= Tile.FirstVertex + Tile.VertexCount ||
			B >= Tile.FirstVertex + Tile.VertexCount ||
			C >= Tile.FirstVertex + Tile.VertexCount)
		{
			OutError = TEXT("dedicated water triangle escaped its validated tile span");
			return false;
		}
		// Tiles are built from whole terrain cells, so a triangle's centre names its cell.
		if (IsRuntimeSea((Positions[static_cast<int32>(A - Tile.FirstVertex)] + Positions[static_cast<int32>(B - Tile.FirstVertex)] +
			Positions[static_cast<int32>(C - Tile.FirstVertex)]) / 3.0))
		{
			++OutSeaTriangles;
			continue;
		}
		// ACWT cascade-bridge guard (ADR 0041 s5, user-flagged at the 0x1CBB/0x1DBA canyon):
		// the offline mesher triangulates a body across elevation discontinuities, emitting
		// near-vertical 'water wall' triangles between an upstream section and the valley
		// below (worst observed: 38 m of rise in one 24 m triangle). The ACWM mask agrees
		// with retail that the bank between them is NOT water (coverage 0), so dropping the
		// bridge leaves exactly retail's read -- grass bank, flat water below -- with no
		// hole (terrain only relinquishes texels the mask claims). Real bodies are flat per
		// section (waves displace centimeters), so a generous per-triangle rise threshold
		// only ever removes bridges. Proper fix is offline in the reconstruction; this
		// guard keeps the corpus presentable until that lands.
		const float TriangleZSpanCm =
			FMath::Max3(Positions[static_cast<int32>(A - Tile.FirstVertex)].Z,
				Positions[static_cast<int32>(B - Tile.FirstVertex)].Z,
				Positions[static_cast<int32>(C - Tile.FirstVertex)].Z) -
			FMath::Min3(Positions[static_cast<int32>(A - Tile.FirstVertex)].Z,
				Positions[static_cast<int32>(B - Tile.FirstVertex)].Z,
				Positions[static_cast<int32>(C - Tile.FirstVertex)].Z);
		// Hover guard: any vertex more than 4 m above the authored heightfield marks the
		// triangle a reconstruction artifact (see FindHoverVertices in the staging pump). The z-span guard stays
		// as the terrain-record-unavailable fallback for the cascade walls themselves.
		const bool bHoverTriangle =
			HoverVertices[static_cast<int32>(A - Tile.FirstVertex)] ||
			HoverVertices[static_cast<int32>(B - Tile.FirstVertex)] ||
			HoverVertices[static_cast<int32>(C - Tile.FirstVertex)];
		if (bHoverTriangle || TriangleZSpanCm > 300.0f)
		{
			++OutDroppedSteepTriangles;
			continue;
		}
		// Emit A,B,C UNswapped: with the y-negation above this lands the FRONT face pointing
		// up. The old A,C,B swap left the visible top surface a backface (proven live: the
		// material flipped single-sided culled the whole surface from above), which broke
		// Lumen reflections -- Lumen biases its ray origins along the geometric facing, so
		// every reflection ray started below the plane and self-occluded into the sky
		// fallback (the ADR 0041 s5 milky-water finding). SSR was blind to it (reflect() is
		// sign-invariant); the material stays two-sided for the underwater view.
		OutTriangles.Add(static_cast<int32>(A - Tile.FirstVertex));
		OutTriangles.Add(static_cast<int32>(B - Tile.FirstVertex));
		OutTriangles.Add(static_cast<int32>(C - Tile.FirstVertex));
		OutKeptVertices[static_cast<int32>(A - Tile.FirstVertex)] = true;
		OutKeptVertices[static_cast<int32>(B - Tile.FirstVertex)] = true;
		OutKeptVertices[static_cast<int32>(C - Tile.FirstVertex)] = true;
	}
	return true;
}

static void DecodeTileVertices(
	const FAcWaterTilePayload& Tile, const uint8* VertexRows,
	const FAcWaterTerrainOwnershipBindingV1& Binding, float Width, float Height,
	TArray<FVector>& OutPositions, TArray<FVector>& OutNormals, TArray<FVector2D>& OutUVs,
	TArray<int32>& OutVertexBaseZcm)
{
	for (uint32 VertexIndex = 0; VertexIndex < Tile.VertexCount; ++VertexIndex)
	{
		const uint8* Row = VertexRows + static_cast<uint64>(VertexIndex) * 32ull;
		const int32 Xcm = ReadWaterI32(Row + 8);
		const int32 Ycm = ReadWaterI32(Row + 12);
		const int32 BaseZcm = ReadWaterI32(Row + 20);
		OutVertexBaseZcm.Add(BaseZcm);
		OutPositions.Add(FVector(
			static_cast<float>(Xcm - Binding.MinimumXcm),
			-static_cast<float>(Ycm - Binding.MinimumYcm),
			static_cast<float>(BaseZcm)));
		OutNormals.Add(DecodeWaterNormal(ReadWaterI16(Row + 24), ReadWaterI16(Row + 26)));
		OutUVs.Add(FVector2D(
			static_cast<float>(Xcm - Binding.MinimumXcm) / Width,
			static_cast<float>(Ycm - Binding.MinimumYcm) / Height));
	}
}

// The section UProceduralMeshComponent::CreateMeshSection makes from the same arrays, with the
// box padded for the waves the material adds.
static FProcMeshSection BuildSection(const TArray<FVector>& Positions, const TArray<FVector>& Normals,
	const TArray<FVector2D>& UVs, const TArray<int32>& Triangles)
{
	FProcMeshSection Section;
	Section.ProcVertexBuffer.SetNum(Positions.Num());
	for (int32 Index = 0; Index < Positions.Num(); ++Index)
	{
		FProcMeshVertex& Vertex = Section.ProcVertexBuffer[Index];
		Vertex.Position = Positions[Index];
		Vertex.Normal = Normals[Index];
		Vertex.UV0 = UVs[Index];
		Section.SectionLocalBox += Vertex.Position;
	}
	Section.ProcIndexBuffer.Reserve(Triangles.Num());
	for (int32 Index = 0; Index + 2 < Triangles.Num(); Index += 3)
	{
		const int32 A = Triangles[Index];
		const int32 B = Triangles[Index + 1];
		const int32 C = Triangles[Index + 2];
		if (A != B && A != C && B != C)
		{
			Section.ProcIndexBuffer.Append({static_cast<uint32>(A), static_cast<uint32>(B), static_cast<uint32>(C)});
		}
	}
	AcSeaSurfaceMesh::PadWaveBounds(Section);
	return Section;
}

static AcWaterBuild::FMesh BuildMesh(TArray<FVector>&& Positions, TArray<FVector>&& Normals,
	TArray<FVector2D>&& UVs, TArray<int32>&& Triangles, bool bSea, TConstArrayView<uint8> SurfProximity)
{
	constexpr double FarSeaCoarseRaiseCm = 3.0;
	AcWaterBuild::FMesh Mesh;
	if (bSea)
	{
		TArray<FVector> RaisedPositions = Positions;
		for (FVector& Position : RaisedPositions)
		{
			Position.Z += FarSeaCoarseRaiseCm;
		}
		Mesh.Far = BuildSection(RaisedPositions, Normals, UVs, Triangles);
		AcSeaSurfaceMesh::Subdivide(Positions, Normals, UVs, Triangles, SurfProximity);
	}
	Mesh.Near = BuildSection(Positions, Normals, UVs, Triangles);
	if (bSea && !SurfProximity.IsEmpty())
	{
		AcSeaSurfaceMesh::BuildSpraySection(Mesh.Near, SurfProximity, Mesh.Spray);
	}
	return Mesh;
}

void AcWaterBuild::PackSurface(FSurface& Surface)
{
	const auto Pack = [](FProcMeshSection& Section)
	{
		FAcPackedMeshSection Packed = FAcPackedMeshSection::Pack(Section, GMaxRHIFeatureLevel);
		Section = FProcMeshSection();
		return Packed;
	};
	for (FMesh& Mesh : Surface.Meshes)
	{
		Mesh.PackedNear = Pack(Mesh.Near);
		Mesh.PackedFar = Pack(Mesh.Far);
		Mesh.PackedSpray = Pack(Mesh.Spray);
	}
}

namespace
{
	/** The heights of the vertices a surface draws. */
	struct FBaseZ
	{
		double SumCm = 0.0;
		int64 Count = 0;
		int32 MinCm = MAX_int32;
		int32 MaxCm = MIN_int32;

		void Add(int32 Zcm)
		{
			SumCm += static_cast<double>(Zcm);
			++Count;
			MinCm = FMath::Min(MinCm, Zcm);
			MaxCm = FMath::Max(MaxCm, Zcm);
		}
	};
}

// The terrain-derived sheet as one more mesh of the surface. False when no cell qualifies.
static bool AddTerrainDerivedMesh(const AcWaterBuild::FTerrainView& Terrain,
	const FAcWaterTerrainOwnershipBindingV1& Binding, bool bSea, TConstArrayView<uint8> SurfProximity,
	bool bRuntimeSeaOnly, AcWaterBuild::FSurface& OutSurface, FBaseZ& BaseZ)
{
	const float Width = static_cast<float>(Binding.MaximumXcm - Binding.MinimumXcm);
	const float Height = static_cast<float>(Binding.MaximumYcm - Binding.MinimumYcm);
	// Issue #1164: the flat terrain-derived sheet. Positions arrive in absolute AC cm and
	// map into the actor frame exactly as an ACWT tile does (x - MinX, -(y - MinY), z).
	TArray<FVector> SheetAcCm;
	TArray<int32> Triangles;
	if (!AcWaterBuild::BuildTerrainDerivedSheet(Terrain, Binding.BoundLandblock, SheetAcCm, Triangles, bRuntimeSeaOnly))
	{
		return false;
	}
	TArray<FVector> Positions;
	TArray<FVector> Normals;
	TArray<FVector2D> UVs;
	Positions.Reserve(SheetAcCm.Num());
	Normals.Reserve(SheetAcCm.Num());
	UVs.Reserve(SheetAcCm.Num());
	for (const FVector& P : SheetAcCm)
	{
		Positions.Add(FVector(
			P.X - static_cast<double>(Binding.MinimumXcm),
			-(P.Y - static_cast<double>(Binding.MinimumYcm)), P.Z));
		Normals.Add(FVector::UpVector);
		UVs.Add(FVector2D(
			(P.X - static_cast<double>(Binding.MinimumXcm)) / Width,
			(P.Y - static_cast<double>(Binding.MinimumYcm)) / Height));
		BaseZ.Add(FMath::RoundToInt(static_cast<float>(P.Z)));
	}
	OutSurface.Meshes.Add(BuildMesh(
		MoveTemp(Positions), MoveTemp(Normals), MoveTemp(UVs), MoveTemp(Triangles), bSea, SurfProximity));
	OutSurface.Meshes.Last().bRuntimeSea = bRuntimeSeaOnly;
	return true;
}

bool AcWaterBuild::BuildTerrainDerivedSurface(const FTerrainView& Terrain,
	const FAcWaterTerrainOwnershipBindingV1& Binding, bool bSea, TConstArrayView<uint8> SurfProximity,
	FSurface& OutSurface, FString& OutError)
{
	FBaseZ BaseZ;
	if (!AddTerrainDerivedMesh(Terrain, Binding, bSea, SurfProximity, false, OutSurface, BaseZ))
	{
		OutError = TEXT("terrain-derived water sheet has no renderable geometry");
		return false;
	}
	OutSurface.BaseZcm = static_cast<float>(BaseZ.SumCm / static_cast<double>(BaseZ.Count));
	OutSurface.BaseZMinCm = static_cast<float>(BaseZ.MinCm);
	OutSurface.BaseZMaxCm = static_cast<float>(BaseZ.MaxCm);
	UE_LOG(LogAcWaterDomain, Verbose,
		TEXT("terrain-derived water landblock=0x%08X vertices=%d triangles=%d base_z=[%d..%d]cm"),
		Binding.BoundLandblock, OutSurface.Meshes[0].Near.ProcVertexBuffer.Num(),
		OutSurface.Meshes[0].Near.ProcIndexBuffer.Num() / 3, BaseZ.MinCm, BaseZ.MaxCm);
	return true;
}

bool AcWaterBuild::BuildTiledSurface(const FTerrainView& Terrain, const FAcWaterTileStagePlan& Plan, TConstArrayView<uint8> Payload,
	TConstArrayView<bool> HoverVertices, const FAcWaterTerrainOwnershipBindingV1& Binding,
	bool bSea, TConstArrayView<uint8> SurfProximity, FSurface& OutSurface, FString& OutError)
{
	const float Width = static_cast<float>(Binding.MaximumXcm - Binding.MinimumXcm);
	const float Height = static_cast<float>(Binding.MaximumYcm - Binding.MinimumYcm);
	int64 Cursor = 0;
	int32 FirstVertex = 0;
	FBaseZ BaseZ;
	const int32 Cells = Terrain.VertexDim - 1;
	const auto IsRuntimeSea = [&](const FVector& Local)
	{
		return Cells > 0 && IsRuntimeSeaCell(Terrain, Binding.BoundLandblock,
			FMath::Clamp(FMath::FloorToInt32(Local.X / Width * Cells), 0, Cells - 1),
			FMath::Clamp(FMath::FloorToInt32(-Local.Y / Height * Cells), 0, Cells - 1));
	};
	for (const FAcWaterTilePayload& Tile : Plan.Tiles)
	{
		const uint64 TileBytes = Tile.TotalBytes();
		if (Tile.VertexBytes != static_cast<uint64>(Tile.VertexCount) * 32ull ||
			Tile.TriangleBytes != static_cast<uint64>(Tile.TriangleCount) * 16ull ||
			Cursor < 0 || static_cast<uint64>(Cursor) > static_cast<uint64>(Payload.Num()) ||
			TileBytes > static_cast<uint64>(Payload.Num()) - static_cast<uint64>(Cursor))
		{
			OutError = TEXT("dedicated water staged tile layout is inconsistent");
			return false;
		}
		const uint8* VertexRows = Payload.GetData() + Cursor;
		const uint8* TriangleRows = VertexRows + Tile.VertexBytes;
		TArray<FVector> Positions;
		TArray<FVector> Normals;
		TArray<FVector2D> UVs;
		TArray<int32> VertexBaseZcm;
		Positions.Reserve(static_cast<int32>(Tile.VertexCount));
		Normals.Reserve(static_cast<int32>(Tile.VertexCount));
		UVs.Reserve(static_cast<int32>(Tile.VertexCount));
		VertexBaseZcm.Reserve(static_cast<int32>(Tile.VertexCount));
		DecodeTileVertices(Tile, VertexRows, Binding, Width, Height,
			Positions, Normals, UVs, VertexBaseZcm);
		TArray<int32> Triangles;
		Triangles.Reserve(static_cast<int32>(Tile.TriangleCount) * 3);
		// The RegionBaseZ stats gate underwater admission (spread <= 2 m) and the wake/rain
		// surface bands (mean +- 4 m), so they must describe the geometry that actually
		// RENDERS: a vertex referenced only by dropped cascade-bridge/hover triangles (worst
		// observed 38 m up a canyon wall) would otherwise inflate the spread and silently
		// disqualify a body whose rendered surface is now flat.
		TArray<bool> KeptVertices;
		KeptVertices.SetNumZeroed(static_cast<int32>(Tile.VertexCount));
		int32 DroppedSteepTriangles = 0;
		int32 SeaTriangles = 0;
		if (!FilterAcWaterDedicatedTileTriangles(Tile, TriangleRows, Positions,
				HoverVertices.Slice(FirstVertex, static_cast<int32>(Tile.VertexCount)), IsRuntimeSea, Triangles, KeptVertices,
				DroppedSteepTriangles, SeaTriangles, OutError))
		{
			return false;
		}
		FirstVertex += static_cast<int32>(Tile.VertexCount);
		for (int32 VertexIndex = 0; VertexIndex < KeptVertices.Num(); ++VertexIndex)
		{
			if (!KeptVertices[VertexIndex])
			{
				continue;
			}
			BaseZ.Add(VertexBaseZcm[VertexIndex]);
		}
		if (DroppedSteepTriangles > 0)
		{
			UE_LOG(LogAcWaterDomain, Log,
				TEXT("dedicated water landblock=0x%08X dropped %d cascade-bridge/hover ")
				TEXT("triangle(s) (z-span > 3 m or vertex > 4 m above terrain; offline ")
				TEXT("mesher item)"),
				Binding.BoundLandblock, DroppedSteepTriangles);
		}
		if (Positions.IsEmpty() || (Triangles.IsEmpty() && DroppedSteepTriangles == 0 && SeaTriangles == 0))
		{
			OutError = TEXT("dedicated water tile contains no renderable geometry");
			return false;
		}
		if (Triangles.IsEmpty())
		{
			// Every triangle in this tile was a cascade bridge or lies in the sea sheet's cells,
			// so the tile itself has nothing to present. Skip the component, keep the commit.
			Cursor += static_cast<int64>(TileBytes);
			continue;
		}
		OutSurface.Meshes.Add(BuildMesh(
			MoveTemp(Positions), MoveTemp(Normals), MoveTemp(UVs), MoveTemp(Triangles), bSea, SurfProximity));
		Cursor += static_cast<int64>(TileBytes);
	}
	if (Cursor != Payload.Num())
	{
		OutError = TEXT("dedicated water payload has trailing bytes after tile decode");
		return false;
	}
	AddTerrainDerivedMesh(Terrain, Binding, bSea, SurfProximity, true, OutSurface, BaseZ);
	OutSurface.BaseZcm = BaseZ.Count > 0
		? static_cast<float>(BaseZ.SumCm / static_cast<double>(BaseZ.Count)) : 0.0f;
	OutSurface.BaseZMinCm = BaseZ.Count > 0 ? static_cast<float>(BaseZ.MinCm) : 0.0f;
	OutSurface.BaseZMaxCm = BaseZ.Count > 0 ? static_cast<float>(BaseZ.MaxCm) : 0.0f;
	return true;
}
