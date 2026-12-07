#include "AcOlthoiWideRoomGeneratorDressing.h"

#include "AcOlthoiWideRoomGeneratorLod.h"
#include "AcOlthoiWideRoomGeneratorMath.h"
#include "AcOlthoiWideRoomGeneratorRamp.h"
#include "AcOlthoiWideRoomGeneratorRoutes.h"
#include "AcOlthoiWideRoomGeneratorSpine.h"
#include "Dom/JsonValue.h"

#include <cmath>

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

namespace AcOlthoiWideRoomGenerator
{
using AcOlthoiGeneratorMath::Sum;
using AcOlthoiGeneratorMath::Distance2;
using AcOlthoiGeneratorMath::Distance3;
using AcOlthoiGeneratorMath::Min;
using AcOlthoiGeneratorMath::Max;
using AcOlthoiGeneratorMath::Power;
using AcOlthoiGeneratorMath::Sin;
using AcOlthoiGeneratorMath::Pi;

bool FRouteDonor::Load(const FFitInputs& Inputs, FString& OutError)
{
	if (!GalleryDonor(Inputs, Jambs, Canopy, OutError)) { return false; }
	double Low[3] = {INFINITY, INFINITY, INFINITY};
	double High[3] = {-INFINITY, -INFINITY, -INFINITY};
	for (const FMesh& Level : Canopy)
	{
		for (const FVector& Point : Level.Vertices)
		{
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				Low[Axis] = Min(Low[Axis], Point[Axis]);
				High[Axis] = Max(High[Axis], Point[Axis]);
			}
		}
	}
	Corners.Reset();
	for (const double X : {Low[0], High[0]})
	{
		for (const double Y : {Low[1], High[1]})
		{
			for (const double Z : {Low[2], High[2]}) { Corners.Emplace(X, Y, Z); }
		}
	}
	return true;
}

bool FirstLevel(const TArray<uint8>& Raw, FMesh& OutMesh)
{
	uint32 Counts[2] = {};
	if (Raw.Num() < 8) { return false; }
	FMemory::Memcpy(Counts, Raw.GetData(), 8);
	const int64 End = 8 + Counts[0] * 36ll + Counts[1] * 4ll;
	if (End > Raw.Num()) { return false; }
	OutMesh = FMesh();
	for (uint32 Vertex = 0; Vertex < Counts[0]; ++Vertex)
	{
		float Values[3] = {};
		FMemory::Memcpy(Values, Raw.GetData() + 8 + Vertex * 36ll, 12);
		OutMesh.Vertices.Emplace(Values[0], Values[1], Values[2]);
	}
	OutMesh.Triangles.SetNumUninitialized(Counts[1]);
	FMemory::Memcpy(OutMesh.Triangles.GetData(), Raw.GetData() + 8 + Counts[0] * 36ll, Counts[1] * 4ll);
	return true;
}

static FVector Lerp(const FVector& A, const FVector& B, double T)
{
	return FVector(A.X + (B.X - A.X) * T, A.Y + (B.Y - A.Y) * T, A.Z + (B.Z - A.Z) * T);
}

static FPoint2 PlanOf(const FVector& Point)
{
	return {Point.X, Point.Y};
}

static const FRow* FindRow(TConstArrayView<FRow> Rows, uint32 Cell)
{
	for (const FRow& Row : Rows) { if (Row.Cell == Cell) { return &Row; } }
	return nullptr;
}

TArray<double> ArcDistances(TConstArrayView<FHit> Hits)
{
	TArray<double> Distances{0.};
	for (int32 Index = 1; Index < Hits.Num(); ++Index) { Distances.Add(Distances.Last() + Distance3(Hits[Index - 1].Point, Hits[Index].Point)); }
	return Distances;
}

namespace
{
	/** The anchors dict, "floor" then "crown". */
	struct FAnchors
	{
		TArray<FPoint2> Floor;
		TArray<FPoint2> Crown;
		TArray<FPoint2>& Of(EKind Kind) { return Kind == EKind::Crown ? Crown : Floor; }
	};

	/** A climb's mount: the wall seat, its inward normal and the wall's cell. */
	struct FMount
	{
		FVector Base{ForceInit};
		FVector Inward{ForceInit};
		uint32 Cell = 0;
	};

	/** dress's working state for one chamber. */
	struct FDressing
	{
		FOwners& Owners;
		FFrame Frame;
		FSurfaces Surfaces = FSurfaces::WithoutMinimum();
		TArray<TPair<uint32, FMesh>> Walls;
		FAnchors Anchors;
		TArray<TPair<FPoint2, FMount>> Climbs;
		FCellLinks Links;
		FCellOpenings Openings;

		explicit FDressing(FOwners& InOwners) : Owners(InOwners) {}

		void SetClimb(const FPoint2& At, const FMount& Mount)
		{
			for (TPair<FPoint2, FMount>& Item : Climbs) { if (Item.Key == At) { Item.Value = Mount; return; } }
			Climbs.Emplace(At, Mount);
		}
	};
}

bool EmitTube(FOwners& Owners, const FFrame& Frame, TConstArrayView<FHit> Hits, const FString& Name, double Radius, double Seed,
	bool bTaper, bool bBuryStart, FString& OutError)
{
	if (Hits.Num() < 2) { return true; }
	const TArray<double> Distances = ArcDistances(Hits);
	TArray<FTubeSample> Samples;
	for (int32 Index = 0; Index < Hits.Num(); ++Index)
	{
		FTubeSample& Sample = Samples.Add_GetRef({Hits[Index].Point, Hits[Index].Normal, Hits[Index].Owner, Radius, 1.});
		if (bTaper || bBuryStart)
		{
			Sample.Fade = Min(Min(1., bTaper ? (Distances.Last() - Distances[Index]) / 95. : 1.), bBuryStart ? Distances[Index] / 95. : 1.);
		}
	}
	if (!AppendTube(Owners, Frame, Samples, Name, Seed, OutError)) { return false; }
	// At every reduction the centreline error is bounded by the fine stations'
	// distance to the corresponding coarse chord, plus both section radii.
	TArray<uint32> Cells;
	for (const FHit& Hit : Hits) { Cells.AddUnique(Hit.Owner); }
	Cells.Sort();
	for (const uint32 Cell : Cells)
	{
		int32 Start = 0;
		double Moves[3] = {0., 0., 0.};
		for (int32 Index = 1; Index < Hits.Num(); ++Index)
		{
			if (Index != Hits.Num() - 1 && Hits[Index].Owner == Hits[Start].Owner) { continue; }
			if (Hits[Start].Owner == Cell)
			{
				for (int32 Level = 0; Level < 3; ++Level)
				{
					const int32 Step = 2 << Level;
					for (int32 A = Start; A < Index; A += Step)
					{
						const int32 B = FMath::Min(Index, A + Step);
						double Error = -INFINITY;
						for (int32 K = A; K <= B; ++K)
						{
							Error = Max(Error, Distance3(Hits[K].Point, Lerp(Hits[A].Point, Hits[B].Point, static_cast<double>(K - A) / (B - A))));
						}
						Moves[Level] = Max(Moves[Level], Error + 2 * (Radius * 1.1 + 12.));
					}
				}
			}
			Start = Index;
		}
		FOwner* Owner = Owners.Find(Cell);
		if (!Owner) { OutError = TEXT("route owner missing"); return false; }
		TArray<double>& Swaps = Owner->SpineSwaps.FindOrAdd(Name, TArray<double>({0., 0., 0.}));
		const TArray<double> Planned = SwapDistances(Moves);
		for (int32 Level = 0; Level < 3; ++Level) { Swaps[Level] = Max(Swaps[Level], Planned[Level]); }
	}
	return true;
}

static bool Emit(FDressing& Dressing, TConstArrayView<FHit> Hits, const FString& Name, double Radius, double Seed, bool bTaper,
	bool bBuryStart, FString& OutError)
{
	return EmitTube(Dressing.Owners, Dressing.Frame, Hits, Name, Radius, Seed, bTaper, bBuryStart, OutError);
}

// olthoi_gallery_dressing.supported_climb: up the mouth's wall from the bank to the vault. Empty when unsupported.
static bool SupportedClimb(const FDressing& Dressing, const FMount& Mount, const FHit& Crown, const FVector& Tangent,
	TArray<FHit>& OutHits, FString& OutError)
{
	OutHits.Reset();
	const FVector& Base = Mount.Base;
	const FVector& Inward = Mount.Inward;
	const FVector& End = Crown.Point;
	const FVector Outward(-Inward.X, -Inward.Y, -Inward.Z);
	FWallField Field;
	// WallField((*outward, 0.), ...): the outward normal is used whole, its height included.
	if (!Unit(Outward, Field.Direction)) { OutError = TEXT("Degenerate spine frame"); return false; }
	Field.Side = FVector(Field.Direction.Y, -Field.Direction.X, 0.);
	Field.Minimum = AcOlthoiGeneratorMath::Dot(Base, Outward) - 80.;
	for (const TPair<uint32, FMesh>& Wall : Dressing.Walls)
	{
		if (Wall.Key == Mount.Cell) { Field.Add(Wall.Key, Wall.Value, [](const FVector& Point) { return Point; }); }
	}
	const double Height = End.Z - Base.Z;
	if (Height < 45.) { return true; }
	TArray<FHit> Hits{FHit{Base, Inward, Mount.Cell}};
	const FVector Side(-Inward.Y, Inward.X, 0.);
	const int32 Steps = FMath::Max(4, static_cast<int32>(std::ceil(Height / 14.)));
	for (int32 Index = 1; Index < Steps; ++Index)
	{
		const double T = static_cast<double>(Index) / Steps;
		const double Sway = Sin(T * Pi);
		const FVector Probe = AddPoints(Lerp(Base, End, T), FVector(Side.X * 24. * Sway, Side.Y * 24. * Sway, Side.Z * 24. * Sway));
		if (End.Z - Probe.Z < 75.) { break; }
		const TOptional<FHit> Hit = Field.Seat(Probe);
		if (!Hit) { continue; }
		if (Distance3(Hit->Point, Hits.Last().Point) > 65.) { return true; }
		if (Distance3(Hit->Point, Hits.Last().Point) > 3.) { Hits.Add(*Hit); }
	}
	if (Hits.Num() < 3 || Distance3(Hits.Last().Point, End) > 150.) { return true; }
	// Round the roll under the vault, including the change of surface normal.
	const FHit Top = Hits.Last();
	const double Reach = Min(66., Distance3(Top.Point, End) * .53);
	FVector Rising{ForceInit};
	if (!Unit(SubtractPoints(Top.Point, Hits[Hits.Num() - 2].Point), Rising)) { OutError = TEXT("Degenerate spine frame"); return false; }
	const FVector A = AddPoints(Top.Point, ScalePoint(Rising, Reach));
	const FVector B = SubtractPoints(End, ScalePoint(Tangent, Reach));
	const FVector Controls[4] = {Top.Point, A, B, End};
	for (int32 Index = 1; Index < 10; ++Index)
	{
		const double T = Index / 9.;
		double P[3] = {};
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			P[Axis] = Power(1 - T, 3) * Controls[0][Axis] + 3 * Power(1 - T, 2) * T * Controls[1][Axis] + 3 * (1 - T) * T * T * Controls[2][Axis] +
				Power(T, 3) * Controls[3][Axis];
		}
		FVector Point(P[0], P[1], P[2]);
		TArray<FVector, TInlineAllocator<2>> Support;
		if (const TOptional<FHit> Roof = Dressing.Surfaces.Sample(EKind::Crown, Point.X, Point.Y)) { Support.Add(Roof->Point); }
		if (const TOptional<FHit> Seat = Field.Seat(Point)) { Support.Add(Seat->Point); }
		if (Support.IsEmpty()) { OutHits.Reset(); return true; }
		FVector Seat = Support[0];
		for (const FVector& Candidate : Support) { if (Distance3(Point, Candidate) < Distance3(Point, Seat)) { Seat = Candidate; } }
		const double Gap = Distance3(Point, Seat);
		if (Gap > 20.) { Point = Lerp(Seat, Point, 20. / Gap); }
		FVector Normal{ForceInit};
		if (!Unit(Lerp(Top.Normal, Crown.Normal, T), Normal)) { OutError = TEXT("Degenerate spine frame"); return false; }
		Hits.Add({Point, Normal, T < .5 ? Top.Owner : Crown.Owner});
	}
	OutHits = MoveTemp(Hits);
	return true;
}

// olthoi_gallery_dressing.attachments: where branches meet the mouths and the bank bays' openings.
static bool Attachments(FDressing& Dressing, TConstArrayView<FRow> Rows, TConstArrayView<FEntrance> Matches, FString& OutError)
{
	TSet<uint32> Matched;
	for (const FEntrance& Match : Matches) { Matched.Add(Match.Room->Cell); }
	for (const FEntrance& Match : Matches)
	{
		const FRow& Row = *Match.Room;
		const auto Place = [&](const FVector& Point) { return WorldPoint(Row, YawPoint(Point, Match.Yaw)); };
		// The original jamb rises from the bank to the canopy at local -495.
		// Use its shoulder rather than sending a vertical tube through the opening.
		const FVector Base = Place(FVector(-495., 85., 383.));
		FVector Inside{ForceInit};
		if (!Unit(SubtractPoints(Place(FVector(0., 0., 0.)), Place(FVector(-100., 0., 0.))), Inside)) { OutError = TEXT("Degenerate spine frame"); return false; }
		static const FVector2D FloorCandidates[] = {{-343., 201.}, {-140., 285.}, {0., 260.}};
		static const FVector2D CrownCandidates[] = {{-424., 242.}, {-445., 195.}};
		for (const EKind Kind : {EKind::Floor, EKind::Crown})
		{
			for (const FVector2D& Candidate : Kind == EKind::Floor ? MakeArrayView(FloorCandidates) : MakeArrayView(CrownCandidates))
			{
				const FPoint2 At = PlanOf(Place(FVector(Candidate.X, Candidate.Y, 0.)));
				if (!Dressing.Surfaces.Sample(Kind, At.X, At.Y)) { continue; }
				Dressing.Anchors.Of(Kind).Add(At);
				if (Kind == EKind::Crown) { Dressing.SetClimb(At, {Base, Inside, Row.Cell}); }
				break;
			}
		}
	}
	for (const FRow& Row : Rows)
	{
		if (!Row.bRoom || Matched.Contains(Row.Cell)) { continue; }
		for (const FPortalRow& Portal : Row.Portals)
		{
			const FRow* Other = FindRow(Rows, Portal.Other);
			if (!Other || Other->bRoom || !Portal.bHasBounds) { continue; }
			if (!Other->Portals.ContainsByPredicate([&Row](const FPortalRow& Back) { return Back.Other == Row.Cell; })) { continue; }
			if (!Other->Faces.ContainsByPredicate([](const FFace& Face) { return Face.Finish >= 0x08000110 && Face.Finish <= 0x08000113; }))
			{
				continue;
			}
			const FVector Centre = Lerp(Portal.Min, Portal.Max, .5);
			const FVector World = WorldPoint(Row, FVector(Centre.X * 100, -Centre.Y * 100, Centre.Z * 100));
			const FVector Origin = WorldPoint(Row, FVector(0., 0., 0.));
			for (const EKind Kind : {EKind::Floor, EKind::Crown})
			{
				const FPoint2 At = Interpolate(PlanOf(World), PlanOf(Origin), .35);
				if (!Dressing.Surfaces.Sample(Kind, At.X, At.Y)) { continue; }
				TArray<FPoint2>& Anchors = Dressing.Anchors.Of(Kind);
				if (!Anchors.ContainsByPredicate([&At](const FPoint2& Point) { return !(Distance2(At.X, At.Y, Point.X, Point.Y) > 290.); }))
				{
					Anchors.Add(At);
				}
			}
		}
	}
	return true;
}

// olthoi_gallery_dressing.wall_return: a continuous upright plate between a visible bank and the vault.
static bool WallReturn(FDressing& Dressing, TConstArrayView<FRow> Rows, FString& OutError)
{
	bool bFound = false;
	double Best = 0.0;
	FPoint2 BestAt;
	FMount BestMount;
	for (const FRow& Row : Rows)
	{
		if (!Row.bRoom) { continue; }
		TArray<FPatch> Patches;
		if (!Describe(MakeArrayView(&Row, 1), {}, Patches, OutError)) { return false; }
		for (const FPatch& Patch : Patches)
		{
			if (Patch.Role != ERole::Wall || std::fabs(Patch.WorldNormal.Z) > .05) { continue; }
			TArray<double> Xs, Ys;
			double Low = INFINITY;
			double High = -INFINITY;
			for (const FVector& Point : Patch.WorldOutline)
			{
				Xs.Add(Point.X);
				Ys.Add(-Point.Y);
				Low = Min(Low, Point.Z);
				High = Max(High, Point.Z);
			}
			const FVector Normal(Patch.WorldNormal.X, -Patch.WorldNormal.Y, Patch.WorldNormal.Z);
			const int32 Count = Patch.WorldOutline.Num();
			const FPoint2 At{Sum(Xs) / Count + Normal.X * 32., Sum(Ys) / Count + Normal.Y * 32.};
			const TOptional<FHit> Floor = Dressing.Surfaces.Sample(EKind::Floor, At.X, At.Y);
			const TOptional<FHit> Crown = Dressing.Surfaces.Sample(EKind::Crown, At.X, At.Y);
			if (!Floor || !Crown) { continue; }
			if (std::fabs(Floor->Point.Z - Low) > 65. || std::fabs(Crown->Point.Z - High) > 80. || High - Low < 130.) { continue; }
			double Distance = 1300.;
			for (int32 Index = 0; Index < Dressing.Anchors.Crown.Num(); ++Index)
			{
				const FPoint2& Anchor = Dressing.Anchors.Crown[Index];
				const double Apart = Distance2(At.X, At.Y, Anchor.X, Anchor.Y);
				Distance = Index == 0 ? Apart : Min(Distance, Apart);
			}
			if (Distance > 400.)
			{
				const double Score = Min(1600., Distance) * Min(Area(Patch.Outline), 200000.);
				if (!bFound || Score > Best)
				{
					bFound = true;
					Best = Score;
					BestAt = At;
					BestMount = {Floor->Point, Normal, Row.Cell};
				}
			}
		}
	}
	if (bFound)
	{
		Dressing.Anchors.Floor.Add(BestAt);
		Dressing.Anchors.Crown.Add(BestAt);
		Dressing.SetClimb(BestAt, BestMount);
	}
	return true;
}

// dress's links: adjoining vaults may connect solely through the floor bays below them. The
// projected seam still has to pass the ribbon's width and height checks.
static void LinkCells(FDressing& Dressing, TConstArrayView<FRow> Rows)
{
	TMap<uint32, TSet<uint32>> Direct;
	for (const FRow& Row : Rows)
	{
		TSet<uint32>& Others = Direct.Add(Row.Cell);
		for (const FPortalRow& Portal : Row.Portals) { Others.Add(Portal.Other); }
	}
	Dressing.Links = Direct;
	TMap<uint32, TSet<uint32>> Peers;
	for (const FRow& Row : Rows)
	{
		TSet<uint32>& Group = Peers.Add(Row.Cell);
		Group.Add(Row.Cell);
		for (const uint32 Neighbor : Direct[Row.Cell])
		{
			const FRow* Other = FindRow(Rows, Neighbor);
			if (Other && Direct[Neighbor].Contains(Row.Cell) &&
				Distance2(Row.Position.X, Row.Position.Y, Other->Position.X, Other->Position.Y) < .02)
			{
				Group.Add(Neighbor);
			}
		}
	}
	for (const FRow& Row : Rows)
	{
		for (const FPortalRow& Portal : Row.Portals)
		{
			const uint32 Other = Portal.Other;
			if (!Peers.Contains(Other) || !Portal.bHasBounds || !Direct[Other].Contains(Row.Cell)) { continue; }
			FPlanBox Box{{INFINITY, INFINITY}, {-INFINITY, -INFINITY}};
			for (const double X : {Portal.Min.X, Portal.Max.X})
			{
				for (const double Y : {Portal.Min.Y, Portal.Max.Y})
				{
					for (const double Z : {Portal.Min.Z, Portal.Max.Z})
					{
						const FVector Corner = WorldPoint(Row, FVector(100 * X, -100 * Y, 100 * Z));
						Box.Low = {Min(Box.Low.X, Corner.X), Min(Box.Low.Y, Corner.Y)};
						Box.High = {Max(Box.High.X, Corner.X), Max(Box.High.Y, Corner.Y)};
					}
				}
			}
			for (const uint32 Cell : Peers[Row.Cell])
			{
				for (const uint32 Neighbor : Peers[Other])
				{
					Dressing.Links.FindOrAdd(Cell).Add(Neighbor);
					Dressing.Openings.FindOrAdd({Cell, Neighbor}).Add(Box);
				}
			}
		}
	}
}

// dress's surfaces: the gallery skins in the block, and at a mouth the bank bay's own throat floor.
static bool IndexSurfaces(FDressing& Dressing, TConstArrayView<FRow> Rows, TConstArrayView<FGallerySkin> Skins,
	TConstArrayView<FEntrance> Matches, FString& OutError)
{
	for (const FGallerySkin& Skin : Skins)
	{
		const FRow* Row = FindRow(Rows, Skin.Cell);
		if (!Row || !Row->bRoom) { OutError = TEXT("gallery skin outside its room"); return false; }
		// A flat native lid is bound by material only, so its visible surface
		// is the measured plane, even when the cache also contains a relief skin.
		const bool bFlatLid = Skin.Kind == EKind::Crown && Row->Portals.Num() == 1 && !Row->Patches.ContainsByPredicate(
			[](const FAcEnvCellPatch& Patch) { return !(Patch.Normal.Z < -.99999 && std::fabs(Patch.Distance) < .001); });
		FMesh World;
		World.Triangles = Skin.Mesh.Triangles;
		for (const FVector& Vertex : Skin.Mesh.Vertices)
		{
			World.Vertices.Add(WorldPoint(*Row, bFlatLid ? FVector(Vertex.X, Vertex.Y, 0.) : Vertex));
		}
		if (Skin.Kind == EKind::Wall) { Dressing.Walls.Emplace(Skin.Cell, MoveTemp(World)); }
		else { Dressing.Surfaces.Append(Skin.Cell, Skin.Kind, World.Vertices, World.Triangles); }
	}
	// At a mouth the walkable throat has its own shell in the bank's bay.
	// Fit its short continuation to that floor and give it to that streaming cell.
	for (const FRow& Row : Rows)
	{
		if (Row.bRoom || !Matches.ContainsByPredicate([&Row](const FEntrance& Match) { return Distance3(Row.Position, Match.Room->Position) < .02; }))
		{
			continue;
		}
		FRow Floors = Row;
		Floors.Patches.Reset();
		for (const FAcEnvCellPatch& Patch : Row.Patches)
		{
			if (Row.Surfaces.IsValidIndex(Patch.Slot) && Row.Surfaces[Patch.Slot] == CaveRampFinish && Patch.Normal.Z > .95) { Floors.Patches.Add(Patch); }
		}
		if (Floors.Patches.IsEmpty()) { continue; }
		ResetOwner(Dressing.Owners.Assign(Row.Cell), Row);
		TArray<FPatch> Patches;
		const uint32 Ramp[1] = {Row.Cell};
		if (!Describe(MakeArrayView(&Floors, 1), Ramp, Patches, OutError)) { return false; }
		for (const FPatch& Patch : Patches)
		{
			TArray<bool> Boundaries;
			Boundaries.Init(true, Patch.Outline.Num());
			const FMesh Mesh = Build(Patch, 125., [](ERole, double, double) { return 0.; }, Boundaries);
			Dressing.Surfaces.Append(Row.Cell, EKind::Floor, Mesh, [&Row](const FVector& Point) { return WorldPoint(Row, Point); });
		}
	}
	return true;
}

// One kind's routes with their tubes, gills, lilac lights and (floor) tendrils, then (crown) the climbs.
static bool DressKind(FDressing& Dressing, EKind Kind, double Radius, const FFitInputs& Inputs, TArray<FVector>& Lit,
	TArray<FVector>& Gills, FString& OutError)
{
	const bool bCrown = Kind == EKind::Crown;
	const FString Name = bCrown ? TEXT("crown") : TEXT("floor");
	FGroundPlan Plan(Dressing.Surfaces, Kind, Dressing.Links, Dressing.Openings);
	const TArray<FPoint2>& Anchors = Dressing.Anchors.Of(Kind);
	const TArray<TArray<FHit>> Routes = Plan.Routes(Anchors, Radius);
	const FJsonObject& Preset = *Inputs.Network->GetObjectField(TEXT("light_preset"));
	for (int32 Number = 0; Number < Routes.Num(); ++Number)
	{
		const TArray<FHit>& Hits = Routes[Number];
		const double Seed = Number + 1.3;
		TSet<FPoint2> Ends(Anchors);
		for (int32 Other = 0; Other < Routes.Num(); ++Other)
		{
			if (Other == Number) { continue; }
			for (const FHit& Hit : Routes[Other]) { Ends.Add(PlanOf(Hit.Point)); }
		}
		if (!Emit(Dressing, Hits, Name, Radius, Seed, !Ends.Contains(PlanOf(Hits.Last().Point)), !Ends.Contains(PlanOf(Hits[0].Point)), OutError))
		{
			return false;
		}
		const TArray<double> Distances = ArcDistances(Hits);
		for (int32 Index = 1; Index + 1 < Hits.Num(); ++Index)
		{
			const FHit& Hit = Hits[Index];
			if (Min(Distances[Index], Distances.Last() - Distances[Index]) < 165.) { continue; }
			FOwner* Owner = Dressing.Owners.Find(Hit.Owner);
			const auto Clear = [&Hit](TConstArrayView<FVector> Points, double Spacing)
			{
				return !Points.ContainsByPredicate([&](const FVector& Point) { return !(Distance3(Hit.Point, Point) > Spacing); });
			};
			if (bCrown && Distances[Index] >= 440. && Hit.Normal.Z < -.75 && Owner && !Owner->GillMount && Clear(Gills, 1600.))
			{
				if (!SeatGill(Dressing.Owners, Dressing.Frame, Radius, Seed, Distances[Index] / Distances.Last(), .75, Hits, Distances, OutError))
				{
					return false;
				}
				Gills.Add(Hit.Point);
			}
			else if (bCrown && Clear(Lit, 950.) && Clear(Gills, 950.))
			{
				if (!Owner) { OutError = TEXT("lilac light owner missing"); return false; }
				double Across = 0.0;
				double Crest = 0.0;
				FVector4 Colour{ForceInit};
				Section::Sample(Radius, Distances[Index], 0., Seed, 1., Across, Crest, Colour);
				const TArray<double> Tint = Numbers(Preset, TEXT("colour"));
				FSpineLight& Light = Owner->SpineLights.AddDefaulted_GetRef();
				Light.Point = Dressing.Frame.OwnerPoint(*Owner, AddPoints(Hit.Point, ScalePoint(Hit.Normal, Crest + 1.)));
				Light.Normal = Dressing.Frame.OwnerNormal(*Owner, Hit.Normal);
				Light.Colour = FVector(Tint[0], Tint[1], Tint[2]);
				Light.Scale = .62;
				Light.Power = Preset.GetNumberField(TEXT("power")) * .65;
				Light.Reach = Preset.GetNumberField(TEXT("crown_reach")) * .78;
				Light.Falloff = Preset.GetNumberField(TEXT("falloff"));
				Lit.Add(Hit.Point);
			}
		}
		if (bCrown) { continue; }
		for (const TPair<double, double>& Tendril : {TPair<double, double>(.36, 1.), TPair<double, double>(.72, -1.)})
		{
			const double Fraction = Tendril.Key;
			const double Sign = Tendril.Value;
			int32 At = 0;
			for (int32 Index = 1; Index < Hits.Num(); ++Index)
			{
				if (std::fabs(Distances[Index] - Fraction * Distances.Last()) < std::fabs(Distances[At] - Fraction * Distances.Last())) { At = Index; }
			}
			const FPoint2 A = PlanOf(Hits[At].Point);
			const FPoint2 B = PlanOf(Hits[FMath::Min(At + 2, Hits.Num() - 1)].Point);
			const double Length = Distance2(A.X, A.Y, B.X, B.Y);
			if (Distances.Last() < 650 || Length < 1) { continue; }
			const double Dx = (B.X - A.X) / Length;
			const double Dy = (B.Y - A.Y) / Length;
			const auto Tip = [&](double U, double V) { return FPoint2{A.X + Dx * U - Dy * V * Sign, A.Y + Dy * U + Dx * V * Sign}; };
			const FPoint2 Controls[5] = {A, Tip(70, 8), Tip(135, 65), Tip(195, 155), Tip(280, 180)};
			const TArray<FHit> Thin = Plan.Smooth(Controls, 5.);
			if (!Thin.IsEmpty() && !Emit(Dressing, Thin, TEXT("tendrils"), 5.5, Number + Fraction, true, false, OutError)) { return false; }
		}
	}
	if (!bCrown) { return true; }
	TArray<TPair<FPoint2, FVector>> Departures;
	for (const TArray<FHit>& Route : Routes)
	{
		for (const bool bReverse : {false, true})
		{
			const auto RunAt = [&](int32 Index) -> const FHit& { return bReverse ? Route[Route.Num() - 1 - Index] : Route[Index]; };
			const FVector P = RunAt(0).Point;
			FVector Lead = RunAt(Route.Num() - 1).Point;
			for (int32 Index = 0; Index < Route.Num(); ++Index)
			{
				if (Distance3(P, RunAt(Index).Point) >= 45.) { Lead = RunAt(Index).Point; break; }
			}
			FVector Direction{ForceInit};
			if (!Unit(SubtractPoints(Lead, P), Direction)) { OutError = TEXT("Degenerate spine frame"); return false; }
			if (TPair<FPoint2, FVector>* Known = Departures.FindByPredicate([&P](const auto& Item) { return Item.Key == PlanOf(P); }))
			{
				Known->Value = Direction;
			}
			else { Departures.Emplace(PlanOf(P), Direction); }
		}
	}
	for (const TPair<FPoint2, FMount>& Climb : Dressing.Climbs)
	{
		const TPair<FPoint2, FVector>* Departure = Departures.FindByPredicate([&Climb](const auto& Item) { return Item.Key == Climb.Key; });
		if (!Departure) { continue; }
		const TOptional<FHit> Crown = Dressing.Surfaces.Sample(Kind, Climb.Key.X, Climb.Key.Y);
		if (!Crown) { OutError = TEXT("climb without a vault"); return false; }
		TArray<FHit> Rise;
		if (!SupportedClimb(Dressing, Climb.Value, *Crown, Departure->Value, Rise, OutError)) { return false; }
		if (!Rise.IsEmpty() && !Emit(Dressing, Rise, TEXT("rise"), 17., 2., false, false, OutError)) { return false; }
	}
	return true;
}

bool DressGalleryRoutes(TConstArrayView<FRow> Rows, TConstArrayView<FGallerySkin> Skins, const FFitInputs& Inputs,
	const FRouteDonor& Donor, FOwners& OutOwners, FString& OutError)
{
	OutOwners = FOwners();
	TArray<FEntrance> Matches;
	if (!Entrances(Rows, {}, Matches, OutError)) { return false; }
	Matches.RemoveAll([&Donor](const FEntrance& Match) { return !CanopyFits(Match, Donor.Corners); });
	FDressing Dressing(OutOwners);
	for (const FRow& Row : Rows)
	{
		if (Row.bRoom) { ResetOwner(OutOwners.Assign(Row.Cell), Row); }
	}
	if (!MakeFrame(FVector(0., 0., 0.), 1., 0., Dressing.Frame)) { OutError = TEXT("Degenerate spine frame"); return false; }
	if (!IndexSurfaces(Dressing, Rows, Skins, Matches, OutError) || !Attachments(Dressing, Rows, Matches, OutError)) { return false; }
	if (Matches.IsEmpty() && !WallReturn(Dressing, Rows, OutError)) { return false; }
	LinkCells(Dressing, Rows);
	TArray<FVector> Lit;
	TArray<FVector> Gills;
	if (!DressKind(Dressing, EKind::Crown, 22., Inputs, Lit, Gills, OutError) || !DressKind(Dressing, EKind::Floor, 14., Inputs, Lit, Gills, OutError))
	{
		return false;
	}
	return Matches.IsEmpty() || FitPorts(OutOwners, Matches, Donor.Jambs, Donor.Canopy, OutError);
}
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
