#include "AcOlthoiWideRoomGeneratorRoutes.h"

#include "AcOlthoiWideRoomGeneratorMath.h"
#include "Algo/Reverse.h"

#include <cmath>

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

namespace AcOlthoiWideRoomGenerator
{
using AcOlthoiGeneratorMath::Distance2;
using AcOlthoiGeneratorMath::Distance3;
using AcOlthoiGeneratorMath::Hypot;
using AcOlthoiGeneratorMath::Min;
using AcOlthoiGeneratorMath::Max;

FPoint2 Interpolate(const FPoint2& A, const FPoint2& B, double T)
{
	return {A.X + (B.X - A.X) * T, A.Y + (B.Y - A.Y) * T};
}

static double Dist(const FPoint2& A, const FPoint2& B)
{
	return Distance2(A.X, A.Y, B.X, B.Y);
}

// Python's // on ints.
static int64 FloorDivide(int64 Value, int64 Divisor)
{
	const int64 Quotient = Value / Divisor;
	return (Value % Divisor != 0 && (Value < 0) != (Divisor < 0)) ? Quotient - 1 : Quotient;
}

FGroundPlan::FGroundPlan(const FSurfaces& InSurfaces, EKind InKind, const FCellLinks& InLinks, const FCellOpenings& InOpenings)
	: Surfaces(InSurfaces), Kind(InKind), Links(InLinks), Openings(InOpenings)
{
	TSet<TPair<int64, int64>> Unique;
	for (const TPair<int64, int64>& Bin : Surfaces.BinKeys(Kind)) { Unique.Add({FloorDivide(Bin.Key, 4), FloorDivide(Bin.Value, 4)}); }
	TArray<TPair<int64, int64>> Ordered = Unique.Array();
	Ordered.Sort([](const TPair<int64, int64>& A, const TPair<int64, int64>& B)
	{
		return A.Key < B.Key || (A.Key == B.Key && A.Value < B.Value);
	});
	for (const TPair<int64, int64>& Cell : Ordered)
	{
		const FPoint2 Point{static_cast<double>(Cell.Key) * 200. + 100., static_cast<double>(Cell.Value) * 200. + 100.};
		if (const TOptional<FHit> Hit = Sample(Point.X, Point.Y))
		{
			Nodes.Add(Point, *Hit);
			NodeOrder.Add(Point);
		}
	}
}

bool FGroundPlan::Supports(const FHit& A, const FHit& B) const
{
	if (A.Owner != B.Owner)
	{
		const TSet<uint32>* Linked = Links.Find(A.Owner);
		if (!Linked || !Linked->Contains(B.Owner)) { return false; }
		const TArray<FPlanBox>* Boxes = Openings.Find({A.Owner, B.Owner});
		bool bThrough = false;
		for (int32 Index = 0; Boxes && !bThrough && Index < Boxes->Num(); ++Index)
		{
			const FPlanBox& Box = (*Boxes)[Index];
			bThrough = Min(A.Point.X, B.Point.X) <= Box.High.X + 5. && Max(A.Point.X, B.Point.X) >= Box.Low.X - 5. &&
				Min(A.Point.Y, B.Point.Y) <= Box.High.Y + 5. && Max(A.Point.Y, B.Point.Y) >= Box.Low.Y - 5.;
		}
		if (!bThrough) { return false; }
	}
	return std::fabs(B.Point.Z - A.Point.Z) < 35. + 1.1 * Distance2(A.Point.X, A.Point.Y, B.Point.X, B.Point.Y);
}

TArray<FHit> FGroundPlan::Hits(TConstArrayView<FPoint2> Points, double Radius)
{
	TArray<FHit> Found;
	for (int32 Index = 0; Index < Points.Num(); ++Index)
	{
		const FPoint2& Point = Points[Index];
		const FPoint2& A = Points[FMath::Max(0, Index - 1)];
		const FPoint2& B = Points[FMath::Min(Points.Num() - 1, Index + 1)];
		const double Dx = B.X - A.X;
		const double Dy = B.Y - A.Y;
		const double Pair[2] = {Dx, Dy};
		const double Length = Hypot(Pair);
		if (Length < .001) { return {}; }
		const TOptional<FHit> Hit = Sample(Point.X, Point.Y);
		if (!Hit || (!Found.IsEmpty() && !Supports(Found.Last(), *Hit))) { return {}; }
		for (const double Side : {-Radius, Radius})
		{
			const TOptional<FHit> Shoulder = Sample(Point.X - Dy / Length * Side, Point.Y + Dx / Length * Side);
			if (!Shoulder || !Supports(*Hit, *Shoulder)) { return {}; }
		}
		Found.Add(*Hit);
	}
	return Found;
}

TArray<FPoint2> FGroundPlan::Neighbors(const FPoint2& Node)
{
	if (const TArray<FPoint2>* Known = Edges.Find(Node)) { return *Known; }
	TArray<FPoint2> Options;
	for (const double Dx : {-200., 0., 200.})
	{
		for (const double Dy : {-200., 0., 200.})
		{
			const FPoint2 Other{Node.X + Dx, Node.Y + Dy};
			if (Other == Node || !Nodes.Contains(Other)) { continue; }
			const TPair<FPoint2, FPoint2> Key = Other < Node ? TPair<FPoint2, FPoint2>(Other, Node) : TPair<FPoint2, FPoint2>(Node, Other);
			bool* Clear = ClearEdges.Find(Key);
			if (!Clear)
			{
				TArray<FPoint2> Probes;
				for (int32 Step = 0; Step <= 16; ++Step) { Probes.Add(Interpolate(Node, Other, Step / 16.)); }
				const bool bClear = !Hits(Probes, Kind == EKind::Crown ? 22. : 14.).IsEmpty();
				Clear = &ClearEdges.Add(Key, bClear);
			}
			if (*Clear) { Options.Add(Other); }
		}
	}
	Edges.Add(Node, Options);
	return Options;
}

namespace
{
	struct FQueued
	{
		double Cost = 0.0;
		FPoint2 Node;
	};
}

TArray<FPoint2> FGroundPlan::Shortest(const FPoint2& Start, const TSet<FPoint2>& Targets, const FPoint2& Guide)
{
	TMap<FPoint2, double> Costs{{Start, 0.}};
	TMap<FPoint2, FPoint2> Parents;
	// heapq over (cost, node) tuples: the node breaks cost ties.
	const auto Before = [](const FQueued& A, const FQueued& B) { return A.Cost < B.Cost || (A.Cost == B.Cost && A.Node < B.Node); };
	TArray<FQueued> Queue{{0., Start}};
	while (!Queue.IsEmpty())
	{
		FQueued Item;
		Queue.HeapPop(Item, Before);
		if (Item.Cost != Costs[Item.Node]) { continue; }
		if (Targets.Contains(Item.Node))
		{
			TArray<FPoint2> Path{Item.Node};
			while (Path.Last() != Start) { Path.Add(Parents[Path.Last()]); }
			Algo::Reverse(Path);
			return Path;
		}
		for (const FPoint2& Other : Neighbors(Item.Node))
		{
			double Weight = 1. + Min(2.5, Dist(Other, Guide) / 850.) * .55;
			if (Kind == EKind::Floor)
			{
				// Favour the room's banks and keep the walk between mouths open.
				Weight *= Nodes[Other].Normal.Z < .96 ? .65 : 1.;
			}
			const double Distance = Item.Cost + Dist(Item.Node, Other) * Weight;
			const double* Known = Costs.Find(Other);
			if (Distance < (Known ? *Known : INFINITY))
			{
				Costs.Add(Other, Distance);
				Parents.Add(Other, Item.Node);
				Queue.HeapPush({Distance, Other}, Before);
			}
		}
	}
	return {};
}

void FGroundPlan::ReachableNodes(const FPoint2& Point, TConstArrayView<FPoint2> Candidates, double Radius,
	TFunctionRef<bool(const FPoint2&)> Visit)
{
	TArray<TPair<double, FPoint2>> Ordered;
	for (const FPoint2& Node : Candidates) { Ordered.Emplace(Dist(Node, Point), Node); }
	Ordered.StableSort([](const TPair<double, FPoint2>& A, const TPair<double, FPoint2>& B) { return A.Key < B.Key; });
	for (const TPair<double, FPoint2>& Item : Ordered)
	{
		if (Item.Key > 355.) { break; }
		const FPoint2 Pair[2] = {Point, Item.Value};
		if (Item.Key < 1. || !Smooth(Pair, Radius).IsEmpty())
		{
			if (Visit(Item.Value)) { return; }
		}
	}
}

TArray<FHit> FGroundPlan::Smooth(TConstArrayView<FPoint2> Controls, double Radius)
{
	TArray<FPoint2> Clean{Controls[0]};
	for (int32 Index = 1; Index < Controls.Num(); ++Index)
	{
		if (Dist(Controls[Index], Clean.Last()) > 1.) { Clean.Add(Controls[Index]); }
	}
	if (Clean.Num() < 2) { return {}; }
	// Chaikin corners stay inside the neighbouring segments' triangle.
	// Validate the entire ribbon on real geometry, including after smoothing.
	static const TPair<int32, double> Passes[4] = {{3, .25}, {2, .25}, {1, .16}, {1, .07}};
	for (const TPair<int32, double>& Pass : Passes)
	{
		const double Cut = Pass.Value;
		TArray<FPoint2> Points = Clean;
		for (int32 Round = 0; Round < Pass.Key; ++Round)
		{
			TArray<FPoint2> Next{Points[0]};
			for (int32 Index = 0; Index + 1 < Points.Num(); ++Index)
			{
				Next.Add(Interpolate(Points[Index], Points[Index + 1], Cut));
				Next.Add(Interpolate(Points[Index], Points[Index + 1], 1. - Cut));
			}
			Next.Add(Points.Last());
			Points = MoveTemp(Next);
		}
		TArray<FPoint2> Line{Points[0]};
		for (int32 Index = 0; Index + 1 < Points.Num(); ++Index)
		{
			const int32 Count = FMath::Max(1, static_cast<int32>(std::ceil(Dist(Points[Index], Points[Index + 1]) / 20.)));
			for (int32 Step = 1; Step <= Count; ++Step)
			{
				Line.Add(Interpolate(Points[Index], Points[Index + 1], static_cast<double>(Step) / Count));
			}
		}
		// Even spacing avoids tiny rings on a sharp change of slope.
		TArray<FPoint2> Spaced{Line[0]};
		for (int32 Index = 1; Index + 1 < Line.Num(); ++Index)
		{
			if (Dist(Line[Index], Spaced.Last()) >= 13. && Dist(Line[Index], Line.Last()) > 5.) { Spaced.Add(Line[Index]); }
		}
		Spaced.Add(Line.Last());
		TArray<FHit> Result = Hits(Spaced, Radius);
		if (!Result.IsEmpty()) { return Result; }
	}
	return {};
}

TArray<TArray<FHit>> FGroundPlan::Routes(TConstArrayView<FPoint2> Anchors, double Radius)
{
	if (Nodes.Num() < 2) { return {}; }
	TArray<FPoint2> Candidates;
	for (const FPoint2& Point : NodeOrder)
	{
		if (Sample(Point.X + Radius, Point.Y + 0.0) && Sample(Point.X - Radius, Point.Y + 0.0) && Sample(Point.X + 0.0, Point.Y + Radius) &&
			Sample(Point.X + 0.0, Point.Y - Radius))
		{
			Candidates.Add(Point);
		}
	}
	if (Candidates.Num() < 2) { return {}; }
	// Separate surface islands before choosing a trunk. A hole or a stacked
	// gallery can disconnect the roof even though the room itself connects.
	TSet<FPoint2> Remaining(Candidates);
	TArray<TPair<FPoint2, TOptional<FPoint2>>> Entries;
	for (const FPoint2& Anchor : Anchors)
	{
		TOptional<FPoint2> Entry;
		ReachableNodes(Anchor, Candidates, Radius, [&Entry](const FPoint2& Node) { Entry = Node; return true; });
		if (TPair<FPoint2, TOptional<FPoint2>>* Known = Entries.FindByPredicate([&Anchor](const auto& Item) { return Item.Key == Anchor; }))
		{
			Known->Value = Entry;
		}
		else { Entries.Emplace(Anchor, Entry); }
	}
	TArray<TPair<TArray<FPoint2>, TArray<FPoint2>>> Islands;
	for (const FPoint2& Seed : Candidates)
	{
		if (!Remaining.Contains(Seed)) { continue; }
		Remaining.Remove(Seed);
		TArray<FPoint2> Island{Seed};
		for (int32 Next = 0; Next < Island.Num(); ++Next)
		{
			for (const FPoint2& Other : Neighbors(Island[Next]))
			{
				if (Remaining.Contains(Other))
				{
					Remaining.Remove(Other);
					Island.Add(Other);
				}
			}
		}
		if (Island.Num() < 3) { continue; }
		const TSet<FPoint2> Inside(Island);
		TArray<FPoint2> Tips;
		for (const TPair<FPoint2, TOptional<FPoint2>>& Entry : Entries)
		{
			if (Entry.Value && Inside.Contains(*Entry.Value)) { Tips.Add(Entry.Key); }
		}
		if (Tips.IsEmpty() && Island.Num() < 6) { continue; }
		Island.Sort();
		Islands.Emplace(MoveTemp(Tips), MoveTemp(Island));
	}
	// Keep one trunk. Do not sprout unrelated gills on every isolated lid.
	if (Islands.IsEmpty()) { return {}; }
	int32 Best = 0;
	for (int32 Index = 1; Index < Islands.Num(); ++Index)
	{
		const int32 Tips = Islands[Index].Key.Num();
		const int32 BestTips = Islands[Best].Key.Num();
		if (Tips > BestTips || (Tips == BestTips && Islands[Index].Value.Num() > Islands[Best].Value.Num())) { Best = Index; }
	}
	const TArray<FPoint2>& Tips = Islands[Best].Key;
	const TArray<FPoint2>& Island = Islands[Best].Value;
	TArray<TArray<FHit>> Runs = IslandRoutes(Tips, Island, Radius);
	if (Runs.IsEmpty() && !Tips.IsEmpty())
	{
		// A bound mouth may sit on a sharp step. Prefer a supported bank
		// branch and report the unjoined mouth, keeping the aperture clear.
		for (const FPoint2& Anchor : Tips)
		{
			Runs = IslandRoutes({Anchor}, Island, Radius);
			if (!Runs.IsEmpty()) { break; }
		}
		if (Runs.IsEmpty()) { Runs = IslandRoutes({}, Island, Radius); }
	}
	return Runs;
}

TArray<TArray<FHit>> FGroundPlan::IslandRoutes(TArray<FPoint2> Tips, TConstArrayView<FPoint2> Island, double Radius)
{
	TArray<FPoint2> Boundary;
	for (const FPoint2& Point : Island)
	{
		if (Neighbors(Point).Num() < 8) { Boundary.Add(Point); }
	}
	if (Boundary.IsEmpty()) { Boundary.Append(Island); }
	if (Tips.IsEmpty())
	{
		FPoint2 Lowest = Boundary[0];
		for (const FPoint2& Point : Boundary) { if (Point < Lowest) { Lowest = Point; } }
		Tips.Add(Lowest);
	}
	if (Tips.Num() == 1)
	{
		FPoint2 Farthest = Boundary[0];
		double Far = Dist(Tips[0], Farthest);
		for (const FPoint2& Point : Boundary)
		{
			const double Distance = Dist(Tips[0], Point);
			if (Distance > Far) { Far = Distance; Farthest = Point; }
		}
		Tips.Add(Farthest);
	}
	FPoint2 First = Tips[0];
	FPoint2 Last = Tips[1];
	double Widest = -INFINITY;
	for (int32 I = 0; I < Tips.Num(); ++I)
	{
		for (int32 J = I + 1; J < Tips.Num(); ++J)
		{
			const double Distance = Dist(Tips[I], Tips[J]);
			if (Distance > Widest) { Widest = Distance; First = Tips[I]; Last = Tips[J]; }
		}
	}
	{
		TArray<FPoint2> Ordered{First, Last};
		for (const FPoint2& Point : Tips) { if (Point != First && Point != Last) { Ordered.Add(Point); } }
		Tips = MoveTemp(Ordered);
	}
	TArray<TArray<FHit>> Runs;
	// The finished trunk's 2 m nodes and where the route crossed each, in insertion order.
	TArray<TPair<FPoint2, FPoint2>> Tree;
	TMap<FPoint2, FPoint2> TreeIndex;
	for (int32 TipIndex = 1; TipIndex < Tips.Num(); ++TipIndex)
	{
		const FPoint2 Tip = Tips[TipIndex];
		// A bend away from the line of travel gives the main vessel a broad arc.
		FPoint2 Dest = First;
		if (!Tree.IsEmpty())
		{
			Dest = Tree[0].Value;
			double Nearest = Dist(Dest, Tip);
			for (const TPair<FPoint2, FPoint2>& Item : Tree)
			{
				const double Distance = Dist(Item.Value, Tip);
				if (Distance < Nearest) { Nearest = Distance; Dest = Item.Value; }
			}
		}
		const double Dx = Tip.X - Dest.X;
		const double Dy = Tip.Y - Dest.Y;
		const double Pair[2] = {Dx, Dy};
		const double Length = Max(1., Hypot(Pair));
		const double Bow = Min(Length * .24, 460.) * (Kind == EKind::Crown ? 1. : -1.);
		const FPoint2 Guide{(Tip.X + Dest.X) * .5 - Dy / Length * Bow, (Tip.Y + Dest.Y) * .5 + Dx / Length * Bow};
		TSet<FPoint2> Ends;
		if (!Tree.IsEmpty()) { for (const TPair<FPoint2, FPoint2>& Item : Tree) { Ends.Add(Item.Key); } }
		else { ReachableNodes(Dest, Island, Radius, [&Ends](const FPoint2& Node) { Ends.Add(Node); return false; }); }
		if (Ends.IsEmpty()) { continue; }
		ReachableNodes(Tip, Island, Radius, [&](const FPoint2& Start)
		{
			const TArray<FPoint2> Path = Shortest(Start, Ends, Guide);
			if (Path.IsEmpty()) { return false; }
			FPoint2 End = Tree.IsEmpty() ? Dest : TreeIndex[Path.Last()];
			TArray<FPoint2> Controls{Tip};
			Controls.Append(Path);
			Controls.Add(End);
			if (Tree.IsEmpty() && Path.Num() > 2)
			{
				FPoint2 Pivot = Island[0];
				double Nearest = Dist(Pivot, Guide);
				for (const FPoint2& Point : Island)
				{
					const double Distance = Dist(Point, Guide);
					if (Distance < Nearest) { Nearest = Distance; Pivot = Point; }
				}
				const TArray<FPoint2> Head = Shortest(Start, TSet<FPoint2>{Pivot}, Guide);
				const TArray<FPoint2> Tail = Shortest(Pivot, Ends, Guide);
				if (!Head.IsEmpty() && !Tail.IsEmpty())
				{
					TSet<FPoint2> Leading;
					for (int32 Index = 0; Index + 1 < Head.Num(); ++Index) { Leading.Add(Head[Index]); }
					if (!Tail.ContainsByPredicate([&Leading](const FPoint2& Point) { return Leading.Contains(Point); }))
					{
						Controls = {Tip};
						Controls.Append(Head);
						Controls.Append(MakeArrayView(Tail.GetData() + 1, Tail.Num() - 1));
						Controls.Add(End);
					}
				}
			}
			TArray<FHit> Hits = Smooth(Controls, Radius);
			if (Hits.IsEmpty())
			{
				TArray<FPoint2> Direct{Tip};
				Direct.Append(Path);
				Direct.Add(End);
				Hits = Smooth(Direct, Radius);
			}
			if (Hits.IsEmpty())
			{
				// A junction's cheapest approach can round across a bank
				// edge. Try another contact along the same finished trunk.
				TArray<FPoint2> Alternates;
				for (const FPoint2& Point : Ends) { if (Point != Path.Last()) { Alternates.Add(Point); } }
				Alternates.Sort([&Start](const FPoint2& A, const FPoint2& B)
				{
					const double DistanceA = Dist(Start, A);
					const double DistanceB = Dist(Start, B);
					return DistanceA < DistanceB || (DistanceA == DistanceB && A < B);
				});
				for (int32 Index = 0; Index < FMath::Min(5, Alternates.Num()); ++Index)
				{
					const FPoint2& Alternate = Alternates[Index];
					const TArray<FPoint2> Detour = Shortest(Start, TSet<FPoint2>{Alternate}, Guide);
					if (Detour.IsEmpty()) { continue; }
					End = Tree.IsEmpty() ? Dest : TreeIndex[Alternate];
					TArray<FPoint2> Around{Tip};
					Around.Append(Detour);
					Around.Add(End);
					Hits = Smooth(Around, Radius);
					if (!Hits.IsEmpty()) { break; }
				}
			}
			if (Hits.IsEmpty() || Distance3(Hits[0].Point, Hits.Last().Point) < 80.) { return false; }
			// Branches join a point on the finished trunk, including its bow.
			for (const FHit& Hit : Hits)
			{
				const FPoint2 Node{std::floor(Hit.Point.X / 200) * 200. + 100., std::floor(Hit.Point.Y / 200) * 200. + 100.};
				if (Nodes.Contains(Node) && !TreeIndex.Contains(Node))
				{
					TreeIndex.Add(Node, {Hit.Point.X, Hit.Point.Y});
					Tree.Emplace(Node, FPoint2{Hit.Point.X, Hit.Point.Y});
				}
			}
			Runs.Add(MoveTemp(Hits));
			return true;
		});
	}
	return Runs;
}
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
