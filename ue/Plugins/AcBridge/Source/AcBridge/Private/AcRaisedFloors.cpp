#include "AcRaisedFloors.h"

#include "AcEnvCellPatch.h"
#include "Math/Vector.h"
#include "Templates/Function.h"
#include "Util/AcFrameMath.h"
#include "Util/AcTerrainMath.h"

using FFloorPolygon = TArray<FVector, TInlineAllocator<16>>;

// The part of a convex polygon where a linear function is not negative.
static FFloorPolygon KeepPositive(const FFloorPolygon& Polygon, TFunctionRef<double(const FVector&)> Value)
{
	FFloorPolygon Kept;
	for (int32 Index = 0; Index < Polygon.Num(); ++Index)
	{
		const FVector& Current = Polygon[Index];
		const FVector& Next = Polygon[(Index + 1) % Polygon.Num()];
		const double Here = Value(Current);
		const double There = Value(Next);
		if (Here >= 0)
		{
			Kept.Add(Current);
		}
		if ((Here >= 0) != (There >= 0))
		{
			Kept.Add(FMath::Lerp(Current, Next, Here / (Here - There)));
		}
	}
	return Kept;
}

// Whether a face of the room fills one of its openings onto the landscape.
static bool IsOutsideOpening(const FAcEnvCell& Room, const FAcEnvCellPatch& Patch, const FVector& Centre)
{
	constexpr uint16 Outside = 0xFFFF;
	constexpr double ToleranceM = 0.01;
	return Room.Portals.ContainsByPredicate([&Patch, &Centre](const FAcEnvCellPortal& Portal)
	{
		return Portal.OtherCell == Outside && Portal.bHasBounds &&
			FBox(Portal.Min, Portal.Max).ExpandBy(ToleranceM).IsInsideOrOn(Centre) &&
			(!Portal.bHasPlane || FMath::Abs(FVector::DotProduct(Portal.PlaneNormal, Patch.Normal)) > 0.999);
	});
}

void AcRaisedFloors::Append(uint32 LandblockWord, const FHeights& Heights, const FAcEnvCell& Room,
	TArray<FAcTerrainGroundCoverage::FPolygon>& OutFloors)
{
	constexpr double FloorNormalZ = 0.5; // as the terrain cut's export
	constexpr double CellCm = FAcTerrainGroundCoverage::CellCm;
	constexpr double MinimumAreaCm2 = 1.0;
	const int32 BlockX = static_cast<int32>((LandblockWord >> 8) & 0xFF);
	const int32 BlockY = static_cast<int32>(LandblockWord & 0xFF);
	for (const FAcEnvCellPatch& Patch : Room.Patches)
	{
		if (Patch.Outline.Num() < 3 || Room.AcRot.RotateVector(Patch.Normal).Z < FloorNormalZ)
		{
			continue;
		}
		const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
		const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
		FFloorPolygon Floor;
		FVector Centre = FVector::ZeroVector;
		FBox Bounds(ForceInit);
		for (const FVector2D& Point : Patch.Outline)
		{
			const FVector Local = Along * Point.X + Up * Point.Y + Patch.Normal * Patch.Distance;
			Centre += Local / Patch.Outline.Num();
			Floor.Add((Room.AcRot.RotateVector(Local) + Room.AcPos) * AcUtil::AcToUe);
			Bounds += Floor.Last();
		}
		if (IsOutsideOpening(Room, Patch, Centre))
		{
			continue;
		}
		const int32 MinX = FMath::Max(0, FMath::FloorToInt32(Bounds.Min.X / CellCm));
		const int32 MaxX = FMath::Min(7, FMath::FloorToInt32(Bounds.Max.X / CellCm));
		const int32 MinY = FMath::Max(0, FMath::FloorToInt32(Bounds.Min.Y / CellCm));
		const int32 MaxY = FMath::Min(7, FMath::FloorToInt32(Bounds.Max.Y / CellCm));
		for (int32 X = MinX; X <= MaxX; ++X)
		{
			for (int32 Y = MinY; Y <= MaxY; ++Y)
			{
				const auto Corner = [&Heights, X, Y](int32 DX, int32 DY)
				{
					return FVector((X + DX) * CellCm, (Y + DY) * CellCm,
						Heights[AcTerrainMath::AcVertexIndex(X + DX, Y + DY, 9)]);
				};
				const FVector Corners[4] = {Corner(0, 0), Corner(1, 0), Corner(0, 1), Corner(1, 1)};
				int32 Triangles[6] = {};
				AcTerrainMath::AcCellTriangles(AcTerrainMath::AcSplitDir(BlockX, BlockY, X, Y), 0, 1, 2, 3, Triangles);
				for (int32 Triangle = 0; Triangle < 6; Triangle += 3)
				{
					const FVector& A = Corners[Triangles[Triangle]];
					const FVector& B = Corners[Triangles[Triangle + 1]];
					const FVector& C = Corners[Triangles[Triangle + 2]];
					const FVector Normal = FVector::CrossProduct(B - A, C - A); // never level with Z: a height field
					const auto Above = [&A, &Normal](const FVector& Point)
					{
						return FVector::DotProduct(Point - A, Normal) / Normal.Z;
					};
					FFloorPolygon Low = KeepPositive(Floor, Above);
					Low = KeepPositive(Low, [&Above](const FVector& Point) { return MaximumAboveCm - Above(Point); });
					const double Side = Normal.Z > 0 ? 1.0 : -1.0;
					const FVector* Edges[4] = {&A, &B, &C, &A};
					for (int32 Edge = 0; Edge < 3; ++Edge)
					{
						const FVector2D From(*Edges[Edge]);
						const FVector2D To(*Edges[Edge + 1]);
						Low = KeepPositive(Low, [&From, &To, Side](const FVector& Point)
						{
							return Side * FVector2D::CrossProduct(To - From, FVector2D(Point) - From);
						});
					}
					FAcTerrainGroundCoverage::FPolygon Plan;
					for (const FVector& Point : Low)
					{
						Plan.Emplace(Point.X, Point.Y);
					}
					if (Plan.Num() >= 3 && FMath::Abs(FAcTerrainGroundCoverage::SignedArea(Plan)) >= MinimumAreaCm2)
					{
						OutFloors.Add(MoveTemp(Plan));
					}
				}
			}
		}
	}
}
