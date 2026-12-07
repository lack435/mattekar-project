#include "AcRestoredPartRounding.h"

namespace
{
// A position (and optionally normal) quantized for exact-match keys: positions to 1e-4 cm,
// normals to 1e-3.
struct FAcRoundingKey
{
	int32 Values[6] = {};

	bool operator==(const FAcRoundingKey& Other) const
	{
		return FMemory::Memcmp(Values, Other.Values, sizeof(Values)) == 0;
	}
	friend uint32 GetTypeHash(const FAcRoundingKey& Key)
	{
		return FCrc::MemCrc32(Key.Values, sizeof(Key.Values));
	}
};

}

static FAcRoundingKey AcRoundingPositionKey(const FVector3f& Position)
{
	FAcRoundingKey Key;
	Key.Values[0] = FMath::RoundToInt(Position.X * 1.0e4f);
	Key.Values[1] = FMath::RoundToInt(Position.Y * 1.0e4f);
	Key.Values[2] = FMath::RoundToInt(Position.Z * 1.0e4f);
	return Key;
}

static FAcRoundingKey AcRoundingSmoothKey(const FVector3f& Position, const FVector3f& Normal)
{
	FAcRoundingKey Key = AcRoundingPositionKey(Position);
	Key.Values[3] = FMath::RoundToInt(Normal.X * 1.0e3f);
	Key.Values[4] = FMath::RoundToInt(Normal.Y * 1.0e3f);
	Key.Values[5] = FMath::RoundToInt(Normal.Z * 1.0e3f);
	return Key;
}

namespace
{
// An unordered pair of keys: an edge.
struct FAcRoundingEdge
{
	FAcRoundingKey A;
	FAcRoundingKey B;

	static FAcRoundingEdge Make(const FAcRoundingKey& First, const FAcRoundingKey& Second)
	{
		return FMemory::Memcmp(First.Values, Second.Values, sizeof(First.Values)) <= 0
			? FAcRoundingEdge{First, Second} : FAcRoundingEdge{Second, First};
	}
	bool operator==(const FAcRoundingEdge& Other) const { return A == Other.A && B == Other.B; }
	friend uint32 GetTypeHash(const FAcRoundingEdge& Edge) { return HashCombine(GetTypeHash(Edge.A), GetTypeHash(Edge.B)); }
};

// A PN triangle: a cubic Bezier patch over one source triangle, flat along hard edges.
struct FAcPnPatch
{
	FVector3f P1, P2, P3, N1, N2, N3;
	FVector3f B210, B120, B021, B012, B102, B201, B111;
	float Area = 0.0f;

	static FVector3f Control(const FVector3f& Pi, const FVector3f& Pj, const FVector3f& Ni, bool bCurved)
	{
		if (!bCurved)
		{
			return Pi + (Pj - Pi) / 3.0f;
		}
		const float Length = (Pj - Pi).Size();
		const float W = FMath::Clamp(FVector3f::DotProduct(Pj - Pi, Ni),
			-AcRestoredPartRounding::BulgeCap * Length, AcRestoredPartRounding::BulgeCap * Length);
		return (2.0f * Pi + Pj - W * Ni) / 3.0f;
	}

	FAcPnPatch(const FVector3f& InP1, const FVector3f& InP2, const FVector3f& InP3,
		const FVector3f& InN1, const FVector3f& InN2, const FVector3f& InN3, bool bC12, bool bC23, bool bC31)
		: P1(InP1), P2(InP2), P3(InP3), N1(InN1), N2(InN2), N3(InN3)
	{
		B210 = Control(P1, P2, N1, bC12); B120 = Control(P2, P1, N2, bC12);
		B021 = Control(P2, P3, N2, bC23); B012 = Control(P3, P2, N3, bC23);
		B102 = Control(P3, P1, N3, bC31); B201 = Control(P1, P3, N1, bC31);
		const FVector3f E = (B210 + B120 + B021 + B012 + B102 + B201) / 6.0f;
		const FVector3f V = (P1 + P2 + P3) / 3.0f;
		B111 = E + (E - V) / 2.0f;
		Area = 0.5f * FVector3f::CrossProduct(P2 - P1, P3 - P1).Size();
	}

	void Evaluate(float U, float V, float W, FVector3f& OutPosition, FVector3f& OutLinear, FVector3f& OutNormal) const
	{
		OutPosition = P1 * (U * U * U) + P2 * (V * V * V) + P3 * (W * W * W)
			+ B210 * (3 * U * U * V) + B120 * (3 * U * V * V)
			+ B201 * (3 * U * U * W) + B021 * (3 * V * V * W)
			+ B102 * (3 * U * W * W) + B012 * (3 * V * W * W)
			+ B111 * (6 * U * V * W);
		OutLinear = P1 * U + P2 * V + P3 * W;
		OutNormal = (N1 * U + N2 * V + N3 * W).GetSafeNormal();
	}
};

}

int32 AcRestoredPartRounding::LevelFor(int32 SourceTriangles)
{
	if (SourceTriangles <= 0)
	{
		return 1;
	}
	const int32 Level = FMath::FloorToInt(FMath::Sqrt(static_cast<float>(TriangleBudget) / SourceTriangles));
	return FMath::Clamp(Level, 1, 4);
}

void AcRestoredPartRounding::Round(const FAcRuntimeStaticMeshData& In, int32 Level, FAcRuntimeStaticMeshData& Out)
{
	Out = FAcRuntimeStaticMeshData();
	Level = FMath::Clamp(Level, 1, 4);
	const TArray<FAcRuntimeStaticMeshVertex>& Vertices = In.Vertices;
	const int32 TriangleCount = In.Indices.Num() / 3;
	TArray<uint32> TriangleSurface;
	TriangleSurface.SetNumZeroed(TriangleCount);
	for (const FAcRuntimeStaticMeshSection& Section : In.Sections)
	{
		for (uint32 Triangle = Section.FirstIndex / 3; Triangle < (Section.FirstIndex + Section.IndexCount) / 3; ++Triangle)
		{
			if (TriangleSurface.IsValidIndex(Triangle))
			{
				TriangleSurface[Triangle] = Section.SurfaceId;
			}
		}
	}

	// An edge curves only when two triangles share it with matching normals (a smooth seam), it is
	// interior (exactly two triangles on its positions), and its normals sit within the gate.
	TMap<FAcRoundingEdge, int32> SmoothCount;
	TMap<FAcRoundingEdge, int32> PositionCount;
	auto Corner = [&In](int32 Triangle, int32 Index) { return In.Indices[Triangle * 3 + Index]; };
	for (int32 Triangle = 0; Triangle < TriangleCount; ++Triangle)
	{
		for (int32 Edge = 0; Edge < 3; ++Edge)
		{
			const FAcRuntimeStaticMeshVertex& A = Vertices[Corner(Triangle, Edge)];
			const FAcRuntimeStaticMeshVertex& B = Vertices[Corner(Triangle, (Edge + 1) % 3)];
			++SmoothCount.FindOrAdd(FAcRoundingEdge::Make(AcRoundingSmoothKey(A.Position, A.Normal), AcRoundingSmoothKey(B.Position, B.Normal)));
			++PositionCount.FindOrAdd(FAcRoundingEdge::Make(AcRoundingPositionKey(A.Position), AcRoundingPositionKey(B.Position)));
		}
	}
	const float Gate = FMath::Cos(FMath::DegreesToRadians(GateDegrees));
	auto Curved = [&](uint32 IndexA, uint32 IndexB)
	{
		const FAcRuntimeStaticMeshVertex& A = Vertices[IndexA];
		const FAcRuntimeStaticMeshVertex& B = Vertices[IndexB];
		return SmoothCount.FindRef(FAcRoundingEdge::Make(AcRoundingSmoothKey(A.Position, A.Normal), AcRoundingSmoothKey(B.Position, B.Normal))) >= 2 &&
			PositionCount.FindRef(FAcRoundingEdge::Make(AcRoundingPositionKey(A.Position), AcRoundingPositionKey(B.Position))) == 2 &&
			FVector3f::DotProduct(A.Normal, B.Normal) > Gate;
	};

	TArray<FAcPnPatch> Patches;
	Patches.Reserve(TriangleCount);
	TArray<float> Bulge;
	Bulge.SetNumZeroed(TriangleCount);
	for (int32 Triangle = 0; Triangle < TriangleCount; ++Triangle)
	{
		const uint32 I = Corner(Triangle, 0), J = Corner(Triangle, 1), K = Corner(Triangle, 2);
		const FAcPnPatch& Patch = Patches.Emplace_GetRef(Vertices[I].Position, Vertices[J].Position, Vertices[K].Position,
			Vertices[I].Normal, Vertices[J].Normal, Vertices[K].Normal, Curved(I, J), Curved(J, K), Curved(K, I));
		float Sum = 0.0f;
		int32 Count = 0;
		for (int32 A = 0; A <= Level; ++A)
		{
			for (int32 B = 0; B <= Level - A; ++B)
			{
				FVector3f Position, Linear, Normal;
				Patch.Evaluate(A / static_cast<float>(Level), B / static_cast<float>(Level),
					(Level - A - B) / static_cast<float>(Level), Position, Linear, Normal);
				Sum += FVector3f::DotProduct(Position - Linear, Normal);
				++Count;
			}
		}
		Bulge[Triangle] = Sum / Count;
	}
	// Each corner sinks by the area-weighted mean bulge of the patches around it; interior points
	// interpolate the corner offsets, so the correction stays continuous.
	TMap<FAcRoundingKey, TPair<double, double>> Accumulated;
	for (int32 Triangle = 0; Triangle < TriangleCount; ++Triangle)
	{
		for (int32 Index = 0; Index < 3; ++Index)
		{
			TPair<double, double>& Entry = Accumulated.FindOrAdd(AcRoundingPositionKey(Vertices[Corner(Triangle, Index)].Position));
			Entry.Key += Bulge[Triangle] * Patches[Triangle].Area;
			Entry.Value += Patches[Triangle].Area;
		}
	}
	auto Sink = [&](uint32 Vertex)
	{
		const TPair<double, double>& Entry = Accumulated.FindChecked(AcRoundingPositionKey(Vertices[Vertex].Position));
		return Entry.Value > 1.0e-12 ? static_cast<float>(Entry.Key / Entry.Value) : 0.0f;
	};

	// Emit every patch's grid, welding equal corners, grouped by surface.
	TMap<uint32, TArray<uint32>> BySurface;
	TMap<FAcRoundingKey, TArray<int32>> WeldBuckets;
	auto Weld = [&](const FVector3f& Position, const FVector3f& Normal, const FVector2f& Uv) -> uint32
	{
		TArray<int32>& Bucket = WeldBuckets.FindOrAdd(AcRoundingPositionKey(Position));
		for (const int32 Existing : Bucket)
		{
			const FAcRuntimeStaticMeshVertex& Vertex = Out.Vertices[Existing];
			if (Vertex.Position == Position && Vertex.Normal == Normal && Vertex.Uv == Uv)
			{
				return Existing;
			}
		}
		const int32 Added = Out.Vertices.Add({Position, Normal, Uv});
		Bucket.Add(Added);
		return Added;
	};
	TArray<uint32> Grid;
	Grid.SetNumUninitialized((Level + 1) * (Level + 1));
	for (int32 Triangle = 0; Triangle < TriangleCount; ++Triangle)
	{
		const uint32 I = Corner(Triangle, 0), J = Corner(Triangle, 1), K = Corner(Triangle, 2);
		const float S1 = Sink(I), S2 = Sink(J), S3 = Sink(K);
		for (int32 A = 0; A <= Level; ++A)
		{
			for (int32 B = 0; B <= Level - A; ++B)
			{
				const float U = A / static_cast<float>(Level), V = B / static_cast<float>(Level), W = (Level - A - B) / static_cast<float>(Level);
				FVector3f Position, Linear, Normal;
				Patches[Triangle].Evaluate(U, V, W, Position, Linear, Normal);
				Position -= Normal * (U * S1 + V * S2 + W * S3);
				const FVector2f Uv = Vertices[I].Uv * U + Vertices[J].Uv * V + Vertices[K].Uv * W;
				Grid[A * (Level + 1) + B] = Weld(Position, Normal, Uv);
			}
		}
		TArray<uint32>& Run = BySurface.FindOrAdd(TriangleSurface[Triangle]);
		for (int32 A = 0; A < Level; ++A)
		{
			for (int32 B = 0; B < Level - A; ++B)
			{
				Run.Append({Grid[A * (Level + 1) + B], Grid[(A + 1) * (Level + 1) + B], Grid[A * (Level + 1) + B + 1]});
				if (A + B < Level - 1)
				{
					Run.Append({Grid[(A + 1) * (Level + 1) + B], Grid[(A + 1) * (Level + 1) + B + 1], Grid[A * (Level + 1) + B + 1]});
				}
			}
		}
	}
	BySurface.KeySort(TLess<uint32>());
	for (const TPair<uint32, TArray<uint32>>& Run : BySurface)
	{
		Out.Sections.Add({Run.Key, static_cast<uint32>(Out.Indices.Num()), static_cast<uint32>(Run.Value.Num())});
		Out.Indices.Append(Run.Value);
	}
}
