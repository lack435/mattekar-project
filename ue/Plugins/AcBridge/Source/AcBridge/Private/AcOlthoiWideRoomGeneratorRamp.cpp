#include "AcOlthoiWideRoomGeneratorRamp.h"

#include "AcOlthoiWideRoomGeneratorMath.h"
#include "AcOlthoiWideRoomGeneratorSaddle.h"
#include "AcOlthoiWideRoomGeneratorSpine.h"
#include "AcOlthoiWideRoomGeneratorTube.h"
#include "Algo/BinarySearch.h"

#include <cmath>

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

namespace AcOlthoiWideRoomGenerator
{
using AcOlthoiGeneratorMath::Sum;
using AcOlthoiGeneratorMath::Dot;
using AcOlthoiGeneratorMath::Cross;
using AcOlthoiGeneratorMath::Distance2;
using AcOlthoiGeneratorMath::Distance3;
using AcOlthoiGeneratorMath::Modulo;
using AcOlthoiGeneratorMath::Min;
using AcOlthoiGeneratorMath::Max;
using AcOlthoiGeneratorMath::RoundTo;
using AcOlthoiGeneratorMath::RoundHalfEven;
using AcOlthoiGeneratorMath::Power;
using AcOlthoiGeneratorMath::Sin;
using AcOlthoiGeneratorMath::Cos;
using AcOlthoiGeneratorMath::Asin;
using AcOlthoiGeneratorMath::Atan2;
using AcOlthoiGeneratorMath::Exp;
using AcOlthoiGeneratorMath::Log1p;
using AcOlthoiGeneratorMath::Tau;
using AcOlthoiGeneratorMath::Pi;

static constexpr double EntryLength = 20.;

static bool AnyFace(const FRow& Row, TFunctionRef<bool(const FFace&)> Predicate)
{
	return Row.Faces.ContainsByPredicate(Predicate);
}

static bool HasPortalTo(const FRow& Row, uint32 Cell)
{
	return Row.Portals.ContainsByPredicate([Cell](const FPortalRow& Portal) { return Portal.Other == Cell; });
}

bool RampContext(TConstArrayView<FRow> Rows, FRampContext& OutContext, FString& OutError)
{
	OutContext = {};
	const auto FindRow = [Rows](uint32 Cell) -> const FRow*
	{
		for (const FRow& Row : Rows) { if (Row.Cell == Cell) { return &Row; } }
		return nullptr;
	};
	int32 Found = 0;
	for (const FRow& Ramp : Rows)
	{
		if (Ramp.bRoom || !AnyFace(Ramp, [](const FFace& F) { return F.Finish == CaveRampFinish && .7 < F.Normal.Z && F.Normal.Z < .95; }))
		{
			continue;
		}
		TArray<const FRow*> Adjacent;
		for (const FPortalRow& Portal : Ramp.Portals)
		{
			if (const FRow* Other = FindRow(Portal.Other)) { Adjacent.Add(Other); }
		}
		if (!Adjacent.ContainsByPredicate([](const FRow* Row)
		{
			return AnyFace(*Row, [](const FFace& F) { return F.Finish == GroundFinish && F.Normal.Z > .999; });
		}))
		{
			continue;
		}
		TArray<const FRow*> Outlets;
		TArray<const FRow*> Caps;
		for (const FRow* Row : Adjacent)
		{
			if (AnyFace(*Row, [](const FFace& F) { return F.Finish == CaveRampFinish && F.Normal.Z > .999; }) &&
				AnyFace(*Row, [](const FFace& F) { return F.Finish == CaveRampRoofFinish && F.Normal.Z < -.999; }) &&
				Row->Position.Z < Ramp.Position.Z - 3.)
			{
				Outlets.Add(Row);
			}
			if (!Row->Faces.IsEmpty() && !Row->Faces.ContainsByPredicate([](const FFace& F)
			{
				return !(F.Finish == CaveRampRoofFinish && F.Normal.Z < -.5);
			}))
			{
				Caps.Add(Row);
			}
		}
		if (Outlets.Num() == 1 && Caps.Num() == 1 && HasPortalTo(*Outlets[0], Ramp.Cell) && HasPortalTo(*Caps[0], Ramp.Cell))
		{
			if (Found++ == 0) { OutContext = {&Ramp, Caps[0], Outlets[0]}; }
		}
	}
	if (Found > 1)
	{
		OutContext = {};
		OutError = TEXT("Scope one ramp-to-tunnel connection for audition");
		return false;
	}
	return true;
}

static TArray<FVector> PatchPoints(const FRow& Row, const FAcEnvCellPatch& Patch, const FFrame& Frame)
{
	const FVector& N = Patch.Normal;
	const double D = Patch.Distance;
	const FVector U = Along(N);
	const FVector V = Cross(N, U);
	TArray<FVector> Result;
	for (const FVector2D& Point : Patch.Outline)
	{
		const double A = Point.X;
		const double B = Point.Y;
		const FVector Local(100 * (N.X * D + U.X * A + V.X * B), 100 * (N.Y * D + U.Y * A + V.Y * B), 100 * (N.Z * D + U.Z * A + V.Z * B));
		Result.Add(Frame.Local(WorldPoint(Row, FVector(Local.X, -Local.Y, Local.Z))));
	}
	return Result;
}

static FVector Rounded3(const FVector& Point)
{
	return FVector(RoundTo(Point.X, 3), RoundTo(Point.Y, 3), RoundTo(Point.Z, 3));
}

// A Python set of rounded tuples: equal keys keep the first representative.
static void AddUnique(TArray<FVector>& Set, const FVector& Point)
{
	for (const FVector& Known : Set)
	{
		if (Known.X == Point.X && Known.Y == Point.Y && Known.Z == Point.Z) { return; }
	}
	Set.Add(Point);
}

static bool IsRoofPatch(const FRow& Row, const FAcEnvCellPatch& Patch)
{
	return Row.Surfaces.IsValidIndex(Patch.Slot) && Row.Surfaces[Patch.Slot] == CaveRampRoofFinish;
}

static TArray<FVector> LevelEdge(TConstArrayView<FVector> Points)
{
	TArray<FVector> Edge;
	for (const FVector& Point : Points) { if (std::fabs(Point.Z) < .2) { Edge.Add(Point); } }
	return Edge;
}

bool Ledge(const FRow& Ramp, const FRow& Outlet, const FFrame& Frame, FVector& OutA, FVector& OutTip, FVector& OutB,
	FVector& OutForward, FString& OutError)
{
	const FVector Delta = SubtractPoints(Frame.Local(WorldPoint(Outlet, FVector(0.0, 0.0, 0.0))),
		Frame.Local(WorldPoint(Ramp, FVector(0.0, 0.0, 0.0))));
	FVector Direction{ForceInit};
	if (!Unit(FVector(Delta.X, Delta.Y, 0.), Direction)) { OutError = TEXT("Degenerate spine frame"); return false; }
	const FVector Side(-Direction.Y, Direction.X, 0.);
	int32 Edges = 0;
	TArray<FVector> Vertices;
	for (const FAcEnvCellPatch& Patch : Ramp.Patches)
	{
		if (!IsRoofPatch(Ramp, Patch) || Patch.Normal.Z > -.5) { continue; }
		const TArray<FVector> Edge = LevelEdge(PatchPoints(Ramp, Patch, Frame));
		if (Edge.Num() == 2)
		{
			++Edges;
			for (const FVector& Point : Edge) { AddUnique(Vertices, Rounded3(Point)); }
		}
	}
	if (Edges != 2 || Vertices.Num() != 3) { OutError = TEXT("Expected the two rear ledge edges of the scoped ramp"); return false; }
	int32 Tip = 0;
	for (int32 Index = 1; Index < 3; ++Index)
	{
		if (Dot(Vertices[Index], Direction) > Dot(Vertices[Tip], Direction)) { Tip = Index; }
	}
	TArray<FVector> Ends;
	for (int32 Index = 0; Index < 3; ++Index) { if (Index != Tip) { Ends.Add(Vertices[Index]); } }
	// sorted(..., reverse=True) keeps equal keys in their original order.
	if (Dot(Ends[1], Side) > Dot(Ends[0], Side)) { Ends.Swap(0, 1); }
	OutA = Ends[0];
	OutTip = Vertices[Tip];
	OutB = Ends[1];
	OutForward = Direction;
	return true;
}

bool TailEnd(const FRow& Ramp, const FVector& Start, const FVector& Tip, const FFrame& Frame, FVector& OutEnd, FString& OutError)
{
	TArray<FVector> Unique;
	for (const FAcEnvCellPatch& Patch : Ramp.Patches)
	{
		if (!IsRoofPatch(Ramp, Patch)) { continue; }
		const TArray<FVector> Edge = LevelEdge(PatchPoints(Ramp, Patch, Frame));
		if (Edge.Num() != 2) { continue; }
		const double Nearest = Min(Distance3(Edge[0], Start), Distance3(Edge[1], Start));
		if (Nearest < .2 && Distance3(Edge[0], Tip) > .2 && Distance3(Edge[1], Tip) > .2)
		{
			for (const FVector& Point : Edge) { if (Distance3(Point, Start) > .2) { AddUnique(Unique, Rounded3(Point)); } }
		}
	}
	if (Unique.Num() != 1) { OutError = TEXT("Expected one continuation of the left ramp lip"); return false; }
	OutEnd = Unique[0];
	return true;
}

namespace
{
	/** ramp.Field: the floor, or the roof charted upside down so its underside reads as a floor. */
	class FField final
	{
	public:
		explicit FField(bool bInUnderside) : bUnderside(bInUnderside) {}
		bool bUnderside = false;

		FVector Chart(const FVector& P) const { return bUnderside ? FVector(P.X, -P.Y, -P.Z) : P; }

		void Add(uint32 Cell, const FMesh& Mesh, TFunctionRef<FVector(const FVector&)> Transform)
		{
			TArray<FVector> Vertices;
			for (const FVector& Vertex : Mesh.Vertices) { Vertices.Add(Chart(Transform(Vertex))); }
			TArray<int32> Triangles;
			for (int32 Offset = 0; Offset + 2 < Mesh.Triangles.Num(); Offset += 3)
			{
				const FVector& A = Vertices[Mesh.Triangles[Offset]];
				const FVector& B = Vertices[Mesh.Triangles[Offset + 1]];
				const FVector& C = Vertices[Mesh.Triangles[Offset + 2]];
				const FVector Normal = Cross(SubtractPoints(C, A), SubtractPoints(B, A));
				if (Normal.Z > .1 * std::sqrt(Dot(Normal, Normal)))
				{
					Triangles.Append({Mesh.Triangles[Offset], Mesh.Triangles[Offset + 1], Mesh.Triangles[Offset + 2]});
				}
			}
			Surfaces.Append(Cell, bUnderside ? EKind::Underside : EKind::Floor, Vertices, Triangles);
		}

		bool Sample(double X, double Y, FHit& OutHit) const
		{
			const TOptional<FHit> Hit = Surfaces.Sample(bUnderside ? EKind::Underside : EKind::Floor, X, bUnderside ? -Y : Y);
			if (!Hit) { return false; }
			OutHit = FHit{Chart(Hit->Point), Chart(Hit->Normal), Hit->Owner};
			return true;
		}

	private:
		FSurfaces Surfaces;
	};

	/** ramp.contact's dict. */
	struct FContact
	{
		FVector P{ForceInit};
		FVector N{ForceInit};
		uint32 Cell = 0;
		double Radius = 0.0;
		const FField* Field = nullptr;
		double Fade = 1.0;
	};
}

static bool Contact(const FField& Field, double X, double Y, double Radius, bool bSeat, double Fade, FContact& OutContact)
{
	FHit Hit;
	if (!Field.Sample(X, Y, Hit)) { return false; }
	OutContact = FContact{Hit.Point, Hit.Normal, Hit.Owner, Radius, bSeat ? &Field : nullptr, Fade};
	return true;
}

static TArray<double> ArcDistances(TConstArrayView<FContact> Samples)
{
	TArray<double> Distances{0.};
	for (int32 Index = 1; Index < Samples.Num(); ++Index)
	{
		Distances.Add(Distances.Last() + Distance3(Samples[Index - 1].P, Samples[Index].P));
	}
	return Distances;
}

static bool CurvePath(TConstArrayView<FVector> Controls, const FField& Field, double RadiusStart, double RadiusEnd, bool bFreeEnd,
	TArray<FContact>& OutPath)
{
	TArray<double> Lengths;
	for (int32 Index = 0; Index + 1 < Controls.Num(); ++Index) { Lengths.Add(Distance3(Controls[Index], Controls[Index + 1])); }
	const double Length = Sum(Lengths);
	const int32 Count = FMath::Max(8, static_cast<int32>(std::ceil(Length / 8.)));
	OutPath.Reset();
	for (int32 Index = 0; Index <= Count; ++Index)
	{
		const double T = static_cast<double>(Index) / Count;
		const FVector Point = Section::RampCurve(Controls, T);
		const double Radius = RadiusStart * (1 - T) + RadiusEnd * T;
		FContact& Item = OutPath.AddDefaulted_GetRef();
		if (!Contact(Field, Point.X, Point.Y, Radius, !(bFreeEnd && Length * (1 - T) < 90.), 1., Item)) { return false; }
		Item.N = FVector(0., 0., 1.);
	}
	return true;
}

static FVector Lerp3(const FVector& A, const FVector& B, double T)
{
	return FVector(A.X + (B.X - A.X) * T, A.Y + (B.Y - A.Y) * T, A.Z + (B.Z - A.Z) * T);
}

static FVector Perpendicular(const FVector& Direction)
{
	return FVector(-Direction.Y, Direction.X, 0.);
}

static double Turn(const FVector& First, const FVector& Last, double& OutAngle)
{
	OutAngle = Atan2(First.Y, First.X);
	return Modulo(Atan2(Last.Y, Last.X) - OutAngle + Pi, Tau) - Pi;
}

static bool RimPath(const FVector& A, const FVector& Tip, const FVector& B, const FField& Floor, double Radius, TArray<FContact>& OutPath)
{
	FVector Incoming{ForceInit};
	FVector Outgoing{ForceInit};
	if (!Unit(SubtractPoints(Tip, A), Incoming) || !Unit(SubtractPoints(B, Tip), Outgoing)) { return false; }
	const FVector First = Perpendicular(Incoming);
	const FVector Last = Perpendicular(Outgoing);
	const double Offset = Radius * 3.;
	double Angle = 0.0;
	const double Swing = Turn(First, Last, Angle);
	const auto Reach = [Radius, Offset](double T)
	{
		return Radius * .65 + (Offset - Radius * .65) * T * T * (3. - 2. * T) + Radius * .4 * Power(Sin(Pi * T), 2) * Sin(T * 6. + .4);
	};
	const auto Along = [](const FVector& From, const FVector& To, int32 Index, int32 Count)
	{
		return FVector(From.X + (To.X - From.X) * Index / Count, From.Y + (To.Y - From.Y) * Index / Count,
			From.Z + (To.Z - From.Z) * Index / Count);
	};
	TArray<FVector> Controls;
	int32 Count = FMath::Max(2, static_cast<int32>(std::ceil(Distance3(A, Tip) / 8.)));
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Controls.Add(AddPoints(Along(A, Tip, Index, Count), ScalePoint(First, Reach(static_cast<double>(Index) / Count))));
	}
	Count = FMath::Max(12, static_cast<int32>(std::ceil(std::fabs(Swing) * Offset / 4.)));
	for (int32 Index = 0; Index <= Count; ++Index)
	{
		const double Theta = Angle + Swing * Index / Count;
		Controls.Add(AddPoints(Tip, FVector(Offset * Cos(Theta), Offset * Sin(Theta), 0.)));
	}
	Count = FMath::Max(2, static_cast<int32>(std::ceil(Distance3(Tip, B) / 8.)));
	for (int32 Index = 1; Index <= Count; ++Index)
	{
		Controls.Add(AddPoints(Along(Tip, B, Index, Count), ScalePoint(Last, Reach(1. - static_cast<double>(Index) / Count))));
	}
	OutPath.Reset();
	for (const FVector& Point : Controls)
	{
		FContact& Item = OutPath.AddDefaulted_GetRef();
		if (!Contact(Floor, Point.X, Point.Y, Radius, false, 1., Item)) { return false; }
		Item.N = FVector(0., 0., 1.);
	}
	const TArray<double> Distances = ArcDistances(OutPath);
	for (int32 Index = 0; Index < OutPath.Num(); ++Index) { OutPath[Index].Fade = Min(1., (Distances.Last() - Distances[Index]) / 75.); }
	return true;
}

static bool ExtendTail(TConstArrayView<FContact> Path, const FVector& Start, const FVector& End, const FField& Floor, double Radius,
	TArray<FContact>& OutPath, double& OutBodyLength)
{
	const TArray<double> Distances = ArcDistances(Path);
	const double BodyLength = Distances.Last();
	const FVector Step = SubtractPoints(Path.Last().P, Path[Path.Num() - 2].P);
	FVector Incoming{ForceInit};
	FVector Outgoing{ForceInit};
	if (!Unit(FVector(Step.X, Step.Y, 0.), Incoming) || !Unit(SubtractPoints(End, Start), Outgoing)) { return false; }
	const FVector First = Perpendicular(Incoming);
	const FVector Last = Perpendicular(Outgoing);
	const double TurnRadius = Radius * 2.5;
	OutPath.Reset();
	for (int32 Index = 0; Index < Path.Num(); ++Index)
	{
		double T = Max(0., Min(1., 1. - (BodyLength - Distances[Index]) / 150.));
		T = T * T * (3. - 2. * T);
		const FVector Point = AddPoints(Path[Index].P, FVector(First.X * (TurnRadius - Radius * .65) * T,
			First.Y * (TurnRadius - Radius * .65) * T, First.Z * (TurnRadius - Radius * .65) * T));
		if (!Contact(Floor, Point.X, Point.Y, Radius, false, 1., OutPath.AddDefaulted_GetRef())) { return false; }
	}
	double Angle = 0.0;
	const double Swing = Turn(First, Last, Angle);
	int32 Count = FMath::Max(8, static_cast<int32>(std::ceil(std::fabs(Swing) * TurnRadius / 5.)));
	for (int32 Index = 1; Index <= Count; ++Index)
	{
		const double Theta = Angle + Swing * Index / Count;
		const FVector Point = AddPoints(Start, FVector(TurnRadius * Cos(Theta), TurnRadius * Sin(Theta), 0.));
		if (!Contact(Floor, Point.X, Point.Y, Radius, false, 1., OutPath.AddDefaulted_GetRef())) { return false; }
	}
	const FVector Endpoint = AddPoints(End, ScalePoint(Outgoing, 35.));
	Count = FMath::Max(12, static_cast<int32>(std::ceil(Distance3(Start, Endpoint) / 8.)));
	for (int32 Index = 1; Index <= Count; ++Index)
	{
		const double T = static_cast<double>(Index) / Count;
		double Offset = TurnRadius + (14. - TurnRadius) * T * T * (3. - 2. * T);
		Offset += 5. * Power(Sin(Pi * T), 2) * Sin(T * 5. + .8);
		const FVector Point = AddPoints(Lerp3(Start, Endpoint, T), ScalePoint(Last, Offset));
		if (!Contact(Floor, Point.X, Point.Y, Radius, false, 1., OutPath.AddDefaulted_GetRef())) { return false; }
	}
	OutBodyLength = BodyLength;
	return true;
}

namespace
{
	/** append_saddle's entry dict: the approach tube the saddle's front lofts out of. */
	struct FEntry
	{
		double Radius = 0.0;
		double Distance = 0.0;
		double Seed = 0.0;
	};
}

static double Asin98(double Value)
{
	const double Low = Value < .98 ? Value : .98;
	return Asin(Low > -.98 ? Low : -.98);
}

static double Clamp98(double Value)
{
	const double Low = Value < .98 ? Value : .98;
	return Low > -.98 ? Low : -.98;
}

static bool AppendSaddle(FOwners& Owners, const FFrame& Frame, TConstArrayView<FContact> Path, TConstArrayView<FVector> Edges,
	const FField& Floor, double Width, TConstArrayView<FMesh> Builder, const FVector& Forward, double BodyLength, const FEntry* Entry,
	const TCHAR* Name, FString& OutError)
{
	const uint32 Cell = Path[0].Cell;
	if (Path.ContainsByPredicate([Cell](const FContact& Item) { return Item.Cell != Cell; }))
	{
		OutError = TEXT("Scope one ledge owner for the saddle audition");
		return false;
	}
	FOwner* Owner = Owners.Find(Cell);
	if (!Owner) { OutError = TEXT("saddle owner missing"); return false; }
	const TArray<double> Distances = ArcDistances(Path);
	double SupportHeight = Path[0].P.Z;
	for (const FContact& Item : Path) { SupportHeight = Max(SupportHeight, Item.P.Z); }
	SupportHeight += 3.;
	TArray<FVector> Tangents;
	for (int32 Index = 0; Index < Path.Num(); ++Index)
	{
		const FVector Step = SubtractPoints(Path[FMath::Min(Index + 1, Path.Num() - 1)].P, Path[FMath::Max(Index - 1, 0)].P);
		FVector Tangent{ForceInit};
		if (!Unit(FVector(Step.X, Step.Y, 0.), Tangent)) { OutError = TEXT("Degenerate spine frame"); return false; }
		Tangents.Add(Tangent);
	}
	const double TailStart = SaddleTailStart;
	const auto DistanceAt = [&](double U)
	{
		const double T = Max(0., Min(1., (U - TailStart) / (1. - TailStart)));
		return U * BodyLength + (Distances.Last() - BodyLength) * T * T * (3. - 2. * T);
	};
	bool bFailed = false;
	const auto Place = [&](const FVector& Point, bool bUpper, const FVector2D& Bounds) -> FVector
	{
		const double U = Point.X;
		const double V = Point.Y;
		const double Z = Point.Z;
		double Distance = DistanceAt(U);
		const int32 Index = FMath::Max(0, FMath::Min(Path.Num() - 2, static_cast<int32>(Algo::UpperBound(Distances, Distance)) - 1));
		const double Blend = (Distance - Distances[Index]) / (Distances[Index + 1] - Distances[Index]);
		FVector P = Lerp3(Path[Index].P, Path[Index + 1].P, Blend);
		FVector Tangent{ForceInit};
		if (!Unit(Lerp3(Tangents[Index], Tangents[Index + 1], Blend), Tangent)) { bFailed = true; return P; }
		const FVector Side = Perpendicular(Tangent);
		int32 Best = 0;
		TArray<FVector, TInlineAllocator<4>> Closest;
		for (int32 Edge = 0; Edge + 1 < Edges.Num(); ++Edge)
		{
			const FVector Delta = SubtractPoints(Edges[Edge + 1], Edges[Edge]);
			const double T = Max(0., Min(1., Dot(SubtractPoints(P, Edges[Edge]), Delta) / Dot(Delta, Delta)));
			Closest.Add(AddPoints(Edges[Edge], ScalePoint(Delta, T)));
			if (Distance3(Closest.Last(), P) < Distance3(Closest[Best], P)) { Best = Closest.Num() - 1; }
		}
		const FVector Edge = Closest[Best];
		const double Offset = Dot(SubtractPoints(P, Edge), Side);
		double Hang = Max(0., Min(1., 1. + Dot(SubtractPoints(Edge, Edges[1]), Forward) / 180.));
		Hang = Hang * Hang * (3. - 2. * Hang);
		double Spread = Max(0., Min(1., V / .8));
		Spread = Spread * Spread * (3. - 2. * Spread);
		const double EdgeV = V < 0. ? V * (1. - Hang * (1. - .2 / .34)) : V;
		double Across = EdgeV * (.5 + .5 * (Hang + (1. - Hang) * Spread)) + .15 * (1. - Hang);
		const double Curl = Max(0., Min(1., -V / .2));
		Across -= .12 * (1. - Hang) * Curl * Curl * (3. - 2. * Curl);
		double Bend = Max(0., 1. - Distance3(Edge, Edges[1]) / 150.);
		Bend = Bend * Bend * (3. - 2. * Bend);
		P = AddPoints(P, FVector(-Forward.X * 50. * Bend, -Forward.Y * 50. * Bend, -Forward.Z * 50. * Bend));
		const double Shift = Across * Width - Min(Offset, 48.);
		FVector Q = AddPoints(P, ScalePoint(Side, Shift));
		if (V < 0. && Hang < 1.)
		{
			// Seat the draped back lip beside the cut instead of narrowing the ramp.
			Distance = Dot(SubtractPoints(Q, Edge), Side);
			const double Seated = -1. + 4. * Log1p(Exp(Min(80., (Distance + 1.) / 4.)));
			double EdgeWeight = Max(0., Min(1., -V / .08));
			EdgeWeight = EdgeWeight * EdgeWeight * (3. - 2. * EdgeWeight);
			Q = AddPoints(Q, FVector(Side.X * (Seated - Distance) * (1. - Hang) * EdgeWeight, Side.Y * (Seated - Distance) * (1. - Hang) * EdgeWeight,
				Side.Z * (Seated - Distance) * (1. - Hang) * EdgeWeight));
		}
		FHit Surface;
		if (Floor.Sample(Q.X, Q.Y, Surface))
		{
			const double Follow = Max(0., Min(1., (V - .6) / .5));
			Q = FVector(Q.X, Q.Y, SupportHeight * (1. - Follow) + Surface.Point.Z * Follow);
		}
		else
		{
			if (V > .15) { bFailed = true; return Q; }
			Q = FVector(Q.X, Q.Y, SupportHeight);
		}
		Q = FVector(Q.X, Q.Y, Q.Z + Z);
		if (Entry && U < .075)
		{
			const double Fraction = (V - Bounds.X) / (Bounds.Y - Bounds.X);
			double Angle = Asin98(2. * Fraction - 1.);
			Angle = bUpper ? Angle : Pi - Angle;
			const double Advance = EntryLength * (1. - U / .075);
			double Lateral = 0.0;
			double Outward = 0.0;
			FVector4 Colour{ForceInit};
			Section::Sample(Entry->Radius, Entry->Distance + Distance + Advance, Angle, Entry->Seed, 1., Lateral, Outward, Colour);
			FVector Target(P.X + (Side.X * Lateral + Tangent.X * Advance), P.Y + (Side.Y * Lateral + Tangent.Y * Advance),
				P.Z + (Side.Z * Lateral + Tangent.Z * Advance));
			Target = FVector(Target.X, Target.Y, P.Z + Outward);
			const double Ratio = U / .075;
			const double Weight = 1. - Ratio * Ratio * (3. - 2. * Ratio);
			Q = Lerp3(Q, Target, Weight);
		}
		return Frame.OwnerPoint(*Owner, Q);
	};
	FLevels Levels;
	for (int32 Level = 0; Level < 4; ++Level)
	{
		FMesh Mesh = Builder[Level];
		const TArray<FVector> Original = Mesh.Vertices;
		TMap<double, FVector2D> Bounds;
		for (const FVector& Point : Original)
		{
			// Keyed by the float u: -0.0 never occurs (u >= 0), so the double key is exact.
			if (FVector2D* Known = Bounds.Find(Point.X))
			{
				Known->X = Min(Known->X, Point.Y);
				Known->Y = Max(Known->Y, Point.Y);
			}
			else
			{
				Bounds.Add(Point.X, FVector2D(Point.Y, Point.Y));
			}
		}
		for (int32 Index = 0; Index < Original.Num(); ++Index)
		{
			Mesh.Vertices[Index] = Place(Original[Index], Index < Original.Num() / 2, Bounds[Original[Index].X]);
			if (bFailed) { OutError = TEXT("Ramp feed leaves its floor support"); return false; }
		}
		const double Phase = Entry ? Entry->Distance : 0.;
		for (int32 Index = 0; Index < Original.Num(); ++Index)
		{
			const double U = Original[Index].X;
			const double V = Original[Index].Y;
			double Across = Mesh.Uvs[Index].Y;
			double Advance = 0.;
			if (Entry && U < .075)
			{
				Advance = EntryLength * (1. - U / .075);
				const FVector2D& Range = Bounds[U];
				const double Fraction = (V - Range.X) / (Range.Y - Range.X);
				const double Target = .5 + .48 * Clamp98(2. * Fraction - 1.);
				const double Ratio = U / .075;
				const double Weight = 1. - Ratio * Ratio * (3. - 2. * Ratio);
				Across += (Target - Across) * Weight;
			}
			Mesh.Uvs[Index] = FVector2D((Phase + DistanceAt(U) + Advance) / 24., Across);
		}
		Levels.Add(MoveTemp(Mesh));
	}
	Owner->Spines.Set(Name, MoveTemp(Levels));
	return true;
}

static bool JoinEntry(FOwner& Record, TConstArrayView<FMesh> Builder, FString& OutError)
{
	FLevels* Approaches = Record.Spines.Find(TEXT("ramp_approach"));
	FLevels* Saddles = Record.Spines.Find(TEXT("ramp_saddle"));
	if (!Approaches || !Saddles) { OutError = TEXT("ramp entry pieces missing"); return false; }
	for (int32 Level = 0; Level < 4; ++Level)
	{
		const int32 Sides = TubeSides[Level];
		const FMesh& Approach = (*Approaches)[Level];
		const FMesh& Saddle = (*Saddles)[Level];
		const TArray<FVector>& Original = Builder[Level].Vertices;
		TArray<int32> Front;
		double Low = INFINITY;
		double High = -INFINITY;
		for (int32 Index = 0; Index < Original.Num(); ++Index)
		{
			if (Original[Index].X == 0.)
			{
				Front.Add(Index);
				Low = Min(Low, Original[Index].Y);
				High = Max(High, Original[Index].Y);
			}
		}
		TArray<TPair<double, int32>> Phases;
		for (const int32 Index : Front)
		{
			const double Fraction = (Original[Index].Y - Low) / (High - Low);
			double Angle = Asin98(2. * Fraction - 1.);
			if (Index >= Original.Num() / 2) { Angle = Pi - Angle; }
			const double Phase = Modulo(Angle, Tau);
			Phases.Emplace(Min(Phase, Tau - Phase) < 1e-8 ? 0. : Phase, Index);
		}
		Phases.Sort([](const TPair<double, int32>& A, const TPair<double, int32>& B)
		{
			return A.Key != B.Key ? A.Key < B.Key : A.Value < B.Value;
		});
		const int32 ApproachCount = Approach.Vertices.Num();
		const int32 Offset = ApproachCount - 1;
		TArray<int32> First;
		for (int32 Index = ApproachCount - Sides - 2; Index < ApproachCount - 2; ++Index) { First.Add(Index); }
		const double Shift = RoundHalfEven(Saddle.Uvs[Phases[0].Value].X - Approach.Uvs[First[0]].X - EntryLength / 24.);
		FMesh Merged;
		Merged.Vertices.Append(Approach.Vertices.GetData(), Offset);
		Merged.Vertices.Append(Saddle.Vertices);
		Merged.Uvs.Append(Approach.Uvs.GetData(), Offset);
		for (const FVector2D& Uv : Saddle.Uvs) { Merged.Uvs.Emplace(Uv.X - Shift, Uv.Y); }
		Merged.Colors.Append(Approach.Colors.GetData(), Offset);
		Merged.Colors.Append(Saddle.Colors);
		for (int32 At = 0; At + 2 < Approach.Triangles.Num(); At += 3)
		{
			const int32 A = Approach.Triangles[At], B = Approach.Triangles[At + 1], C = Approach.Triangles[At + 2];
			if (A != Offset && B != Offset && C != Offset) { Merged.Triangles.Append({A, B, C}); }
		}
		TSet<int32> FrontSet(Front);
		for (int32 At = 0; At + 2 < Saddle.Triangles.Num(); At += 3)
		{
			const int32 A = Saddle.Triangles[At], B = Saddle.Triangles[At + 1], C = Saddle.Triangles[At + 2];
			if (!(FrontSet.Contains(A) && FrontSet.Contains(B) && FrontSet.Contains(C))) { Merged.Triangles.Append({A + Offset, B + Offset, C + Offset}); }
		}
		TArray<int32> Second;
		for (const TPair<double, int32>& Phase : Phases) { Second.Add(Phase.Value + Offset); }
		const int32 Count = Second.Num();
		int32 A = 0;
		int32 B = 0;
		// The two boundary rings have unequal counts; advance in angular order.
		while (A < Sides || B < Count)
		{
			const double NextA = A < Sides ? (A + 1) * Tau / Sides : INFINITY;
			const double NextB = B < Count ? Phases[(B + 1) % Count].Key + (B + 1 >= Count ? Tau : 0.) : INFINITY;
			if (NextA <= NextB)
			{
				Merged.Triangles.Append({First[A % Sides], First[(A + 1) % Sides], Second[B % Count]});
				++A;
			}
			else
			{
				Merged.Triangles.Append({First[A % Sides], Second[(B + 1) % Count], Second[B % Count]});
				++B;
			}
		}
		(*Saddles)[Level] = MoveTemp(Merged);
	}
	Record.Spines.Remove(TEXT("ramp_approach"));
	return true;
}

static bool OriginalTunnel(const FFitInputs& Inputs, const FRow& Outlet, double Fraction, TArray<FMesh>& OutDonor, FVector& OutTarget,
	FString& OutError)
{
	const auto Matches = [&Outlet](const double (&Expected)[2][3])
	{
		const FVector* Actual[2] = {&Outlet.Low, &Outlet.High};
		for (int32 Corner = 0; Corner < 2; ++Corner)
		{
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				if (!(std::fabs((*Actual[Corner])[Axis] - Expected[Corner][Axis]) < .002)) { return false; }
			}
		}
		return true;
	};
	const double Repeated[2][3] = {{-2.6667, -5., 0.}, {2.6667, 5., 3.75}};
	const double ArmX[2][3] = {{-5., -2.6667, 0.}, {-3.0199, 2.6667, 3.75}};
	const double ArmY[2][3] = {{-2.6667, 3.0199, 0.}, {2.6667, 5., 3.75}};
	const bool bRepeatedPanel = Matches(Repeated);
	FString Arm;
	FVector Aim{ForceInit};
	if (Matches(ArmX)) { Arm = TEXT("arm_x"); Aim = FVector(-500. + 198. * Fraction, 0., 360.); }
	else if (Matches(ArmY)) { Arm = TEXT("arm_y"); Aim = FVector(0., 500. - 198. * Fraction, 360.); }
	else if (bRepeatedPanel) { Arm = TEXT("arm_y"); Aim = FVector(0., -500. + 200. * Fraction, 360.); }
	else { OutError = TEXT("Ramp audition needs the matching straight outlet donor"); return false; }
	OutDonor.Reset();
	for (const TCHAR* Finish : {TEXT("bed"), TEXT("veins")})
	{
		TArray<FMesh> Levels;
		if (!RecipeLevels(*Inputs.Recipe, FString::Printf(TEXT("mesh/tunnel/%s_%s"), *Arm, Finish), Levels) || Levels.IsEmpty())
		{
			OutError = TEXT("tunnel donor missing from the recipe");
			return false;
		}
		FMesh& Mesh = OutDonor.Add_GetRef(MoveTemp(Levels[0]));
		if (bRepeatedPanel)
		{
			for (FVector& Vertex : Mesh.Vertices) { Vertex = FVector(Vertex.X, -500. + (Vertex.Y - 302.) * 200. / 198., Vertex.Z); }
		}
		Mesh.Triangles = Reversed(Mesh.Triangles);
	}
	const FMesh& Veins = OutDonor.Last();
	bool bFound = false;
	double Best = 0.0;
	for (int32 Index = 0; Index < Veins.Vertices.Num(); ++Index)
	{
		const FVector& Point = Veins.Vertices[Index];
		if (!(Veins.Colors[Index].X > .9 && Point.Z > 330.)) { continue; }
		const double Apart = Distance3(Point, Aim);
		if (!bFound || Apart < Best)
		{
			bFound = true;
			Best = Apart;
			OutTarget = Point;
		}
	}
	if (!bFound) { OutError = TEXT("tunnel donor has no ridge"); return false; }
	return true;
}

static bool DescentPath(const FVector& Tip, const FVector& Forward, const FRow& Cap, const FField& Roof, const FField& Floor,
	const FVector& Target, const FJsonObject& Spec, TArray<FContact>& OutPath)
{
	const double Radius = Spec.GetNumberField(TEXT("roll_radius"));
	const TArray<double> Radii = Numbers(Spec, TEXT("radii"));
	TArray<FVector2D> Guide;
	for (const TSharedPtr<FJsonValue>& Point : Spec.GetArrayField(TEXT("roof_guide"))) { Guide.Add(Point2(Point)); }
	const FVector Start = AddPoints(Tip, ScalePoint(Forward, Radius));
	FHit First;
	FHit Last;
	if (!Floor.Sample(Start.X, Start.Y, First) || !Roof.Sample(Start.X, Start.Y, Last)) { return false; }
	const FVector Back(-Forward.X * Radius * 1.5, -Forward.Y * Radius * 1.5, -Forward.Z * Radius * 1.5);
	const FVector Controls[4] = {First.Point, AddPoints(First.Point, Back), AddPoints(Last.Point, Back), Last.Point};
	OutPath.Reset();
	for (int32 Index = 0; Index < 33; ++Index)
	{
		const double T = Index / 32.;
		double P[3] = {};
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			P[Axis] = Power(1 - T, 3) * Controls[0][Axis] + 3 * Power(1 - T, 2) * T * Controls[1][Axis] + 3 * (1 - T) * T * T * Controls[2][Axis] +
				Power(T, 3) * Controls[3][Axis];
		}
		FVector Normal{ForceInit};
		const double Lean = Sin(Pi * T);
		if (!Unit(FVector(-Forward.X * Lean + 0.0, -Forward.Y * Lean + 0.0, -Forward.Z * Lean + Cos(Pi * T)), Normal)) { return false; }
		OutPath.Add(FContact{FVector(P[0], P[1], P[2]), Normal, Cap.Cell, Radii[1] * (1 - T) + Radii[2] * T, nullptr, 1.});
	}
	const double Length = Distance3(Last.Point, Target);
	const int32 Count = FMath::Max(12, static_cast<int32>(std::ceil(Length / 8.)));
	const FVector Side = Perpendicular(Forward);
	for (int32 Index = 1; Index <= Count; ++Index)
	{
		const double T = static_cast<double>(Index) / Count;
		const double Shift = GuideOffset(Guide, T) * 145.;
		const FVector Point = AddPoints(Lerp3(Last.Point, Target, T), ScalePoint(Side, Shift));
		const double Fade = Min(1., Length * (1 - T) / 65.);
		if (!Contact(Roof, Point.X, Point.Y, Radii[2], true, Fade, OutPath.AddDefaulted_GetRef())) { return false; }
	}
	return true;
}

// ramp.append_tube over either sample type; Seat moves a ring point onto the sample's field, if it has one.
template <typename SampleType, typename SeatType>
static bool AppendTubeOver(FOwners& Owners, const FFrame& Frame, TConstArrayView<SampleType> Samples, const FString& Name, double Seed,
	SeatType&& Seat, FString& OutError)
{
	TArray<double> Distances{0.};
	for (int32 Index = 1; Index < Samples.Num(); ++Index)
	{
		Distances.Add(Distances.Last() + Distance3(Samples[Index - 1].P, Samples[Index].P));
	}
	TArray<TTuple<uint32, int32, int32>> Chunks;
	int32 Start = 0;
	for (int32 Index = 1; Index < Samples.Num(); ++Index)
	{
		if (Index == Samples.Num() - 1 || Samples[Index].Cell != Samples[Start].Cell)
		{
			Chunks.Emplace(Samples[Start].Cell, Start, Index);
			Start = Index;
		}
	}
	for (const TTuple<uint32, int32, int32>& Chunk : Chunks)
	{
		FOwner* Record = Owners.Find(Chunk.Get<0>());
		if (!Record) { OutError = TEXT("ramp tube owner missing"); return false; }
		for (int32 Level = 0; Level < 4; ++Level)
		{
			FMesh& Mesh = Record->Spines.FindOrAdd(Name)[Level];
			const int32 Sides = TubeSides[Level];
			const TArray<int32> Rings = RingIndices(Chunk.Get<1>(), Chunk.Get<2>(), Level);
			const int32 Offset = Mesh.Vertices.Num();
			const double Phase = std::floor(Distances[Chunk.Get<1>()] / 24.);
			for (const int32 Index : Rings)
			{
				const SampleType& Item = Samples[Index];
				FVector Tangent{ForceInit};
				FVector Normal{ForceInit};
				FVector Lateral{ForceInit};
				if (!Unit(SubtractPoints(Samples[FMath::Min(Index + 1, Samples.Num() - 1)].P, Samples[FMath::Max(Index - 1, 0)].P), Tangent) ||
					!Unit(SubtractPoints(Item.N, ScalePoint(Tangent, Dot(Item.N, Tangent))), Normal) || !Unit(Cross(Normal, Tangent), Lateral))
				{
					OutError = TEXT("Degenerate spine frame");
					return false;
				}
				for (int32 Side = 0; Side < Sides; ++Side)
				{
					const double Angle = Tau * Side / Sides;
					double Across = 0.0;
					double Outward = 0.0;
					FVector4 Colour{ForceInit};
					Section::Sample(Item.Radius, Distances[Index], Angle, Seed, Item.Fade, Across, Outward, Colour);
					FVector P = AddPoints(Item.P, ScalePoint(Lateral, Across));
					FVector N = Normal;
					if (!Seat(Item, P, N)) { OutError = TEXT("Ramp feed leaves its support"); return false; }
					P = AddPoints(P, ScalePoint(N, Outward));
					Mesh.Vertices.Add(Frame.OwnerPoint(*Record, P));
					Mesh.Uvs.Emplace(Distances[Index] / 24. - Phase, .5 + .48 * Sin(Angle));
					Mesh.Colors.Add(Colour);
				}
			}
			AppendTubeFaces(Mesh, Offset, Rings.Num(), Sides);
			AppendTubeCaps(Mesh, Offset, Rings.Num(), Sides, [&](int32 Ring) { return FVector2D(Distances[Rings[Ring]] / 24. - Phase, .5); });
		}
	}
	return true;
}

static bool AppendTube(FOwners& Owners, const FFrame& Frame, TConstArrayView<FContact> Samples, const TCHAR* Name, double Seed,
	FString& OutError)
{
	return AppendTubeOver(Owners, Frame, Samples, Name, Seed, [](const FContact& Item, FVector& InOutPoint, FVector& InOutNormal)
	{
		if (!Item.Field) { return true; }
		FHit Hit;
		if (!Item.Field->Sample(InOutPoint.X, InOutPoint.Y, Hit)) { return false; }
		InOutPoint = Hit.Point;
		InOutNormal = Item.Field->bUnderside ? Hit.Normal : FVector(0., 0., 1.);
		return true;
	}, OutError);
}

bool AppendTube(FOwners& Owners, const FFrame& Frame, TConstArrayView<FTubeSample> Samples, const FString& Name, double Seed,
	FString& OutError)
{
	return AppendTubeOver(Owners, Frame, Samples, Name, Seed, [](const FTubeSample&, FVector&, FVector&) { return true; }, OutError);
}

bool FitRamp(FOwners& Owners, TConstArrayView<FRow> Rows, const FFrame& Frame, const FFitInputs& Inputs, FString& OutError)
{
	const TSharedPtr<FJsonObject>* Found = nullptr;
	if (!Inputs.Network->TryGetObjectField(TEXT("ramp_feed"), Found)) { return true; }
	const FJsonObject& Spec = **Found;
	FRampContext Context;
	if (!RampContext(Rows, Context, OutError)) { return false; }
	if (!Context.Ramp) { return true; }
	const FRow& Ramp = *Context.Ramp;
	const FRow& Cap = *Context.Cap;
	const FRow& Outlet = *Context.Outlet;
	{
		TArray<FPatch> Patches;
		const uint32 Scope[1] = {Cap.Cell};
		if (!Describe(MakeArrayView(&Cap, 1), Scope, Patches, OutError)) { return false; }
		TArray<const FPatch*> Pointers;
		for (const FPatch& Patch : Patches) { Pointers.Add(&Patch); }
		FLevels Crown;
		for (const double Step : {12.5, 25., 50., 100.})
		{
			TArray<FMesh> Parts;
			for (const FPatch& Patch : Patches)
			{
				Parts.Add(Build(Patch, Step, [&Inputs](ERole Role, double U, double V) { return Inputs.Relief(Role, U, V); }, ExposedEdges(Patch, Pointers)));
			}
			Crown.Add(Combine(Parts));
		}
		FOwner& Record = Owners.Assign(Cap.Cell);
		ResetOwner(Record, Cap);
		Record.Groups.Set(TEXT("crown"), MoveTemp(Crown));
	}
	if (!Owners.Find(Outlet.Cell)) { ResetOwner(Owners.Assign(Outlet.Cell), Outlet); }
	FField Floor(false);
	FField Roof(true);
	for (const TUniquePtr<FOwner>& Item : Owners.Items)
	{
		const FOwner& Record = *Item;
		for (const TPair<FString, FLevels>& Group : Record.Groups.Items)
		{
			const auto Transform = [&](const FVector& Point) { return Frame.LocalOf(Record, Point); };
			if (Group.Key == TEXT("floor") && Record.Cell != Ramp.Cell) { Floor.Add(Record.Cell, Group.Value[0], Transform); }
			if (Group.Key == TEXT("crown") && (Record.Cell == Ramp.Cell || Record.Cell == Cap.Cell)) { Roof.Add(Record.Cell, Group.Value[0], Transform); }
		}
	}
	TArray<FMesh> Donor;
	FVector DonorTarget{ForceInit};
	if (!OriginalTunnel(Inputs, Outlet, Spec.GetNumberField(TEXT("tunnel_fraction")), Donor, DonorTarget, OutError)) { return false; }
	for (const FMesh& Mesh : Donor) { Roof.Add(Outlet.Cell, Mesh, [&](const FVector& Point) { return Frame.Local(WorldPoint(Outlet, Point)); }); }
	FVector A{ForceInit}, Tip{ForceInit}, B{ForceInit}, Forward{ForceInit};
	if (!Ledge(Ramp, Outlet, Frame, A, Tip, B, Forward, OutError)) { return false; }
	const TArray<double> Radii = Numbers(Spec, TEXT("radii"));
	const double Seed = Spec.GetNumberField(TEXT("seed"));
	TArray<FContact> Rim;
	if (!RimPath(A, Tip, B, Floor, Radii[1], Rim)) { OutError = TEXT("Ramp feed leaves its floor support"); return false; }
	FVector Incoming{ForceInit};
	Unit(SubtractPoints(Tip, A), Incoming);
	TArray<FVector2D> Guide;
	for (const TSharedPtr<FJsonValue>& Point : Spec.GetArrayField(TEXT("approach"))) { Guide.Add(Point2(Point)); }
	if (Forward.X < 0)
	{
		for (FVector2D& Point : Guide) { Point = FVector2D(-Point.X, -Point.Y); }
		// The nearest original floor network node to the mirrored start (first of equals).
		bool bFirst = true;
		double Best = 0.0;
		FVector2D Nearest = Guide[0];
		for (const TSharedPtr<FJsonValue>& Route : Inputs.Network->GetArrayField(TEXT("floor")))
		{
			for (const TSharedPtr<FJsonValue>& Value : Route->AsObject()->GetArrayField(TEXT("points")))
			{
				const FVector2D Node = Point2(Value);
				const double Apart = Distance2(Node.X, Node.Y, Guide[0].X, Guide[0].Y);
				if (bFirst || Apart < Best) { bFirst = false; Best = Apart; Nearest = Node; }
			}
		}
		Guide[0] = Nearest;
	}
	TArray<FVector> Controls;
	for (const FVector2D& Point : Guide) { Controls.Emplace(Point.X * Frame.Half[0], Point.Y * Frame.Half[1], 0.); }
	Controls.Add(AddPoints(Rim[0].P, FVector(-Incoming.X * 140., -Incoming.Y * 140., -Incoming.Z * 140.)));
	Controls.Add(Rim[0].P);
	TArray<FContact> Approach;
	TArray<FContact> Descent;
	if (!CurvePath(Controls, Floor, Radii[0], Radii[1], true, Approach) ||
		!DescentPath(Tip, Forward, Cap, Roof, Floor, Frame.Local(WorldPoint(Outlet, DonorTarget)), Spec, Descent))
	{
		OutError = TEXT("Ramp feed leaves its support");
		return false;
	}
	if (!AppendTube(Owners, Frame, Approach, TEXT("ramp_approach"), Seed, OutError) ||
		!AppendTube(Owners, Frame, Descent, TEXT("ramp_descent"), Seed, OutError))
	{
		return false;
	}
	FVector End{ForceInit};
	if (!TailEnd(Ramp, B, Tip, Frame, End, OutError)) { return false; }
	TArray<FContact> Tail;
	double BodyLength = 0.0;
	if (!ExtendTail(Rim, B, End, Floor, Radii[1], Tail, BodyLength)) { OutError = TEXT("Ramp feed leaves its floor support"); return false; }
	TArray<FMesh> Saddles;
	TArray<FMesh> Mucus;
	for (int32 Level = 0; Level < 4; ++Level)
	{
		Saddles.Add(SaddleMesh(Level));
		Mucus.Add(MucusMesh(Level));
	}
	const FEntry Entry{Approach.Last().Radius, ArcDistances(Approach).Last(), Seed};
	const FVector Edges[4] = {A, Tip, B, End};
	const double Width = Spec.GetNumberField(TEXT("saddle_width"));
	if (!AppendSaddle(Owners, Frame, Tail, Edges, Floor, Width, Saddles, Forward, BodyLength, &Entry, TEXT("ramp_saddle"), OutError))
	{
		return false;
	}
	FOwner* Ledger = Owners.Find(Tail[0].Cell);
	if (!Ledger || !JoinEntry(*Ledger, Saddles, OutError)) { return false; }
	return AppendSaddle(Owners, Frame, Tail, Edges, Floor, Width, Mucus, Forward, BodyLength, nullptr, TEXT("ramp_mucus"), OutError);
}
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
