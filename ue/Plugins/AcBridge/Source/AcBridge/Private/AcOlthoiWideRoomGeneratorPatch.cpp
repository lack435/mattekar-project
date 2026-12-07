#include "AcOlthoiWideRoomGeneratorPatch.h"

#include "AcOlthoiWideRoomGeneratorMath.h"

#include <cmath>

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

namespace AcOlthoiWideRoomGenerator
{
using AcOlthoiGeneratorMath::Cross;
using AcOlthoiGeneratorMath::Distance2;
using AcOlthoiGeneratorMath::Dot;
using AcOlthoiGeneratorMath::Max;
using AcOlthoiGeneratorMath::Min;
using AcOlthoiGeneratorMath::RoundTo;
using AcOlthoiGeneratorMath::Sum;

bool Rotate(const FVector& Point, const FPythonQuat& Rotation, FVector& OutPoint)
{
	const double Length = std::sqrt(Rotation.W * Rotation.W + Rotation.X * Rotation.X + Rotation.Y * Rotation.Y + Rotation.Z * Rotation.Z);
	if (!std::isfinite(Length) || Length < 1e-8) { return false; }
	const double W = Rotation.W / Length;
	const FVector Q(Rotation.X / Length, Rotation.Y / Length, Rotation.Z / Length);
	const FVector Product = Cross(Q, Point);
	const FVector Twice(2 * Product.X, 2 * Product.Y, 2 * Product.Z);
	const FVector Second = Cross(Q, Twice);
	OutPoint = FVector(Point.X + W * Twice.X + Second.X, Point.Y + W * Twice.Y + Second.Y, Point.Z + W * Twice.Z + Second.Z);
	return true;
}

TArray<FVector2D> Clip(TArray<FVector2D> Polygon, TConstArrayView<FVector2D> Border)
{
	for (int32 Edge = 0; Edge < Border.Num(); ++Edge)
	{
		if (Polygon.IsEmpty()) { break; }
		const FVector2D A = Border[Edge];
		const FVector2D B = Border[(Edge + 1) % Border.Num()];
		const auto Distance = [&A, &B](const FVector2D& P) { return (B.X - A.X) * (P.Y - A.Y) - (B.Y - A.Y) * (P.X - A.X); };
		TArray<FVector2D> Result;
		FVector2D Previous = Polygon.Last();
		double Before = Distance(Previous);
		for (const FVector2D& Current : Polygon)
		{
			const double After = Distance(Current);
			if ((Before >= -1e-8) != (After >= -1e-8))
			{
				const double Alpha = Before / (Before - After);
				Result.Emplace(Previous.X + (Current.X - Previous.X) * Alpha, Previous.Y + (Current.Y - Previous.Y) * Alpha);
			}
			if (After >= -1e-8) { Result.Add(Current); }
			Previous = Current;
			Before = After;
		}
		Polygon = MoveTemp(Result);
	}
	return Polygon;
}

double Area(TConstArrayView<FVector2D> Polygon)
{
	TArray<double, TInlineAllocator<32>> Terms;
	for (int32 Index = 0; Index < Polygon.Num(); ++Index)
	{
		const FVector2D& A = Polygon[Index];
		const FVector2D& B = Polygon[(Index + 1) % Polygon.Num()];
		Terms.Add(A.X * B.Y - A.Y * B.X);
	}
	return Sum(Terms) * .5;
}

FVector FPatch::World(const FVector& Point) const
{
	FVector Rotated{ForceInit};
	Rotate(Point, Rotation, Rotated);
	return FVector((Rotated.X + Position.X) * 100, (Rotated.Y + Position.Y) * 100, (Rotated.Z + Position.Z) * 100);
}

static bool IsConvexInward(TConstArrayView<FVector2D> Outline)
{
	if (Outline.Num() < 3 || Area(Outline) <= 1e-8) { return false; }
	for (const FVector2D& Point : Outline)
	{
		if (!std::isfinite(Point.X) || !std::isfinite(Point.Y)) { return false; }
	}
	for (int32 Edge = 0; Edge < Outline.Num(); ++Edge)
	{
		const FVector2D& A = Outline[Edge];
		const FVector2D& B = Outline[(Edge + 1) % Outline.Num()];
		for (const FVector2D& P : Outline)
		{
			if ((B.X - A.X) * (P.Y - A.Y) - (B.Y - A.Y) * (P.X - A.X) < -1e-5) { return false; }
		}
	}
	return true;
}

bool Describe(TConstArrayView<FRow> Rows, TConstArrayView<uint32> RampCells, TArray<FPatch>& OutPatches, FString& OutError)
{
	OutPatches.Reset();
	for (const FRow& Row : Rows)
	{
		const bool bRamp = RampCells.Contains(Row.Cell);
		for (const FAcEnvCellPatch& Native : Row.Patches)
		{
			if (!Row.Surfaces.IsValidIndex(Native.Slot)) { OutError = TEXT("patch slot outside the cell's surfaces"); return false; }
			const uint32 Finish = Row.Surfaces[Native.Slot];
			const FVector& Normal = Native.Normal;
			ERole Role = FinishRole(Finish);
			if (bRamp && (Finish == CaveRampFinish || Finish == CaveRampRoofFinish))
			{
				Role = Normal.Z > .7 ? ERole::Floor : Normal.Z < -.4 ? ERole::Crown : ERole::Wall;
			}
			if (Role == ERole::None) { continue; }
			if (!IsConvexInward(Native.Outline)) { OutError = TEXT("Expected a convex inward patch"); return false; }
			const double Distance = Native.Distance;
			if (!std::isfinite(Distance) || std::fabs(Dot(Normal, Normal) - 1.) > .001)
			{
				OutError = TEXT("Invalid native patch plane");
				return false;
			}
			FPatch& Patch = OutPatches.AddDefaulted_GetRef();
			Patch.Cell = Row.Cell;
			Patch.Slot = Native.Slot;
			Patch.Role = Role;
			Patch.Normal = Normal;
			Patch.Distance = Distance;
			Patch.Rotation = Row.Rotation;
			Patch.Position = Row.Position;
			Patch.bRamp = bRamp;
			Patch.U = Along(Normal);
			Patch.V = Cross(Normal, Patch.U);
			for (const FVector2D& Point : Native.Outline) { Patch.Outline.Emplace(Point.X * 100, Point.Y * 100); }
			if (!Rotate(Normal, Row.Rotation, Patch.WorldNormal)) { OutError = TEXT("Invalid cell rotation"); return false; }
			for (const FVector2D& Point : Native.Outline)
			{
				const FVector Local(Normal.X * Distance + Patch.U.X * Point.X + Patch.V.X * Point.Y,
					Normal.Y * Distance + Patch.U.Y * Point.X + Patch.V.Y * Point.Y,
					Normal.Z * Distance + Patch.U.Z * Point.X + Patch.V.Z * Point.Y);
				Patch.WorldOutline.Add(Patch.World(Local));
			}
		}
	}
	return true;
}

static FVector Subtract(const FVector& A, const FVector& B)
{
	return FVector(A.X - B.X, A.Y - B.Y, A.Z - B.Z);
}

TArray<bool> ExposedEdges(const FPatch& Patch, TConstArrayView<const FPatch*> Patches)
{
	TArray<bool> Result;
	const TArray<FVector>& Outline = Patch.WorldOutline;
	for (int32 Edge = 0; Edge < Outline.Num(); ++Edge)
	{
		const FVector& A = Outline[Edge];
		const FVector& B = Outline[(Edge + 1) % Outline.Num()];
		const FVector Middle((A.X + B.X) * .5, (A.Y + B.Y) * .5, (A.Z + B.Z) * .5);
		const FVector Inward = Cross(Patch.WorldNormal, Subtract(B, A));
		const double Length = std::sqrt(Dot(Inward, Inward));
		const FVector Probe(Middle.X - Inward.X / Length * .1, Middle.Y - Inward.Y / Length * .1, Middle.Z - Inward.Z / Length * .1);
		bool bShared = false;
		for (const FPatch* Other : Patches)
		{
			if (Other == &Patch || Other->Role != Patch.Role || Dot(Other->WorldNormal, Patch.WorldNormal) < .99999) { continue; }
			const TArray<FVector>& Vertices = Other->WorldOutline;
			if (std::fabs(Dot(Other->WorldNormal, Subtract(Probe, Vertices[0]))) > .05) { continue; }
			bool bInside = true;
			for (int32 Corner = 0; Corner < Vertices.Num() && bInside; ++Corner)
			{
				const FVector& C = Vertices[Corner];
				const FVector& D = Vertices[(Corner + 1) % Vertices.Num()];
				bInside = Dot(Cross(Subtract(D, C), Subtract(Probe, C)), Other->WorldNormal) >= -1e-5;
			}
			if (bInside)
			{
				bShared = true;
				break;
			}
		}
		Result.Add(!bShared);
	}
	return Result;
}

FMesh Build(const FPatch& Patch, double Step, FReliefSample Sample, TConstArrayView<bool> Boundaries)
{
	const TArray<FVector2D>& Border = Patch.Outline;
	double Low[2] = {Border[0].X, Border[0].Y};
	double High[2] = {Border[0].X, Border[0].Y};
	for (const FVector2D& Point : Border)
	{
		Low[0] = Min(Low[0], Point.X);
		Low[1] = Min(Low[1], Point.Y);
		High[0] = Max(High[0], Point.X);
		High[1] = Max(High[1], Point.Y);
	}
	FMesh Data;
	// round(a, 6), round(b, 6) as the weld key: distinct six-digit decimals read back as distinct doubles,
	// and adding 0.0 keys -0.0 with 0.0 as Python does.
	TMap<TPair<double, double>, int32> Shared;
	const FVector& Normal = Patch.Normal;
	const FVector& U = Patch.U;
	const FVector& V = Patch.V;
	const ERole Role = Patch.Role;
	FVector Direction{ForceInit};
	Rotate(U, Patch.Rotation, Direction);
	const auto Mapping = [&](const FVector& Point)
	{
		if (Role == ERole::Wall) { return FVector2D(Dot(Point, Direction) / 750, -Point.Z / 280); }
		const double Repeat = Role == ERole::Floor ? 300 : 450;
		// The descending vault includes upright returns. Projecting them onto
		// XY collapses a texture axis and stretches both the colour and relief.
		if (Role == ERole::Crown && std::fabs(Patch.WorldNormal.Z) < .01)
		{
			return FVector2D(Dot(Point, Direction) / Repeat, -Point.Z / Repeat);
		}
		return FVector2D(Point.X / Repeat, -Point.Y / Repeat);
	};
	// Keep interpolation continuous, but avoid large UV magnitudes in the GPU's
	// half-precision buffer. Whole repeats preserve phase across adjacent owners.
	const FVector2D Origin = Mapping(Patch.World(FVector(0.0, 0.0, 0.0)));
	const FVector2D Phase(std::floor(Origin.X), std::floor(Origin.Y));
	const bool bBank = Role == ERole::Floor && Normal.Z < .95 && !Patch.bRamp;
	const int64 FirstX = static_cast<int64>(std::floor(Low[0] / Step));
	const int64 LastX = static_cast<int64>(std::ceil(High[0] / Step));
	const int64 FirstY = static_cast<int64>(std::floor(Low[1] / Step));
	const int64 LastY = static_cast<int64>(std::ceil(High[1] / Step));
	for (int64 IndexX = FirstX; IndexX < LastX; ++IndexX)
	{
		for (int64 IndexY = FirstY; IndexY < LastY; ++IndexY)
		{
			const double X = static_cast<double>(IndexX) * Step;
			const double Y = static_cast<double>(IndexY) * Step;
			const TArray<FVector2D> Clipped = Clip({FVector2D(X, Y), FVector2D(X + Step, Y), FVector2D(X + Step, Y + Step),
				FVector2D(X, Y + Step)}, Border);
			TArray<FVector2D> Cut;
			for (int32 Index = 0; Index < Clipped.Num(); ++Index)
			{
				const FVector2D& Previous = Clipped[(Index + Clipped.Num() - 1) % Clipped.Num()];
				if (Distance2(Clipped[Index].X, Clipped[Index].Y, Previous.X, Previous.Y) > 1e-6) { Cut.Add(Clipped[Index]); }
			}
			if (Cut.Num() < 3 || Area(Cut) < 1e-6) { continue; }
			TArray<int32, TInlineAllocator<16>> Indices;
			for (const FVector2D& Point : Cut)
			{
				const double A = Point.X;
				const double B = Point.Y;
				const FVector Local(Normal.X * Patch.Distance * 100 + U.X * A + V.X * B,
					Normal.Y * Patch.Distance * 100 + U.Y * A + V.Y * B, Normal.Z * Patch.Distance * 100 + U.Z * A + V.Z * B);
				const FVector World = Patch.World(FVector(Local.X / 100, Local.Y / 100, Local.Z / 100));
				const FVector2D Uv = Mapping(World);
				const double Stone = Sample(Role, Uv.X, Uv.Y);
				double Margin = 1.;
				for (int32 Edge = 0; Edge < Border.Num(); ++Edge)
				{
					if (!Boundaries[Edge]) { continue; }
					const FVector2D& C = Border[Edge];
					const FVector2D& D = Border[(Edge + 1) % Border.Num()];
					const double Distance = ((D.X - C.X) * (B - C.Y) - (D.Y - C.Y) * (A - C.X)) / Distance2(C.X, C.Y, D.X, D.Y);
					Margin = Min(Margin, Max(0., Min(1., Distance / 20)));
				}
				Margin = Margin * Margin * (3 - 2 * Margin);
				const double Relief = bBank ? (1 + 11 * Stone) : Role == ERole::Floor ? (.25 + 4.5 * Stone)
					: Role == ERole::Crown ? (1.5 + 28.5 * Stone) : (1.5 + 9 * Stone);
				const double Depth = .7 + Margin * Relief;
				// Walk relief is shallow; banks and crown stay inside the native volume.
				const FVector Raised(Local.X + Normal.X * Depth, Local.Y + Normal.Y * Depth, Local.Z + Normal.Z * Depth);
				const TPair<double, double> Key(RoundTo(A, 6) + 0.0, RoundTo(B, 6) + 0.0);
				if (const int32* Existing = Shared.Find(Key))
				{
					Indices.Add(*Existing);
					continue;
				}
				const int32 Added = Data.Vertices.Add(FVector(Raised.X, -Raised.Y, Raised.Z));
				Shared.Add(Key, Added);
				Data.Uvs.Emplace(Uv.X - Phase.X, Uv.Y - Phase.Y);
				Data.Colors.Emplace(Stone, 0., 0., bBank ? .4 : Role == ERole::Crown ? 1. : 0.);
				Indices.Add(Added);
			}
			for (int32 Index = 1; Index < Indices.Num() - 1; ++Index)
			{
				// AC -> UE reflection supplies Unreal's clockwise inward faces.
				Data.Triangles.Append({Indices[0], Indices[Index], Indices[Index + 1]});
			}
		}
	}
	return Data;
}

FMesh Combine(TConstArrayView<FMesh> Parts)
{
	FMesh Result;
	for (const FMesh& Part : Parts)
	{
		const int32 Start = Result.Vertices.Num();
		for (const int32 Index : Part.Triangles) { Result.Triangles.Add(Index + Start); }
		Result.Vertices.Append(Part.Vertices);
		Result.Uvs.Append(Part.Uvs);
		Result.Colors.Append(Part.Colors);
	}
	return Result;
}
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
