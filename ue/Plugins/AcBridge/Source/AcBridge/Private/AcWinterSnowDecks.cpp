#include "AcWinterSnowField.h"

#include "Containers/BitArray.h"
#include "Math/IntRect.h"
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

void AcWinterSnow::FSnowSurfaceMask::Build(const FSnowField& Field, const FSnowSurfaceCells& Surface)
{
	MinX = Surface.MinX;
	MinY = Surface.MinY;
	Width = Surface.MaxX - Surface.MinX + 1;
	Height = Surface.MaxY - Surface.MinY + 1;
	Cells.SetNumZeroed(Width * Height);
	for (const int32 Cell : Surface.Cells)
	{
		const int32 CX = Cell % Field.NX;
		const int32 CY = Cell / Field.NX;
		Cells[(CY - MinY) * Width + (CX - MinX)] = 1;
	}
}

int32 AcWinterSnow::FSnowSurfaceMask::EdgeReach(const FSnowField& Field, int32 FromX, int32 FromY, int32 ToX, int32 ToY,
	int32 Step, float FromZ, float ToZ, bool& bOutConnected) const
{
	// Only treat a broken corridor as a tier split when the two nodes actually lie on different roof heights;
	// small curved-eave notches at the same elevation stay intact (#9918).
	const float HeightDiff = FMath::Abs(FromZ - ToZ);
	if (HeightDiff <= TierStepMinCm)
	{
		bOutConnected = true;
		return Step;
	}
	const int32 DirX = FMath::Clamp(ToX - FromX, -1, 1);
	const int32 DirY = FMath::Clamp(ToY - FromY, -1, 1);
	const int32 PerpX = -FMath::Abs(DirY);
	const int32 PerpY = -FMath::Abs(DirX);
	const float StepMax = StepMaxCm(Field.Cell);
	const float MaxEdgeRiseCm = 2.4f * Step * Field.Cell + 30.0f;
	auto CellsLink = [&Field, StepMax](int32 IndexA, int32 IndexB)
	{
		return !Field.AreSplit(IndexA, IndexB) && FMath::Abs(Field.Top[IndexA] - Field.Top[IndexB]) <= StepMax;
	};
	auto CellAt = [&](int32 Slice, int32 Side, int32& OutIndex)
	{
		const int32 BaseX = FromX + (DirX > 0 ? Slice : (DirX < 0 ? -1 - Slice : 0));
		const int32 BaseY = FromY + (DirY > 0 ? Slice : (DirY < 0 ? -1 - Slice : 0));
		const int32 CX = BaseX + Side * PerpX;
		const int32 CY = BaseY + Side * PerpY;
		if (!Contains(CX, CY)) { return false; }
		OutIndex = Field.Index(CX, CY);
		return true;
	};
	auto LinkSides = [&](int32 Slice, bool (&Reach)[2], int32 (&SliceIndex)[2])
	{
		if (Reach[0] == Reach[1]) { return; }
		int32 Index0 = INDEX_NONE;
		int32 Index1 = INDEX_NONE;
		if (CellAt(Slice, 0, Index0) && CellAt(Slice, 1, Index1) && CellsLink(Index0, Index1))
		{
			Reach[0] = true;
			Reach[1] = true;
			SliceIndex[0] = Index0;
			SliceIndex[1] = Index1;
		}
	};
	bool Reach[2] = {false, false};
	int32 CurIndex[2] = {INDEX_NONE, INDEX_NONE};
	for (int32 Side = 0; Side < 2; ++Side)
	{
		if (!CellAt(0, Side, CurIndex[Side])) { continue; }
		int32 BehindIndex = INDEX_NONE;
		if (CellAt(-1, Side, BehindIndex) && !CellsLink(BehindIndex, CurIndex[Side]) &&
			FMath::Abs(Field.Top[BehindIndex] - FromZ) < FMath::Abs(Field.Top[CurIndex[Side]] - FromZ))
		{
			continue;
		}
		Reach[Side] = true;
	}
	LinkSides(0, Reach, CurIndex);
	int32 Reached = (Reach[0] || Reach[1]) ? 1 : 0;
	for (int32 Slice = 1; Slice < Step && (Reach[0] || Reach[1]); ++Slice)
	{
		bool NextReach[2] = {false, false};
		int32 NextIndex[2] = {INDEX_NONE, INDEX_NONE};
		for (int32 Side = 0; Side < 2; ++Side)
		{
			if (Reach[Side] && CellAt(Slice, Side, NextIndex[Side]) && CellsLink(CurIndex[Side], NextIndex[Side]))
			{
				NextReach[Side] = true;
			}
		}
		LinkSides(Slice, NextReach, NextIndex);
		Reach[0] = NextReach[0];
		Reach[1] = NextReach[1];
		CurIndex[0] = NextIndex[0];
		CurIndex[1] = NextIndex[1];
		if (Reach[0] || Reach[1]) { Reached = Slice + 1; }
	}
	bool bEndConnects = false;
	if (Reached == Step)
	{
		for (int32 Side = 0; Side < 2; ++Side)
		{
			if (!Reach[Side]) { continue; }
			int32 LastIndex = INDEX_NONE;
			if (!CellAt(Step - 1, Side, LastIndex)) { continue; }
			int32 BeyondIndex = INDEX_NONE;
			if (CellAt(Step, Side, BeyondIndex) && !CellsLink(LastIndex, BeyondIndex) &&
				FMath::Abs(Field.Top[BeyondIndex] - ToZ) < FMath::Abs(Field.Top[LastIndex] - ToZ))
			{
				continue;
			}
			bEndConnects = true;
		}
	}
	bOutConnected = bEndConnects && HeightDiff <= MaxEdgeRiseCm;
	return Reached;
}

bool AcWinterSnow::FSnowSurfaceMask::FindMainComponent(const FSnowField& Field, int32 NodeCX, int32 NodeCY, int32 Box,
	TArray<int32, TInlineAllocator<64>>& OutCells) const
{
	const int32 Side = 2 * Box;
	const int32 Area = Side * Side;
	const int32 X0 = NodeCX - Box;
	const int32 Y0 = NodeCY - Box;
	const float StepMax = StepMaxCm(Field.Cell);
	TArray<int32, TInlineAllocator<64>> Label;
	Label.Init(INDEX_NONE, Area);
	TArray<int32, TInlineAllocator<64>> Stack;
	TArray<float, TInlineAllocator<8>> CompMeanZ;
	int32 ComponentCount = 0;
	int32 BestComp = INDEX_NONE;
	bool bBestTouchesCenter = false;
	int32 BestSize = 0;
	for (int32 LY = 0; LY < Side; ++LY)
	{
		for (int32 LX = 0; LX < Side; ++LX)
		{
			const int32 Local = LY * Side + LX;
			if (Label[Local] != INDEX_NONE || !Contains(X0 + LX, Y0 + LY)) { continue; }
			const int32 Comp = ComponentCount++;
			Label[Local] = Comp;
			Stack.Reset();
			Stack.Add(Local);
			int32 CompSize = 0;
			double CompZSum = 0.0;
			bool bTouchesCenter = false;
			while (!Stack.IsEmpty())
			{
				const int32 Cur = Stack.Pop(EAllowShrinking::No);
				const int32 CLX = Cur % Side;
				const int32 CLY = Cur / Side;
				++CompSize;
				if (CLX >= Box - 1 && CLX <= Box && CLY >= Box - 1 && CLY <= Box) { bTouchesCenter = true; }
				const int32 CurField = Field.Index(X0 + CLX, Y0 + CLY);
				CompZSum += Field.Top[CurField];
				const int32 Offsets[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
				for (const int32 (&Off)[2] : Offsets)
				{
					const int32 NLX = CLX + Off[0];
					const int32 NLY = CLY + Off[1];
					if (NLX < 0 || NLX >= Side || NLY < 0 || NLY >= Side) { continue; }
					const int32 Next = NLY * Side + NLX;
					if (Label[Next] != INDEX_NONE || !Contains(X0 + NLX, Y0 + NLY)) { continue; }
					const int32 NextField = Field.Index(X0 + NLX, Y0 + NLY);
					if (Field.AreSplit(CurField, NextField) ||
						FMath::Abs(Field.Top[NextField] - Field.Top[CurField]) > StepMax) { continue; }
					Label[Next] = Comp;
					Stack.Add(Next);
				}
			}
			CompMeanZ.Add(static_cast<float>(CompZSum / CompSize));
			if (BestComp == INDEX_NONE || (bTouchesCenter && !bBestTouchesCenter) ||
				(bTouchesCenter == bBestTouchesCenter && CompSize > BestSize))
			{
				BestComp = Comp;
				bBestTouchesCenter = bTouchesCenter;
				BestSize = CompSize;
			}
		}
	}
	if (ComponentCount <= 1) { return false; }
	// Leave same-elevation curved eaves untouched; prune only when another component sits on a distinct height tier.
	bool bHasTierStep = false;
	for (int32 Comp = 0; Comp < ComponentCount; ++Comp)
	{
		if (Comp != BestComp && FMath::Abs(CompMeanZ[Comp] - CompMeanZ[BestComp]) > TierStepMinCm)
		{
			bHasTierStep = true;
			break;
		}
	}
	if (!bHasTierStep) { return false; }
	OutCells.Reset();
	OutCells.Reserve(BestSize);
	for (int32 LY = 0; LY < Side; ++LY)
	{
		for (int32 LX = 0; LX < Side; ++LX)
		{
			if (Label[LY * Side + LX] == BestComp) { OutCells.Add(Field.Index(X0 + LX, Y0 + LY)); }
		}
	}
	return true;
}

void AcWinterSnow::LiftOverRidges(const FSnowField& Field, const FSnowSurfaceCells& Surface, int32 Step,
	const FIntRect& Nodes, const TArray<float>& Coverage, float Iso, bool bFineRoof, TFunctionRef<float(int32)> GetHeight,
	TFunctionRef<void(int32, float)> Raise)
{
	constexpr float ClearanceCm = 3.0f;
	const float MaxTierRise = 2.4f * Step * Field.Cell + 30.0f;
	// A thatched hip can stand more than one close mesh step above the mean of
	// the pitches either side. Keep the tier rejection and the distant budget.
	const float MaxLift = (bFineRoof ? 1.25f : 0.75f) * Step * Field.Cell;
	TArray<float> Lifts;
	Lifts.Init(0.0f, Coverage.Num());
	for (const int32 Cell : Surface.Cells)
	{
		const int32 X = Cell % Field.NX;
		const int32 Y = Cell / Field.NX;
		const float AcrossX = (X % Step + 0.5f) / Step;
		const float AcrossY = (Y % Step + 0.5f) / Step;
		const int32 First = (Y / Step - Nodes.Min.Y) * Nodes.Width() + X / Step - Nodes.Min.X;
		const int32 Around[4] = {First, First + 1, First + Nodes.Width(), First + Nodes.Width() + 1};
		float Weights[4] = {(1.0f - AcrossX) * (1.0f - AcrossY), AcrossX * (1.0f - AcrossY), (1.0f - AcrossX) * AcrossY, AcrossX * AcrossY};
		// A complete close quad is two triangles along 00-11. Bilinear interpolation can
		// miss a hip running across that diagonal. Keep the estimate for clipped quads.
		if (bFineRoof && Coverage[Around[0]] >= Iso && Coverage[Around[1]] >= Iso &&
			Coverage[Around[2]] >= Iso && Coverage[Around[3]] >= Iso)
		{
			Weights[0] = 1.0f - FMath::Max(AcrossX, AcrossY);
			Weights[1] = FMath::Max(AcrossX - AcrossY, 0.0f);
			Weights[2] = FMath::Max(AcrossY - AcrossX, 0.0f);
			Weights[3] = FMath::Min(AcrossX, AcrossY);
		}
		// The top sample can land in a groove. Reuse the same-surface course
		// lips measured before smoothing so a raised bundle between samples clears.
		const float Crest = bFineRoof ? Field.Lips[Cell] : Field.Top[Cell];
		const float Wanted = FMath::Max(Crest + ClearanceCm, Field.Smooth[Cell] + 0.5f * Field.Depth[Cell]);
		float Skin = 0.0f;
		float Total = 0.0f;
		float Squares = 0.0f;
		bool bSameTier[4] = {false, false, false, false};
		for (int32 K = 0; K < 4; ++K)
		{
			if (Coverage[Around[K]] < Iso) { continue; }
			const float CornerZ = GetHeight(Around[K]);
			if (FMath::Abs(CornerZ - Wanted) > MaxTierRise) { continue; }
			bSameTier[K] = true;
			Skin += Weights[K] * CornerZ;
			Total += Weights[K];
			Squares += Weights[K] * Weights[K];
		}
		if (Total < 0.5f) { continue; }
		// Cap the close lift. Dropping it outright exposes the tallest reeds.
		const float Gap = Wanted - Skin / Total;
		if (Gap <= 0.0f || (!bFineRoof && Gap > MaxLift)) { continue; }
		const float Short = FMath::Min(Gap, MaxLift);
		for (int32 K = 0; K < 4; ++K)
		{
			if (bSameTier[K])
			{
				Lifts[Around[K]] = FMath::Max(Lifts[Around[K]], Short * Weights[K] * Total / Squares);
			}
		}
	}
	for (int32 Node = 0; Node < Lifts.Num(); ++Node)
	{
		if (Lifts[Node] > 0.0f) { Raise(Node, Lifts[Node]); }
	}
}

void AcWinterSnow::PartitionQuadCorners(const bool (&bIn)[4], const bool (&bEdgeConnected)[4], int32 (&OutComponent)[4])
{
	for (int32 K = 0; K < 4; ++K) { OutComponent[K] = bIn[K] ? K : INDEX_NONE; }
	for (int32 Pass = 0; Pass < 3; ++Pass)
	{
		for (int32 K = 0; K < 4; ++K)
		{
			const int32 Next = (K + 1) % 4;
			if (bEdgeConnected[K])
			{
				const int32 Shared = FMath::Min(OutComponent[K], OutComponent[Next]);
				OutComponent[K] = Shared;
				OutComponent[Next] = Shared;
			}
		}
	}
}
