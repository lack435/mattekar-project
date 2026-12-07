#include "AcDungeonShellGeometry.h"
#include "AcEnvCellPatch.h"

#include "Engine/StaticMesh.h"
#include "Math/Box.h"
#include "Math/Plane.h"
#include "StaticMeshResources.h"

namespace
{
struct FShellFace
{
	FPlane Plane = FPlane(EForceInit::ForceInit);
	double Area = 0;
};
}

static double ShellFaceArea(const FPlane& Plane, const TArray<FVector>& Points)
{
	TArray<FVector> Face;
	FVector Center = FVector::ZeroVector;
	for (const FVector& Point : Points)
	{
		if (FMath::Abs(Plane.PlaneDot(Point)) < .02) { Face.Add(Point); Center += Point; }
	}
	if (Face.Num() < 3) { return 0; }
	Center /= Face.Num();
	const FVector Normal(Plane.X, Plane.Y, Plane.Z);
	const FVector FirstAxis = (Face[0] - Center).GetSafeNormal();
	const FVector SecondAxis = FVector::CrossProduct(Normal, FirstAxis);
	Face.Sort([&Center, &FirstAxis, &SecondAxis](const FVector& First, const FVector& Second)
	{
		const FVector A = First - Center;
		const FVector B = Second - Center;
		return FMath::Atan2(FVector::DotProduct(A, SecondAxis), FVector::DotProduct(A, FirstAxis)) <
			FMath::Atan2(FVector::DotProduct(B, SecondAxis), FVector::DotProduct(B, FirstAxis));
	});
	double Area = 0;
	for (int32 Index = 1; Index + 1 < Face.Num(); ++Index)
	{
		Area += FVector::CrossProduct(Face[Index] - Face[0], Face[Index + 1] - Face[0]).Size() * .5;
	}
	return Area;
}

static TArray<FShellFace> ShellFaces(const TArray<FVector>& Points, TFunctionRef<double(const FPlane&, double)> DrawableArea)
{
	TArray<FShellFace> Result;
	for (int32 First = 0; First < Points.Num(); ++First)
	{
		for (int32 Second = First + 1; Second < Points.Num(); ++Second)
		{
			for (int32 Third = Second + 1; Third < Points.Num(); ++Third)
			{
				FVector Normal = FVector::CrossProduct(Points[Second] - Points[First], Points[Third] - Points[First]);
				if (!Normal.Normalize()) { continue; }
				FPlane Plane(Points[First], Normal);
				const bool bPositive = Points.ContainsByPredicate([&Plane](const FVector& Point) { return Plane.PlaneDot(Point) > .02; });
				const bool bNegative = Points.ContainsByPredicate([&Plane](const FVector& Point) { return Plane.PlaneDot(Point) < -.02; });
				if (bPositive && bNegative) { continue; }
				if (bPositive) { Plane = Plane.Flip(); }
				if (Result.ContainsByPredicate([&Plane](const FShellFace& Face) { return Face.Plane.Equals(Plane, .001); })) { continue; }
				double Area = ShellFaceArea(Plane, Points);
				Area = DrawableArea(Plane, Area);
				Result.Add({Plane, Area});
			}
		}
	}
	return Result;
}

bool AcDungeonShellGeometry::Matches(const UStaticMesh& Mesh, const TArray<FVector>& Points,
	TFunctionRef<double(const FPlane&, double)> DrawableArea)
{
	const FStaticMeshRenderData* Data = Mesh.GetRenderData();
	if (!Mesh.bAllowCPUAccess || !Data || Data->LODResources.IsEmpty()) { return false; }
	const FStaticMeshLODResources& Level = Data->LODResources[0];
	const FPositionVertexBuffer& Positions = Level.VertexBuffers.PositionVertexBuffer;
	if (!Positions.GetVertexData()) { return false; }
	const FBox Bounds = Mesh.GetBoundingBox();
	const FBox Expected(Points);
	if (!Bounds.Min.Equals(Expected.Min, .1) || !Bounds.Max.Equals(Expected.Max, .1)) { return false; }
	const TArray<FShellFace> Boundary = ShellFaces(Points, DrawableArea);
	for (uint32 Index = 0; Index < Positions.GetNumVertices(); ++Index)
	{
		const FVector Point(Positions.VertexPosition(Index));
		if (Point.ContainsNaN() || Boundary.ContainsByPredicate([&Point](const FShellFace& Face)
			{ return Face.Plane.PlaneDot(Point) > .1; })) { return false; }
	}
	TArray<uint32> Indices;
	Level.IndexBuffer.GetCopy(Indices);
	if (Indices.IsEmpty() || Indices.Num() % 3) { return false; }
	TArray<double> Areas;
	Areas.Init(0, Boundary.Num());
	for (int32 Index = 0; Index < Indices.Num(); Index += 3)
	{
		if (Indices[Index] >= Positions.GetNumVertices() || Indices[Index + 1] >= Positions.GetNumVertices() ||
			Indices[Index + 2] >= Positions.GetNumVertices()) { return false; }
		const FVector A(Positions.VertexPosition(Indices[Index]));
		const FVector B(Positions.VertexPosition(Indices[Index + 1]));
		const FVector C(Positions.VertexPosition(Indices[Index + 2]));
		const int32 Face = Boundary.IndexOfByPredicate([&A, &B, &C](const FShellFace& Candidate)
		{
			return Candidate.Area > 0 && FMath::Abs(Candidate.Plane.PlaneDot(A)) < .1 &&
				FMath::Abs(Candidate.Plane.PlaneDot(B)) < .1 && FMath::Abs(Candidate.Plane.PlaneDot(C)) < .1;
		});
		if (Face == INDEX_NONE) { return false; }
		Areas[Face] += FVector::CrossProduct(B - A, C - A).Size() * .5;
	}
	for (int32 Index = 0; Index < Boundary.Num(); ++Index)
	{
		if (!FMath::IsNearlyEqual(Areas[Index], Boundary[Index].Area, FMath::Max(3.0, Boundary[Index].Area * .002))) { return false; }
	}
	return true;
}

bool AcDungeonShellGeometry::Matches(const TArray<FAcEnvCellPatch>& Patches, const TArray<FVector>& Points,
	TFunctionRef<double(const FPlane&, double)> DrawableArea)
{
	if (Patches.IsEmpty()) { return false; }
	const TArray<FShellFace> Boundary = ShellFaces(Points, DrawableArea);
	TArray<double> Areas;
	Areas.Init(0, Boundary.Num());
	FBox Bounds(EForceInit::ForceInit);
	for (const FAcEnvCellPatch& Patch : Patches)
	{
		if (Patch.Outline.Num() < 3) { return false; }
		const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
		const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
		TArray<FVector> Polygon;
		for (const FVector2D& Coordinate : Patch.Outline)
		{
			const FVector Point = (Patch.Normal * Patch.Distance + Along * Coordinate.X + Up * Coordinate.Y) * FVector(100, -100, 100);
			if (Point.ContainsNaN() || Boundary.ContainsByPredicate([&Point](const FShellFace& Face)
				{ return Face.Plane.PlaneDot(Point) > .1; })) { return false; }
			Bounds += Point;
			Polygon.Add(Point);
		}
		const int32 Face = Boundary.IndexOfByPredicate([&Polygon](const FShellFace& Candidate)
		{
			return Candidate.Area > 0 && !Polygon.ContainsByPredicate([&Candidate](const FVector& Point)
				{ return FMath::Abs(Candidate.Plane.PlaneDot(Point)) >= .1; });
		});
		if (Face == INDEX_NONE) { return false; }
		for (int32 Index = 1; Index + 1 < Polygon.Num(); ++Index)
		{
			Areas[Face] += FVector::CrossProduct(Polygon[Index] - Polygon[0], Polygon[Index + 1] - Polygon[0]).Size() * .5;
		}
	}
	const FBox Expected(Points);
	if (!Bounds.Min.Equals(Expected.Min, .1) || !Bounds.Max.Equals(Expected.Max, .1)) { return false; }
	for (int32 Index = 0; Index < Boundary.Num(); ++Index)
	{
		if (!FMath::IsNearlyEqual(Areas[Index], Boundary[Index].Area, FMath::Max(3.0, Boundary[Index].Area * .002))) { return false; }
	}
	return true;
}
