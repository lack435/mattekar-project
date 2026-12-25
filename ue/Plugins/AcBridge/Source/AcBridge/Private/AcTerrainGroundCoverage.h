#pragma once

#include "Algo/Reverse.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Box2D.h"
#include "Math/Vector2D.h"
#include "Templates/SharedPointer.h"
#include "Templates/Function.h"

// Point coverage of the same clipped terrain triangles the renderer uses, in AC-local cm.
// Bin by the 8x8 land cells so dense grass checks only nearby triangles, once at block build.
class FAcTerrainGroundCoverage final
{
public:
	using FPolygon = TArray<FVector2D, TInlineAllocator<16>>;

	static constexpr double CellCm = 2400.0;
	static constexpr double BlockCm = CellCm * 8;

	/** InFloors: convex outlines that are not ground although the terrain under them is drawn, such as a
	 *  building floor standing just above it (AcRaisedFloors). They may overlap. */
	explicit FAcTerrainGroundCoverage(const TArray<FVector2D>& InTriangles, TConstArrayView<FPolygon> InFloors = {})
		: Triangles(InTriangles)
		, Floors(InFloors)
	{
		for (int32 Index = 0; Index < Floors.Num(); ++Index)
		{
			FPolygon& Floor = Floors[Index];
			if (SignedArea(Floor) < 0)
			{
				Algo::Reverse(Floor);
			}
			const FBox2D Bounds(Floor.GetData(), Floor.Num());
			for (int32 X = Cell(Bounds.Min.X); X <= Cell(Bounds.Max.X); ++X)
			{
				for (int32 Y = Cell(Bounds.Min.Y); Y <= Cell(Bounds.Max.Y); ++Y)
				{
					FloorBins[X * 8 + Y].Add(Index);
				}
			}
		}
		for (int32 Index = 0; Index + 2 < Triangles.Num(); Index += 3)
		{
			const FVector2D& A = Triangles[Index];
			const FVector2D& B = Triangles[Index + 1];
			const FVector2D& C = Triangles[Index + 2];
			const int32 MinX = Cell(FMath::Min3(A.X, B.X, C.X));
			const int32 MaxX = Cell(FMath::Max3(A.X, B.X, C.X));
			const int32 MinY = Cell(FMath::Min3(A.Y, B.Y, C.Y));
			const int32 MaxY = Cell(FMath::Max3(A.Y, B.Y, C.Y));
			for (int32 X = MinX; X <= MaxX; ++X)
			{
				for (int32 Y = MinY; Y <= MaxY; ++Y)
				{
					Bins[X * 8 + Y].Add(Index);
				}
			}
		}
		for (int32 X = 0; X < 8; ++X)
		{
			for (int32 Y = 0; Y < 8; ++Y)
			{
				const double Left = X * CellCm, Bottom = Y * CellCm;
				WholeBins[X * 8 + Y] = Covers({FVector2D(Left, Bottom), FVector2D(Left + CellCm, Bottom),
					FVector2D(Left + CellCm, Bottom + CellCm), FVector2D(Left, Bottom + CellCm)});
			}
		}
	}

	/** An uncut block's triangles: two for each land cell. */
	static TArray<FVector2D> WholeBlock()
	{
		TArray<FVector2D> Triangles;
		Triangles.Reserve(8 * 8 * 6);
		for (int32 X = 0; X < 8; ++X)
		{
			for (int32 Y = 0; Y < 8; ++Y)
			{
				const double Left = X * CellCm, Bottom = Y * CellCm;
				const FVector2D LowerRight(Left + CellCm, Bottom), UpperLeft(Left, Bottom + CellCm);
				Triangles.Append({FVector2D(Left, Bottom), LowerRight, UpperLeft,
					LowerRight, FVector2D(Left + CellCm, Bottom + CellCm), UpperLeft});
			}
		}
		return Triangles;
	}

	bool Contains(double Xcm, double Ycm) const
	{
		if (Xcm < 0 || Ycm < 0 || Xcm > BlockCm || Ycm > BlockCm)
		{
			return false;
		}
		const FVector2D Point(Xcm, Ycm);
		for (const int32 Index : FloorBins[Cell(Xcm) * 8 + Cell(Ycm)])
		{
			if (IsInside(Floors[Index], Point))
			{
				return false;
			}
		}
		for (const int32 Index : Bins[Cell(Xcm) * 8 + Cell(Ycm)])
		{
			const FVector2D& A = Triangles[Index];
			const FVector2D& B = Triangles[Index + 1];
			const FVector2D& C = Triangles[Index + 2];
			const double Area = FVector2D::CrossProduct(B - A, C - A);
			if (FMath::Abs(Area) < 1.e-6)
			{
				continue;
			}
			const double U = FVector2D::CrossProduct(B - Point, C - Point) / Area;
			const double V = FVector2D::CrossProduct(C - Point, A - Point) / Area;
			if (U >= -1.e-8 && V >= -1.e-8 && U + V <= 1.0 + 1.e-8)
			{
				return true;
			}
		}
		return false;
	}

	// The retained ACTX triangles, also used by Original View's full-detail landscape.
	void VisitTriangles(TFunctionRef<void(const FVector2D&, const FVector2D&, const FVector2D&)> Visit) const
	{
		for (int32 Index = 0; Index + 2 < Triangles.Num(); Index += 3)
		{
			Visit(Triangles[Index], Triangles[Index + 1], Triangles[Index + 2]);
		}
	}

	// True when the ground covers this block's part of a plant's footprint disc (#3082): a root on the
	// block is ground and no floor cut reaches under the radius, so a clump rooted beside a wall
	// cannot lean through it. The centre may lie off the block, and the part past its edge is not
	// this block's to judge (FAcTerrainGroundNeighborhood tests it against the neighbour's cut). The
	// disc is tested as its circumscribed octagon, so no part of it goes untested.
	bool CoversDiscOnBlock(double Xcm, double Ycm, double RadiusCm) const
	{
		const double Reach = FMath::Max(RadiusCm, 0.0);
		if (Xcm + Reach < 0 || Ycm + Reach < 0 || Xcm - Reach > BlockCm || Ycm - Reach > BlockCm)
		{
			return true;
		}
		const bool bRootOnBlock = Xcm >= 0 && Ycm >= 0 && Xcm <= BlockCm && Ycm <= BlockCm;
		if (bRootOnBlock && !Contains(Xcm, Ycm))
		{
			return false;
		}
		if (RadiusCm <= 0)
		{
			return true;
		}
		const int32 MinX = Cell(Xcm - RadiusCm), MaxX = Cell(Xcm + RadiusCm);
		const int32 MinY = Cell(Ycm - RadiusCm), MaxY = Cell(Ycm + RadiusCm);
		bool bWhole = true;
		for (int32 X = MinX; X <= MaxX && bWhole; ++X)
		{
			for (int32 Y = MinY; Y <= MaxY && bWhole; ++Y)
			{
				bWhole = WholeBins[X * 8 + Y];
			}
		}
		if (bWhole)
		{
			return true;
		}
		const double VertexCm = RadiusCm / FMath::Cos(UE_DOUBLE_PI / 8.0);
		FPolygon Octagon;
		for (int32 Index = 0; Index < 8; ++Index)
		{
			const double Angle = (Index + 0.5) * UE_DOUBLE_PI / 4.0;
			Octagon.Emplace(Xcm + VertexCm * FMath::Cos(Angle), Ycm + VertexCm * FMath::Sin(Angle));
		}
		const FPolygon Block = {FVector2D(0, 0), FVector2D(BlockCm, 0), FVector2D(BlockCm, BlockCm),
			FVector2D(0, BlockCm)};
		FPolygon OnBlock;
		Clip(Octagon, Block, OnBlock);
		return Covers(OnBlock);
	}

	// True when the ground covers the whole of a convex polygon (either winding), so a footprint whose
	// samples all land on ground still fails when a floor's edge cuts between them. The clipped
	// triangles do not overlap, so the covered area is the sum of each one's overlap with the polygon.
	bool Covers(const FPolygon& Polygon) const
	{
		FPolygon Clipper = Polygon;
		double PolygonArea = SignedArea(Clipper);
		if (PolygonArea < 0)
		{
			Algo::Reverse(Clipper);
			PolygonArea = -PolygonArea;
		}
		if (PolygonArea <= CoverToleranceCm2)
		{
			return true;
		}
		FBox2D Bounds(ForceInit);
		for (const FVector2D& Point : Clipper)
		{
			Bounds += Point;
		}
		const int32 MinX = Cell(Bounds.Min.X), MaxX = Cell(Bounds.Max.X);
		const int32 MinY = Cell(Bounds.Min.Y), MaxY = Cell(Bounds.Max.Y);
		double Covered = 0;
		FPolygon Piece;
		for (int32 X = MinX; X <= MaxX; ++X)
		{
			for (int32 Y = MinY; Y <= MaxY; ++Y)
			{
				for (const int32 Index : FloorBins[X * 8 + Y])
				{
					Clip(Floors[Index], Clipper, Piece);
					if (SignedArea(Piece) > CoverToleranceCm2)
					{
						return false;
					}
				}
			}
		}
		for (int32 X = MinX; X <= MaxX; ++X)
		{
			for (int32 Y = MinY; Y <= MaxY; ++Y)
			{
				for (const int32 Index : Bins[X * 8 + Y])
				{
					const FPolygon Triangle = {Triangles[Index], Triangles[Index + 1], Triangles[Index + 2]};
					const FBox2D TriangleBounds(Triangle.GetData(), Triangle.Num());
					// A triangle is binned in every cell its bounds touch; count it in the first one
					// this scan visits.
					if (!TriangleBounds.Intersect(Bounds) ||
						X != FMath::Max(MinX, Cell(TriangleBounds.Min.X)) ||
						Y != FMath::Max(MinY, Cell(TriangleBounds.Min.Y)))
					{
						continue;
					}
					Clip(Triangle, Clipper, Piece);
					Covered += FMath::Abs(SignedArea(Piece));
				}
			}
		}
		return Covered >= PolygonArea - CoverToleranceCm2;
	}

	// Sutherland-Hodgman: Subject clipped to the convex, counter-clockwise ClipPolygon.
	static void Clip(const FPolygon& Subject, const FPolygon& ClipPolygon, FPolygon& OutPolygon)
	{
		OutPolygon = Subject;
		FPolygon Input;
		for (int32 Edge = 0; Edge < ClipPolygon.Num() && OutPolygon.Num() > 0; ++Edge)
		{
			const FVector2D A = ClipPolygon[Edge];
			const FVector2D B = ClipPolygon[(Edge + 1) % ClipPolygon.Num()];
			Input = MoveTemp(OutPolygon);
			OutPolygon.Reset();
			for (int32 Index = 0; Index < Input.Num(); ++Index)
			{
				const FVector2D& P = Input[Index];
				const FVector2D& Q = Input[(Index + 1) % Input.Num()];
				const double SideP = FVector2D::CrossProduct(B - A, P - A);
				const double SideQ = FVector2D::CrossProduct(B - A, Q - A);
				if (SideP >= 0)
				{
					OutPolygon.Add(P);
				}
				if ((SideP >= 0) != (SideQ >= 0))
				{
					OutPolygon.Add(P + (Q - P) * (SideP / (SideP - SideQ)));
				}
			}
		}
	}

	// Positive for a counter-clockwise polygon.
	static double SignedArea(const FPolygon& Polygon)
	{
		double Twice = 0;
		for (int32 Index = 0, Previous = Polygon.Num() - 1; Index < Polygon.Num(); Previous = Index++)
		{
			Twice += FVector2D::CrossProduct(Polygon[Previous], Polygon[Index]);
		}
		return Twice * .5;
	}

private:
	// Area a polygon may miss and still count as covered: float seams in the cut, far below a stone.
	static constexpr double CoverToleranceCm2 = .5;

	static bool IsInside(const FPolygon& CounterClockwise, const FVector2D& Point)
	{
		for (int32 Index = 0, Previous = CounterClockwise.Num() - 1; Index < CounterClockwise.Num(); Previous = Index++)
		{
			const FVector2D& From = CounterClockwise[Previous];
			if (FVector2D::CrossProduct(CounterClockwise[Index] - From, Point - From) < 0)
			{
				return false;
			}
		}
		return true;
	}

	static int32 Cell(double Coordinate)
	{
		return FMath::Clamp(FMath::FloorToInt(Coordinate / CellCm), 0, 7);
	}

	TArray<FVector2D> Triangles;
	TArray<int32> Bins[64];
	TArray<FPolygon> Floors; // counter-clockwise
	TArray<int32> FloorBins[64];
	// Land cells the ground covers whole (no floor cut), where a footprint needs no clipping.
	bool WholeBins[64] = {};
};

// The rendered ground of a block and its eight neighbours, indexed [DX+1][DY+1]; coordinates are the
// centre block's AC-local cm. A footprint that crosses a block edge is tested against each block's
// part of it, so nothing rooted near the edge reaches a floor cut in the next block (#2895, #3111).
// A null block is uncut (or absent): every point of it is ground.
struct FAcTerrainGroundNeighborhood
{
	TSharedPtr<const FAcTerrainGroundCoverage> Blocks[3][3];

	bool HasCut() const
	{
		for (int32 Index = 0; Index < 9; ++Index)
		{
			if (Blocks[Index / 3][Index % 3].IsValid())
			{
				return true;
			}
		}
		return false;
	}

	// True when the ground covers the whole of a convex footprint (either winding).
	bool Covers(const FAcTerrainGroundCoverage::FPolygon& Footprint) const
	{
		constexpr double BlockCm = FAcTerrainGroundCoverage::BlockCm;
		const FAcTerrainGroundCoverage::FPolygon Square = {
			FVector2D(0, 0), FVector2D(BlockCm, 0), FVector2D(BlockCm, BlockCm), FVector2D(0, BlockCm)};
		FAcTerrainGroundCoverage::FPolygon Local, Inside;
		for (int32 DX = -1; DX <= 1; ++DX)
		{
			for (int32 DY = -1; DY <= 1; ++DY)
			{
				const TSharedPtr<const FAcTerrainGroundCoverage>& Block = Blocks[DX + 1][DY + 1];
				if (!Block.IsValid())
				{
					continue;
				}
				Local.Reset();
				for (const FVector2D& Point : Footprint)
				{
					Local.Emplace(Point.X - DX * BlockCm, Point.Y - DY * BlockCm);
				}
				FAcTerrainGroundCoverage::Clip(Local, Square, Inside);
				if (Inside.Num() >= 3 && !Block->Covers(Inside))
				{
					return false;
				}
			}
		}
		return true;
	}

	// True when a plant's footprint disc stands wholly on ground, whichever blocks it spans: its
	// root is ground and no floor cut, here or in a neighbour, reaches under the radius.
	bool CoversDisc(double Xcm, double Ycm, double RadiusCm) const
	{
		constexpr double BlockCm = FAcTerrainGroundCoverage::BlockCm;
		for (int32 DX = -1; DX <= 1; ++DX)
		{
			for (int32 DY = -1; DY <= 1; ++DY)
			{
				const TSharedPtr<const FAcTerrainGroundCoverage>& Block = Blocks[DX + 1][DY + 1];
				if (Block.IsValid() && !Block->CoversDiscOnBlock(Xcm - DX * BlockCm, Ycm - DY * BlockCm, RadiusCm))
				{
					return false;
				}
			}
		}
		return true;
	}
};
