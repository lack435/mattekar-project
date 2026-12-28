#include "AcCharacterSceneClearing.h"

#include "AcCharacterSceneFraming.h"
#include "AcGroundWindow.h"
#include "Math/UnrealMathUtility.h"

/** Nothing grows this near the line from the figure to the camera, and all of it does this much farther out. */
static constexpr double ClearHalfWidthCm = 160.0;
static constexpr double ClearEdgeCm = 140.0;
/** How far behind the figure's feet it reaches: arms, a cloak, an Olthoi's legs. */
static constexpr double ClearBehindCm = 120.0;

float FAcCharacterSceneClearing::FindShare(const FVector2D& Point) const
{
	const FVector2D From = Point - Figure;
	const double Along = FVector2D::DotProduct(From, Ahead);
	if (!HalfSize.IsZero())
	{
		return FMath::Abs(Along) > HalfSize.X || FMath::Abs(FVector2D::CrossProduct(Ahead, From)) > HalfSize.Y ? 1.0f : 0.0f;
	}
	const double Past = FMath::Max3(Along - ClearBehindCm, -Along - Reach, 0.0);
	const double HalfWidth = FMath::Max(ClearHalfWidthCm, FMath::Min(-Along, Reach) * AcCharacterSceneFraming::MostSideStep);
	const double Side = FMath::Max(FMath::Abs(FVector2D::CrossProduct(Ahead, From)) - HalfWidth, 0.0);
	return static_cast<float>(FMath::Min(FMath::Sqrt(Past * Past + Side * Side) / ClearEdgeCm, 1.0));
}

bool FAcCharacterSceneClearing::TouchesLandblock() const
{
	constexpr double BlockCm = static_cast<double>(AcUtil::AcLandblockMeters) * AcUtil::AcToUe;
	const FVector2D Reached(FMath::Abs(Ahead.X) * HalfSize.X + FMath::Abs(Ahead.Y) * HalfSize.Y,
		FMath::Abs(Ahead.Y) * HalfSize.X + FMath::Abs(Ahead.X) * HalfSize.Y);
	return FBox2D(Figure - Reached, Figure + Reached).Intersect(FBox2D(FVector2D(0.0, -BlockCm), FVector2D(BlockCm, 0.0)));
}

TArray<FAcCharacterSceneClearing> AcCharacterSceneClearing::FindIn(uint32 Landblock)
{
	constexpr double BlockCm = static_cast<double>(AcUtil::AcLandblockMeters) * AcUtil::AcToUe;
	const FVector2D Corner(((Landblock >> 8) & 0xFF) * BlockCm, -((Landblock & 0xFF) * BlockCm));
	const FBox2D Block(FVector2D(0.0, -BlockCm), FVector2D(BlockCm, 0.0));
	TArray<FAcCharacterSceneClearing> Clearings;
	for (const AcGroundWindow::FScenePlace& Place : AcGroundWindow::GetScenePlaces())
	{
		if (Place.ClearCm <= 0.0)
		{
			continue;
		}
		const double Yaw = FMath::DegreesToRadians(Place.CameraYaw);
		const FAcCharacterSceneClearing Clearing{
			FVector2D(Place.FigureCm) - Corner, FVector2D(FMath::Cos(Yaw), FMath::Sin(Yaw)), Place.ClearCm};
		const double Farthest = Place.ClearCm * (1.0 + AcCharacterSceneFraming::MostSideStep) + ClearHalfWidthCm + ClearEdgeCm;
		if (Block.ComputeSquaredDistanceToPoint(Clearing.Figure) < FMath::Square(Farthest))
		{
			Clearings.Add(Clearing);
		}
	}
	return Clearings;
}

bool AcCharacterSceneClearing::IsKept(
	const TArray<FAcCharacterSceneClearing>& Clearings, const FVector2D& Point, uint8 Chance)
{
	return !Clearings.ContainsByPredicate([&Point, Chance](const FAcCharacterSceneClearing& Clearing)
	{
		return Chance >= Clearing.FindShare(Point) * 256.0f;
	});
}
