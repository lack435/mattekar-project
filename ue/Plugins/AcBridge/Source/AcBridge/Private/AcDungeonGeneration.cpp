#include "AcDungeonGeneration.h"

#include "Async/ParallelFor.h"
#include "ProceduralMeshComponent.h"

namespace AcDungeonGeneration
{
const FAcEnvCell* FBlockSnapshot::Find(uint32 FullCellId) const
{
	const int32* Position = Positions.Find(FullCellId);
	return Position ? &Cells[*Position].Value : nullptr;
}

void FBlockSnapshot::Index()
{
	Positions.Reset();
	for (int32 Position = 0; Position < Cells.Num(); ++Position) { Positions.Add(Cells[Position].Key, Position); }
}

TSharedPtr<const AcDungeonFeatures::FShapeFeatures, ESPMode::ThreadSafe> FBlockSnapshot::Features(const FAcEnvCell& Cell) const
{
	using FValue = TSharedPtr<const AcDungeonFeatures::FShapeFeatures, ESPMode::ThreadSafe>;
	if (!FeatureCache) { return MakeShared<const AcDungeonFeatures::FShapeFeatures, ESPMode::ThreadSafe>(AcDungeonFeatures::Extract(Cell)); }
	const FSHAHash Key = AcDungeonFeatures::Key(Cell);
	if (FValue Known = FeatureCache->Find(Key)) { return Known; }
	// Two workers may extract one shape at once; the first stored wins and both get it.
	return FeatureCache->Add(Key, MakeShared<const AcDungeonFeatures::FShapeFeatures, ESPMode::ThreadSafe>(AcDungeonFeatures::Extract(Cell)));
}

static uint32 ReadUnsigned(const uint8* Data)
{
	uint32 Value = 0;
	FMemory::Memcpy(&Value, Data, 4);
	return Value;
}

void CalculateBasis(const TArray<FVector>& Positions, const TArray<int32>& Triangles, const TArray<FVector2D>& Coordinates,
	TArray<FVector>& OutNormals, TArray<FProcMeshTangent>& OutTangents)
{
	OutNormals.Reset();
	OutTangents.Reset();
	const int32 VertexCount = Positions.Num();
	if (VertexCount == 0) { return; }
	const int32 TriangleCount = Triangles.Num() / 3;
	const auto CornerVertex = [&Triangles, VertexCount](int32 Corner) { return FMath::Min(Triangles[Corner], VertexCount - 1); };

	// Each face's basis, exactly as the engine computes it.
	TArray<FVector3f> FaceTangentX, FaceTangentY, FaceNormals;
	FaceTangentX.SetNumUninitialized(TriangleCount);
	FaceTangentY.SetNumUninitialized(TriangleCount);
	FaceNormals.SetNumUninitialized(TriangleCount);
	const bool bHasCoordinates = Coordinates.Num() == VertexCount;
	for (int32 Triangle = 0; Triangle < TriangleCount; ++Triangle)
	{
		int32 Corners[3];
		FVector3f P[3];
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			Corners[Corner] = CornerVertex(Triangle * 3 + Corner);
			P[Corner] = static_cast<FVector3f>(Positions[Corners[Corner]]);
		}
		const FVector3f Edge21 = P[1] - P[2];
		const FVector3f Edge20 = P[0] - P[2];
		const FVector3f Normal = (Edge21 ^ Edge20).GetSafeNormal();
		if (bHasCoordinates)
		{
			const FVector2D T1 = Coordinates[Corners[0]];
			const FVector2D T2 = Coordinates[Corners[1]];
			const FVector2D T3 = Coordinates[Corners[2]];
			const FMatrix ParameterToLocal(
				FPlane(P[1].X - P[0].X, P[1].Y - P[0].Y, P[1].Z - P[0].Z, 0),
				FPlane(P[2].X - P[0].X, P[2].Y - P[0].Y, P[2].Z - P[0].Z, 0),
				FPlane(P[0].X, P[0].Y, P[0].Z, 0),
				FPlane(0, 0, 0, 1));
			const FMatrix ParameterToTexture(
				FPlane(T2.X - T1.X, T2.Y - T1.Y, 0, 0),
				FPlane(T3.X - T1.X, T3.Y - T1.Y, 0, 0),
				FPlane(T1.X, T1.Y, 1, 0),
				FPlane(0, 0, 0, 1));
			const FMatrix TextureToLocal = ParameterToTexture.Inverse() * ParameterToLocal;
			FaceTangentX[Triangle] = FVector4f(TextureToLocal.TransformVector(FVector(1, 0, 0)).GetSafeNormal());
			FaceTangentY[Triangle] = FVector4f(TextureToLocal.TransformVector(FVector(0, 1, 0)).GetSafeNormal());
		}
		else
		{
			FaceTangentX[Triangle] = Edge20.GetSafeNormal();
			FaceTangentY[Triangle] = (FaceTangentX[Triangle] ^ Normal).GetSafeNormal();
		}
		FaceNormals[Triangle] = Normal;
	}

	// The triangles each vertex is a corner of, grouped by vertex.
	TArray<int32> FirstCorner;
	FirstCorner.Init(0, VertexCount + 1);
	for (int32 Corner = 0; Corner < TriangleCount * 3; ++Corner) { ++FirstCorner[CornerVertex(Corner) + 1]; }
	for (int32 Vertex = 0; Vertex < VertexCount; ++Vertex) { FirstCorner[Vertex + 1] += FirstCorner[Vertex]; }
	TArray<int32> CornerTriangles;
	CornerTriangles.SetNumUninitialized(TriangleCount * 3);
	{
		TArray<int32> Cursor(FirstCorner);
		for (int32 Corner = 0; Corner < TriangleCount * 3; ++Corner) { CornerTriangles[Cursor[CornerVertex(Corner)]++] = Corner / 3; }
	}

	// Vertices by grid cell, to find the ones at the same position (FVector::Equals) without scanning them all.
	constexpr double Tolerance = UE_KINDA_SMALL_NUMBER;
	const auto CellOf = [](double Value) { return static_cast<int32>(FMath::FloorToDouble(Value)); };
	TMap<FIntVector, int32> CellFirst;
	CellFirst.Reserve(VertexCount);
	TArray<int32> CellNext;
	CellNext.SetNumUninitialized(VertexCount);
	for (int32 Vertex = 0; Vertex < VertexCount; ++Vertex)
	{
		const FVector& P = Positions[Vertex];
		int32& First = CellFirst.FindOrAdd(FIntVector(CellOf(P.X), CellOf(P.Y), CellOf(P.Z)), INDEX_NONE);
		CellNext[Vertex] = First;
		First = Vertex;
	}

	OutNormals.SetNumUninitialized(VertexCount);
	OutTangents.SetNumUninitialized(VertexCount);
	TArray<int32, TInlineAllocator<64>> Unique;
	for (int32 Vertex = 0; Vertex < VertexCount; ++Vertex)
	{
		const FVector& P = Positions[Vertex];
		// The normal smooths over every triangle with a corner at this position, each once.
		Unique.Reset();
		for (int32 X = CellOf(P.X - Tolerance); X <= CellOf(P.X + Tolerance); ++X)
		{
			for (int32 Y = CellOf(P.Y - Tolerance); Y <= CellOf(P.Y + Tolerance); ++Y)
			{
				for (int32 Z = CellOf(P.Z - Tolerance); Z <= CellOf(P.Z + Tolerance); ++Z)
				{
					const int32* First = CellFirst.Find(FIntVector(X, Y, Z));
					for (int32 Other = First ? *First : INDEX_NONE; Other != INDEX_NONE; Other = CellNext[Other])
					{
						if (!Positions[Other].Equals(P, Tolerance)) { continue; }
						for (int32 Index = FirstCorner[Other]; Index < FirstCorner[Other + 1]; ++Index) { Unique.AddUnique(CornerTriangles[Index]); }
					}
				}
			}
		}
		FVector3f TangentZ = FVector3f::ZeroVector;
		for (const int32 Triangle : Unique) { TangentZ += FaceNormals[Triangle]; }
		// The tangents average this vertex's own triangles only (a UV seam keeps its split).
		Unique.Reset();
		for (int32 Index = FirstCorner[Vertex]; Index < FirstCorner[Vertex + 1]; ++Index) { Unique.AddUnique(CornerTriangles[Index]); }
		FVector3f TangentX = FVector3f::ZeroVector;
		FVector3f TangentY = FVector3f::ZeroVector;
		for (const int32 Triangle : Unique)
		{
			TangentX += FaceTangentX[Triangle];
			TangentY += FaceTangentY[Triangle];
		}
		TangentX.Normalize();
		TangentZ.Normalize();
		OutNormals[Vertex] = static_cast<FVector>(TangentZ);
		// Gram-Schmidt X against Z, and flip Y when the cross product disagrees.
		TangentX -= TangentZ * (TangentZ | TangentX);
		TangentX.Normalize();
		const bool bFlipBitangent = ((TangentZ ^ TangentX) | TangentY) < 0.f;
		OutTangents[Vertex] = FProcMeshTangent(static_cast<FVector>(TangentX), bFlipBitangent);
	}
}

bool DecodeLevels(const TArray<uint8>& Raw, TArray<FProcMeshSection>& OutLevels)
{
	int64 Cursor = 0;
	OutLevels.Reset();
	for (int32 Level = 0; Level < MaxLevels && (Level == 0 || Cursor < Raw.Num()); ++Level)
	{
		if (Cursor + 8 > Raw.Num()) { return false; }
		const uint32 Vertices = ReadUnsigned(Raw.GetData() + Cursor);
		const uint32 Indices = ReadUnsigned(Raw.GetData() + Cursor + 4);
		Cursor += 8;
		if (!Vertices || !Indices || Indices % 3 || Vertices > 1000000 || Indices > 6000000 ||
			Cursor + Vertices * 36ull + Indices * 4ull > static_cast<uint64>(Raw.Num())) { return false; }
		FProcMeshSection& Section = OutLevels.AddDefaulted_GetRef();
		TArray<FVector> Positions;
		TArray<FVector2D> Coordinates;
		for (uint32 Index = 0; Index < Vertices; ++Index)
		{
			float Values[9] = {};
			FMemory::Memcpy(Values, Raw.GetData() + Cursor, 36); Cursor += 36;
			for (const float Value : Values) { if (!FMath::IsFinite(Value)) { return false; } }
			FProcMeshVertex& Vertex = Section.ProcVertexBuffer.AddDefaulted_GetRef();
			Vertex.Position = FVector(Values[0], Values[1], Values[2]);
			Vertex.UV0 = FVector2D(Values[3], Values[4]);
			Vertex.Color = FLinearColor(Values[5], Values[6], Values[7], Values[8]).ToFColor(true);
			Positions.Add(Vertex.Position); Coordinates.Add(Vertex.UV0);
		}
		TArray<int32> Triangles;
		for (uint32 Index = 0; Index < Indices; ++Index)
		{
			const uint32 Vertex = ReadUnsigned(Raw.GetData() + Cursor); Cursor += 4;
			if (Vertex >= Vertices) { return false; }
			Section.ProcIndexBuffer.Add(Vertex); Triangles.Add(static_cast<int32>(Vertex));
		}
		TArray<FVector> Normals;
		TArray<FProcMeshTangent> Tangents;
		CalculateBasis(Positions, Triangles, Coordinates, Normals, Tangents);
		for (int32 Index = 0; Index < Section.ProcVertexBuffer.Num(); ++Index)
		{
			Section.ProcVertexBuffer[Index].Normal = Normals[Index];
			Section.ProcVertexBuffer[Index].Tangent = Tangents[Index];
		}
	}
	return Cursor == Raw.Num();
}

void FKeyWriter::Bytes(const void* Data, int32 Size)
{
	Hash.Update(static_cast<const uint8*>(Data), Size);
}

void FKeyWriter::Word(uint32 Value)
{
	Bytes(&Value, sizeof(Value));
}

void FKeyWriter::Wide(uint64 Value)
{
	Bytes(&Value, sizeof(Value));
}

void FKeyWriter::Number(double Value)
{
	Value += 0.0;
	Bytes(&Value, sizeof(Value));
}

void FKeyWriter::Vector(const FVector& Value)
{
	Number(Value.X);
	Number(Value.Y);
	Number(Value.Z);
}

FSHAHash FKeyWriter::Finish()
{
	Hash.Final();
	FSHAHash Result;
	Hash.GetHash(Result.Hash);
	return Result;
}

static double ProjectionMultiple()
{
	const double Horizontal = 1.0 / FMath::Tan(FMath::DegreesToRadians(105.0) * .5);
	return FMath::Max(.5 * Horizontal, .5 * Horizontal * 16.0 / 9.0);
}

double ScreenSizeAt(double Radius, double Distance)
{
	return 2.0 * ProjectionMultiple() * Radius / Distance;
}

double DistanceAt(double Radius, double ScreenSize)
{
	return 2.0 * ProjectionMultiple() * Radius / ScreenSize;
}

void ForEachJob(int32 Num, TFunctionRef<void(int32 Job)> Body)
{
	ParallelFor(TEXT("DungeonGeneration"), Num, 1, Body, EParallelForFlags::Unbalanced | EParallelForFlags::BackgroundPriority);
}
}
