#include "AcCanyonRelief.h"
#include "AcCanyonRandom.h"

namespace
{
	struct FPlateVertex
	{
		// Z is height above the retail triangle until final projection.
		FVector OffsetPosition = FVector::ZeroVector;
		FLinearColor Color = FLinearColor::White;
	};
	using FPlatePolygon = TArray<int32, TInlineAllocator<8>>;
}

static void SplitPlate(const TArray<FIntVector>& Faces, TArray<FPlateVertex>& Vertices, TArray<FIntVector>& OutFaces)
{
	static const FVector2D Planes[] = {{1, 0}, {0, 1}, {1, 1}, {1, -1}};
	TMap<FIntVector4, int32> Intersections;
	for (const FIntVector& Face : Faces)
	{
		TArray<FPlatePolygon, TInlineAllocator<8>> Polygons;
		Polygons.Add({Face.X, Face.Y, Face.Z});
		for (int32 Axis = 0; Axis < 4; ++Axis)
		{
			const auto Coordinate = [&](int32 Index)
			{
				const FVector& Position = Vertices[Index].OffsetPosition;
				return Planes[Axis].X * Position.X + Planes[Axis].Y * Position.Y;
			};
			const double A = Coordinate(Face.X);
			const double B = Coordinate(Face.Y);
			const double C = Coordinate(Face.Z);
			const int32 Line = FMath::FloorToInt(FMath::Min3(A, B, C) / 24.0) + 1;
			const double Boundary = Line * 24.0;
			if (Boundary >= FMath::Max3(A, B, C) - 1.e-5)
			{
				continue;
			}
			const int32 Size = Polygons.Num();
			for (int32 Piece = 0; Piece < Size; ++Piece)
			{
				const FPlatePolygon Original = Polygons[Piece];
				FPlatePolygon Left;
				FPlatePolygon Right;
				int32 Previous = Original.Last();
				double From = Coordinate(Previous) - Boundary;
				for (const int32 Current : Original)
				{
					const double To = Coordinate(Current) - Boundary;
					if ((From < -1.e-5 && To > 1.e-5) || (From > 1.e-5 && To < -1.e-5))
					{
						const FIntVector4 Key(FMath::Min(Previous, Current), FMath::Max(Previous, Current), Axis, Line);
						int32* Existing = Intersections.Find(Key);
						int32 Cut = INDEX_NONE;
						if (Existing)
						{
							Cut = *Existing;
						}
						else
						{
							const double T = From / (From - To);
							FPlateVertex Vertex;
							Vertex.OffsetPosition = FMath::Lerp(Vertices[Previous].OffsetPosition, Vertices[Current].OffsetPosition, T);
							Vertex.Color = FMath::Lerp(Vertices[Previous].Color, Vertices[Current].Color, float(T));
							Cut = Vertices.Add(Vertex);
							Intersections.Add(Key, Cut);
						}
						Left.Add(Cut);
						Right.Add(Cut);
					}
					if (To <= 1.e-5) { Left.Add(Current); }
					if (To >= -1.e-5) { Right.Add(Current); }
					Previous = Current;
					From = To;
				}
				if (Left.Num() >= 3 && Right.Num() >= 3 && Left != Right)
				{
					Polygons[Piece] = MoveTemp(Left);
					Polygons.Add(MoveTemp(Right));
				}
			}
		}
		for (const FPlatePolygon& Polygon : Polygons)
		{
			for (int32 Index = 2; Index < Polygon.Num(); ++Index)
			{
				OutFaces.Emplace(Polygon[0], Polygon[Index - 1], Polygon[Index]);
			}
		}
	}
}

static void BuildPlate(const FAcCanyonGround& Ground, const FAcCanyonPlate& Plate, FProcMeshSection& Section)
{
	static const FVector2D Outline[] = {{-.93,-.48},{-.43,-.94},{.22,-.86},{.77,-.67},{1.,-.16},
		{.87,.42},{.58,.65},{.43,.92},{.15,.87},{.045,.73},{-.08,.86},{-.44,.98},{-.66,.71},{-.93,.55},{-1.,.12}};
	static constexpr double RingScale[] = {1.073, 1.034, 1.0, .932, .79, .46};
	static constexpr double SpallOffset[] = {.105, .083, .031, -.068, 0, 0};
	static constexpr double Green[] = {1, .94, .70, .19, .02, 0};
	FAcCanyonRandom Random(Plate.Seed);
	const double Phase = Random.Uniform(0, UE_TWO_PI);
	TArray<FVector2D> Corners;
	for (const FVector2D& P : Outline)
	{
		const double X = P.X * Random.Uniform(.88, 1.09);
		const double Y = P.Y * Random.Uniform(.84, 1.12);
		Corners.Emplace(X, Y);
	}
	TArray<FVector2D> Perimeter;
	for (int32 Index = 0; Index < Corners.Num(); ++Index)
	{
		const FVector2D A = Corners[Index];
		const FVector2D B = Corners[(Index + 1) % Corners.Num()];
		const int32 Steps = FMath::Max(1, FMath::CeilToInt(((B - A) * FVector2D(Plate.RadiiMeters)).Size() / .105));
		for (int32 Step = 0; Step < Steps; ++Step)
		{
			const FVector2D P = FMath::Lerp(A, B, double(Step) / Steps);
			const double X = P.X + Random.Uniform(-.025, .025);
			const double Y = P.Y + Random.Uniform(-.023, .023);
			Perimeter.Emplace(X, Y);
		}
	}
	const auto Top = [&](double A, double B)
	{
		const double Buried = FMath::Max(0., 1. - FMath::Abs(A - .32 * FMath::Sin(Phase)) / .44);
		return Plate.RiseMeters * (-.28 + 1.48 * (B + .58) / 1.54 - .91 * Buried * FMath::Max(B, 0.))
			+ .026 * FMath::Sin(5.*A + 1.3*B + Phase) + .013 * FMath::Sin(9.*B - 2.*A + Phase);
	};
	const float Shade = Random.Uniform(.28, .76);
	double Sine = 0.;
	double Cosine = 0.;
	FMath::SinCos(&Sine, &Cosine, FMath::DegreesToRadians(double(Plate.YawDegrees)));
	TArray<FPlateVertex> Vertices;
	const int32 Count = Perimeter.Num();
	for (int32 Ring = 0; Ring < 6; ++Ring)
	{
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const FVector2D P = Perimeter[Index];
			const double Spall = (.46 + .54 * FMath::Sin(5.42*P.X + 2.36*P.Y + Phase)) * (.55 + .45 * FMath::Sin(Index*.47));
			const FVector2D Shape = P * FVector2D(Plate.RadiiMeters) * (RingScale[Ring] + SpallOffset[Ring]*Spall);
			const double H = Top(P.X*RingScale[Ring], P.Y*RingScale[Ring]);
			double Rise = Ring == 0 ? -.037 : Ring < 3 ? FMath::Min(H - .008, H * (Ring == 1 ? .13 : .62)) : H;
			Rise += (.013*FMath::Sin(Index*1.67 + Phase) + .009*FMath::Sin(Index*.63)) * (Ring == 2 ? 1.38 : Ring == 3 ? .51 : .12);
			Vertices.Add({FVector(Plate.PositionMeters.X + Shape.X*Cosine - Shape.Y*Sine,
				Plate.PositionMeters.Y + Shape.X*Sine + Shape.Y*Cosine, FMath::Min(Rise, .13)),
				FLinearColor(Shade, Green[Ring], FMath::Clamp(Rise/.072, 0., 1.), 1.)});
		}
	}
	const double CenterRise = Top(0., 0.);
	const int32 Center = Vertices.Add({FVector(Plate.PositionMeters.X, Plate.PositionMeters.Y, FMath::Min(CenterRise, .13)),
		FLinearColor(Shade, 0., FMath::Clamp(CenterRise/.072, 0., 1.), 1.)});
	TArray<FIntVector> Faces;
	for (int32 Ring = 0; Ring < 6; ++Ring)
	{
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const int32 A = Ring*Count + Index;
			const int32 B = Ring*Count + (Index + 1) % Count;
			if (Ring == 5)
			{
				Faces.Emplace(B, A, Center);
			}
			else
			{
				Faces.Emplace(A, B + Count, B);
				Faces.Emplace(A, A + Count, B + Count);
			}
		}
	}
	TArray<FIntVector> Fitted;
	SplitPlate(Faces, Vertices, Fitted);
	const int32 Base = Section.ProcVertexBuffer.Num();
	for (const FPlateVertex& V : Vertices)
	{
		FVector Position = V.OffsetPosition;
		Position.Z += Ground.HeightMeters(Position.X, Position.Y);
		AcCanyonRelief::Vertex(Section, Position, V.Color);
	}
	for (const FIntVector& Face : Fitted)
	{
		AcCanyonRelief::Triangle(Section, Base + Face.X, Base + Face.Y, Base + Face.Z);
	}
}

void AcCanyonRelief::BuildPlates(const FAcCanyonGround& Ground, const TArray<FAcCanyonPlate>& Plates, FProcMeshSection& OutSection)
{
	for (const FAcCanyonPlate& Plate : Plates)
	{
		BuildPlate(Ground, Plate, OutSection);
	}
}
