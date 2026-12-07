#include "AcCanyonGround.h"
#include "AcWorldStreamer.h"
#include "Math/RotationMatrix.h"
#include "Util/AcTerrainMath.h"

bool FAcCanyonGround::Load(const UAcWorldStreamer& Streamer, uint32 Word)
{
	BlockX = Word >> 8;
	BlockY = Word & 255;
	for (int32 X = -1; X <= 9; ++X)
	{
		for (int32 Y = -1; Y <= 9; ++Y)
		{
			int32 SampleBlockX = 0;
			int32 SampleBlockY = 0;
			int32 VertexX = 0;
			int32 VertexY = 0;
			AcTerrainMath::AcNeighborVertex(BlockX, BlockY, X, Y, 9, SampleBlockX, SampleBlockY, VertexX, VertexY);
			float HeightCm = 0.0f;
			uint8 TerrainType = 0;
			const bool bInWorld = SampleBlockX >= 0 && SampleBlockX < 255 && SampleBlockY >= 0 && SampleBlockY < 255;
			if (!bInWorld || !Streamer.GetTerrainVertex((SampleBlockX << 8) | SampleBlockY, VertexX, VertexY, HeightCm, TerrainType))
			{
				if (!Streamer.GetTerrainVertex(Word, FMath::Clamp(X, 0, 8), FMath::Clamp(Y, 0, 8), HeightCm, TerrainType))
				{
					return false;
				}
			}
			Heights[X + 1][Y + 1] = HeightCm * 0.01f;
		}
	}
	return true;
}

double FAcCanyonGround::HeightMeters(double EastMeters, double SouthMeters) const
{
	const double U = EastMeters / 24.0;
	const double V = 8.0 - SouthMeters / 24.0;
	const int32 X = FMath::Clamp(FMath::FloorToInt(U), -1, 8);
	const int32 Y = FMath::Clamp(FMath::FloorToInt(V), -1, 8);
	return AcTerrainMath::AcTriangleInterpolate(AcTerrainMath::AcSplitDir(BlockX, BlockY, X, Y),
		U - X, V - Y, Heights[X + 1][Y + 1], Heights[X + 2][Y + 1], Heights[X + 1][Y + 2], Heights[X + 2][Y + 2]);
}

bool FAcCanyonGround::Fit(const FAcCanyonPlacement& Placement, FTransform& OutTransform) const
{
	const double X = Placement.PositionMeters.X;
	const double Y = Placement.PositionMeters.Y;
	const double Height = HeightMeters(X, Y);
	const double SlopeX = (HeightMeters(X + 0.25, Y) - Height) * 4.0;
	const double SlopeY = (HeightMeters(X, Y + 0.25) - Height) * 4.0;
	const EAcCanyonKind Kind = Placement.Kind;
	FVector2D Footprint = FVector2D::ZeroVector;
	switch (Kind)
	{
	case EAcCanyonKind::Wood: Footprint = FVector2D(0.99, 0.48); break;
	case EAcCanyonKind::Lichen: Footprint = FVector2D(0.53, 0.39); break;
	case EAcCanyonKind::Gravel: Footprint = FVector2D(0.35, 0.35); break;
	case EAcCanyonKind::Chips: Footprint = FVector2D(1.60, 0.65); break;
	default: break;
	}
	const bool bHard = Footprint.X > 0.0;
	if (SlopeX * SlopeX + SlopeY * SlopeY > FMath::Square(bHard ? 0.65 : 0.91))
	{
		return false;
	}
	double Sine = 0.0;
	double Cosine = 0.0;
	FMath::SinCos(&Sine, &Cosine, FMath::DegreesToRadians(double(Placement.YawDegrees)));
	if (bHard)
	{
		for (const double Along : {-1.0, 1.0})
		{
			for (const double Across : {-1.0, 1.0})
			{
				const double A = Along * Footprint.X * Placement.Scale.X;
				const double B = Across * Footprint.Y * Placement.Scale.Y;
				const double OffsetX = Cosine * A - Sine * B;
				const double OffsetY = Sine * A + Cosine * B;
				const double Plane = Height + SlopeX * OffsetX + SlopeY * OffsetY;
				if (FMath::Abs(HeightMeters(X + OffsetX, Y + OffsetY) - Plane) > 0.012)
				{
					return false;
				}
			}
		}
	}
	const double Tilt = bHard || Kind == EAcCanyonKind::Rosette ? 1.0 : 0.55;
	const FVector Heading(Cosine, Sine, (Cosine * SlopeX + Sine * SlopeY) * Tilt);
	const FVector Up(-SlopeX * Tilt, -SlopeY * Tilt, 1.0);
	const FVector Location(X * 100.0, Y * 100.0, Height * 100.0 - (Kind == EAcCanyonKind::Gravel ? 0.35 : 1.0));
	OutTransform = FTransform(FRotationMatrix::MakeFromXZ(Heading, Up).ToQuat(), Location, FVector(Placement.Scale));
	return true;
}

TArray<uint8> AcCanyonGrassExclusion(const FAcCanyonTile& Tile)
{
	constexpr int32 Side = FAcCanyonTile::Resolution;
	const double Low = FMath::Sin(FMath::DegreesToRadians(28.0));
	const double High = FMath::Sin(FMath::DegreesToRadians(40.0));
	TArray<uint8> Result;
	Result.SetNumUninitialized(Side * Side);
	for (int32 Y = 0; Y < Side; ++Y)
	{
		for (int32 X = 0; X < Side; ++X)
		{
			const int32 Source = Y * Side + X;
			const double NormalX = Tile.Banks[Source * 4] * (2.0 / 255.0) - 1.0;
			const double NormalY = Tile.Banks[Source * 4 + 1] * (2.0 / 255.0) - 1.0;
			const double Blend = FMath::SmoothStep(Low, High, FMath::Sqrt(NormalX * NormalX + NormalY * NormalY));
			Result[(Side - 1 - Y) * Side + X] = FMath::RoundToInt(Tile.Weight[Source] * Blend);
		}
	}
	return Result;
}
