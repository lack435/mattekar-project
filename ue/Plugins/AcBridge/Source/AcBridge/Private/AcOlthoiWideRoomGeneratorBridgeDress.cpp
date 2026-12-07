#include "AcOlthoiWideRoomGeneratorBridgeDress.h"

#include "AcOlthoiWideRoomGeneratorDressing.h"
#include "AcOlthoiWideRoomGeneratorMath.h"
#include "AcOlthoiWideRoomGeneratorSpine.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

#include <cmath>

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

namespace AcOlthoiWideRoomGenerator
{
using AcOlthoiGeneratorMath::Cos;
using AcOlthoiGeneratorMath::Cross;
using AcOlthoiGeneratorMath::Distance2;
using AcOlthoiGeneratorMath::Distance3;
using AcOlthoiGeneratorMath::Dot;
using AcOlthoiGeneratorMath::Max;
using AcOlthoiGeneratorMath::Min;
using AcOlthoiGeneratorMath::RoundTo;
using AcOlthoiGeneratorMath::Sin;
using AcOlthoiGeneratorMath::Tau;

static const FVector HallDown(0.0, 0.0, -1.0);

// min(range(Count), key=Key): the first index with the smallest key.
template <typename KeyType>
static int32 FirstSmallest(int32 Count, KeyType Key)
{
	int32 Best = 0;
	double Smallest = 0.0;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const double Value = Key(Index);
		if (Index == 0 || Value < Smallest)
		{
			Best = Index;
			Smallest = Value;
		}
	}
	return Best;
}

namespace
{
	/** One upright hall face over 5.9 m2: its owner, inward normal (UE handedness) and padded-box bounds. */
	struct FHallWall
	{
		uint32 Cell = 0;
		FVector Normal{ForceInit};
		double Low[3] = {};
		double High[3] = {};
	};

	/** bridge_hall.dress's frame and supports. */
	struct FHall
	{
		FOwners& Owners;
		TConstArrayView<FBridgeCarrier> Carriers;
		FFrame World = BridgeWorld();
		FVector Base{ForceInit};
		int32 Axes[2][2] = {};
		TArray<TPair<uint32, FVector>> Roofs;
		TArray<FHallWall> Walls;
		FString& Error;

		FHall(FOwners& InOwners, TConstArrayView<FBridgeCarrier> InCarriers, FString& OutError)
			: Owners(InOwners), Carriers(InCarriers), Error(OutError) {}

		// Authored guide positions are metres from the first landing, with deck at zero.
		FVector Xyz(double X, double Y, double H) const
		{
			return FVector(Base.X + 100.0 * (X * Axes[0][0] + Y * Axes[1][0]), Base.Y + 100.0 * (X * Axes[0][1] + Y * Axes[1][1]), Base.Z + 100.0 * H);
		}

		bool Ceiling(const FVector& Point, uint32& OutCell) const
		{
			const int32 Nearest = FirstSmallest(Roofs.Num(), [&](int32 Index) { return Distance2(Roofs[Index].Value.X, Roofs[Index].Value.Y, Point.X, Point.Y); });
			const FVector& Roof = Roofs[Nearest].Value;
			if (Max(std::fabs(Roof.X - Point.X), std::fabs(Roof.Y - Point.Y)) > 501 || std::fabs(Roof.Z - Point.Z) > 65)
			{
				Error = TEXT("Unsupported ceiling run");
				return false;
			}
			OutCell = Roofs[Nearest].Key;
			return true;
		}

		bool Wall(const FVector& Point, const FVector& Normal, uint32& OutCell) const
		{
			for (const FHallWall& Wall : Walls)
			{
				if (Dot(Wall.Normal, Normal) < 0.999) { continue; }
				bool bInside = true;
				for (int32 Axis = 0; Axis < 3 && bInside; ++Axis)
				{
					const double Pad = std::fabs(Wall.Normal[Axis]) > 0.9 ? 65.0 : 0.1;
					bInside = Wall.Low[Axis] - Pad <= Point[Axis] && Point[Axis] <= Wall.High[Axis] + Pad;
				}
				if (bInside)
				{
					OutCell = Wall.Cell;
					return true;
				}
			}
			Error = TEXT("No supporting wall");
			return false;
		}

		bool Support(const FVector& Point, const TOptional<FVector>& Normal, FHit& OutHit) const
		{
			const double Drop = Base.Z + 600.0 - Point.Z;
			OutHit.Point = Point;
			if (!Normal)
			{
				OutHit.Normal = HallDown;
				return Ceiling(Point, OutHit.Owner);
			}
			const FVector& N = *Normal;
			const double Blend = Clamp01((130.0 - Drop) / 111.0);
			if (!Unit(FVector(N.X * (1.0 - Blend) + HallDown.X * Blend, N.Y * (1.0 - Blend) + HallDown.Y * Blend, N.Z * (1.0 - Blend) + HallDown.Z * Blend),
				OutHit.Normal))
			{
				Error = TEXT("Degenerate spine frame");
				return false;
			}
			return Drop > 64.0 ? Wall(Point, N, OutHit.Owner) : Ceiling(Point, OutHit.Owner);
		}

		bool Run(TConstArrayView<FVector> Controls, double Radius, double Phase, TOptional<FVector> Normal, const TCHAR* Name,
			TArray<FHit>& OutHits) const
		{
			if (Normal)
			{
				const FVector N = *Normal;
				Normal = FVector(N.X * Axes[0][0] + N.Y * Axes[1][0], N.X * Axes[0][1] + N.Y * Axes[1][1], N.Z);
			}
			TArray<FVector> Points;
			if (!BridgePath(Controls, Points, Error)) { return false; }
			OutHits.Reset();
			for (const FVector& Point : Points)
			{
				if (!Support(Point, Normal, OutHits.AddDefaulted_GetRef())) { return false; }
			}
			return EmitTube(Owners, World, OutHits, Name, Radius, Phase, true, true, Error);
		}

		void CeilingPoints(TConstArrayView<FVector2D> Points, TArray<FVector>& OutControls) const
		{
			for (const FVector2D& Point : Points) { OutControls.Add(Xyz(Point.X, Point.Y, 5.87)); }
		}

		bool Join(TConstArrayView<FHit> Hits, const FVector& Target, TArray<FVector>& OutControls) const
		{
			const int32 J = FirstSmallest(Hits.Num(), [&](int32 K) { return Distance3(Hits[K].Point, Target); });
			if (J + 10 >= Hits.Num()) { Error = TEXT("Insufficient overlap for the spine join"); return false; }
			OutControls.Append({Hits[J].Point, Hits[J + 5].Point, Hits[J + 10].Point});
			return true;
		}

		// end(seed, bay): the last three stations of a fork's carrier, reversed when bReverse.
		bool End(uint32 Seed, uint32 Bay, bool bReverse, TArray<FVector>& OutControls) const
		{
			const FBridgeCarrier* Carrier = FindCarrier(Carriers, Seed, Bay);
			if (!Carrier || Carrier->Hits.Num() < 13) { Error = TEXT("bridge carrier missing"); return false; }
			const TArray<FHit>& Hits = Carrier->Hits;
			const int32 Count = Hits.Num();
			if (bReverse) { OutControls.Append({Hits[Count - 1].Point, Hits[Count - 7].Point, Hits[Count - 13].Point}); }
			else { OutControls.Append({Hits[Count - 13].Point, Hits[Count - 7].Point, Hits[Count - 1].Point}); }
			return true;
		}

		bool Light(TConstArrayView<FHit> Hits, const FVector& Target, double Scale, double Power, double Reach, const FVector& Colour) const
		{
			const FHit& Hit = Hits[FirstSmallest(Hits.Num(), [&](int32 K) { return Distance3(Hits[K].Point, Target); })];
			FOwner* Owner = Owners.Find(Hit.Owner);
			if (!Owner) { Error = TEXT("hall light outside the owners"); return false; }
			BridgeOrgan(*Owner, AddPoints(Hit.Point, ScalePoint(Hit.Normal, 8.0)), Hit.Normal, Scale, Power, Reach, Colour, 55.0);
			return true;
		}
	};
}

bool DressBridgeHall(FOwners& Owners, TConstArrayView<FBridgeRow> Rows, TConstArrayView<FBridgeCarrier> Carriers, const FBridgeHall& Hall,
	FString& OutError)
{
	FHall Dress(Owners, Carriers, OutError);
	FMemory::Memcpy(Dress.Axes, Hall.Axes, sizeof(Hall.Axes));
	const uint32 Seed = Hall.At(0, 0, 0);
	const uint32 B = Hall.At(30, 20, 0);
	const uint32 C = Hall.At(40, 0, 0);
	const FBridgeRow* SeedRow = FindBridgeRow(Rows, Seed);
	if (!SeedRow || !B || !C) { OutError = TEXT("bridge hall grid incomplete"); return false; }
	Dress.Base = WorldPoint(*SeedRow->Row, FVector(0.0, 0.0, 0.0));
	for (const FBridgeRow& Row : Rows)
	{
		if (Row.Kind == EBridgeKind::Roof) { Dress.Roofs.Emplace(Row.Row->Cell, WorldPoint(*Row.Row, FVector(0.0, 0.0, 0.0))); }
	}
	for (const FBridgeRow& Row : Rows)
	{
		TArray<FPatch> Patches;
		if (!DescribeBridgeRow(*Row.Row, true, Patches, OutError)) { return false; }
		for (const FPatch& Face : Patches)
		{
			if (Face.Role != ERole::Wall || Area(Face.Outline) < 590000) { continue; }
			FHallWall& Wall = Dress.Walls.AddDefaulted_GetRef();
			Wall.Cell = Row.Row->Cell;
			Wall.Normal = FVector(Face.WorldNormal.X, -Face.WorldNormal.Y, Face.WorldNormal.Z);
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				for (int32 Index = 0; Index < Face.WorldOutline.Num(); ++Index)
				{
					const FVector& Corner = Face.WorldOutline[Index];
					const double Value = FVector(Corner.X, -Corner.Y, Corner.Z)[Axis];
					Wall.Low[Axis] = Index == 0 ? Value : Min(Wall.Low[Axis], Value);
					Wall.High[Axis] = Index == 0 ? Value : Max(Wall.High[Axis], Value);
				}
			}
		}
	}
	// Continue along the original tips so neither bridge ends at a cell boundary.
	TArray<FVector> Controls;
	TArray<FHit> North;
	const FVector2D NorthPoints[] = {{17.5, 1.35}, {19.4, 0.65}, {21.3, -0.30}, {23.3, 0.02}};
	if (!Dress.End(Seed, Hall.At(10, 0, 0), false, Controls)) { return false; }
	Dress.CeilingPoints(NorthPoints, Controls);
	if (!Dress.End(C, Hall.At(30, 0, 0), true, Controls) || !Dress.Run(Controls, 21.0, 2.7, {}, TEXT("hall_spine"), North)) { return false; }
	TArray<FHit> Gallery;
	const FVector2D GalleryPoints[] = {{2.0, 17.25}, {2.85, 18.85}, {5.1, 19.84}, {7.4, 19.7}, {9.8, 19.83}, {12.1, 20.9}};
	Controls.Reset();
	if (!Dress.End(Seed, Hall.At(0, 10, 0), false, Controls)) { return false; }
	Dress.CeilingPoints(GalleryPoints, Controls);
	if (!Dress.End(B, Hall.At(20, 20, 0), true, Controls) || !Dress.Run(Controls, 22.0, 3.1, {}, TEXT("hall_spine"), Gallery)) { return false; }
	const FVector GillTarget = Dress.Xyz(7.0, 19.8, 5.87);
	const TArray<double> Distances = ArcDistances(Gallery);
	const int32 G = FirstSmallest(Gallery.Num(), [&](int32 K) { return Distance3(Gallery[K].Point, GillTarget); });
	if (!SeatGill(Owners, Dress.World, 22.0, 3.1, Distances[G] / Distances.Last(), 0.77, Gallery, Distances, OutError)) { return false; }
	// Sweep once over the open basin. Its walking surface and the pit remain clear.
	TArray<FHit> Basin;
	const FVector2D BasinPoints[] = {{3.75, 20.65}, {4.42, 22.8}, {4.03, 25.2}, {3.54, 27.35}, {4.39, 29.45}, {6.65, 30.65}, {10.0, 30.85},
		{13.7, 30.04}, {16.8, 29.35}, {19.45, 30.05}, {21.05, 32.05}, {21.62, 34.95}, {22.9, 37.15}, {25.35, 38.23}, {27.28, 37.99},
		{28.21, 36.8}};
	Controls.Reset();
	if (!Dress.Join(Gallery, Dress.Xyz(2.3, 17.8, 5.87), Controls)) { return false; }
	Dress.CeilingPoints(BasinPoints, Controls);
	if (!Dress.End(B, Hall.At(30, 30, 0), true, Controls) || !Dress.Run(Controls, 19.0, 4.6, {}, TEXT("hall_spine"), Basin)
		|| !Dress.Light(Basin, Dress.Xyz(16.8, 29.35, 5.87), 0.82, 152.0, 575.0, FVector(0.62, 0.43, 0.69)))
	{
		return false;
	}
	// Rounded returns on five solid faces. The ceiling ends borrow a metre of
	// an existing carrier. Full wall faces and the actual roof lids own each run.
	const FBridgeCarrier* Last = FindCarrier(Carriers, C, Hall.At(40, 10, 0));
	if (!Last) { OutError = TEXT("bridge carrier missing"); return false; }
	struct FReturn
	{
		FVector Normal;
		TArray<FVector> Points;
		const TArray<FHit>* Other;
		FVector2D Target;
		int32 Mount;
	};
	const FReturn Returns[] = {
		{FVector(0.0, -1.0, 0.0),
			{{15.45, 4.85, 0.8}, {16.4, 4.66, 1.45}, {17.7, 4.64, 1.97}, {18.9, 4.62, 2.72}, {19.35, 4.62, 3.8}, {19.24, 4.59, 4.65},
				{18.96, 4.43, 5.27}, {18.71, 4.07, 5.67}, {18.69, 3.46, 5.85}, {18.97, 2.45, 5.87}, {19.68, 1.31, 5.87}},
			&North, FVector2D(20.5, 0.1), 2},
		{FVector(0.0, 1.0, 0.0),
			{{5.3, 15.17, 0.78}, {6.1, 15.34, 1.44}, {7.5, 15.35, 1.96}, {8.8, 15.36, 2.63}, {10.0, 15.38, 3.54}, {10.5, 15.40, 4.43},
				{10.44, 15.54, 5.18}, {10.12, 15.94, 5.67}, {10.01, 16.63, 5.85}, {10.29, 17.95, 5.87}, {11.2, 19.53, 5.87}},
			&Gallery, FVector2D(12.3, 21.0), 3},
		{FVector(1.0, 0.0, 0.0),
			{{-4.86, 25.6, 0.71}, {-4.66, 26.72, 1.32}, {-4.64, 28.25, 1.89}, {-4.65, 29.8, 2.53}, {-4.64, 31.1, 3.47}, {-4.63, 32.0, 4.48},
				{-4.42, 32.46, 5.26}, {-4.06, 32.57, 5.65}, {-3.37, 32.55, 5.84}, {-1.77, 32.21, 5.87}, {0.7, 31.3, 5.87}, {3.1, 30.58, 5.87},
				{5.05, 30.38, 5.87}},
			&Basin, FVector2D(7.0, 30.72), 3},
		{FVector(0.0, -1.0, 0.0),
			{{32.5, 44.82, 0.86}, {31.22, 44.67, 1.49}, {29.28, 44.64, 2.16}, {27.42, 44.64, 2.52}, {25.65, 44.64, 3.23}, {24.72, 44.62, 4.14},
				{24.50, 44.44, 5.19}, {24.37, 44.05, 5.68}, {24.02, 43.28, 5.83}, {23.32, 41.87, 5.87}, {23.24, 40.22, 5.87}, {23.64, 38.77, 5.87}},
			&Basin, FVector2D(24.2, 37.95), 2},
		{FVector(-1.0, 0.0, 0.0),
			{{44.83, -3.45, 0.92}, {44.66, -2.57, 1.58}, {44.64, -1.25, 2.18}, {44.64, 0.06, 2.82}, {44.62, 0.91, 3.62}, {44.60, 1.41, 4.58},
				{44.44, 1.62, 5.25}, {44.04, 1.77, 5.69}, {43.4, 1.92, 5.85}, {42.14, 2.57, 5.87}, {41.22, 3.83, 5.87}, {40.78, 5.52, 5.87},
				{40.65, 7.08, 5.87}},
			&Last->Hits, FVector2D(38.0, 9.7), 2},
	};
	for (int32 Index = 0; Index < static_cast<int32>(UE_ARRAY_COUNT(Returns)); ++Index)
	{
		const FReturn& Return = Returns[Index];
		Controls.Reset();
		for (const FVector& Point : Return.Points) { Controls.Add(Dress.Xyz(Point.X, Point.Y, Point.Z)); }
		const FVector Mount = Controls[Return.Mount];
		TArray<FHit> Hits;
		if (!Dress.Join(*Return.Other, Dress.Xyz(Return.Target.X, Return.Target.Y, 5.87), Controls)
			|| !Dress.Run(Controls, Index % 2 ? 18.0 : 16.0, 1.4 + Index * 0.76, Return.Normal, TEXT("hall_spine"), Hits)
			|| !Dress.Light(Hits, Mount, 0.90, 185.0, 645.0, FVector(0.70, 0.45, 0.67)))
		{
			return false;
		}
	}
	// Low broken rim on the long landing's vertical face, just below deck level.
	static const double Rim[6][3] = {{5.9, 0.07, -0.12}, {7.1, 0.22, -0.25}, {8.5, 0.24, -0.33}, {10.15, 0.23, -0.2}, {11.5, 0.2, -0.18},
		{13.15, 0.08, -0.12}};
	Controls.Reset();
	for (const double (&Station)[3] : Rim) { Controls.Add(Dress.Xyz(Station[0], 25.0 + Station[1], Station[2])); }
	TArray<FHit> RimHits;
	return Dress.Run(Controls, 12.0, 2.3, FVector(0.0, 1.0, 0.0), TEXT("hall_rim"), RimHits)
		&& Dress.Light(RimHits, Dress.Xyz(8.7, 25.21, -0.3), 0.57, 95.0, 310.0, FVector(0.67, 0.40, 0.53));
}

// platform_fan.profile: a smoothstep between the knots around T.
static double FanProfile(double T, TConstArrayView<FVector2D> Knots)
{
	int32 Count = 0;
	while (Count < Knots.Num() && Knots[Count].X <= T) { ++Count; }
	const int32 I = FMath::Min(Knots.Num() - 2, Count - 1);
	const double A = Knots[I].X;
	const double First = Knots[I].Y;
	const double B = Knots[I + 1].X;
	const double Last = Knots[I + 1].Y;
	const double F = (T - A) / (B - A);
	return First + (Last - First) * F * F * (3 - 2 * F);
}

bool PlatformFan(const FJsonObject& Blade, const FString& Kind, bool bStripe, int32 Level, FMesh& OutMesh, FString& OutError)
{
	static const int32 Levels[4][3] = {{80, 20, 6}, {44, 14, 4}, {24, 10, 4}, {14, 6, 2}};
	static const FVector2D WidthKnots[] = {{0, .09}, {.17, .84}, {.31, 1}, {.44, .68}, {.61, .39}, {.81, .17}, {1, .014}};
	static const FVector2D HeightKnots[] = {{0, .1}, {.17, .82}, {.32, 1}, {.52, .65}, {.82, .24}, {1, .03}};
	const int32 Steps = Levels[Level][0];
	const int32 Sides = bStripe ? Levels[Level][2] : Levels[Level][1];
	OutMesh = FMesh();
	TArray<FVector> Points;
	const TArray<TSharedPtr<FJsonValue>>* Guide = nullptr;
	double Phase = 0.0;
	double BladeWidth = 0.0;
	double BladeHeight = 0.0;
	if (!Blade.TryGetArrayField(TEXT("points"), Guide) || !Blade.TryGetNumberField(TEXT("phase"), Phase)
		|| !Blade.TryGetNumberField(TEXT("width"), BladeWidth) || !Blade.TryGetNumberField(TEXT("height"), BladeHeight) || Guide->Num() < 2)
	{
		OutError = TEXT("platform fan blade incomplete");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Guide)
	{
		const TArray<TSharedPtr<FJsonValue>>& Point = Value->AsArray();
		if (Point.Num() != 3) { OutError = TEXT("platform fan point is not 3D"); return false; }
		Points.Emplace(Point[0]->AsNumber(), Point[1]->AsNumber(), Point[2]->AsNumber());
	}
	const bool bTilted = Kind == TEXT("rim") || Kind == TEXT("edge");
	for (int32 J = 0; J <= Steps; ++J)
	{
		const double T = static_cast<double>(J) / Steps;
		const double Walk = bStripe ? .33 + .62 * T : T;
		const FVector P = Section::Curve3(Points, Walk);
		FVector Tangent{ForceInit};
		FVector Side{ForceInit};
		const double Tilt = bTilted ? Clamp01((P.Y + 5) / 26) : 0.;
		if (!Unit(SubtractPoints(Section::Curve3(Points, Min(1., Walk + .001)), Section::Curve3(Points, Max(0., Walk - .001))), Tangent)
			|| !Unit(Cross(FVector(0., Tilt, 1. - Tilt), Tangent), Side))
		{
			OutError = TEXT("Degenerate spine frame");
			return false;
		}
		const FVector Normal = Cross(Tangent, Side);
		const double Width = BladeWidth * FanProfile(Walk, WidthKnots);
		const double Height = BladeHeight * FanProfile(Walk, HeightKnots);
		for (int32 K = 0; K <= Sides; ++K)
		{
			const double F = static_cast<double>(K) / Sides;
			double Angle = Tau * F;
			if (bStripe) { Angle = 1.48 + .38 * Sin(4.7 * Walk + Phase) + (1.15 - .30 * T) * Min(1., .03 + 16 * T) * (F - .5); }
			const double Lobe = 1 + .065 * Cos(3 * Angle + 2 * Sin(5 * Walk + Phase)) + .035 * Sin(13 * Walk + Phase);
			const double Across = Width * Cos(Angle) * Lobe;
			const double Rise = Height * Sin(Angle) * Lobe + (bStripe ? 1. : 0.);
			OutMesh.Vertices.Emplace(P.X + Side.X * Across + Normal.X * Rise, P.Y + Side.Y * Across + Normal.Y * Rise, P.Z + Side.Z * Across + Normal.Z * Rise);
			OutMesh.Uvs.Emplace(bStripe ? 2 + T : 4 * T, F);
			OutMesh.Colors.Add(bStripe ? FVector4(1., 1., 1., 1.) : FVector4(.2, .33, .8, 1.));
			if (J && K)
			{
				const int32 D = J * (Sides + 1) + K;
				const int32 A = D - Sides - 2;
				OutMesh.Triangles.Append({A, D - 1, D, A, D, D - Sides - 1});
			}
		}
	}
	return true;
}

namespace
{
	/** A platform vertex before placement: position then UV, as olthoi_bridge_floor carries it. */
	struct FFanVertex
	{
		double Values[5] = {};
	};

	/** cut's half-plane: keep Direction * (vertex[Axis] - Boundary) >= 0. */
	struct FSeam
	{
		int32 Axis = 0;
		int32 Boundary = 0;
		int32 Direction = 1;
	};

	/** (round(v, 8) for v in vertex), -0.0 folded into 0.0. */
	struct FFanKey
	{
		double Values[5] = {};
		bool operator==(const FFanKey& Other) const
		{
			for (int32 Index = 0; Index < 5; ++Index) { if (Values[Index] != Other.Values[Index]) { return false; } }
			return true;
		}
		friend uint32 GetTypeHash(const FFanKey& Key)
		{
			uint32 Hash = 0;
			for (const double Value : Key.Values) { Hash = HashCombine(Hash, ::GetTypeHash(Value)); }
			return Hash;
		}
	};
}

// olthoi_bridge_floor.cut: clip one triangle to a cell half-plane, interpolating UVs at the seam.
static TArray<FFanVertex> Cut(TConstArrayView<FFanVertex> Face, const FSeam& Seam)
{
	TArray<FFanVertex> Result;
	FFanVertex Previous = Face.Last();
	for (const FFanVertex& Current : Face)
	{
		const double A = Seam.Direction * (Previous.Values[Seam.Axis] - Seam.Boundary);
		const double B = Seam.Direction * (Current.Values[Seam.Axis] - Seam.Boundary);
		if (A * B < 0)
		{
			const double T = A / (A - B);
			FFanVertex& Crossing = Result.AddDefaulted_GetRef();
			for (int32 Index = 0; Index < 5; ++Index)
			{
				Crossing.Values[Index] = Previous.Values[Index] + (Current.Values[Index] - Previous.Values[Index]) * T;
			}
		}
		if (B >= 0) { Result.Add(Current); }
		Previous = Current;
	}
	return Result;
}

// olthoi_bridge_floor.append: the placed blade's faces into one owner level, welded on rounded keys.
static void AppendFan(FMesh& Mesh, TConstArrayView<FFanVertex> Vertices, TConstArrayView<int32> Triangles, const FSeam* Seam, const FFrame& Frame,
	const FOwner& Owner, const FVector4& Colour, bool bMirrored)
{
	TMap<FFanKey, int32> Indices;
	for (int32 Offset = 0; Offset + 2 < Triangles.Num(); Offset += 3)
	{
		TArray<FFanVertex> Face{Vertices[Triangles[Offset]], Vertices[Triangles[Offset + 1]], Vertices[Triangles[Offset + 2]]};
		if (Seam) { Face = Cut(Face, *Seam); }
		if (Face.Num() < 3) { continue; }
		TArray<int32> Corners;
		for (const FFanVertex& Vertex : Face)
		{
			FFanKey Key;
			for (int32 Index = 0; Index < 5; ++Index) { Key.Values[Index] = RoundTo(Vertex.Values[Index], 8) + 0.0; }
			if (const int32* Known = Indices.Find(Key))
			{
				Corners.Add(*Known);
				continue;
			}
			const int32 Added = Mesh.Vertices.Num();
			Indices.Add(Key, Added);
			Mesh.Vertices.Add(Frame.OwnerPoint(Owner, FVector(Vertex.Values[0], Vertex.Values[1], Vertex.Values[2])));
			Mesh.Uvs.Emplace(Vertex.Values[3], Vertex.Values[4]);
			Mesh.Colors.Add(Colour);
			Corners.Add(Added);
		}
		for (int32 I = 1; I < Corners.Num() - 1; ++I)
		{
			const int32 B = Corners[I];
			const int32 C = Corners[I + 1];
			if (Corners[0] != B && B != C && Corners[0] != C)
			{
				if (bMirrored) { Mesh.Triangles.Append({Corners[0], C, B}); }
				else { Mesh.Triangles.Append({Corners[0], B, C}); }
			}
		}
	}
}

namespace
{
	/** One olthoi_bridge_floor.PLACEMENTS entry. */
	struct FPlacement
	{
		const TCHAR* Kind;
		/** The landing grid key in metres, the root offset in centimetres, the local X and Y axes. */
		int32 Cell[2];
		int32 Offset[2];
		int32 XAxis[2];
		int32 YAxis[2];
		double Scale;
		/** The adjoining landing where a long branch continues. */
		bool bNeighbor;
		int32 Neighbor[2];
	};
}

// The first four placements are the approved two-cell landing.
static const FPlacement Placements[] = {
	{TEXT("rim"), {10, 20}, {-90, 500}, {1, 0}, {0, 1}, 1., false, {0, 0}},
	{TEXT("fork"), {0, 20}, {210, -500}, {1, 0}, {0, 1}, 1., true, {10, 20}},
	{TEXT("sweep"), {10, 20}, {500, -187}, {1, 0}, {0, 1}, 1., false, {0, 0}},
	{TEXT("edge"), {0, 20}, {155, 500}, {1, 0}, {0, 1}, 1., true, {10, 20}},
	{TEXT("sweep"), {0, 0}, {500, -187}, {1, 0}, {0, 1}, .75, false, {0, 0}},
	{TEXT("sweep"), {20, 0}, {-500, 187}, {-1, 0}, {0, -1}, .84, false, {0, 0}},
	{TEXT("sweep"), {30, 20}, {187, 500}, {0, 1}, {-1, 0}, .78, false, {0, 0}},
	{TEXT("fork"), {30, 40}, {-210, -500}, {1, 0}, {0, 1}, .65, false, {0, 0}},
	{TEXT("fork"), {40, 0}, {-500, 210}, {0, 1}, {1, 0}, .92, true, {40, 10}},
};

bool DressBridgeFloor(FOwners& Owners, const FBridgeHall& Hall, const FFitInputs& Inputs, FString& OutError)
{
	TSharedPtr<FJsonObject> Guides;
	if (!ReadJson(*Inputs.Recipe, TEXT("json/platform_fans"), Guides)) { OutError = TEXT("recipe lacks the platform fans"); return false; }
	const FOwner* First = Owners.Find(Hall.At(0, 0, 0));
	if (!First) { OutError = TEXT("bridge hall origin missing"); return false; }
	FFrame Frame;
	if (!MakeFrame(WorldPoint(*First, FVector(0., 0., 0.)), Hall.Axes[0][0], Hall.Axes[0][1], Frame)) { OutError = TEXT("Degenerate spine frame"); return false; }
	TMap<FString, FMesh> Donors;
	for (const FPlacement& Placement : Placements)
	{
		const FString Kind(Placement.Kind);
		const int32 OriginX = 100 * Placement.Cell[0] + Placement.Offset[0];
		const int32 OriginY = 100 * Placement.Cell[1] + Placement.Offset[1];
		struct FTarget
		{
			int32 X;
			int32 Y;
			TOptional<FSeam> Seam;
		};
		TArray<FTarget> Targets{{Placement.Cell[0], Placement.Cell[1], {}}};
		if (Placement.bNeighbor)
		{
			const int32 Axis = Placement.Cell[0] != Placement.Neighbor[0] ? 0 : 1;
			const int32 Boundary = 50 * (Placement.Cell[Axis] + Placement.Neighbor[Axis]);
			const int32 Direction = Placement.Neighbor[Axis] > Placement.Cell[Axis] ? 1 : -1;
			Targets = {{Placement.Cell[0], Placement.Cell[1], FSeam{Axis, Boundary, -Direction}},
				{Placement.Neighbor[0], Placement.Neighbor[1], FSeam{Axis, Boundary, Direction}}};
		}
		const bool bMirrored = Placement.XAxis[0] * Placement.YAxis[1] - Placement.XAxis[1] * Placement.YAxis[0] < 0;
		const TArray<TSharedPtr<FJsonValue>>* Blades = nullptr;
		if (!Guides->TryGetArrayField(Kind, Blades)) { OutError = TEXT("platform fan kind missing: ") + Kind; return false; }
		for (int32 Index = 0; Index < Blades->Num(); ++Index)
		{
			const FJsonObject& Blade = *(*Blades)[Index]->AsObject();
			bool bStriped = false;
			Blade.TryGetBoolField(TEXT("stripe"), bStriped);
			for (const bool bStripe : {false, true})
			{
				if (bStripe && !bStriped) { continue; }
				const TCHAR* Name = bStripe ? TEXT("platform_stripe") : TEXT("platform_chitin");
				for (int32 Lod = 0; Lod < 4; ++Lod)
				{
					const FString Key = FString::Printf(TEXT("%s/%d/%d/%d"), *Kind, Index, bStripe ? 1 : 0, Lod);
					if (!Donors.Contains(Key))
					{
						FMesh Surface;
						if (!PlatformFan(Blade, Kind, bStripe, Lod, Surface, OutError)) { return false; }
						Donors.Add(Key, MoveTemp(Surface));
					}
					const FMesh& Donor = Donors[Key];
					const double Scale = Placement.Scale;
					TArray<FFanVertex> Vertices;
					for (int32 Vertex = 0; Vertex < Donor.Vertices.Num(); ++Vertex)
					{
						const FVector& P = Donor.Vertices[Vertex];
						Vertices.Add({{OriginX + Scale * (P.X * Placement.XAxis[0] + P.Y * Placement.YAxis[0]),
							OriginY + Scale * (P.X * Placement.XAxis[1] + P.Y * Placement.YAxis[1]), Scale * P.Z, Donor.Uvs[Vertex].X,
							Donor.Uvs[Vertex].Y}});
					}
					for (const FTarget& Target : Targets)
					{
						FOwner* Owner = Owners.Find(Hall.At(Target.X, Target.Y, 0));
						if (!Owner) { OutError = TEXT("platform landing without an owner"); return false; }
						FMesh& Mesh = Owner->Groups.FindOrAdd(Name)[Lod];
						AppendFan(Mesh, Vertices, Donor.Triangles, Target.Seam.GetPtrOrNull(), Frame, *Owner, Donor.Colors[0], bMirrored);
					}
				}
			}
		}
	}
	return true;
}
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
