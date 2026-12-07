#include "AcExcavatedPassageMesh.h"

#include "AcEnvCellPatch.h"
#include "Math/Box2D.h"
#include "Misc/Optional.h"
#include "ProceduralMeshComponent.h"

namespace
{
struct FRootStrand
{
	TConstArrayView<FVector2D> Points;
	double Radius = 0.;
	double Phase = 0.;
	bool bFork = false;
};

struct FRoofFace
{
	TArray<FVector2D, TInlineAllocator<8>> Outline;
	FBox2D Bounds{ForceInit};
	FVector Origin{ForceInit};
	FVector Normal{ForceInit};
};
}

#include "AcExcavatedChamberRootStrands.inl"

static TArray<FRoofFace> BuildRoofFaces(TConstArrayView<AcExcavatedPassageMesh::FRoofTile> Tiles)
{
	TArray<FRoofFace> Faces;
	const FVector ToCentimeters(100., -100., 100.);
	for (const AcExcavatedPassageMesh::FRoofTile& Tile : Tiles)
	{
		for (const FAcEnvCellPatch& Patch : Tile.Cell->Patches)
		{
			const FVector Normal = Tile.Frame.TransformVectorNoScale(Patch.Normal * FVector(1., -1., 1.));
			if (Normal.Z >= -.25 || Patch.Outline.Num() < 3)
			{
				continue;
			}
			const FVector Along = AcEnvCellPatch::Along(Patch.Normal);
			const FVector Up = FVector::CrossProduct(Patch.Normal, Along);
			FRoofFace& Face = Faces.AddDefaulted_GetRef();
			Face.Origin = Tile.Frame.TransformPosition(Patch.Normal * Patch.Distance * ToCentimeters);
			Face.Normal = Normal;
			for (const FVector2D& UV : Patch.Outline)
			{
				const FVector Point = Tile.Frame.TransformPosition(
					(Patch.Normal * Patch.Distance + Along * UV.X + Up * UV.Y) * ToCentimeters);
				Face.Outline.Add(FVector2D(Point));
				Face.Bounds += FVector2D(Point);
			}
		}
	}
	return Faces;
}

static bool FitsRoofFace(const FRoofFace& Face, const FVector2D& Point)
{
	if (!Face.Bounds.ExpandBy(.02).IsInsideOrOn(Point))
	{
		return false;
	}
	bool bClockwise = false;
	bool bCounterclockwise = false;
	for (int32 Index = 0; Index < Face.Outline.Num(); ++Index)
	{
		const FVector2D A = Face.Outline[Index];
		const FVector2D B = Face.Outline[(Index + 1) % Face.Outline.Num()];
		const double Cross = FVector2D::CrossProduct(B - A, Point - A);
		bClockwise |= Cross < -.02;
		bCounterclockwise |= Cross > .02;
	}
	return !bClockwise || !bCounterclockwise;
}

static TOptional<double> RoofAt(TConstArrayView<FRoofFace> Faces, const FVector2D& Point)
{
	TOptional<double> Height;
	for (const FRoofFace& Face : Faces)
	{
		if (FitsRoofFace(Face, Point))
		{
			const double Native = Face.Origin.Z -
				FVector2D::DotProduct(FVector2D(Face.Normal), Point - FVector2D(Face.Origin)) / Face.Normal.Z;
			const double Shaped = AcExcavatedPassageMesh::ChamberRoofHeight(FVector(Point, Native));
			Height = Height ? FMath::Min(*Height, Shaped) : Shaped;
		}
	}
	return Height;
}

static FVector2D SampleRoot(TConstArrayView<FVector2D> Points, double Fraction)
{
	const double Sample = FMath::Clamp(Fraction, 0., 1.) * (Points.Num() - 1);
	const int32 Index = FMath::Min(static_cast<int32>(Sample), Points.Num() - 2);
	const FVector2D A = Points[FMath::Max(0, Index - 1)];
	const FVector2D B = Points[Index];
	const FVector2D C = Points[Index + 1];
	const FVector2D D = Points[FMath::Min(Index + 2, Points.Num() - 1)];
	const double U = Sample - Index;
	return .5 * (2. * B + U * (C - A + U * (2. * A - 5. * B + 4. * C - D +
		U * (3. * B - A - 3. * C + D))));
}

static double RootBurial(const FRootStrand& Strand, double Fraction, double Length, double Radius)
{
	const double Tip = (Strand.bFork ? 0. : 1. - FMath::SmoothStep(0., .10, Fraction)) +
		FMath::SmoothStep(.88, 1., Fraction);
	const auto Hollow = [Fraction](double Center, double Width)
	{
		return FMath::Exp(-FMath::Square((Fraction - Center) / Width));
	};
	double Cover = Strand.bFork ? .45 * Hollow(.74, .12) :
		.78 * Hollow(.09, .082) + 1.04 * Hollow(Strand.Phase < 3. ? .54 : .66, .046);
	if (Strand.bFork && Length > 500.)
	{
		Cover += 1.3 * Hollow(.40, .041) + .95 * Hollow(.80, .056);
	}
	return (.26 + .15 * FMath::Sin(8. * Fraction + Strand.Phase) - Cover - 2.7 * Tip) * Radius - 4. * Tip;
}

static bool AddRootVertices(TArray<FProcMeshVertex>& Vertices, const FRootStrand& Strand,
	TConstArrayView<FRoofFace> Roof, double Length, int32 Steps, int32 Sides)
{
	double Distance = 0.;
	FVector Previous{ForceInit};
	for (int32 Row = 0; Row <= Steps; ++Row)
	{
		const double Fraction = static_cast<double>(Row) / Steps;
		const FVector2D Here = SampleRoot(Strand.Points, Fraction);
		const FVector2D Direction = (SampleRoot(Strand.Points, Fraction + .002) -
			SampleRoot(Strand.Points, Fraction - .002)).GetSafeNormal();
		const FVector2D Side(-Direction.Y, Direction.X);
		const double Radius = Strand.Radius * (.13 + .87 * FMath::Pow(1. - Fraction, .72)) *
			(1. + .075 * FMath::Sin(14. * Fraction + Strand.Phase));
		const double Burial = RootBurial(Strand, Fraction, Length, Radius);
		const TOptional<double> Height = RoofAt(Roof, Here);
		if (!Height)
		{
			return false;
		}
		const FVector Center(Here, *Height - Burial);
		if (Row > 0)
		{
			Distance += FVector::Dist(Center, Previous);
		}
		Previous = Center;
		for (int32 Column = 0; Column <= Sides; ++Column)
		{
			const double Angle = UE_TWO_PI * Column / Sides;
			const double Rib = 1. + .11 * FMath::Cos(4. * Angle + 4. * Fraction + Strand.Phase) +
				.06 * FMath::Sin(7. * Angle - 6. * Fraction);
			const FVector2D XY = Here + Side * (FMath::Cos(Angle) * Radius * Rib * 1.48);
			const TOptional<double> Seat = RoofAt(Roof, XY);
			if (!Seat)
			{
				return false;
			}
			FProcMeshVertex& Vertex = Vertices.AddDefaulted_GetRef();
			Vertex.Position = FVector(XY, *Seat - Burial + FMath::Sin(Angle) * Radius * Rib * .85);
			Vertex.UV0 = FVector2D(static_cast<double>(Column) / Sides + Strand.Phase * .16, Distance / 59.);
			Vertex.Color = FColor(158, 0, FMath::RoundToInt(255. * (.48 +
				.19 * FMath::Sin(XY.X * .022 - XY.Y * .051 + 29.))), 255);
		}
	}
	const int32 Stride = Sides + 1;
	for (int32 Row = 0; Row <= Steps; ++Row)
	{
		const int32 First = Row * Stride;
		for (int32 Column = 0; Column < Sides; ++Column)
		{
			const int32 Index = First + Column;
			const FVector Ring = Vertices[Index + 1].Position - Vertices[Index].Position;
			const FVector Along = Row < Steps ? Vertices[Index + Stride].Position - Vertices[Index].Position :
				Vertices[Index].Position - Vertices[Index - Stride].Position;
			Vertices[Index].Normal = FVector::CrossProduct(Ring, Along).GetSafeNormal();
			Vertices[Index].Tangent = FProcMeshTangent(Ring.GetSafeNormal(), false);
		}
		Vertices[First + Sides].Normal = Vertices[First].Normal;
		Vertices[First + Sides].Tangent = Vertices[First].Tangent;
	}
	return true;
}

static void AddRootStrand(FProcMeshSection& Section, const FRootStrand& Strand,
	TConstArrayView<FRoofFace> Roof, const FTransform& Frame, int32 Level)
{
	double Length = 0.;
	for (int32 Index = 1; Index < Strand.Points.Num(); ++Index)
	{
		Length += FVector2D::Distance(Strand.Points[Index - 1], Strand.Points[Index]);
	}
	const int32 Steps = FMath::Max(9, FMath::CeilToInt(Length / (5. * (1 << Level))));
	const int32 Sides = (Strand.Radius > 5. ? 14 : 10) - 2 * Level;
	const int32 Stride = Sides + 1;
	TArray<FProcMeshVertex> Vertices;
	if (!AddRootVertices(Vertices, Strand, Roof, Length, Steps, Sides))
	{
		return;
	}

	// Hand off whole triangles at the cap boundary. Every cap evaluates the
	// same root and host surface, so both halves use identical seam vertices.
	const FVector2D Center(Frame.GetTranslation());
	TArray<int32> Indices;
	Indices.Init(INDEX_NONE, Vertices.Num());
	const auto AddTriangle = [&](int32 A, int32 B, int32 C)
	{
		const FVector2D Offset = FVector2D((Vertices[A].Position + Vertices[B].Position + Vertices[C].Position) / 3.) - Center;
		if (Offset.X < -500. || Offset.X >= 500. || Offset.Y < -500. || Offset.Y >= 500.)
		{
			return;
		}
		const FVector Surface = FVector::CrossProduct(Vertices[C].Position - Vertices[A].Position,
			Vertices[B].Position - Vertices[A].Position);
		if (FVector::DotProduct(Surface, Vertices[A].Normal + Vertices[B].Normal + Vertices[C].Normal) < 0.)
		{
			Swap(B, C);
		}
		for (const int32 Index : {A, B, C})
		{
			if (Indices[Index] == INDEX_NONE)
			{
				FProcMeshVertex Local = Vertices[Index];
				Local.Position = Frame.InverseTransformPosition(Local.Position);
				Local.Normal = Frame.InverseTransformVectorNoScale(Local.Normal);
				Local.Tangent.TangentX = Frame.InverseTransformVectorNoScale(Local.Tangent.TangentX);
				Section.SectionLocalBox += Local.Position;
				Indices[Index] = Section.ProcVertexBuffer.Add(Local);
			}
			Section.ProcIndexBuffer.Add(static_cast<uint32>(Indices[Index]));
		}
	};
	for (int32 Row = 0; Row < Steps; ++Row)
	{
		for (int32 Column = 0; Column < Sides; ++Column)
		{
			const int32 A = Row * Stride + Column;
			const int32 B = A + 1, C = A + Stride;
			AddTriangle(A, B, C + 1);
			AddTriangle(A, C + 1, C);
		}
	}
}

TArray<FProcMeshSection> AcExcavatedPassageMesh::BuildChamberRoots(TConstArrayView<FRoofTile> Tiles, const FTransform& Frame)
{
	TArray<FProcMeshSection> Levels;
	Levels.SetNum(3);
	const TArray<FRoofFace> Roof = BuildRoofFaces(Tiles);
	for (const FRootStrand& Strand : ChamberRootStrands)
	{
		FBox2D Bounds(ForceInit);
		for (const FVector2D& Point : Strand.Points)
		{
			Bounds += Point;
		}
		const FVector2D Center(Frame.GetTranslation());
		if (!Bounds.ExpandBy(560.).IsInsideOrOn(Center))
		{
			continue;
		}
		const FVector2D First = Bounds.Min - FVector2D(22., 22.);
		const FVector2D Last = Bounds.Max + FVector2D(22., 22.);
		// A strand that crosses a cap boundary retains its edge samples at
		// every distance. Each isolated fork can reduce independently.
		const bool bCrossesCap = FMath::FloorToInt((First.X + 500.) / 1000.) != FMath::FloorToInt((Last.X + 500.) / 1000.) ||
			FMath::FloorToInt((First.Y + 500.) / 1000.) != FMath::FloorToInt((Last.Y + 500.) / 1000.);
		for (int32 Level = 0; Level < Levels.Num(); ++Level)
		{
			AddRootStrand(Levels[Level], Strand, Roof, Frame, bCrossesCap ? 0 : Level);
		}
	}
	return Levels;
}
