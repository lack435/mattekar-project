#include "AcOlthoiWideRoomGeneratorSaddle.h"

#include "AcOlthoiWideRoomGeneratorMath.h"
#include "Math/IntPoint.h"

#include <cmath>

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

namespace AcOlthoiWideRoomGenerator
{
using AcOlthoiGeneratorMath::Sum;
using AcOlthoiGeneratorMath::Min;
using AcOlthoiGeneratorMath::Max;
using AcOlthoiGeneratorMath::Power;
using AcOlthoiGeneratorMath::Sin;
using AcOlthoiGeneratorMath::Cos;
using AcOlthoiGeneratorMath::Exp;
using AcOlthoiGeneratorMath::Tau;
using AcOlthoiGeneratorMath::Pi;

static constexpr double Holes[8][4] = {{.13, .51, .045, .20}, {.29, .68, .057, .23}, {.45, .46, .052, .20},
	{.61, .72, .060, .21}, {.77, .45, .050, .19}, {.89, .70, .043, .19}, {.20, .91, .025, .10}, {.53, .94, .027, .11}};
static constexpr double Ribs[7][3] = {{.06, .020, 11.}, {.23, .023, 15.}, {.38, .021, 12.}, {.55, .025, 14.}, {.71, .018, 13.},
	{.85, .022, 11.}, {.96, .018, 8.}};
static constexpr double Roots[7][3] = {{.055, .022, .4}, {.19, .025, .65}, {.36, .028, .45}, {.52, .021, .7}, {.69, .027, .5},
	{.84, .025, .65}, {.965, .02, .4}};

static double Smoothed(double T)
{
	return T * T * (3. - 2. * T);
}

// ramp_saddle.form: the shell's along, across and height at one normalised (u, v).
static FVector Form(double U, double V)
{
	double Fade = Min(Min(1., U / .075), (1. - U) / .095);
	Fade = Max(0., Fade);
	Fade = Smoothed(Fade);
	const double Reach = 1. + .12 * Sin(U * 21. + .7) + .065 * Sin(U * 53. + 1.1);
	double Tail = Max(0., Min(1., (U - SaddleTailStart) / (1. - SaddleTailStart)));
	Tail = Smoothed(Tail);
	Fade = Power(Fade, 1. + Tail);
	const double Minimum = .12 * (1. - Tail) + .015 * Tail;
	double Across = V * (Minimum + (1. - Minimum) * Fade) * Reach;
	TArray<double, TInlineAllocator<8>> Terms;
	for (const double* Term : Roots) { Terms.Add(Term[2] * Exp(-Power((U - Term[0]) / Term[1], 2))); }
	const double RootSum = Sum(Terms);
	Across += RootSum * Power(Max(0., (V - .55) / .65), 2) * Fade;
	double Lip = 12. * Exp(-Power((V - .03) / .22, 2));
	if (V < 0.) { Lip -= 26. * Power(-V / .34, 1.5); }
	Terms.Reset();
	for (const double* Rib : Ribs) { Terms.Add(Rib[2] * Exp(-Power((U - Rib[0] - .018 * Sin(V * 3.2 + Rib[0] * 9.)) / Rib[1], 2))); }
	const double RibSum = Sum(Terms);
	Terms.Reset();
	for (const double* Hole : Holes)
	{
		const double Radius = std::sqrt(Power((U - Hole[0]) / Hole[2], 2) + Power((V - Hole[1]) / Hole[3], 2));
		Terms.Add(2.2 * Exp(-Power((Radius - 1.) / .12, 2)));
	}
	const double Rim = Sum(Terms);
	double Z = (Lip + RibSum * Max(0., 1. - V) * .55 + Rim + 1.2 * Sin(U * 39. + V * 4.)) * Fade - 4. * (1. - Fade);
	const double Bury = Max(0., Min(1., (V - 1.) / .2));
	Z -= 8. * Bury * Bury * (3. - 2. * Bury);
	return FVector(U, Across, Z);
}

static double ShellV(double V)
{
	return Min(.98, Max(.02, .04 + .92 * (V + .3) / 1.8));
}

using FKey = FIntPoint;

namespace
{
	/** A grid quad's four corners, as ramp_saddle's tuples of (i, j). */
	struct FQuad
	{
		FKey Corners[4];
	};
}

static FQuad QuadAt(const FKey& Key)
{
	return {{Key, FKey(Key.X + 1, Key.Y), FKey(Key.X + 1, Key.Y + 1), FKey(Key.X, Key.Y + 1)}};
}

// The shared kept-quad clean-up: fill diagonal-only contacts, sort, and find the open boundary.
static void Settle(TArray<FQuad>& Kept, int32 Along, int32 Across, TArray<TPair<FKey, FKey>>& OutBoundary)
{
	TSet<FKey> Active;
	for (const FQuad& Quad : Kept) { Active.Add(Quad.Corners[0]); }
	for (int32 I = 1; I < Along; ++I)
	{
		for (int32 J = 1; J < Across; ++J)
		{
			const FKey Ring[4] = {FKey(I - 1, J - 1), FKey(I, J - 1), FKey(I, J), FKey(I - 1, J)};
			const bool State[4] = {Active.Contains(Ring[0]), Active.Contains(Ring[1]), Active.Contains(Ring[2]), Active.Contains(Ring[3])};
			if ((State[0] && !State[1] && State[2] && !State[3]) || (!State[0] && State[1] && !State[2] && State[3]))
			{
				for (const FKey& Corner : Ring)
				{
					if (!Active.Contains(Corner)) { Active.Add(Corner); break; }
				}
			}
		}
	}
	TArray<FKey> Sorted = Active.Array();
	Sorted.Sort([](const FKey& A, const FKey& B) { return A.X != B.X ? A.X < B.X : A.Y < B.Y; });
	Kept.Reset();
	for (const FKey& Key : Sorted) { Kept.Add(QuadAt(Key)); }
	TArray<TPair<FKey, FKey>> Edges;
	TSet<TPair<FKey, FKey>> Known;
	for (const FQuad& Quad : Kept)
	{
		for (int32 Corner = 0; Corner < 4; ++Corner)
		{
			const TPair<FKey, FKey> Edge(Quad.Corners[Corner], Quad.Corners[(Corner + 1) % 4]);
			bool bSeen = false;
			Known.Add(Edge, &bSeen);
			if (!bSeen) { Edges.Add(Edge); }
		}
	}
	OutBoundary.Reset();
	for (const TPair<FKey, FKey>& Edge : Edges)
	{
		if (!Known.Contains(TPair<FKey, FKey>(Edge.Value, Edge.Key))) { OutBoundary.Add(Edge); }
	}
}

// Two shell sides, each face's quad in both windings and the open boundary sealed between them.
static FMesh Shell(TConstArrayView<FVector> Positions, TConstArrayView<FVector4> Colours, double Thickness, TConstArrayView<FQuad> Kept,
	TConstArrayView<TPair<FKey, FKey>> Boundary, const TMap<FKey, int32>& Indices)
{
	FMesh Result;
	const int32 Count = Positions.Num();
	for (const double Side : {1., -1.})
	{
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const FVector& Point = Positions[Index];
			Result.Vertices.Emplace(Point.X, Point.Y, Point.Z + Side * Thickness);
			Result.Uvs.Emplace(Point.X * 40., ShellV(Point.Y));
			Result.Colors.Add(Colours[Index]);
		}
	}
	for (const FQuad& Quad : Kept)
	{
		const int32 A = Indices[Quad.Corners[0]], B = Indices[Quad.Corners[1]], C = Indices[Quad.Corners[2]], D = Indices[Quad.Corners[3]];
		Result.Triangles.Append({A, C, B, A, D, C, A + Count, B + Count, C + Count, A + Count, C + Count, D + Count});
	}
	for (const TPair<FKey, FKey>& Edge : Boundary)
	{
		const int32 A = Indices[Edge.Key];
		const int32 B = Indices[Edge.Value];
		Result.Triangles.Append({A, B, B + Count, A, B + Count, A + Count});
	}
	return Result;
}

static bool OutsideHoles(double U, double V, double Scale)
{
	for (const double* Hole : Holes)
	{
		if (!(Power((U - Hole[0]) / (Hole[2] * Scale), 2) + Power((V - Hole[1]) / (Hole[3] * Scale), 2) > 1.)) { return false; }
	}
	return true;
}

static FMesh BaseMesh(int32 Level)
{
	static constexpr int32 Sizes[4][2] = {{192, 18}, {128, 14}, {80, 12}, {48, 10}};
	const int32 Along = Sizes[Level][0];
	const int32 Across = Sizes[Level][1];
	TArray<FQuad> Kept;
	for (int32 I = 0; I < Along; ++I)
	{
		for (int32 J = 0; J < Across; ++J)
		{
			const double U = (I + .5) / Along;
			const double V = -.34 + 1.54 * (J + .5) / Across;
			// all(((u-x)/rx)**2 + ((v-y)/ry)**2 > 1.), without the 1.15 widening.
			bool bClear = true;
			for (const double* Hole : Holes)
			{
				if (!(Power((U - Hole[0]) / Hole[2], 2) + Power((V - Hole[1]) / Hole[3], 2) > 1.)) { bClear = false; break; }
			}
			if (bClear) { Kept.Add(QuadAt(FKey(I, J))); }
		}
	}
	TArray<TPair<FKey, FKey>> Boundary;
	Settle(Kept, Along, Across, Boundary);
	TSet<FKey> Cut;
	for (const TPair<FKey, FKey>& Edge : Boundary)
	{
		for (const FKey& Point : {Edge.Key, Edge.Value})
		{
			if (0 < Point.X && Point.X < Along && 0 < Point.Y && Point.Y < Across) { Cut.Add(Point); }
		}
	}
	TMap<FKey, int32> Indices;
	TArray<FVector> Positions;
	for (const FQuad& Quad : Kept)
	{
		for (const FKey& Key : Quad.Corners)
		{
			if (Indices.Contains(Key)) { continue; }
			const double U = static_cast<double>(Key.X) / Along;
			double V = -.34 + 1.54 * Key.Y / Across;
			if (Cut.Contains(Key))
			{
				const double* Best = Holes[0];
				double BestScore = INFINITY;
				for (const double* Hole : Holes)
				{
					const double Score = std::fabs(Power((U - Hole[0]) / Hole[2], 2) + Power((V - Hole[1]) / Hole[3], 2) - 1.);
					if (Score < BestScore) { Best = Hole; BestScore = Score; }
				}
				if (std::fabs(U - Best[0]) < Best[2])
				{
					const double Target = Best[1] + std::copysign(Best[3] * std::sqrt(1. - Power((U - Best[0]) / Best[2], 2)), V - Best[1]);
					V = V * .4 + Target * .6;
				}
			}
			Indices.Add(Key, Positions.Num());
			Positions.Add(Form(U, V));
		}
	}
	TArray<FVector4> Colours;
	Colours.Init(FVector4(.7, .12, 1., 1.), Positions.Num());
	return Shell(Positions, Colours, 1.8, Kept, Boundary, Indices);
}

static TArray<FMesh> PlateMeshes(int32 Level)
{
	static constexpr int32 Sizes[4][2] = {{16, 20}, {12, 16}, {8, 12}, {6, 10}};
	const int32 Along = Sizes[Level][0];
	const int32 Across = Sizes[Level][1];
	TArray<FMesh> Patches;
	const double Centres[5] = {.23, .38, .55, .71, .85};
	for (int32 Index = 0; Index < 5; ++Index)
	{
		const double Centre = Centres[Index];
		const auto Coordinate = [&](double I, double J)
		{
			const double S = I / Along;
			const double T = J / Across;
			const double V = -.14 + 1.20 * T;
			double U = Centre - .030 + .069 * S + .018 * Sin(V * 3.2 + Centre * 9.);
			U += .0055 * Sin(T * 17. + Index) * S * S + .002 * Sin(T * 39. + Index * 2.);
			return FVector2D(U, V);
		};
		const auto Clear = [&](double I, double J)
		{
			const FVector2D Point = Coordinate(I, J);
			return OutsideHoles(Point.X, Point.Y, 1.15);
		};
		TArray<FQuad> Kept;
		for (int32 I = 0; I < Along; ++I)
		{
			for (int32 J = 0; J < Across; ++J)
			{
				if (Clear(I, J) && Clear(I + 1, J) && Clear(I + 1, J + 1) && Clear(I, J + 1) && Clear(I + .5, J + .5)) { Kept.Add(QuadAt(FKey(I, J))); }
			}
		}
		TArray<TPair<FKey, FKey>> Boundary;
		Settle(Kept, Along, Across, Boundary);
		TMap<FKey, int32> Indices;
		TArray<FVector> Positions;
		TArray<FVector4> Colours;
		for (const FQuad& Quad : Kept)
		{
			for (const FKey& Key : Quad.Corners)
			{
				if (Indices.Contains(Key)) { continue; }
				const double S = static_cast<double>(Key.X) / Along;
				const double T = static_cast<double>(Key.Y) / Across;
				const FVector2D Point = Coordinate(Key.X, Key.Y);
				const FVector Formed = Form(Point.X, Point.Y);
				const double Shoulder = Power(Sin(Pi * T), .35);
				const double Lift = (.8 + 4.4 * Power(1. - S, 2)) * Shoulder;
				Indices.Add(Key, Positions.Num());
				Positions.Emplace(Formed.X, Formed.Y, Formed.Z + Lift);
				Colours.Emplace(.54 + .06 * Index, .12 + .53 * Power(1. - S, 4), 1., 1.);
			}
		}
		Patches.Add(Shell(Positions, Colours, .7, Kept, Boundary, Indices));
	}
	return Patches;
}

FMesh SaddleMesh(int32 Level)
{
	TArray<FMesh> Pieces{BaseMesh(Level)};
	Pieces.Append(PlateMeshes(Level));
	int32 Total = 0;
	for (const FMesh& Piece : Pieces) { Total += Piece.Vertices.Num() / 2; }
	FMesh Result;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		for (const FMesh& Piece : Pieces)
		{
			const int32 Count = Piece.Vertices.Num() / 2;
			Result.Vertices.Append(Piece.Vertices.GetData() + Side * Count, Count);
			Result.Uvs.Append(Piece.Uvs.GetData() + Side * Count, Count);
			Result.Colors.Append(Piece.Colors.GetData() + Side * Count, Count);
		}
	}
	int32 Offset = 0;
	for (const FMesh& Piece : Pieces)
	{
		const int32 Count = Piece.Vertices.Num() / 2;
		for (const int32 Index : Piece.Triangles) { Result.Triangles.Add(Index < Count ? Offset + Index : Total + Offset + Index - Count); }
		Offset += Count;
	}
	return Result;
}

FMesh MucusMesh(int32 Level)
{
	FMesh Result;
	static constexpr int32 LensSizes[4][2] = {{10, 40}, {8, 32}, {6, 24}, {4, 16}};
	const auto Vertex = [&Result](double U, double V, double Z, double Thickness, double Pigment)
	{
		const int32 Index = Result.Vertices.Num();
		Result.Vertices.Emplace(U, V, Z);
		Result.Uvs.Emplace(U * 40., ShellV(V));
		Result.Colors.Emplace(.3, Thickness, Pigment, 0.);
		return Index;
	};
	{
		const int32 Radial = LensSizes[Level][0];
		const int32 Sides = LensSizes[Level][1];
		const double Lenses[3][4] = {{.29, .68, .055, .22}, {.61, .72, .058, .20}, {.89, .70, .040, .17}};
		for (int32 Index = 0; Index < 3; ++Index)
		{
			const double U = Lenses[Index][0], V = Lenses[Index][1], RadiusU = Lenses[Index][2], RadiusV = Lenses[Index][3];
			TArray<int32> Layers[2];
			for (int32 Layer = 0; Layer < 2; ++Layer)
			{
				const double Direction = Layer == 0 ? 1. : -1.;
				const FVector Centred = Form(U, V);
				const int32 Centre = Vertex(Centred.X, Centred.Y, Centred.Z - 2.9 + Direction * .25, .2, .3 + Index * .17);
				TArray<TArray<int32>> Rings;
				for (int32 Row = 1; Row <= Radial; ++Row)
				{
					const double R = static_cast<double>(Row) / Radial;
					TArray<int32>& Ring = Rings.AddDefaulted_GetRef();
					for (int32 Side = 0; Side < Sides; ++Side)
					{
						const double Angle = Tau * Side / Sides;
						FVector Point = Form(U + RadiusU * R * Cos(Angle), V + RadiusV * R * Sin(Angle));
						Point.Z -= 1.2 + 1.7 * (1. - R * R);
						Ring.Add(Vertex(Point.X, Point.Y, Point.Z + Direction * .25, .2 + .65 * Power(R, 4), .3 + Index * .17));
					}
				}
				for (int32 Side = 0; Side < Sides; ++Side)
				{
					const int32 A = Rings[0][Side];
					const int32 B = Rings[0][(Side + 1) % Sides];
					if (Direction > 0) { Result.Triangles.Append({Centre, B, A}); }
					else { Result.Triangles.Append({Centre, A, B}); }
				}
				for (int32 Row = 0; Row + 1 < Rings.Num(); ++Row)
				{
					for (int32 Side = 0; Side < Sides; ++Side)
					{
						const int32 A = Rings[Row][Side], D = Rings[Row][(Side + 1) % Sides];
						const int32 B = Rings[Row + 1][Side], C = Rings[Row + 1][(Side + 1) % Sides];
						if (Direction > 0) { Result.Triangles.Append({A, C, B, A, D, C}); }
						else { Result.Triangles.Append({A, B, C, A, C, D}); }
					}
				}
				Layers[Layer] = Rings.Last();
			}
			for (int32 Side = 0; Side < Sides; ++Side)
			{
				const int32 A = Layers[0][Side], B = Layers[1][Side];
				const int32 D = Layers[0][(Side + 1) % Sides], C = Layers[1][(Side + 1) % Sides];
				Result.Triangles.Append({A, C, B, A, D, C});
			}
		}
	}
	static constexpr int32 ThreadSizes[4][2] = {{16, 12}, {12, 10}, {8, 8}, {6, 6}};
	const int32 Rows = ThreadSizes[Level][0];
	const int32 Sides = ThreadSizes[Level][1];
	const double Threads[3][3] = {{.558, -.255, 19.}, {.604, -.204, 29.}, {.672, -.272, 16.}};
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const FVector Anchor = Form(Threads[Index][0], Threads[Index][1]);
		const double Length = Threads[Index][2];
		TArray<TArray<int32>> Rings;
		for (int32 Row = 0; Row <= Rows; ++Row)
		{
			const double T = static_cast<double>(Row) / Rows;
			const double Radius = (.50 + .32 * Exp(-Power((T - .92) / .10, 2))) * (.35 + .65 * (1. - T));
			TArray<int32>& Ring = Rings.AddDefaulted_GetRef();
			for (int32 Side = 0; Side < Sides; ++Side)
			{
				const double Angle = Tau * Side / Sides;
				Ring.Add(Vertex(Anchor.X + .0025 * Sin(T * 2.5 + Index) * T + Radius * Cos(Angle) / 1000.,
					Anchor.Y + .025 * Sin(Pi * T) + Radius * Sin(Angle) / 105., Anchor.Z - Length * T, .45 + .30 * T, .3 + Index * .17));
			}
		}
		for (int32 Row = 0; Row + 1 < Rings.Num(); ++Row)
		{
			for (int32 Side = 0; Side < Sides; ++Side)
			{
				const int32 A = Rings[Row][Side], D = Rings[Row][(Side + 1) % Sides];
				const int32 B = Rings[Row + 1][Side], C = Rings[Row + 1][(Side + 1) % Sides];
				Result.Triangles.Append({A, C, B, A, D, C});
			}
		}
		for (const int32 Row : {0, Rows})
		{
			double Centre[3] = {};
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				TArray<double, TInlineAllocator<16>> Values;
				for (const int32 At : Rings[Row]) { Values.Add(Result.Vertices[At][Axis]); }
				Centre[Axis] = Sum(Values) / Sides;
			}
			const int32 Middle = Vertex(Centre[0], Centre[1], Centre[2], .5, .3 + Index * .17);
			for (int32 Side = 0; Side < Sides; ++Side)
			{
				const int32 A = Rings[Row][Side];
				const int32 B = Rings[Row][(Side + 1) % Sides];
				if (Row == 0) { Result.Triangles.Append({Middle, B, A}); }
				else { Result.Triangles.Append({Middle, A, B}); }
			}
		}
	}
	return Result;
}
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
