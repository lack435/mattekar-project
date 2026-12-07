#include "AcDungeonFeatures.h"

#include "AcDungeonGeneration.h"
#include "AcEnvCellPatch.h"
#include "AcWorldStreamerTypes.h"

namespace AcDungeonFeatures
{
// AC metres. The corner, probe and lean limits are the retired install sweep's.
static constexpr double PlaneTolerance = .02;
static constexpr double JoinTolerance = .02;
static constexpr double CornerTolerance = .1;
static constexpr double SideProbe = .05;
static constexpr double OpeningPlaneTolerance = .05;
// A floor faces at most 60 deg off up; a wall leans at most ~17 deg; anything facing further down is ceiling.
static constexpr double FloorNormalZ = .5;
static constexpr double WallNormalZ = .3;
static constexpr double CeilingNormalZ = -.3;
// A downward face this close above the main floor is that floor's underside, not a ceiling.
static constexpr double CeilingClearance = .5;
// A portal box this thin on an axis is a polygon in that plane.
static constexpr double ThinBox = .05;
// A portal plane whose normal has less than this in plan is too near level to stand on a footprint line.
static constexpr double MinimumPlaneFacing = .01;

namespace
{
	/** One patch in the cell frame: its plane, its outline frame and its corners. */
	struct FFace
	{
		uint16 Slot = 0;
		FVector Normal{ForceInit};
		double Distance = 0.0;
		FVector Along{ForceInit};
		FVector Up{ForceInit};
		TArray<FVector2D> Outline;
		TArray<FVector> Points;
		FVector Centroid{ForceInit};
	};

}

static double Cross2(const FVector2D& A, const FVector2D& B)
{
	return A.X * B.Y - A.Y * B.X;
}

static FVector2D Flat(const FVector& Point)
{
	return FVector2D(Point.X, Point.Y);
}

static bool IsFloor(const FFace& Face) { return Face.Normal.Z >= FloorNormalZ; }
static bool IsWall(const FFace& Face) { return FMath::Abs(Face.Normal.Z) <= WallNormalZ; }
static bool IsCeiling(const FFace& Face) { return Face.Normal.Z <= CeilingNormalZ; }

static bool Coplanar(const FFace& A, const FFace& B)
{
	return FVector::DotProduct(A.Normal, B.Normal) > .9999 && FMath::Abs(A.Distance - B.Distance) <= PlaneTolerance;
}

// Whether Point lies on Face: on its plane, and inside its outline grown by Grow.
static bool Contains(const FFace& Face, const FVector& Point, double Grow)
{
	if (FMath::Abs(FVector::DotProduct(Face.Normal, Point) - Face.Distance) > PlaneTolerance) { return false; }
	const FVector2D Local(FVector::DotProduct(Point, Face.Along), FVector::DotProduct(Point, Face.Up));
	for (int32 Index = 0; Index < Face.Outline.Num(); ++Index)
	{
		const FVector2D& A = Face.Outline[Index];
		const FVector2D Edge = Face.Outline[(Index + 1) % Face.Outline.Num()] - A;
		const double Length = Edge.Size();
		if (Length > 0.0 && Cross2(Edge, Local - A) / Length < -Grow) { return false; }
	}
	return true;
}

// Whether two edges are collinear and overlap by more than the join tolerance.
static bool Overlaps(const FVector& P0, const FVector& P1, const FVector& Q0, const FVector& Q1)
{
	const FVector Segment = P1 - P0;
	const double Length = Segment.Size();
	if (Length < JoinTolerance) { return false; }
	const FVector Direction = Segment / Length;
	const auto OffLine = [&P0, &Direction](const FVector& Point)
	{
		const FVector Offset = Point - P0;
		return (Offset - Direction * FVector::DotProduct(Offset, Direction)).Size();
	};
	if (OffLine(Q0) > JoinTolerance || OffLine(Q1) > JoinTolerance) { return false; }
	const double T0 = FVector::DotProduct(Q0 - P0, Direction);
	const double T1 = FVector::DotProduct(Q1 - P0, Direction);
	return FMath::Min(Length, FMath::Max(T0, T1)) - FMath::Max(0.0, FMath::Min(T0, T1)) > JoinTolerance;
}

static bool SharesEdge(const FFace& A, const FFace& B)
{
	for (int32 Index = 0; Index < A.Points.Num(); ++Index)
	{
		const FVector& P0 = A.Points[Index];
		const FVector& P1 = A.Points[(Index + 1) % A.Points.Num()];
		for (int32 Other = 0; Other < B.Points.Num(); ++Other)
		{
			if (Overlaps(P0, P1, B.Points[Other], B.Points[(Other + 1) % B.Points.Num()])) { return true; }
		}
	}
	return false;
}

static TArray<FFace> ReadFaces(const FAcEnvCell& Cell)
{
	TArray<FFace> Faces;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		FFace& Face = Faces.AddDefaulted_GetRef();
		Face.Slot = Patch.Slot;
		Face.Normal = Patch.Normal.GetSafeNormal();
		Face.Distance = Patch.Distance;
		Face.Along = AcEnvCellPatch::Along(Face.Normal);
		Face.Up = FVector::CrossProduct(Face.Normal, Face.Along);
		Face.Outline = Patch.Outline;
		for (const FVector2D& Point : Patch.Outline)
		{
			Face.Points.Add(Face.Normal * Face.Distance + Face.Along * Point.X + Face.Up * Point.Y);
			Face.Centroid += Face.Points.Last();
		}
		Face.Centroid /= FMath::Max(1, Face.Points.Num());
	}
	return Faces;
}

static double OutlineArea(const TArray<FVector2D>& Outline)
{
	double Area = 0.0;
	for (int32 Index = 0; Index < Outline.Num(); ++Index) { Area += Cross2(Outline[Index], Outline[(Index + 1) % Outline.Num()]); }
	return Area * .5;
}

// Coplanar floor faces of one slot that share an edge form one region, in first-face order.
static TArray<FFloorRegion> FloorRegions(const TArray<FFace>& Faces)
{
	TArray<int32> Floors;
	for (int32 Index = 0; Index < Faces.Num(); ++Index)
	{
		if (IsFloor(Faces[Index])) { Floors.Add(Index); }
	}
	TArray<int32> Group;
	Group.SetNum(Floors.Num());
	for (int32 Index = 0; Index < Floors.Num(); ++Index) { Group[Index] = Index; }
	const auto Root = [&Group](int32 Index)
	{
		while (Group[Index] != Index) { Index = Group[Index]; }
		return Index;
	};
	for (int32 First = 0; First < Floors.Num(); ++First)
	{
		for (int32 Second = First + 1; Second < Floors.Num(); ++Second)
		{
			const FFace& A = Faces[Floors[First]];
			const FFace& B = Faces[Floors[Second]];
			if (A.Slot == B.Slot && Coplanar(A, B) && SharesEdge(A, B))
			{
				const int32 Left = Root(First);
				const int32 Right = Root(Second);
				Group[FMath::Max(Left, Right)] = FMath::Min(Left, Right);
			}
		}
	}
	TArray<FFloorRegion> Regions;
	TMap<int32, int32> RegionOfRoot;
	for (int32 Index = 0; Index < Floors.Num(); ++Index)
	{
		const FFace& Face = Faces[Floors[Index]];
		const int32 RootIndex = Root(Index);
		int32* Known = RegionOfRoot.Find(RootIndex);
		if (!Known)
		{
			Known = &RegionOfRoot.Add(RootIndex, Regions.Num());
			FFloorRegion& Region = Regions.AddDefaulted_GetRef();
			Region.Slot = Face.Slot;
			Region.Normal = Face.Normal;
			Region.Distance = Face.Distance;
		}
		FFloorRegion& Region = Regions[*Known];
		Region.Area += OutlineArea(Face.Outline);
		Region.Pieces.Add(Face.Points);
		for (const FVector& Point : Face.Points) { Region.Bounds += Point; }
	}
	return Regions;
}

TArray<FWallRun> MergeRuns(TArray<FWallRun> Edges)
{
	bool bMerged = true;
	while (bMerged)
	{
		bMerged = false;
		for (int32 First = 0; First < Edges.Num() && !bMerged; ++First)
		{
			for (int32 Second = First + 1; Second < Edges.Num() && !bMerged; ++Second)
			{
				const FWallRun& X = Edges[First];
				const FWallRun& Y = Edges[Second];
				if (X.Slot != Y.Slot || FVector2D::DotProduct(X.Inward, Y.Inward) < .999 || FMath::Abs(X.Lean - Y.Lean) > .001 ||
					FMath::Abs(X.A.Z - Y.A.Z) > PlaneTolerance)
				{
					continue;
				}
				const FVector2D Direction = (Flat(X.B) - Flat(X.A)).GetSafeNormal();
				if (FMath::Abs(Cross2(Direction, (Flat(Y.B) - Flat(Y.A)).GetSafeNormal())) > .001 ||
					FMath::Abs(Cross2(Direction, Flat(Y.A) - Flat(X.A))) > JoinTolerance)
				{
					continue;
				}
				const auto Along = [&X, &Direction](const FVector& Point) { return FVector2D::DotProduct(Flat(Point) - Flat(X.A), Direction); };
				const double X0 = FMath::Min(Along(X.A), Along(X.B));
				const double X1 = FMath::Max(Along(X.A), Along(X.B));
				const double Y0 = FMath::Min(Along(Y.A), Along(Y.B));
				const double Y1 = FMath::Max(Along(Y.A), Along(Y.B));
				if (Y0 > X1 + JoinTolerance || X0 > Y1 + JoinTolerance) { continue; }
				const FVector Start = X.A;
				const FVector Step(Direction.X, Direction.Y, 0.0);
				Edges[First].A = Start + Step * FMath::Min(X0, Y0);
				Edges[First].B = Start + Step * FMath::Max(X1, Y1);
				Edges.RemoveAt(Second);
				bMerged = true;
			}
		}
	}
	// Counter-clockwise round the space: the room on the left of A -> B.
	for (FWallRun& Edge : Edges)
	{
		if (Cross2(Flat(Edge.B) - Flat(Edge.A), Edge.Inward) < 0.0) { Swap(Edge.A, Edge.B); }
	}
	return Edges;
}

// Each wall's horizontal foot at a floor level (Bases) and its top where no coplanar wall carries on above (Tops).
// As in the install sweep, a one-sided wall's foot counts at any of the shape's floor levels, since the floor in
// front of it can belong to the next cell of its tile; a wall drawn both ways counts on the side its floor continues.
static void WallEdges(const TArray<FFace>& Faces, TArray<FWallRun>& OutBases, TArray<FWallRun>& OutTops)
{
	TArray<double> FloorLevels;
	for (const FFace& Face : Faces)
	{
		if (Face.Normal.Z > .9 && !FloorLevels.ContainsByPredicate([&Face](double Level) { return FMath::Abs(Level - Face.Centroid.Z) <= PlaneTolerance; }))
		{
			FloorLevels.Add(Face.Centroid.Z);
		}
	}
	for (const FFace& Face : Faces)
	{
		if (!IsWall(Face)) { continue; }
		const bool bTwoSided = Faces.ContainsByPredicate([&Face](const FFace& Other)
		{
			return FVector::DotProduct(Face.Normal, Other.Normal) < -.9999 && FMath::Abs(Face.Distance + Other.Distance) <= PlaneTolerance &&
				SharesEdge(Face, Other);
		});
		const FVector2D Horizontal(Face.Normal.X, Face.Normal.Y);
		const double Reach = Horizontal.Size();
		if (Reach < KINDA_SMALL_NUMBER) { continue; }
		FWallRun Edge;
		Edge.Slot = Face.Slot;
		Edge.Inward = Horizontal / Reach;
		Edge.Lean = -Face.Normal.Z / Reach;
		for (int32 Index = 0; Index < Face.Points.Num(); ++Index)
		{
			const FVector& P0 = Face.Points[Index];
			const FVector& P1 = Face.Points[(Index + 1) % Face.Points.Num()];
			if (FMath::Abs(P0.Z - P1.Z) > PlaneTolerance || FVector::Dist2D(P0, P1) < .01) { continue; }
			const double Height = (P0.Z + P1.Z) * .5;
			Edge.A = FVector(P0.X, P0.Y, Height);
			Edge.B = FVector(P1.X, P1.Y, Height);
			const FVector Middle = (Edge.A + Edge.B) * .5;
			if (Face.Centroid.Z > Height + PlaneTolerance)
			{
				const FVector Probe = Middle + FVector(Edge.Inward.X, Edge.Inward.Y, 0.0) * SideProbe;
				const bool bFoot = bTwoSided
					? Faces.ContainsByPredicate([&Probe](const FFace& Floor) { return IsFloor(Floor) && Contains(Floor, Probe, .001); })
					: FloorLevels.ContainsByPredicate([Height](double Level) { return FMath::Abs(Level - Height) <= PlaneTolerance; });
				if (bFoot) { OutBases.Add(Edge); }
			}
			else if (Face.Centroid.Z < Height - PlaneTolerance)
			{
				// A finish seam (a coplanar wall of any slot above it) is not the wall's top.
				const bool bSeam = Faces.ContainsByPredicate([&Face, &P0, &P1](const FFace& Other)
				{
					if (&Other == &Face || !IsWall(Other) || !Coplanar(Face, Other)) { return false; }
					for (int32 Point = 0; Point < Other.Points.Num(); ++Point)
					{
						if (Overlaps(P0, P1, Other.Points[Point], Other.Points[(Point + 1) % Other.Points.Num()])) { return true; }
					}
					return false;
				});
				if (!bSeam) { OutTops.Add(Edge); }
			}
		}
	}
}

static double SegmentDistance2D(const FVector& Point, const FVector& A, const FVector& B)
{
	const FVector2D Segment = Flat(B) - Flat(A);
	const double Squared = Segment.SizeSquared();
	const double T = Squared > 0.0 ? FMath::Clamp(FVector2D::DotProduct(Flat(Point) - Flat(A), Segment) / Squared, 0.0, 1.0) : 0.0;
	return FVector2D::Distance(Flat(Point), Flat(A) + Segment * T);
}

// Each run end: the nearest non-parallel run at the same height (its end, or along it: a wall ending against
// another wall's face, a T) makes a corner; else a side opening's jamb; else free.
void ClassifyEnds(TArray<FWallRun>& Runs, const TArray<FOpening>* Openings)
{
	for (FWallRun& Run : Runs)
	{
		Run.StartEnd = {};
		Run.EndEnd = {};
	}
	for (int32 Index = 0; Index < Runs.Num(); ++Index)
	{
		const FVector2D Direction = (Flat(Runs[Index].B) - Flat(Runs[Index].A)).GetSafeNormal();
		for (const bool bStart : {true, false})
		{
			const FVector& Point = bStart ? Runs[Index].A : Runs[Index].B;
			FRunEnd& End = bStart ? Runs[Index].StartEnd : Runs[Index].EndEnd;
			double Nearest = CornerTolerance;
			for (int32 Other = 0; Other < Runs.Num(); ++Other)
			{
				const FWallRun& Run = Runs[Other];
				// A collinear continuation, or the other face of a wall drawn both ways, is never a corner.
				if (Other == Index || FMath::Abs(FVector2D::DotProduct(Run.Inward, Runs[Index].Inward)) > .999 ||
					FMath::Abs(Run.A.Z - Point.Z) > PlaneTolerance)
				{
					continue;
				}
				const double Apart = SegmentDistance2D(Point, Run.A, Run.B);
				if (Apart > Nearest) { continue; }
				Nearest = Apart;
				// Into a room's corner the next wall faces back along the run; round a pier it faces on.
				const double Facing = FVector2D::DotProduct(Run.Inward, Direction);
				End.Kind = (bStart ? Facing > 0.0 : Facing < 0.0) ? EEnd::InsideCorner : EEnd::OutsideCorner;
				End.Other = Other;
			}
			if (End.Kind != EEnd::Free || !Openings) { continue; }
			for (int32 Opening = 0; Opening < Openings->Num(); ++Opening)
			{
				const FOpening& Candidate = (*Openings)[Opening];
				if (Candidate.Kind == EOpening::Side && FMath::Abs(Candidate.Sill() - Point.Z) <= OpeningPlaneTolerance &&
					SegmentDistance2D(Point, Candidate.JambA, Candidate.JambB) <= CornerTolerance)
				{
					End = {EEnd::Jamb, Opening};
					break;
				}
			}
		}
	}
}

// The footprint of a portal whose plane is known (ACEP v6, #4483): the plane's line at the sill, as long as the
// box reaches along it. Exact for an upright polygon in any direction and for one leaning along an axis; a
// polygon leaning on a diagonal gets the box's reach, a little longer than its foot. False for a plane too near
// level to cross the sill in a line.
static bool PlaneFootprint(const FAcEnvCellPortal& Portal, TPair<FVector, FVector>& OutFootprint)
{
	const FVector2D Facing = Flat(Portal.PlaneNormal);
	const double Horizontal = Facing.Size();
	if (!Portal.bHasPlane || Horizontal < MinimumPlaneFacing) { return false; }
	const FVector2D Across = Facing / Horizontal;
	const FVector2D Line(-Across.Y, Across.X);
	const FVector& Min = Portal.Min;
	const FVector& Max = Portal.Max;
	const double Offset = (Portal.PlaneDistance - Portal.PlaneNormal.Z * Min.Z) / Horizontal;
	double Low = UE_BIG_NUMBER;
	double High = -UE_BIG_NUMBER;
	for (const FVector2D& Corner : {FVector2D(Min.X, Min.Y), FVector2D(Max.X, Min.Y), FVector2D(Min.X, Max.Y), FVector2D(Max.X, Max.Y)})
	{
		const double Along = FVector2D::DotProduct(Corner, Line);
		Low = FMath::Min(Low, Along);
		High = FMath::Max(High, Along);
	}
	OutFootprint.Key = FVector(Across * Offset + Line * Low, Min.Z);
	OutFootprint.Value = FVector(Across * Offset + Line * High, Min.Z);
	return true;
}

// A side opening's footprint and facing. The footprint is the portal plane's (ACEP v6), else the box's thin axis,
// else either diagonal of the box. Its facing is a wall in the footprint's plane (facing the shape's middle), else
// the side walls ending at its corners, else toward the middle; a diagonal box neither settles stays unresolved.
static void ResolveSide(FOpening& Opening, const FAcEnvCellPortal& Portal, const TArray<FFace>& Faces, const FVector& Middle)
{
	const FVector& Min = Opening.Min;
	const FVector& Max = Opening.Max;
	const FVector Size = Max - Min;
	const double Mid = (Min.X + Max.X) * .5;
	const double MidY = (Min.Y + Max.Y) * .5;
	TArray<TPair<FVector, FVector>> Candidates;
	TPair<FVector, FVector> OnPlane;
	if (PlaneFootprint(Portal, OnPlane)) { Candidates.Add(OnPlane); }
	else if (Size.X < ThinBox) { Candidates.Emplace(FVector(Mid, Min.Y, Min.Z), FVector(Mid, Max.Y, Min.Z)); }
	else if (Size.Y < ThinBox) { Candidates.Emplace(FVector(Min.X, MidY, Min.Z), FVector(Max.X, MidY, Min.Z)); }
	else
	{
		Candidates.Emplace(FVector(Min.X, Min.Y, Min.Z), FVector(Max.X, Max.Y, Min.Z));
		Candidates.Emplace(FVector(Min.X, Max.Y, Min.Z), FVector(Max.X, Min.Y, Min.Z));
	}
	const FVector2D Centre = (Flat(Candidates[0].Key) + Flat(Candidates[0].Value)) * .5;
	const FVector2D ToMiddle = Flat(Middle) - Centre;
	const FFace* Found = nullptr;
	const TPair<FVector, FVector>* Footprint = nullptr;
	for (const TPair<FVector, FVector>& Candidate : Candidates)
	{
		for (const FFace& Face : Faces)
		{
			if (!IsWall(Face) || FMath::Abs(FVector::DotProduct(Face.Normal, Candidate.Key) - Face.Distance) > OpeningPlaneTolerance ||
				FMath::Abs(FVector::DotProduct(Face.Normal, Candidate.Value) - Face.Distance) > OpeningPlaneTolerance)
			{
				continue;
			}
			// Of a two-sided wall's faces, the one facing the shape's middle.
			const bool bFacesMiddle = FVector2D::DotProduct(Flat(Face.Normal), (Flat(Middle) - (Flat(Candidate.Key) + Flat(Candidate.Value)) * .5)) > 0.0;
			if (!Found || bFacesMiddle)
			{
				Found = &Face;
				Footprint = &Candidate;
				if (bFacesMiddle) { break; }
			}
		}
		if (Found) { break; }
	}
	// No wall in its plane (a corridor's open end): the footprint whose corners the side walls end at.
	const auto WallEndsAt = [&Faces, &Opening](const FVector& Corner)
	{
		return Faces.ContainsByPredicate([&Corner, &Opening](const FFace& Face)
		{
			return IsWall(Face) && Face.Points.ContainsByPredicate([&Corner, &Opening](const FVector& Point)
			{
				return FVector::Dist2D(Point, Corner) <= OpeningPlaneTolerance && Point.Z >= Opening.Min.Z - OpeningPlaneTolerance &&
					Point.Z <= Opening.Max.Z + OpeningPlaneTolerance;
			});
		});
	};
	const TPair<FVector, FVector>* Bounded = nullptr;
	if (!Found)
	{
		Bounded = Candidates.FindByPredicate([&WallEndsAt](const TPair<FVector, FVector>& Candidate)
		{
			return WallEndsAt(Candidate.Key) && WallEndsAt(Candidate.Value);
		});
	}
	if (Found)
	{
		Opening.Inward = Flat(Found->Normal).GetSafeNormal();
		Opening.bResolved = true;
	}
	else if (Bounded)
	{
		Footprint = Bounded;
		const FVector2D Line = (Flat(Footprint->Value) - Flat(Footprint->Key)).GetSafeNormal();
		const FVector2D Normal(-Line.Y, Line.X);
		const FVector2D Away = Flat(Middle) - (Flat(Footprint->Key) + Flat(Footprint->Value)) * .5;
		Opening.Inward = FVector2D::DotProduct(Normal, Away) >= 0.0 ? Normal : -Normal;
		Opening.bResolved = true;
	}
	else
	{
		Footprint = &Candidates[0];
		const FVector2D Line = (Flat(Footprint->Value) - Flat(Footprint->Key)).GetSafeNormal();
		const FVector2D Normal(-Line.Y, Line.X);
		Opening.Inward = FVector2D::DotProduct(Normal, ToMiddle) >= 0.0 ? Normal : -Normal;
		Opening.bResolved = Candidates.Num() == 1;
	}
	Opening.JambA = Footprint->Key;
	Opening.JambB = Footprint->Value;
	if (Cross2(Flat(Opening.JambB) - Flat(Opening.JambA), Opening.Inward) < 0.0) { Swap(Opening.JambA, Opening.JambB); }
}

static TArray<FOpening> Openings(const FAcEnvCell& Cell, const TArray<FFace>& Faces, const FBox& Bounds, double MainFloor)
{
	TArray<FOpening> Result;
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		if (!Portal.bHasBounds || Result.ContainsByPredicate([&Portal](const FOpening& Known) { return Known.PolygonId == Portal.PolygonId; }))
		{
			continue;
		}
		FOpening& Opening = Result.AddDefaulted_GetRef();
		Opening.PolygonId = Portal.PolygonId;
		Opening.Min = Portal.Min;
		Opening.Max = Portal.Max;
		if (Portal.Max.Z - Portal.Min.Z < ThinBox)
		{
			Opening.Kind = Portal.Min.Z > MainFloor + CeilingClearance ? EOpening::Up : EOpening::Down;
			Opening.bResolved = true;
			continue;
		}
		ResolveSide(Opening, Portal, Faces, Bounds.GetCenter());
	}
	Result.Sort([](const FOpening& A, const FOpening& B) { return A.PolygonId < B.PolygonId; });
	return Result;
}

static void ReadCeiling(const TArray<FFace>& Faces, FShapeFeatures& Features)
{
	bool bAny = false;
	bool bSloped = false;
	TArray<double> Levels;
	for (const FFace& Face : Faces)
	{
		if (!IsCeiling(Face)) { continue; }
		double Highest = -UE_BIG_NUMBER;
		for (const FVector& Point : Face.Points) { Highest = FMath::Max(Highest, Point.Z); }
		if (Highest < Features.MainFloor + CeilingClearance) { continue; }
		for (const FVector& Point : Face.Points)
		{
			Features.CeilingLow = bAny ? FMath::Min(Features.CeilingLow, Point.Z) : Point.Z;
			Features.CeilingHigh = bAny ? FMath::Max(Features.CeilingHigh, Point.Z) : Point.Z;
			bAny = true;
		}
		if (Face.Normal.Z > -.999) { bSloped = true; }
		else if (!Levels.ContainsByPredicate([&Face](double Level) { return FMath::Abs(Level - Face.Centroid.Z) <= PlaneTolerance; }))
		{
			Levels.Add(Face.Centroid.Z);
		}
	}
	if (!bAny)
	{
		const bool bUp = Features.Openings.ContainsByPredicate([](const FOpening& Opening) { return Opening.Kind == EOpening::Up; });
		Features.Ceiling = bUp ? ECeiling::Open : ECeiling::None;
		return;
	}
	Features.Ceiling = bSloped ? ECeiling::Vaulted : Levels.Num() > 1 ? ECeiling::Stepped : ECeiling::Flat;
}

FShapeFeatures Extract(const FAcEnvCell& Cell)
{
	FShapeFeatures Features;
	Features.ShapeKey = Cell.ShapeKey;
	const TArray<FFace> Faces = ReadFaces(Cell);
	if (Faces.IsEmpty())
	{
		// The portal boxes are their own input: keep the openings (no wall settles a side opening's facing).
		Features.Openings = Openings(Cell, Faces, Features.Bounds, Features.MainFloor);
		for (FOpening& Opening : Features.Openings) { Opening.bResolved &= Opening.Kind != EOpening::Side; }
		ReadCeiling(Faces, Features);
		return Features;
	}
	Features.bHasGeometry = true;
	for (const FFace& Face : Faces)
	{
		Features.Slots.AddUnique(Face.Slot);
		for (const FVector& Point : Face.Points) { Features.Bounds += Point; }
	}
	Features.Slots.Sort();
	Features.Floors = FloorRegions(Faces);
	Features.MainFloor = Features.Bounds.Min.Z;
	bool bLevel = false;
	for (const FFloorRegion& Region : Features.Floors)
	{
		if (Region.IsLevel() && (!bLevel || Region.Bounds.Min.Z < Features.MainFloor))
		{
			Features.MainFloor = Region.Bounds.Min.Z;
			bLevel = true;
		}
	}
	Features.Openings = Openings(Cell, Faces, Features.Bounds, Features.MainFloor);
	TArray<FWallRun> Bases;
	TArray<FWallRun> Tops;
	WallEdges(Faces, Bases, Tops);
	Features.Bases = MergeRuns(MoveTemp(Bases));
	Features.Tops = MergeRuns(MoveTemp(Tops));
	ClassifyEnds(Features.Bases, &Features.Openings);
	ClassifyEnds(Features.Tops, nullptr);
	for (FWallRun& Top : Features.Tops)
	{
		const FVector Middle = (Top.A + Top.B) * .5;
		Top.bUnderCeiling = Faces.ContainsByPredicate([&Middle](const FFace& Face) { return IsCeiling(Face) && Contains(Face, Middle, PlaneTolerance); });
	}
	const auto IsCorner = [](const FRunEnd& End) { return End.Kind == EEnd::InsideCorner || End.Kind == EEnd::OutsideCorner; };
	const auto AddCorner = [&Features](const FVector& Position, const FRunEnd& End, int32 Ending)
	{
		const FWallRun& Meeting = Features.Bases[End.Other];
		const bool bTee = FVector::Dist2D(Meeting.A, Position) > CornerTolerance && FVector::Dist2D(Meeting.B, Position) > CornerTolerance;
		Features.Corners.Add({Position, End.Kind == EEnd::InsideCorner, Ending, End.Other, bTee});
	};
	for (int32 Index = 0; Index < Features.Bases.Num(); ++Index)
	{
		const FWallRun& Run = Features.Bases[Index];
		if (IsCorner(Run.EndEnd)) { AddCorner(Run.B, Run.EndEnd, Index); }
		// A corner where two runs end is listed once, at the one arriving; a run starting at a T is no run's end there.
		const FWallRun* Before = IsCorner(Run.StartEnd) ? &Features.Bases[Run.StartEnd.Other] : nullptr;
		if (Before && !(IsCorner(Before->EndEnd) && Before->EndEnd.Other == Index)) { AddCorner(Run.A, Run.StartEnd, Index); }
	}
	ReadCeiling(Faces, Features);
	return Features;
}

FSHAHash Key(const FAcEnvCell& Cell)
{
	TArray<uint16> Polygons;
	for (const FAcEnvCellPortal& Portal : Cell.Portals) { Polygons.AddUnique(Portal.PolygonId); }
	Polygons.Sort();
	AcDungeonGeneration::FKeyWriter Writer;
	Writer.Word(Cell.ShapeKey);
	Writer.Word(Polygons.Num());
	for (const uint16 Polygon : Polygons) { Writer.Word(Polygon); }
	return Writer.Finish();
}
}
