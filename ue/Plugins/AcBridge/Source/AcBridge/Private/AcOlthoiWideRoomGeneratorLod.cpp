#include "AcOlthoiWideRoomGeneratorLod.h"

#include "AcOlthoiWideRoomGeneratorMath.h"
#include "Algo/BinarySearch.h"
#include "Math/IntVector.h"

#include <cmath>

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

namespace AcOlthoiWideRoomGenerator
{
using AcOlthoiGeneratorMath::FPythonRandom;
using AcOlthoiGeneratorMath::Max;
using AcOlthoiGeneratorMath::Min;
using AcOlthoiGeneratorMath::Power;

static constexpr double CameraFieldOfViewDegrees = 105.0;
static constexpr double ReferenceWidthPixels = 3840;
static constexpr double BudgetPixels = 2.0;
static constexpr double Percentile = .95;
static constexpr double MinimumStep = 1.25;
static constexpr double DungeonFloors[3] = {2500.0, 6000.0, 15000.0};

// lod_budget's own helpers are plain left-to-right arithmetic, not sum().
static FVector Minus(const FVector& A, const FVector& B)
{
	return FVector(A.X - B.X, A.Y - B.Y, A.Z - B.Z);
}

static double PlainDot(const FVector& A, const FVector& B)
{
	return A.X * B.X + A.Y * B.Y + A.Z * B.Z;
}

static double SquaredDistanceToTriangle(const FVector& P, const FVector& A, const FVector& B, const FVector& C)
{
	const FVector AB = Minus(B, A);
	const FVector AC = Minus(C, A);
	const FVector AP = Minus(P, A);
	const double D1 = PlainDot(AB, AP);
	const double D2 = PlainDot(AC, AP);
	if (D1 <= 0 && D2 <= 0) { return PlainDot(AP, AP); }
	const FVector BP = Minus(P, B);
	const double D3 = PlainDot(AB, BP);
	const double D4 = PlainDot(AC, BP);
	if (D3 >= 0 && D4 <= D3) { return PlainDot(BP, BP); }
	const double VC = D1 * D4 - D3 * D2;
	if (VC <= 0 && D1 >= 0 && D3 <= 0)
	{
		const double F = D1 != D3 ? D1 / (D1 - D3) : 0;
		const FVector Q = Minus(AP, FVector(AB.X * F, AB.Y * F, AB.Z * F));
		return PlainDot(Q, Q);
	}
	const FVector CP = Minus(P, C);
	const double D5 = PlainDot(AB, CP);
	const double D6 = PlainDot(AC, CP);
	if (D6 >= 0 && D5 <= D6) { return PlainDot(CP, CP); }
	const double VB = D5 * D2 - D1 * D6;
	if (VB <= 0 && D2 >= 0 && D6 <= 0)
	{
		const double F = D2 != D6 ? D2 / (D2 - D6) : 0;
		const FVector Q = Minus(AP, FVector(AC.X * F, AC.Y * F, AC.Z * F));
		return PlainDot(Q, Q);
	}
	const double VA = D3 * D6 - D5 * D4;
	if (VA <= 0 && D4 - D3 >= 0 && D5 - D6 >= 0)
	{
		const double Denominator = (D4 - D3) + (D5 - D6);
		const double F = Denominator != 0 ? (D4 - D3) / Denominator : 0;
		const FVector Q = Minus(BP, FVector((C.X - B.X) * F, (C.Y - B.Y) * F, (C.Z - B.Z) * F));
		return PlainDot(Q, Q);
	}
	const FVector Normal(AB.Y * AC.Z - AB.Z * AC.Y, AB.Z * AC.X - AB.X * AC.Z, AB.X * AC.Y - AB.Y * AC.X);
	const double Squared = PlainDot(Normal, Normal);
	if (Squared == 0) { return PlainDot(AP, AP); }
	const double Height = PlainDot(AP, Normal);
	return Height * Height / Squared;
}

static double Coordinate(const FVector& Point, int32 Axis)
{
	return Axis == 0 ? Point.X : Axis == 1 ? Point.Y : Point.Z;
}

/** lod_budget._Surface: an exact nearest-triangle search over a uniform grid, traversed as Python does. */
class FSurface final
{
public:
	explicit FSurface(TConstArrayView<FTriangle> InTriangles)
		: Triangles(InTriangles)
	{
		for (const FTriangle& Triangle : Triangles)
		{
			FBox& Box = Boxes.AddDefaulted_GetRef();
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				const double A = Coordinate(Triangle.A, Axis), B = Coordinate(Triangle.B, Axis), C = Coordinate(Triangle.C, Axis);
				Box.Low[Axis] = Min(Min(A, B), C);
				Box.High[Axis] = Max(Max(A, B), C);
			}
		}
		double High[3] = {};
		double Largest = 0.0;
		bool bFirst = true;
		for (const FTriangle& Triangle : Triangles)
		{
			for (const FVector* Point : {&Triangle.A, &Triangle.B, &Triangle.C})
			{
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					const double Value = Coordinate(*Point, Axis);
					Low[Axis] = bFirst ? Value : Min(Low[Axis], Value);
					High[Axis] = bFirst ? Value : Max(High[Axis], Value);
					Largest = bFirst && Axis == 0 ? std::fabs(Value) : Max(Largest, std::fabs(Value));
				}
				bFirst = false;
			}
		}
		double Extent = Max(Max(High[0] - Low[0], High[1] - Low[1]), High[2] - Low[2]);
		if (Extent == 0.0) { Extent = 1.0; }
		// Rounding in a squared distance grows with the coordinates' scale (see lod_budget._Surface).
		Rounding = 1e-12 * Power(Extent + Largest, 2);
		Stamps.Init(0, Triangles.Num());
		Cell = Max(Max(Extent / Max(2.0, Power(static_cast<double>(Triangles.Num()), 1.0 / 3.0)), Extent / 128), 1e-3);
		for (int32 Axis = 0; Axis < 3; ++Axis) { Size[Axis] = static_cast<int64>((High[Axis] - Low[Axis]) / Cell) + 1; }
		for (int32 Index = 0; Index < Triangles.Num(); ++Index)
		{
			const FTriangle& Triangle = Triangles[Index];
			int64 Begin[3], End[3];
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				const double A = Coordinate(Triangle.A, Axis), B = Coordinate(Triangle.B, Axis), C = Coordinate(Triangle.C, Axis);
				Begin[Axis] = CellIndex(Min(Min(A, B), C), Axis);
				End[Axis] = CellIndex(Max(Max(A, B), C), Axis);
			}
			for (int64 X = Begin[0]; X <= End[0]; ++X)
			{
				for (int64 Y = Begin[1]; Y <= End[1]; ++Y)
				{
					for (int64 Z = Begin[2]; Z <= End[2]; ++Z)
					{
						Cells.FindOrAdd(FIntVector(static_cast<int32>(X), static_cast<int32>(Y), static_cast<int32>(Z))).Add(Index);
					}
				}
			}
		}
	}

	double Distance(const FVector& Point) const
	{
		const double P[3] = {Point.X, Point.Y, Point.Z};
		const int64 Centre[3] = {CellIndex(P[0], 0), CellIndex(P[1], 1), CellIndex(P[2], 2)};
		const int64 Limit = FMath::Max3(Size[0], Size[1], Size[2]);
		double Best = INFINITY;
		// The point's own scale adds to the rounding (a sample can lie well outside the grid).
		const double PointRounding = Rounding + 1e-12 * Power(Max(Max(std::fabs(P[0]), std::fabs(P[1])), std::fabs(P[2])), 2);
		double Slack = INFINITY;
		// A per-query visit stamp stands in for Python's seen set: same skips, no allocation.
		++Query;
		for (int64 Shell = 0; Shell <= Limit; ++Shell)
		{
			// A triangle in a farther shell is at least this far from the point's cell.
			if (Shell > 1 && Best <= Power(static_cast<double>(Shell - 1) * Cell, 2)) { break; }
			if (Shell)
			{
				const double Reach = ReachOf(P, Centre, Shell);
				if (Reach > 0 && Best + Slack <= Reach * Reach) { break; }
			}
			// Only the shell's outer layer: its inside was searched by the smaller shells.
			for (int64 X = Centre[0] - Shell; X <= Centre[0] + Shell; ++X)
			{
				const bool bFaceX = X == Centre[0] - Shell || X == Centre[0] + Shell;
				for (int64 Y = Centre[1] - Shell; Y <= Centre[1] + Shell; ++Y)
				{
					TArray<int64, TInlineAllocator<64>> Depths;
					if (bFaceX || Y == Centre[1] - Shell || Y == Centre[1] + Shell)
					{
						for (int64 Z = Centre[2] - Shell; Z <= Centre[2] + Shell; ++Z) { Depths.Add(Z); }
					}
					else if (Shell)
					{
						Depths.Add(Centre[2] - Shell);
						Depths.Add(Centre[2] + Shell);
					}
					else
					{
						Depths.Add(Centre[2]);
					}
					for (const int64 Z : Depths)
					{
						const TArray<int32>* Listed = Cells.Find(FIntVector(static_cast<int32>(X), static_cast<int32>(Y), static_cast<int32>(Z)));
						if (!Listed) { continue; }
						for (const int32 Index : *Listed)
						{
							if (Stamps[Index] == Query) { continue; }
							Stamps[Index] = Query;
							const FBox& Box = Boxes[Index];
							const double DX = P[0] < Box.Low[0] ? Box.Low[0] - P[0] : P[0] > Box.High[0] ? P[0] - Box.High[0] : 0.0;
							const double DY = P[1] < Box.Low[1] ? Box.Low[1] - P[1] : P[1] > Box.High[1] ? P[1] - Box.High[1] : 0.0;
							const double DZ = P[2] < Box.Low[2] ? Box.Low[2] - P[2] : P[2] > Box.High[2] ? P[2] - Box.High[2] : 0.0;
							if (DX * DX + DY * DY + DZ * DZ > Best + Slack) { continue; }
							const FTriangle& Triangle = Triangles[Index];
							const double Squared = SquaredDistanceToTriangle(Point, Triangle.A, Triangle.B, Triangle.C);
							if (Squared < Best)
							{
								Best = Squared;
								Slack = 1e-12 * Best + PointRounding;
							}
						}
					}
				}
			}
		}
		return std::sqrt(Best);
	}

private:
	struct FBox
	{
		double Low[3] = {};
		double High[3] = {};
	};
	TConstArrayView<FTriangle> Triangles;
	TArray<FBox> Boxes;
	double Low[3] = {};
	double Rounding = 0.0;
	double Cell = 0.0;
	int64 Size[3] = {};
	TMap<FIntVector, TArray<int32>> Cells;
	mutable TArray<uint32> Stamps;
	mutable uint32 Query = 0;

	int64 CellIndex(double Value, int32 Axis) const
	{
		// max(0, min(size - 1, int((value - low) / cell))), with int() truncating toward zero.
		const double Quotient = (Value - Low[Axis]) / Cell;
		if (!(Quotient < static_cast<double>(Size[Axis] - 1))) { return Size[Axis] - 1; }
		if (Quotient <= -1.0) { return 0; }
		return FMath::Max<int64>(0, static_cast<int64>(Quotient));
	}

	double ReachOf(const double* Point, const int64* Centre, int64 Shell) const
	{
		double Reach = INFINITY;
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const int64 First = Centre[Axis] - (Shell - 1);
			const int64 Last = Centre[Axis] + (Shell - 1);
			if (First > 0) { Reach = Min(Reach, Point[Axis] - (Low[Axis] + static_cast<double>(First) * Cell)); }
			if (Last < Size[Axis] - 1) { Reach = Min(Reach, Low[Axis] + static_cast<double>(Last + 1) * Cell - Point[Axis]); }
		}
		return Reach;
	}
};

static TArray<FVector> SamplePoints(TConstArrayView<FTriangle> Triangles, int32 Count, FPythonRandom& Random)
{
	TArray<double> Running;
	double Total = 0.0;
	for (const FTriangle& Triangle : Triangles)
	{
		const FVector AB = Minus(Triangle.B, Triangle.A);
		const FVector AC = Minus(Triangle.C, Triangle.A);
		const FVector Normal(AB.Y * AC.Z - AB.Z * AC.Y, AB.Z * AC.X - AB.X * AC.Z, AB.X * AC.Y - AB.Y * AC.X);
		Total += std::sqrt(PlainDot(Normal, Normal)) * .5;
		Running.Add(Total);
	}
	TArray<FVector> Points;
	if (Total == 0.0) { return Points; }
	for (int32 Sample = 0; Sample < Count; ++Sample)
	{
		const double Target = Random.Random() * Total;
		// bisect_left: the first running total not below the target.
		const int32 Found = Algo::LowerBound(Running, Target);
		const FTriangle& Triangle = Triangles[FMath::Min(Found, Triangles.Num() - 1)];
		double U = Random.Random();
		double V = Random.Random();
		if (U + V > 1)
		{
			U = 1 - U;
			V = 1 - V;
		}
		Points.Emplace(Triangle.A.X + (Triangle.B.X - Triangle.A.X) * U + (Triangle.C.X - Triangle.A.X) * V,
			Triangle.A.Y + (Triangle.B.Y - Triangle.A.Y) * U + (Triangle.C.Y - Triangle.A.Y) * V,
			Triangle.A.Z + (Triangle.B.Z - Triangle.A.Z) * U + (Triangle.C.Z - Triangle.A.Z) * V);
	}
	return Points;
}

static double PercentileOf(TArray<double> Values)
{
	if (Values.IsEmpty()) { return 0.0; }
	Values.Sort();
	return Values[FMath::Min(Values.Num() - 1, static_cast<int32>(Values.Num() * Percentile))];
}

bool SurfaceMove(TConstArrayView<FTriangle> Fine, TConstArrayView<FTriangle> Coarse, double& OutMove, int32 Samples, uint64 Seed)
{
	if (Fine.IsEmpty() || Coarse.IsEmpty()) { return false; }
	FPythonRandom Random(Seed);
	TArray<double> Distances;
	{
		const FSurface CoarseSurface(Coarse);
		for (const FVector& Point : SamplePoints(Fine, Samples, Random)) { Distances.Add(CoarseSurface.Distance(Point)); }
	}
	const double Forward = PercentileOf(MoveTemp(Distances));
	Distances.Reset();
	{
		const FSurface FineSurface(Fine);
		for (const FVector& Point : SamplePoints(Coarse, Samples, Random)) { Distances.Add(FineSurface.Distance(Point)); }
	}
	const double Backward = PercentileOf(MoveTemp(Distances));
	OutMove = Max(Forward, Backward);
	return true;
}

TArray<double> SwapDistances(TConstArrayView<double> Moves)
{
	const double FocalPixels = ReferenceWidthPixels / 2 / std::tan(CameraFieldOfViewDegrees * (UE_DOUBLE_PI / 180.0) / 2);
	TArray<double> Distances;
	for (int32 Level = 0; Level < Moves.Num(); ++Level)
	{
		const double Floor = DungeonFloors[FMath::Min(Level, 2)];
		double Distance = Max(Moves[Level] * FocalPixels / BudgetPixels, Floor);
		if (!Distances.IsEmpty()) { Distance = Max(Distance, Distances.Last() * MinimumStep); }
		Distances.Add(Distance);
	}
	return Distances;
}

static TArray<FTriangle> TrianglesOf(const FMesh& Mesh)
{
	TArray<FTriangle> Result;
	for (int32 At = 0; At + 2 < Mesh.Triangles.Num(); At += 3)
	{
		Result.Add({Mesh.Vertices[Mesh.Triangles[At]], Mesh.Vertices[Mesh.Triangles[At + 1]], Mesh.Vertices[Mesh.Triangles[At + 2]]});
	}
	return Result;
}

bool LodPlan(TConstArrayView<FMesh> Levels, TArray<double>& OutSwaps)
{
	TArray<double> Moves;
	for (int32 Level = 0; Level + 1 < Levels.Num(); ++Level)
	{
		double Move = 0.0;
		if (!SurfaceMove(TrianglesOf(Levels[Level]), TrianglesOf(Levels[Level + 1]), Move)) { return false; }
		Moves.Add(Move);
	}
	OutSwaps = SwapDistances(Moves);
	return true;
}

bool EncodeLevels(TConstArrayView<FMesh> Levels, TArray<uint8>& OutBytes)
{
	OutBytes.Reset();
	if (Levels.Num() != 4) { return false; }
	const auto Append = [&OutBytes](const void* Data, int32 Size) { OutBytes.Append(static_cast<const uint8*>(Data), Size); };
	for (const FMesh& Mesh : Levels)
	{
		const int32 Count = Mesh.Vertices.Num();
		if (!Count || Mesh.Triangles.IsEmpty() || Mesh.Triangles.Num() % 3 ||
			Mesh.Triangles.ContainsByPredicate([Count](int32 Index) { return Index < 0 || Index >= Count; }) ||
			Mesh.Uvs.Num() != Count || Mesh.Colors.Num() != Count)
		{
			return false;
		}
		const uint32 Counts[2] = {static_cast<uint32>(Count), static_cast<uint32>(Mesh.Triangles.Num())};
		Append(Counts, sizeof(Counts));
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const double Values[9] = {Mesh.Vertices[Index].X, Mesh.Vertices[Index].Y, Mesh.Vertices[Index].Z, Mesh.Uvs[Index].X,
				Mesh.Uvs[Index].Y, Mesh.Colors[Index].X, Mesh.Colors[Index].Y, Mesh.Colors[Index].Z, Mesh.Colors[Index].W};
			for (const double Value : Values)
			{
				if (!std::isfinite(Value)) { return false; }
				const float Packed = static_cast<float>(Value);
				Append(&Packed, sizeof(Packed));
			}
		}
		for (const int32 Index : Mesh.Triangles)
		{
			const uint32 Packed = static_cast<uint32>(Index);
			Append(&Packed, sizeof(Packed));
		}
	}
	return true;
}
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
