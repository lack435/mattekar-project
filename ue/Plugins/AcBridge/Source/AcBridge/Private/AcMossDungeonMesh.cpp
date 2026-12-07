#include "AcMossDungeon.h"

#include "AcDungeonPatchMesh.h"
#include "AcEnvCellPatch.h"
#include "AcWorldStreamerTypes.h"
#include "ProceduralMeshComponent.h"
#include "Math/Box.h"
#include "Math/RandomStream.h"
#include "Math/RotationMatrix.h"

// The GroundFern module: its tiles become placed ferns (FernPlacements), not merged geometry.
static constexpr int32 FernModule = 5;
// The donor fern's root in its 200 cm tile, module (UE) space.
static const FVector FernRoot(100, -100, 0);
// The biome fern clump is 1.8 m across; this keeps the donor fern's 1.2 m spread.
static constexpr double FernScale = .68;

/** One ground or canopy tile's deterministic turn, scale and jitter. The same tile gets the same
 *  transform on both sides of a patch seam. */
static FTransform TileVariation(const FAcEnvCell& Cell, int32 Column, int32 Row, int32 SeedModule, double Size)
{
	const uint32 Seed = Cell.ShapeKey ^ (static_cast<uint32>(Column) * 73856093u) ^
		(static_cast<uint32>(Row) * 19349663u) ^ (static_cast<uint32>(SeedModule) * 83492791u);
	FRandomStream Random(static_cast<int32>(Seed));
	const FQuat Rotation(FVector::UpVector, Random.FRandRange(-PI, PI));
	const FVector Scale(Random.FRandRange(.8, 1.2), Random.FRandRange(.8, 1.2), Random.FRandRange(.85, 1.4));
	const FVector Pivot(Size * .5, -Size * .5, 0);
	const FVector Jitter(Random.FRandRange(-Size * .2, Size * .2), Random.FRandRange(-Size * .2, Size * .2), 0);
	return FTransform(Rotation, Pivot - Rotation.RotateVector(Pivot * Scale) + Jitter, Scale);
}

/** The confirmed earth-owned openings in Patch's plane, as boxes in the cell's AC frame (cm). */
static TArray<FBox> EarthOpenings(const FAcEnvCell& Cell, const FAcEnvCellPatch& Patch, uint16 Boundaries)
{
	TArray<FBox> Openings;
	const bool bFloor = Patch.Normal.Z > .999;
	// Opening order, not list order: ReserveEarthOpening's nearest-opening tie must resolve
	// alike for every placement sharing this generated mesh.
	for (int32 Index = 0; Index < 14; ++Index)
	{
		if (!(Boundaries & (1u << Index))) { continue; }
		const FAcEnvCellPortal* Portal = Cell.Portals.FindByPredicate([Index](const FAcEnvCellPortal& Candidate)
		{
			return Candidate.bEarthOpening && Candidate.bHasBounds && Candidate.EarthOpeningIndex == Index;
		});
		if (!Portal) { continue; }
		const FVector Extent = Portal->Max - Portal->Min;
		const bool bSamePlane = FVector::DotProduct(Patch.Normal.GetAbs(), Extent) < .02 &&
			FMath::Abs(FVector::DotProduct(Patch.Normal, Portal->Min) - Patch.Distance) < .02;
		if (bFloor ? FMath::Abs(Portal->Min.Z - Patch.Distance / Patch.Normal.Z) < .02 : bSamePlane)
		{
			Openings.Emplace(Portal->Min * 100.0, Portal->Max * 100.0);
		}
	}
	return Openings;
}

static void ReserveEarthOpening(const FAcEnvCell& Cell, const FAcEnvCellPatch& Patch,
	int32 FirstVertex, bool bMotion, uint16 Boundaries, FProcMeshSection& Section)
{
	const bool bFloor = Patch.Normal.Z > .999;
	if (!bFloor && FMath::Abs(Patch.Normal.Z) >= .01) { return; }
	const TArray<FBox> Openings = EarthOpenings(Cell, Patch, Boundaries);
	if (Openings.IsEmpty()) { return; }
	const FVector Flip(1,-1,1);
	const FVector Normal = Patch.Normal * Flip;
	const FVector Origin = Normal * Patch.Distance * 100.0;
	for (int32 Index = FirstVertex; Index < Section.ProcVertexBuffer.Num(); ++Index)
	{
		FProcMeshVertex& Vertex = Section.ProcVertexBuffer[Index];
		const double Depth = FVector::DotProduct(Vertex.Position - Origin, Normal);
		const FVector Point = (Vertex.Position - Normal * Depth) * Flip;
		double Distance = TNumericLimits<double>::Max();
		FVector Outward = FVector::ZeroVector;
		for (const FBox& Opening : Openings)
		{
			const FVector Delta = Point - Opening.GetClosestPointTo(Point);
			const double Candidate = Delta.Size();
			if (Candidate < Distance) { Distance = Candidate; Outward = Delta; }
		}
		if (Distance >= 160) { continue; }
		// The earth owner keeps its native-frame lip/apron. Reserve its first
		// 80 cm, then ease the room's relief back in over the next 80 cm.
		const double Fraction = FMath::Clamp((Distance - 80) / 80, 0.0, 1.0);
		const double Blend = Fraction * Fraction * (3 - 2 * Fraction);
		const double Scale = .005 + .995 * Blend;
		const FVector Direction = Outward.GetSafeNormal() * Flip;
		const FVector Gradient = (Direction - Normal * FVector::DotProduct(Direction, Normal)) *
			(6 * Fraction * (1 - Fraction) / 80);
		const double RampDepth = .995 * Depth - .2;
		// A small positive thickness keeps the compressed solid donors non-degenerate
		// and above the retained native plane, behind the transition's exposed face.
		Vertex.Position += Normal * ((Scale - 1) * Depth + .2 * (1 - Blend));
		const double Facing = FVector::DotProduct(Vertex.Normal, Normal);
		const FVector SurfaceNormal = ((Vertex.Normal - Normal * Facing) * Scale + Normal * Facing -
			Gradient * (RampDepth * Facing)).GetSafeNormal(UE_SMALL_NUMBER, Normal);
		const FVector Tangent = Vertex.Tangent.TangentX + Normal *
			((Scale - 1) * FVector::DotProduct(Vertex.Tangent.TangentX, Normal) +
				RampDepth * FVector::DotProduct(Gradient, Vertex.Tangent.TangentX));
		Vertex.Normal = SurfaceNormal;
		Vertex.Tangent.TangentX = (Tangent - SurfaceNormal * FVector::DotProduct(Tangent, SurfaceNormal)).GetSafeNormal();
		if (bMotion) { Vertex.UV0.X *= Scale; }
	}
}

static double MossRouteDistance(const FAcEnvCell& Cell, const FVector& Position)
{
	double Distance = 100000;
	// Preserve a worn route from the cell centre to each floor-level native opening.
	for (const FAcEnvCellPortal& Portal : Cell.Portals)
	{
		if (!Portal.bHasBounds || Portal.Min.Z > .3 || Portal.Max.Z < .3) { continue; }
		const FVector End = (Portal.Min + Portal.Max) * 50.0;
		const FVector2D Point(Position.X, Position.Y), Target(End.X, End.Y);
		const double Alpha = FMath::Clamp(FVector2D::DotProduct(Point, Target) / FMath::Max(1.0, Target.SizeSquared()), 0.0, 1.0);
		Distance = FMath::Min(Distance, (Point - Target * Alpha).Size());
	}
	return Distance;
}

static void AppendMossFloor(const FAcEnvCell& Cell, const FAcEnvCellPatch& Patch, int32 Lod, FProcMeshSection& Out)
{
	// An original shallow quad field joins the clumps, with portal-derived wear.
	// It is fitted only on the player's machine; native floor collision is retained.
	const double Step = Lod == 0 ? 50 : Lod == 1 ? 75 : Lod == 2 ? 100 : 150;
	FProcMeshSection Tile;
	for (const FVector& Point : {FVector(0,0,.3), FVector(0,-Step,.3), FVector(Step,-Step,.3), FVector(Step,0,.3)})
	{
		FProcMeshVertex& Vertex = Tile.ProcVertexBuffer.AddDefaulted_GetRef();
		Vertex.Position = Point; Vertex.Normal = FVector::UpVector;
		Vertex.Tangent = FProcMeshTangent(1,0,0); Vertex.Color = FColor::White;
		Vertex.UV0 = FVector2D::ZeroVector; Vertex.UV1 = FVector2D::ZeroVector;
		Vertex.UV2 = FVector2D::ZeroVector; Vertex.UV3 = FVector2D::ZeroVector;
	}
	Tile.ProcIndexBuffer = {0,2,1,0,3,2};
	const TArray<FProcMeshSection> Tiles = {Tile};
	FVector2D Minimum(TNumericLimits<double>::Max()), Maximum(TNumericLimits<double>::Lowest());
	for (const FVector2D& Point : Patch.Outline)
	{
		Minimum.X = FMath::Min(Minimum.X, Point.X*100); Minimum.Y = FMath::Min(Minimum.Y, Point.Y*100);
		Maximum.X = FMath::Max(Maximum.X, Point.X*100); Maximum.Y = FMath::Max(Maximum.Y, Point.Y*100);
	}
	const int32 FirstX = FMath::FloorToInt(Minimum.X/Step), LastX = FMath::CeilToInt(Maximum.X/Step);
	const int32 FirstY = FMath::FloorToInt(Minimum.Y/Step), LastY = FMath::CeilToInt(Maximum.Y/Step);
	if (static_cast<int64>(LastX-FirstX)*(LastY-FirstY)>16384) { return; }
	const int32 Begin = Out.ProcVertexBuffer.Num();
	for (int32 Row = FirstY; Row < LastY; ++Row)
	{
		for (int32 Column = FirstX; Column < LastX; ++Column)
		{
			AcDungeonPatchMesh::Clip(Tiles, Patch, FVector2D(Column*Step, Row*Step), Out);
		}
	}
	for (int32 Index = Begin; Index < Out.ProcVertexBuffer.Num(); ++Index)
	{
		FProcMeshVertex& Vertex = Out.ProcVertexBuffer[Index];
		const double Distance = MossRouteDistance(Cell, Vertex.Position * FVector(1,-1,1));
		const double Blend = FMath::Clamp((Distance-30)/55, 0.0, 1.0);
		Vertex.Color.A = static_cast<uint8>(FMath::RoundToInt((1-Blend*Blend*(3-2*Blend))*255));
	}
}

bool AcMossDungeon::Build(const FAcEnvCell& Cell, uint32 Mask, const FModuleLods& Modules, int32 Lod,
	TArray<FProcMeshSection>& OutSections, uint16 Boundaries)
{
	OutSections.Reset(); OutSections.SetNum(4);
	if (Modules.Num() != 8 || Modules.ContainsByPredicate([Lod](const auto& Module) { return !Module.IsValidIndex(Lod); })) { return false; }
	const double HeightPhase = static_cast<double>((CacheKey(Cell) >> 8) & 0x3FF);
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (Patch.Slot >= 8 || !(Mask & (1u << Patch.Slot))) { continue; }
		const bool bWall = FMath::Abs(Patch.Normal.Z) < .01;
		const bool bFloor = Patch.Normal.Z > .999;
		const int32 FirstVertices[] = {OutSections[0].ProcVertexBuffer.Num(), OutSections[1].ProcVertexBuffer.Num(),
			OutSections[2].ProcVertexBuffer.Num(), OutSections[3].ProcVertexBuffer.Num()};
		if (bFloor) { AppendMossFloor(Cell, Patch, Lod, OutSections[0]); }
		const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
		const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
		const FVector Origin = Patch.Normal * Patch.Distance * 100.0;
		for (int32 Module = bWall ? 0 : bFloor ? 3 : 6; Module < (bWall ? 3 : bFloor ? 6 : 8); ++Module)
		{
			const double Size = bWall ? 1000 : bFloor ? (Module == 3 ? 100 : 200) : 500;
			const double BaseX = bWall ? -500 : 0;
			const double BaseY = bWall ? -HeightPhase : 0;
			FVector2D Minimum(TNumericLimits<double>::Max()), Maximum(TNumericLimits<double>::Lowest());
			for (const FVector2D& Point : Patch.Outline)
			{
				Minimum.X = FMath::Min(Minimum.X, Point.X * 100.0); Minimum.Y = FMath::Min(Minimum.Y, Point.Y * 100.0);
				Maximum.X = FMath::Max(Maximum.X, Point.X * 100.0); Maximum.Y = FMath::Max(Maximum.Y, Point.Y * 100.0);
			}
			const int32 FirstX = FMath::FloorToInt((Minimum.X - BaseX) / Size), LastX = FMath::CeilToInt((Maximum.X - BaseX) / Size);
			const int32 FirstY = FMath::FloorToInt((Minimum.Y - BaseY) / Size), LastY = FMath::CeilToInt((Maximum.Y - BaseY) / Size);
			if (static_cast<int64>(LastX - FirstX) * (LastY - FirstY) > 1024) { return false; }
			for (int32 Row = FirstY; Row < LastY; ++Row)
			{
				for (int32 Column = FirstX; Column < LastX; ++Column)
				{
					const FVector2D Offset(Column * Size + BaseX, Row * Size + BaseY);
					const FVector Center = Origin + Along * (Offset.X + Size * .5) + Up * (Offset.Y + Size * .5);
					if (bFloor && Module == 3 && MossRouteDistance(Cell, Center) < 75) { continue; }
					if (Module == 4 && (Column * 7 + Row * 13) % 4) { continue; }
					// The fern tiles are placed meshes (FernPlacements), not merged growth.
					if (Module == FernModule) { continue; }
					const int32 Material = Module == 0 || Module == 4 ? 1 : Module == 2 || Module == 7 ? 3 : 2;
					const FTransform Variation = bWall ? FTransform::Identity :
						TileVariation(Cell, Column, Row, bFloor ? Module : 6, Size);
					AcDungeonPatchMesh::Clip(Modules[Module][Lod], Patch, Offset, OutSections[Material], true, Variation);
					// Bound unsupported enormous cells; failure retains their complete native skin.
					if (OutSections[Material].ProcVertexBuffer.Num() > 900000) { return false; }
				}
			}
		}
		for (int32 Section = 0; Section < OutSections.Num(); ++Section)
		{
			ReserveEarthOpening(Cell, Patch, FirstVertices[Section], Section == 3, Boundaries, OutSections[Section]);
		}
	}
	return OutSections.ContainsByPredicate([](const FProcMeshSection& Section) { return !Section.ProcIndexBuffer.IsEmpty(); });
}

TArray<FTransform> AcMossDungeon::FernPlacements(const FAcEnvCell& Cell, uint32 Mask, uint16 Boundaries)
{
	// A fern stands on its tile's floor: its root stays this far inside the floor's outline, so no
	// frond grows through a wall, and clear of an earth collar's reserved relief (ReserveEarthOpening).
	constexpr double WallClearance = 40;
	constexpr double OutsideTolerance = 20;
	constexpr double CollarClearance = 160;
	constexpr double Size = 200;
	const FVector Flip(1, -1, 1);
	TArray<FTransform> Result;
	for (const FAcEnvCellPatch& Patch : Cell.Patches)
	{
		if (Patch.Slot >= 8 || !(Mask & (1u << Patch.Slot)) || Patch.Normal.Z <= .999 || Patch.Outline.Num() < 3) { continue; }
		const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
		const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
		const FVector Origin = Patch.Normal * Patch.Distance * 100.0;
		// Module (UE) vectors to the cell's UE frame, as AcDungeonPatchMesh::Clip maps them.
		auto Direction = [&Along, &Up, &Patch, &Flip](const FVector& Vector)
		{
			return (Along * Vector.X - Up * Vector.Y + Patch.Normal * Vector.Z) * Flip;
		};
		const TArray<FBox> Openings = EarthOpenings(Cell, Patch, Boundaries);
		FVector2D Minimum(TNumericLimits<double>::Max()), Maximum(TNumericLimits<double>::Lowest());
		for (const FVector2D& Point : Patch.Outline)
		{
			Minimum = FVector2D::Min(Minimum, Point * 100.0);
			Maximum = FVector2D::Max(Maximum, Point * 100.0);
		}
		const int32 FirstX = FMath::FloorToInt(Minimum.X / Size), LastX = FMath::CeilToInt(Maximum.X / Size);
		const int32 FirstY = FMath::FloorToInt(Minimum.Y / Size), LastY = FMath::CeilToInt(Maximum.Y / Size);
		if (static_cast<int64>(LastX - FirstX) * (LastY - FirstY) > 1024) { continue; }
		for (int32 Row = FirstY; Row < LastY; ++Row)
		{
			for (int32 Column = FirstX; Column < LastX; ++Column)
			{
				const FVector2D Offset(Column * Size, Row * Size);
				const FVector Center = Origin + Along * (Offset.X + Size * .5) + Up * (Offset.Y + Size * .5);
				// The GroundFern module leaves the middle of a room open, as Build always has.
				if (FMath::Abs(Center.X) < 330 && FMath::Abs(Center.Y) < 330) { continue; }
				const FTransform Variation = TileVariation(Cell, Column, Row, FernModule, Size);
				const FVector Root = Variation.TransformPosition(FernRoot);
				FVector2D Plane(Root.X + Offset.X, -Root.Y + Offset.Y);
				// The merged fern was clipped at the walls, so a tile beside one showed part of a
				// fern: draw it whole, its root pulled back inside the floor. A root well outside
				// the floor drew almost nothing and is not placed.
				// Inside the convex outline is the left of each edge, as AcDungeonPatchMesh::Clip keeps it.
				auto Inset = [&Patch, &Plane](int32 Edge, FVector2D& OutInward)
				{
					const FVector2D A = Patch.Outline[Edge] * 100.0;
					const FVector2D B = Patch.Outline[(Edge + 1) % Patch.Outline.Num()] * 100.0;
					const double Length = (B - A).Size();
					if (Length <= 0) { OutInward = FVector2D::ZeroVector; return TNumericLimits<double>::Max(); }
					OutInward = FVector2D(A.Y - B.Y, B.X - A.X) / Length;
					return FVector2D::CrossProduct(B - A, Plane - A) / Length;
				};
				FVector2D Inward;
				bool bInside = true;
				for (int32 Edge = 0; Edge < Patch.Outline.Num() && bInside; ++Edge)
				{
					bInside = Inset(Edge, Inward) >= -OutsideTolerance;
				}
				for (int32 Pass = 0; Pass < 2 && bInside; ++Pass)
				{
					for (int32 Edge = 0; Edge < Patch.Outline.Num(); ++Edge)
					{
						const double Distance = Inset(Edge, Inward);
						if (Distance < WallClearance) { Plane += Inward * (WallClearance - Distance); }
					}
				}
				// A floor too small to hold a fern clear of its walls keeps none.
				for (int32 Edge = 0; Edge < Patch.Outline.Num() && bInside; ++Edge)
				{
					bInside = Inset(Edge, Inward) >= WallClearance - 1;
				}
				const FVector AcPoint = Origin + Along * Plane.X + Up * Plane.Y;
				const bool bNearCollar = Openings.ContainsByPredicate([&AcPoint](const FBox& Opening)
				{
					return (AcPoint - Opening.GetClosestPointTo(AcPoint)).Size() < CollarClearance;
				});
				if (!bInside || bNearCollar) { continue; }
				const FVector Forward = Direction(Variation.TransformVectorNoScale(FVector::ForwardVector));
				const FVector Right = Direction(Variation.TransformVectorNoScale(FVector::RightVector));
				Result.Emplace(FRotationMatrix::MakeFromXY(Forward, Right).ToQuat(), AcPoint * Flip,
					Variation.GetScale3D() * FernScale);
			}
		}
	}
	return Result;
}
