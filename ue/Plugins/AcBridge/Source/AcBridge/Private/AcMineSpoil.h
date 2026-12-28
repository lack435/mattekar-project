#pragma once

#include "AcDarkChamber.h"
#include "AcEnvCellPatch.h"
#include "AcExcavatedPassageMesh.h"
#include "Containers/Map.h"
#include "Math/RandomStream.h"
#include "ProceduralMeshComponent.h"

namespace AcMineSpoil
{
// In the 01E7 cut the landing and the first triangle of the slope each
// own a copy of the skew lip, with opposite winding. Work from that edge
// on both sides so the roll survives independent streaming and LOD.
struct FCrest
{
	FVector Start = FVector::ZeroVector;
	FVector Along = FVector::ZeroVector;
	double Span = 0.;

	void Ease(const FVector& Local, FProcMeshVertex& Vertex) const
	{
		if (Span == 0.) { return; }
		const FVector Down = FVector::UpVector.Cross(Along);
		const double Depth = (Local - Start).Dot(Down);
		const double Across = (Local - Start).Dot(Along);
		// Pin the returns and the diagonal to the second triangle.
		const double Margin = FMath::Min(Across, Span - Across) - FMath::Abs(Depth);
		if (Margin <= 0. || FMath::Abs(Depth) >= 28.) { return; }
		const double Radius = 22. + 5. * FMath::PerlinNoise1D(Across / 72.);
		const double Weight = FMath::SmoothStep(0., 52., Margin);
		const double Reach = FMath::Max(0., 1. - FMath::Abs(Depth) / Radius);
		// A six metre drop over 8.81 m normal to the lip. The quadratic
		// meets each plane tangentially with under 5 cm lost at the top.
		constexpr double Grade = 600. / 881.;
		const double Cut = .25 * Grade * Radius * Reach * Reach * Weight;
		Vertex.Position.Z -= Cut;
		Vertex.UV1.X -= Cut / 100.;
		const FVector Half = FVector::UpVector + Down * (.5 * Grade);
		const FVector Slope = Vertex.Normal / Vertex.Normal.Z;
		Vertex.Normal = FMath::Lerp(Slope, Half, Reach * Weight).GetSafeNormal();
		Vertex.Tangent = FProcMeshTangent(AcEnvCellPatch::Along(Vertex.Normal), false);
	}
};

inline FCrest FindCrest(uint32 Shape, TConstArrayView<FVector> Points)
{
	if (Shape != 0x01E70001 && Shape != 0x01E70002) { return {}; }
	for (int32 Index = 0; Index < Points.Num(); ++Index)
	{
		FVector A = Points[Index];
		FVector B = Points[(Index + 1) % Points.Num()];
		if (A.Y > -300. || B.Y > -300. || FMath::Abs(A.Z) > .1 || FMath::Abs(B.Z) > .1 ||
			FMath::Abs(FVector::Dist(A, B) - 594.) > 2.) { continue; }
		if (A.X > B.X) { Swap(A, B); }
		return {A, (B - A).GetSafeNormal2D(), FVector::Dist2D(A, B)};
	}
	return {};
}

// Use the same low relief on both sides of a retail triangle and across
// rotated cells. Leave the entrance, the wall seat and the open lane alone.
inline double Runoff(const FVector2D& Point, const AcDarkChamber::FPanel* Foot)
{
	const double Drift = FMath::PerlinNoise2D(Point / 146.);
	const double Furrow = FMath::PerlinNoise2D(Point / 56. + FVector2D(Drift, -.6 * Drift));
	const double Grit = FMath::PerlinNoise2D(Point / 28.);
	double Height = 6. * Drift + 5. * Furrow + 2.5 * Grit;
	if (Foot)
	{
		// Comb the spoil downhill. The streaks widen and break up where
		// the soil runs onto the walk. Ease out before the next bank.
		const FVector Delta = FVector(Point, 0.) - Foot->Base;
		const double Depth = Delta.Dot(Foot->Normal);
		const double Across = Delta.Dot(FVector::UpVector.Cross(Foot->Normal));
		const double Width = 39. + 25. * (1. - FMath::SmoothStep(-90., 58., Depth));
		const double Rill = FMath::PerlinNoise2D(FVector2D((Across + 32. * Drift) / Width, Depth / 236.));
		const double Mask = 1. - FMath::SmoothStep(.61, 1., FMath::Abs(Across) / Foot->HalfWidth);
		Height += Mask * (1. - FMath::SmoothStep(120., 267., Depth)) * (9. * Rill + 1.5);
	}
	return Height;
}

inline void Shape(const AcDarkChamber::FTile& Tile, const FVector& Point, double Edge, double Door,
	FProcMeshVertex& Vertex)
{
	if (Tile.Panels.IsEmpty() || Point.Z >= 300. || Door <= 0. || (Point.Z < 1. && Edge >= 148.)) { return; }
	const FVector2D Plane(Point.X, Point.Y);
	const double Flow = FMath::PerlinNoise2D(Plane / 92.);
	const double Spread = 1. - FMath::SmoothStep(0., 93. + 51. * Flow, Edge);
	const double Weight = FMath::SmoothStep(0., 134., Door) * (1. - FMath::SmoothStep(213., 300., Point.Z));
	const double Body = FMath::SmoothStep(0., 58., Point.Z);
	const double Loose = Weight * FMath::Max(Body, Spread);
	if (Loose <= 0.) { return; }

	// Ease the sharp crests and fill the crease against the walk. The
	// underlying bank is climbable, so take only a few cm off its ridges.
	FVector Normal = Vertex.Normal;
	double Distance = Edge;
	const double Shoulder = Tile.BlendWalkFolds(Point, Normal, Distance, true);
	const AcDarkChamber::FPanel* Foot = nullptr;
	double Best = 268.;
	for (const AcDarkChamber::FPanel& Panel : Tile.Panels)
	{
		const FVector Delta = Point - Panel.Base;
		const double Depth = Delta.Dot(Panel.Normal);
		const double Across = Delta.Dot(FVector::UpVector.Cross(Panel.Normal));
		if (FMath::Abs(Depth) < Best && FMath::Abs(Across) < Panel.HalfWidth && Panel.HalfWidth > 84.)
		{
			Foot = &Panel;
			Best = FMath::Abs(Depth);
		}
	}
	const double Drift = Runoff(Plane, Foot);
	const double Lift = FMath::Clamp(Drift + Spread * (3.8 + 2.6 * Flow) - Shoulder * 3., -2.4, 5.2);
	Vertex.Position.Z += Lift * Loose;
	Vertex.UV1.X += Lift * Loose / 100.;
	const FVector2D X(9., 0.);
	const FVector2D Y(0., 9.);
	const FVector Slope(Runoff(Plane - X, Foot) - Runoff(Plane + X, Foot),
		Runoff(Plane - Y, Foot) - Runoff(Plane + Y, Foot), 0.);
	Normal = FMath::Lerp(Vertex.Normal, Normal, Weight);
	Vertex.Normal = (Normal + Tile.Frame.InverseTransformVectorNoScale(Slope) * (Loose * Normal.Z / 18.)).GetSafeNormal();
	Vertex.Tangent = FProcMeshTangent(AcEnvCellPatch::Along(Vertex.Normal), false);
	// Light fines spill over the tread in uneven lobes.
	const double Grain = Vertex.Color.A + Loose * (33. + 11. * Drift + 48. * Flow);
	Vertex.UV1.Y = FMath::Max(Vertex.UV1.Y, Loose * .45 * (1. - FMath::SmoothStep(-6., .2, Drift)));
	Vertex.Color.A = FMath::Clamp(FMath::RoundToInt(Grain), 0, 255);
	// Blue carries inverse gravel coverage from the slide to the walk.
	const double Deposit = Loose * FMath::Clamp(.64 + .39 * Flow + .16 * Spread - .045 * Drift, 0., 1.);
	Vertex.Color.B = FMath::RoundToInt(255. * (1. - Deposit));
}

// Seat each clump on the actual triangles at this detail level. The
// coarse rings can be several centimetres away from the fine surface.
inline bool Seat(const FProcMeshSection& Level, TConstArrayView<int32> Faces, FVector& Point, FVector& OutNormal)
{
	for (const int32 Index : Faces)
	{
		const FVector& A = Level.ProcVertexBuffer[Level.ProcIndexBuffer[Index]].Position;
		const FVector& B = Level.ProcVertexBuffer[Level.ProcIndexBuffer[Index + 1]].Position;
		const FVector& C = Level.ProcVertexBuffer[Level.ProcIndexBuffer[Index + 2]].Position;
		if (Point.X < FMath::Min3(A.X, B.X, C.X) || Point.X > FMath::Max3(A.X, B.X, C.X) ||
			Point.Y < FMath::Min3(A.Y, B.Y, C.Y) || Point.Y > FMath::Max3(A.Y, B.Y, C.Y)) { continue; }
		const FVector Face = (C - A).Cross(B - A);
		if (Face.Z <= .01) { continue; }
		const FVector Delta = Point - A;
		const double U = (C - A).Cross(Delta).Z / Face.Z;
		const double V = Delta.Cross(B - A).Z / Face.Z;
		if (U < 0. || V < 0. || U + V > 1.) { continue; }
		Point.Z = A.Z + U * (B.Z - A.Z) + V * (C.Z - A.Z);
		OutNormal = Face.GetSafeNormal();
		return Point.Z < 223. && OutNormal.Z > .48;
	}
	return false;
}

// Round the shared edges of the same fragment used in distant views.
// Keep the original corners and chip the new surface at each finer scale.
inline void RefineStone(FProcMeshSection& Level, int32 Start, int32 FirstIndex, int32 Passes, uint32 Seed)
{
	FRandomStream Weathering(Seed);
	TMap<uint64, uint32> Edges;
	for (int32 Pass = 0; Pass < Passes; ++Pass)
	{
		Edges.Reset();
		const auto Midpoint = [&](uint32 A, uint32 B)
		{
			const uint64 Key = (uint64(FMath::Min(A, B)) << 32) | FMath::Max(A, B);
			if (const uint32* Found = Edges.Find(Key)) { return *Found; }
			const FProcMeshVertex& Left = Level.ProcVertexBuffer[A];
			const FProcMeshVertex& Right = Level.ProcVertexBuffer[B];
			const FVector Span = Right.Position - Left.Position;
			const FVector Normal = (Left.Normal + Right.Normal).GetSafeNormal();
			const double Length = Span.Size();
			const double Bulge = FMath::Clamp(Span.Dot(Right.Normal - Left.Normal) * .115, 0., Length * .15);
			const FVector Point = (Left.Position + Right.Position) * .5 +
				Normal * (Bulge + Length * Weathering.FRandRange(-.055f, .043f));
			const uint32 Id = Level.ProcVertexBuffer.AddDefaulted();
			Level.ProcVertexBuffer[Id].Position = Point;
			Edges.Add(Key, Id);
			return Id;
		};
		const int32 End = Level.ProcIndexBuffer.Num();
		for (int32 I = FirstIndex; I < End; I += 3)
		{
			const uint32 A = Level.ProcIndexBuffer[I], B = Level.ProcIndexBuffer[I + 1], C = Level.ProcIndexBuffer[I + 2];
			const uint32 AB = Midpoint(A, B), BC = Midpoint(B, C), CA = Midpoint(C, A);
			Level.ProcIndexBuffer[I + 1] = AB;
			Level.ProcIndexBuffer[I + 2] = CA;
			Level.ProcIndexBuffer.Append({AB, B, BC, CA, BC, C, AB, BC, CA});
		}

		for (int32 I = Start; I < Level.ProcVertexBuffer.Num(); ++I)
		{
			Level.ProcVertexBuffer[I].Normal = FVector::ZeroVector;
		}
		for (int32 I = FirstIndex; I < Level.ProcIndexBuffer.Num(); I += 3)
		{
			FProcMeshVertex& A = Level.ProcVertexBuffer[Level.ProcIndexBuffer[I]];
			FProcMeshVertex& B = Level.ProcVertexBuffer[Level.ProcIndexBuffer[I + 1]];
			FProcMeshVertex& C = Level.ProcVertexBuffer[Level.ProcIndexBuffer[I + 2]];
			const FVector Face = (C.Position - A.Position).Cross(B.Position - A.Position).GetSafeNormal();
			A.Normal += Face;
			B.Normal += Face;
			C.Normal += Face;
		}
		for (int32 I = Start; I < Level.ProcVertexBuffer.Num(); ++I)
		{
			Level.ProcVertexBuffer[I].Normal.Normalize();
		}
	}
}

inline void Scatter(const AcDarkChamber::FTile& Tile, TArray<FProcMeshSection>& Levels)
{
	for (int32 Detail = 0; Detail < Levels.Num(); ++Detail)
	{
		FProcMeshSection& Level = Levels[Detail];
		// The ten metre tiles have thousands of faces. Only search the
		// metre-wide strip under each crumb, excluding the crumbs themselves.
		const auto Strip = [](double Y) { return FMath::Clamp(FMath::FloorToInt(Y * .01) + 5, 0, 9); };
		TArray<int32> Strips[10];
		for (int32 I = 0; I < Level.ProcIndexBuffer.Num(); I += 3)
		{
			const FVector& A = Level.ProcVertexBuffer[Level.ProcIndexBuffer[I]].Position;
			const FVector& B = Level.ProcVertexBuffer[Level.ProcIndexBuffer[I + 1]].Position;
			const FVector& C = Level.ProcVertexBuffer[Level.ProcIndexBuffer[I + 2]].Position;
			if (FMath::Min3(A.Z, B.Z, C.Z) >= 223.) { continue; }
			const int32 Last = Strip(FMath::Max3(A.Y, B.Y, C.Y));
			for (int32 Row = Strip(FMath::Min3(A.Y, B.Y, C.Y)); Row <= Last; ++Row) { Strips[Row].Add(I); }
		}
		for (const AcDarkChamber::FPanel& Foot : Tile.Panels)
		{
			if (Foot.HalfWidth < 84.) { continue; }
			FRandomStream Random(GetTypeHash(FIntPoint(FMath::RoundToInt(Foot.Base.X), FMath::RoundToInt(Foot.Base.Y))));
			const FVector Along = FVector::UpVector.Cross(Foot.Normal);
			// A few short fans of larger clods grading down to crumbs.
			for (double Run = 68.; Run < Foot.HalfWidth * 2.; Run += Random.FRandRange(98.f, 223.f))
			{
				const FVector Base = Foot.Base + Along * (Run - Foot.HalfWidth);
				const double Drift = Random.FRandRange(-48.f, 48.f);
				const double Width = Random.FRandRange(15.f, 41.f);
				const int32 Count = Random.RandRange(18, 33);
				const double Pocket = Random.FRandRange(.12f, .82f);
				const int32 Rocks = Random.RandRange(2, 5);
				for (int32 Index = 0; Index < Count; ++Index)
				{
					// Keep larger rocks in pockets on the slope, above the walk.
					const bool bRock = Index < Rocks;
					const double Travel = bRock ? Pocket + Random.FRandRange(-.14f, .14f) : Random.FRandRange(-1.f, 1.f);
					const double Across = Width * Random.FRandRange(-1.f, 1.f);
					const FVector Sample = Base + Along * (Across + Drift * Travel) + Foot.Normal * (Travel > 0. ? Travel * 316. : Travel * 94.);
					const double Radius = bRock ? Random.FRandRange(12.f, 25.f) :
						Random.FRandRange(2.4f, 12.f) * (1. - .51 * FMath::Abs(Travel));
					const uint32 Seed = Random.GetUnsignedInt();
					FVector Local = Tile.Frame.InverseTransformPosition(Sample);
					if (Radius < 1.4 + Detail * 2. || FMath::Max(FMath::Abs(Local.X), FMath::Abs(Local.Y)) >= 500. ||
						Tile.BankMouthDistance(Sample) < 72.) { continue; }
					FVector Normal = FVector::UpVector;
					if (!Seat(Level, Strips[Strip(Local.Y)], Local, Normal) || (bRock && Local.Z < 26.)) { continue; }
					const FQuat Turn = FQuat::FindBetweenNormals(FVector::UpVector, Normal);
					const int32 Start = Level.ProcVertexBuffer.Num();
					const int32 FirstIndex = Level.ProcIndexBuffer.Num();
					AcExcavatedPassageMesh::AddStone(Level, Local, Radius, Seed, false);
					const int32 Passes = (bRock ? 2 : (Radius >= 5. ? 1 : 0)) - Detail;
					if (Passes > 0) { RefineStone(Level, Start, FirstIndex, Passes, Seed); }
					for (int32 I = Start; I < Level.ProcVertexBuffer.Num(); ++I)
					{
						FProcMeshVertex& Vertex = Level.ProcVertexBuffer[I];
						FVector Offset = Vertex.Position - Local;
						if (bRock)
						{
							Offset.Z *= .76;
							Vertex.Normal.Z /= .76;
							Vertex.Normal.Normalize();
						}
						Vertex.Position = Local + Turn.RotateVector(Offset) - Normal * (Radius * .12);
						Vertex.Normal = Turn.RotateVector(Vertex.Normal);
						Vertex.Tangent = FProcMeshTangent(AcEnvCellPatch::Along(Vertex.Normal), false);
						const FVector P = Tile.Frame.TransformPosition(Vertex.Position);
						Vertex.UV0 = FVector2D(.92388 * P.X - .38268 * P.Y, .38268 * P.X + .92388 * P.Y) / 100.;
						Vertex.UV1 = FVector2D(P.Z / 100., .65 * (1. - FMath::SmoothStep(.05, .44, Offset.Z / Radius)));
						// Zero course marks a loose rock. One tint per stone.
						Vertex.Color = FColor(0, 0, 0, 32 + Seed % 222);
						Level.SectionLocalBox += Vertex.Position;
					}
				}
			}
		}
	}
}
}
