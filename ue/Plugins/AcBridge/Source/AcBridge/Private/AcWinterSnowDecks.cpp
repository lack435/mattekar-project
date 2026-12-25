#include "AcWinterSnowField.h"

#include "Containers/BitArray.h"
#include "Math/UnrealMathUtility.h"

// Which tops people walk on. They hold a worn film (AcWinterRoofSnowMesh), or none on open stairs.

using AcWinterSnow::FSnowField;
using AcWinterSnow::FSnowSurfaceCells;

void AcWinterSnow::AddCell(const FSnowField& Field, int32 Index, FSnowSurfaceCells& Cells)
{
	const int32 X = Index % Field.NX;
	const int32 Y = Index / Field.NX;
	Cells.Cells.Add(Index);
	Cells.MinX = FMath::Min(Cells.MinX, X);
	Cells.MinY = FMath::Min(Cells.MinY, Y);
	Cells.MaxX = FMath::Max(Cells.MaxX, X);
	Cells.MaxY = FMath::Max(Cells.MaxY, Y);
}

// A landing meets the terrain. Only a known crossing can use a raised
// border in lieu of a ground connection: flat roofs can have parapets too.
bool AcWinterSnow::IsWalkableDeck(const FSnowField& Field, const FSnowSurfaceCells& Surface, int32 Label,
	const AcWinterRoofSnowMesh::FSettings& Settings)
{
	const int32 Span = FMath::Max(Surface.MaxX - Surface.MinX, Surface.MaxY - Surface.MinY) + 1;
	if (Field.HalfWidth[Label] * Field.Cell < 50.0f || Span * Field.Cell < 160.0f) { return false; }
	int32 Steep = 0;
	int32 Rail = 0;
	for (const int32 Index : Surface.Cells)
	{
		if (FMath::Square(Field.GradientX[Index]) + FMath::Square(Field.GradientY[Index]) > FMath::Square(0.52f))
		{
			if (++Steep * 8 > Surface.Cells.Num()) { return false; }
		}
		if (!Settings.bBridge) { continue; }
		for (const int32 Offset : {-1, 1, -Field.NX, Field.NX})
		{
			// The raster's margin leaves at least one empty row on all sides.
			const int32 Other = Index + Offset;
			if (Field.Surface[Other] == Label) { continue; }
			const float Rise = Field.Top[Other] - Field.Top[Index];
			if (Rise >= 22.0f && Rise <= 145.0f) { ++Rail; }
		}
	}
	if (Settings.DockDistanceM >= 0.0f || (Settings.bBridge && Rail >= Span && Rail * Field.Cell >= 300.0f))
	{
		return true;
	}
	// Posts and rails placed on their own along a floor mark a balcony or gallery (#8156).
	int32 Fence = 0;
	for (const int32 Index : Surface.Cells)
	{
		Fence += Field.Border[Index];
	}
	if (Fence * 2 >= Span && Fence * Field.Cell >= 300.0f)
	{
		return true;
	}
	// Short unrailed modules over water can be above the bank by the
	// height of the access ramp. Require a low, platform-sized footprint.
	const float Reach = Field.HalfWidth[Label] * Field.Cell >= 75.0f && Span * Field.Cell >= 200.0f ? 95.0f : 45.0f;
	for (const FVector3f& Point : Settings.Approaches)
	{
		const FVector2f Grid = (FVector2f(Point.X, Point.Y) - Field.Origin) / Field.Cell;
		const int32 X = FMath::Clamp(FMath::FloorToInt32(Grid.X), Surface.MinX, Surface.MaxX);
		const int32 Y = FMath::Clamp(FMath::FloorToInt32(Grid.Y), Surface.MinY, Surface.MaxY);
		if ((FVector2f(X, Y) - Grid).SizeSquared() * FMath::Square(Field.Cell) > FMath::Square(45.0f)) { continue; }
		const int32 Index = Field.Index(X, Y);
		if (Field.Surface[Index] == Label && FMath::Abs(Field.Top[Index] - Point.Z) <= Reach) { return true; }
	}
	return false;
}

// An open-riser ladder or flight of stairs (e.g. fort wall stairs 0x020003FB) has horizontal treads
// separated by vertical jumps larger than StepMax, welded into a single connected surface by sloped
// side stringers. Meshing that surface as one sheet bridges across the open risers into a solid ramp
// (#8307). Detect a surface dominated by repeated sharp riser steps (>= 3 distinct elevation steps
// across a narrow mean tread run) so ladders and steep open stairs stay open and readable.
bool AcWinterSnow::IsSteppedFlight(const FSnowField& Field, const FSnowSurfaceCells& Surface, int32 Label)
{
	if (Surface.Cells.IsEmpty())
	{
		return false;
	}
	const float StepMax = AcWinterSnow::StepMaxCm(Field.Cell);
	const int32 MinRiserCells = FMath::Max(2, FMath::CeilToInt32(20.0f / Field.Cell));
	TArray<float> CliffHeights;
	for (const int32 Index : Surface.Cells)
	{
		const int32 X = Index % Field.NX;
		const int32 Y = Index / Field.NX;
		const float Here = Field.Top[Index];
		const int32 Directions[2][2] = {{1, 0}, {0, 1}};
		for (const int32 (&Direction)[2] : Directions)
		{
			const int32 NX1 = X + Direction[0];
			const int32 NY1 = Y + Direction[1];
			if (!Field.Contains(NX1, NY1))
			{
				continue;
			}
			int32 Other = Field.Index(NX1, NY1);
			if (Field.Top[Other] == AcWinterSnow::NoSurface)
			{
				const int32 NX2 = X + 2 * Direction[0];
				const int32 NY2 = Y + 2 * Direction[1];
				if (!Field.Contains(NX2, NY2))
				{
					continue;
				}
				Other = Field.Index(NX2, NY2);
				if (Field.Top[Other] == AcWinterSnow::NoSurface)
				{
					continue;
				}
			}
			if (Field.Surface[Other] == Label && FMath::Abs(Field.Top[Other] - Here) > StepMax)
			{
				CliffHeights.Add(FMath::Min(Here, Field.Top[Other]));
			}
		}
	}
	if (CliffHeights.Num() < MinRiserCells * 3)
	{
		return false;
	}
	const float MeanRunCm = static_cast<float>(Surface.Cells.Num()) / CliffHeights.Num() * Field.Cell;
	if (MeanRunCm > 125.0f)
	{
		return false;
	}
	CliffHeights.Sort();
	int32 RiserLevels = 0;
	int32 BandCount = 1;
	float BandStart = CliffHeights[0];
	for (int32 Index = 1; Index < CliffHeights.Num(); ++Index)
	{
		if (CliffHeights[Index] - BandStart <= StepMax)
		{
			++BandCount;
		}
		else
		{
			if (BandCount >= MinRiserCells)
			{
				++RiserLevels;
			}
			BandStart = CliffHeights[Index];
			BandCount = 1;
		}
	}
	if (BandCount >= MinRiserCells)
	{
		++RiserLevels;
	}
	return RiserLevels >= 3;
}

// Mark the tops a post or rail stands on: its foot just above the top and its own top at railing height.
void AcWinterSnow::MarkBorders(FSnowField& Field, TConstArrayView<AcWinterRoofSnowMesh::FBorder> Borders)
{
	Field.Border.Init(0, Field.Top.Num());
	for (const AcWinterRoofSnowMesh::FBorder& Border : Borders)
	{
		const FVector2f Across(-Border.Axis.Y, Border.Axis.X);
		// A flat rail card still covers the row of cells beneath it.
		const float HalfLength = Border.HalfExtent.X + 0.5f * Field.Cell;
		const float HalfWidth = Border.HalfExtent.Y + 0.5f * Field.Cell;
		const float Reach = FMath::Sqrt(FMath::Square(HalfLength) + FMath::Square(HalfWidth));
		const int32 MinX = FMath::Max(0, FMath::FloorToInt32((Border.Center.X - Reach - Field.Origin.X) / Field.Cell));
		const int32 MinY = FMath::Max(0, FMath::FloorToInt32((Border.Center.Y - Reach - Field.Origin.Y) / Field.Cell));
		const int32 MaxX = FMath::Min(Field.NX - 1, FMath::FloorToInt32((Border.Center.X + Reach - Field.Origin.X) / Field.Cell));
		const int32 MaxY = FMath::Min(Field.NY - 1, FMath::FloorToInt32((Border.Center.Y + Reach - Field.Origin.Y) / Field.Cell));
		for (int32 Y = MinY; Y <= MaxY; ++Y)
		{
			for (int32 X = MinX; X <= MaxX; ++X)
			{
				const int32 Index = Field.Index(X, Y);
				if (Field.Top[Index] == AcWinterSnow::NoSurface) { continue; }
				const FVector2f Offset = Field.Origin + FVector2f(X + 0.5f, Y + 0.5f) * Field.Cell - Border.Center;
				if (FMath::Abs(FVector2f::DotProduct(Offset, Border.Axis)) > HalfLength ||
					FMath::Abs(FVector2f::DotProduct(Offset, Across)) > HalfWidth) { continue; }
				const float Foot = Border.BottomZ - Field.Top[Index];
				const float Rise = Border.TopZ - Field.Top[Index];
				if (Foot >= -15.0f && Foot <= 60.0f && Rise >= 22.0f && Rise <= 145.0f)
				{
					Field.Border[Index] = 1;
					Field.bHasBorders = true;
				}
			}
		}
	}
}

// A balcony floor can meet its own roof's eave at the same height, so the two label as one surface. Find the
// level, railed floors within it (#8156). OutRest is the remainder, filled only when a floor is found.
void AcWinterSnow::SplitRailedFloors(const FSnowField& Field, const FSnowSurfaceCells& Surface, int32 Label,
	const AcWinterRoofSnowMesh::FSettings& Settings, TArray<FSnowSurfaceCells>& OutFloors, FSnowSurfaceCells& OutRest)
{
	if (!Surface.Cells.ContainsByPredicate([&Field](int32 Index) { return Field.Border[Index] != 0; })) { return; }
	TBitArray<> Level(false, Field.Top.Num());
	for (const int32 Index : Surface.Cells)
	{
		if (FMath::Square(Field.GradientX[Index]) + FMath::Square(Field.GradientY[Index]) < FMath::Square(0.15f))
		{
			Level[Index] = true;
		}
	}
	TBitArray<> Floor(false, Field.Top.Num());
	TArray<int32> Stack;
	for (const int32 Start : Surface.Cells)
	{
		if (!Level[Start]) { continue; }
		FSnowSurfaceCells Part;
		Level[Start] = false;
		Stack.Reset();
		Stack.Add(Start);
		while (!Stack.IsEmpty())
		{
			const int32 Index = Stack.Pop(EAllowShrinking::No);
			AcWinterSnow::AddCell(Field, Index, Part);
			// The raster's margin leaves at least one empty row on all sides.
			for (const int32 Offset : {-1, 1, -Field.NX, Field.NX})
			{
				const int32 Next = Index + Offset;
				// A floor is one level: never step up a shingle course or a sill.
				if (Level[Next] && Field.Surface[Next] == Label && FMath::Abs(Field.Top[Next] - Field.Top[Index]) <= 4.0f)
				{
					Level[Next] = false;
					Stack.Add(Next);
				}
			}
		}
		if (!AcWinterSnow::IsWalkableDeck(Field, Part, Label, Settings)) { continue; }
		// Take in the floor's trimmed edge and joints: the level test leaves them as a strip that would roll a
		// cornice. Stay at the floor's own height so the film never climbs a pitch.
		TArray<float> Heights;
		Heights.Reserve(Part.Cells.Num());
		for (const int32 Index : Part.Cells)
		{
			Floor[Index] = true;
			Heights.Add(Field.Top[Index]);
		}
		Heights.Sort();
		const float FloorZ = Heights[Heights.Num() / 2];
		Stack = Part.Cells;
		while (!Stack.IsEmpty())
		{
			const int32 Index = Stack.Pop(EAllowShrinking::No);
			for (const int32 Offset : {-1, 1, -Field.NX, Field.NX})
			{
				const int32 Next = Index + Offset;
				if (Floor[Next] || Field.Surface[Next] != Label || FMath::Abs(Field.Top[Next] - FloorZ) > 8.0f ||
					FMath::Abs(Field.Top[Next] - Field.Top[Index]) > 4.0f) { continue; }
				Floor[Next] = true;
				Level[Next] = false;
				AcWinterSnow::AddCell(Field, Next, Part);
				Stack.Add(Next);
			}
		}
		OutFloors.Add(MoveTemp(Part));
	}
	if (OutFloors.IsEmpty()) { return; }
	for (const int32 Index : Surface.Cells)
	{
		if (!Floor[Index]) { AcWinterSnow::AddCell(Field, Index, OutRest); }
	}
}
