#include "AcOlthoiWideRoomGeneratorFloors.h"

#include "AcOlthoiWideRoomGeneratorMath.h"
#include "AcOlthoiWideRoomGeneratorRaster.h"
#include "Math/IntVector.h"

#include <cmath>

#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#pragma fp_contract(off)
#endif

namespace AcOlthoiWideRoomGenerator
{
using AcOlthoiGeneratorMath::Sum;
using AcOlthoiGeneratorMath::Max;
using AcOlthoiGeneratorMath::Sin;
using AcOlthoiGeneratorMath::Cos;
using AcOlthoiGeneratorMath::Exp;
using AcOlthoiGeneratorMath::Tanh;
using AcOlthoiGeneratorMath::Power;
using AcOlthoiGeneratorMath::RoundHalfEven;

// floor_profiles.smooth: the clamped smoothstep.
static double SmoothClamped(double Value)
{
	return Smooth(Clamp01(Value));
}

double MoundHeight(double X, double Y, double Radius, double Height, double Stone)
{
	const double A = std::fabs(X);
	const double B = std::fabs(Y);
	const double Distance = (A + B) / Radius;
	const double WidthX = 66. + 49. * (1. - Distance) + 13. * Sin(.010 * Y + .75);
	const double WidthY = 58. + 62. * (1. - Distance) + 17. * Sin(.009 * X - .45);
	double Shoulder = Height / Radius * (A * Exp(-A / WidthX) + B * Exp(-B / WidthY));
	Shoulder = 18. * Tanh(Shoulder / 18.);
	const double Roughness = 9. + 8. * Stone + 2. * Sin(.018 * X + .013 * Y);
	return Height * (1. - Distance) - 4. + SmoothClamped((1. - Distance) / .19) * (Shoulder + Roughness);
}

double BankHeight(double Along, double Across, double Slope, double Stone, double Free)
{
	const double Width = 146. + 17. * Cos(Along * .014) + 8. * Sin(Along * .028);
	const double Rounded = Slope * Power(Max(0., Width - std::fabs(Across)), 2) / (4. * Width);
	const double Blend = SmoothClamped((480. - std::fabs(Along)) / 80.) * Free;
	return Slope * Max(0., Across) - 4. + Blend * (Rounded + SmoothClamped((Width - std::fabs(Across)) / 48.) * (8. + 6. * Stone));
}

namespace
{
	/** One grid sample: the frame-local location, its UV and its colour. */
	struct FFilletSample
	{
		FVector Location{ForceInit};
		FVector2D Uv{ForceInit};
		FVector4 Colour{ForceInit};
	};
}

// olthoi_gallery_floors.grid: split a continuous surface at cell edges, sharing the exact boundary samples.
static bool FilletGrid(int32 Columns, int32 Rows, TFunctionRef<FFilletSample(double U, double V)> Point,
	TFunctionRef<uint32(const FVector (&Points)[3])> OwnerAt, FOwners& Owners, const FFrame& Frame, bool bReverse, FString& OutError)
{
	TArray<FFilletSample> Samples;
	for (int32 J = 0; J <= Rows; ++J)
	{
		for (int32 I = 0; I <= Columns; ++I) { Samples.Add(Point(2. * I / Columns - 1, 2. * J / Rows - 1)); }
	}
	TArray<TPair<uint32, FMesh>> Parts;
	TArray<TMap<int32, int32>> Lookups;
	for (int32 J = 0; J < Rows; ++J)
	{
		for (int32 I = 0; I < Columns; ++I)
		{
			const int32 A = J * (Columns + 1) + I;
			const int32 B = A + 1;
			const int32 D = A + Columns + 1;
			const int32 C = D + 1;
			const int32 Triangles[2][3] = {{A, bReverse ? B : C, bReverse ? C : B}, {A, bReverse ? C : D, bReverse ? D : C}};
			for (const int32 (&Triangle)[3] : Triangles)
			{
				const FVector Points[3] = {Samples[Triangle[0]].Location, Samples[Triangle[1]].Location, Samples[Triangle[2]].Location};
				const uint32 Cell = OwnerAt(Points);
				int32 Part = Parts.IndexOfByPredicate([Cell](const TPair<uint32, FMesh>& Item) { return Item.Key == Cell; });
				if (Part == INDEX_NONE)
				{
					Part = Parts.Emplace(Cell, FMesh());
					Lookups.AddDefaulted();
				}
				const FOwner* Owner = Owners.Find(Cell);
				if (!Owner) { OutError = TEXT("floor fillet owner missing"); return false; }
				FMesh& Mesh = Parts[Part].Value;
				for (const int32 Corner : Triangle)
				{
					int32* Known = Lookups[Part].Find(Corner);
					if (!Known)
					{
						Known = &Lookups[Part].Add(Corner, Mesh.Vertices.Num());
						Mesh.Vertices.Add(Frame.OwnerPoint(*Owner, Samples[Corner].Location));
						Mesh.Uvs.Add(Samples[Corner].Uv);
						Mesh.Colors.Add(Samples[Corner].Colour);
					}
					Mesh.Triangles.Add(*Known);
				}
			}
		}
	}
	for (TPair<uint32, FMesh>& Part : Parts) { Owners.Find(Part.Key)->FloorFillet.Add(MoveTemp(Part.Value)); }
	return true;
}

// olthoi_gallery_floors.position_index: owners with a floor by their rounded frame position.
static TMap<FIntVector, uint32> PositionIndex(const FOwners& Owners, const FFrame& Frame)
{
	TMap<FIntVector, uint32> Index;
	for (const TUniquePtr<FOwner>& Owner : Owners.Items)
	{
		if (!Owner->Groups.Contains(TEXT("floor"))) { continue; }
		const FVector Local = Frame.LocalOf(*Owner, FVector(0.0, 0.0, 0.0));
		Index.Add(FIntVector(static_cast<int32>(RoundHalfEven(Local.X)), static_cast<int32>(RoundHalfEven(Local.Y)),
			static_cast<int32>(RoundHalfEven(Local.Z))), Owner->Cell);
	}
	return Index;
}

bool FitCrossingMound(FOwners& Owners, const FFrame& Frame, const FFitInputs& Inputs, FString& OutError)
{
	const TMap<FIntVector, uint32> Index = PositionIndex(Owners, Frame);
	// One quadrant continues onto the independent crossing, as in the audition.
	// Its small dressing belongs to the adjacent floor; the crossing keeps its shell.
	const uint32* Neighbour = Index.Find(FIntVector(1000, 2000, 0));
	if (!Neighbour) { OutError = TEXT("crossing mound has no neighbouring floor"); return false; }
	const FVector Base = Frame.World(FVector(1500., 1500., 0.));
	const double Phase[2] = {std::floor(Base.X / 300.), std::floor(Base.Y / 300.)};
	const auto Point = [&](double U, double V)
	{
		const double X = (U + V) * 250.;
		const double Y = (V - U) * 250.;
		const FVector Plan(1500. - Y, 1500. + X, 0.);
		const FVector World = Frame.World(Plan);
		const double Uv[2] = {World.X / 300., World.Y / 300.};
		const double Relief = Inputs.Relief(ERole::Floor, Uv[0], Uv[1]);
		return FFilletSample{FVector(Plan.X, Plan.Y, MoundHeight(X, Y, 500., 300., Relief)), FVector2D(Uv[0] - Phase[0], Uv[1] - Phase[1]),
			FVector4(Relief, 0., 0., .4)};
	};
	const auto OwnerAt = [&](const FVector (&Points)[3])
	{
		const double Xs[3] = {Points[0].X, Points[1].X, Points[2].X};
		const double Ys[3] = {Points[0].Y, Points[1].Y, Points[2].Y};
		const double X = Sum(Xs) / 3;
		const double Y = Sum(Ys) / 3;
		const uint32* Cell = Index.Find(FIntVector(X < 1500 ? 1000 : 2000, Y < 1500 ? 1000 : 2000, 0));
		return Cell ? *Cell : *Neighbour;
	};
	for (const int32 Steps : {88, 44, 22, 12})
	{
		if (!FilletGrid(Steps, Steps, Point, OwnerAt, Owners, Frame, false, OutError)) { return false; }
	}
	return true;
}

bool FitBankFillet(FOwners& Owners, const FFrame& Frame, const FFitInputs& Inputs, FString& OutError)
{
	const TMap<FIntVector, uint32> Index = PositionIndex(Owners, Frame);
	const uint32* Cell = Index.Find(FIntVector(0, -1000, 0));
	if (!Cell) { OutError = TEXT("bank fillet has no floor owner"); return false; }
	const FOwner& Owner = *Owners.Find(*Cell);
	const FVector Base = Frame.World(FVector(0., -1000., 0.));
	const double Phase[2] = {std::floor(Base.X / 300.), std::floor(Base.Y / 300.)};
	// Protect the seated roots with the projected footprint of the final generated art.
	FRasterMask Mask = MakeRasterMask(561, 181);
	const FLevels* Footprints[3] = {Owner.Spines.Find(TEXT("floor")), Owner.Growth.Find(TEXT("growth_chitin")), Owner.Growth.Find(TEXT("growth_film"))};
	for (const FLevels* Levels : Footprints)
	{
		if (!Levels || Levels->IsEmpty()) { continue; }
		const FMesh& Mesh = (*Levels)[0];
		TArray<FVector2D> Pixels;
		for (const FVector& Vertex : Mesh.Vertices)
		{
			const FVector Local = Frame.LocalOf(Owner, Vertex);
			Pixels.Emplace((Local.X + 560) / 2, (-1000 - Local.Y + 180) / 2);
		}
		for (int32 Start = 0; Start + 2 < Mesh.Triangles.Num(); Start += 3)
		{
			const FVector2D Triangle[3] = {Pixels[Mesh.Triangles[Start]], Pixels[Mesh.Triangles[Start + 1]], Pixels[Mesh.Triangles[Start + 2]]};
			FillPolygon(Mask, Triangle, 255);
		}
	}
	Mask = GaussianBlur(MaxFilter(Mask, 13), 6.0f);
	const auto Point = [&](double U, double V)
	{
		const double Along = U * 485.;
		const double Across = V * 172.;
		const FVector Position(Along, -1000. - Across, 0.);
		const FVector World = Frame.World(Position);
		const double Uv[2] = {World.X / 300., World.Y / 300.};
		const double Relief = Inputs.Relief(ERole::Floor, Uv[0], Uv[1]);
		const int32 X = static_cast<int32>(RoundHalfEven((Along + 560) / 2));
		const int32 Y = static_cast<int32>(RoundHalfEven((Across + 180) / 2));
		uint8 Value = 0;
		Mask.TryGet(X, Y, Value);
		const double Free = 1. - Value / 255.;
		return FFilletSample{FVector(Position.X, Position.Y, BankHeight(Along, Across, .6, Relief, Free)),
			FVector2D(Uv[0] - Phase[0], Uv[1] - Phase[1]), FVector4(Relief, 0., 0., .4 * SmoothClamped((Across + 60.) / 110.))};
	};
	const uint32 Target = *Cell;
	const auto OwnerAt = [Target](const FVector (&)[3]) { return Target; };
	const int32 Sizes[4][2] = {{92, 38}, {46, 20}, {24, 10}, {12, 6}};
	for (const int32 (&Size)[2] : Sizes)
	{
		if (!FilletGrid(Size[0], Size[1], Point, OwnerAt, Owners, Frame, true, OutError)) { return false; }
	}
	return true;
}
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif
