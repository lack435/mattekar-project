#include "AcSelectionIndicatorLayout.h"

#include "Math/UnrealMathUtility.h"

namespace AcSelectionIndicatorLayout
{
	FCorners PlaceCorners(const FBox2f& TargetRect, const FVector2f& MarkerSize,
		const FVector2f& ScreenSize, float Margin)
	{
		// Retail positions a container from (left - W, top - H) to (right + W, bottom + H) and
		// anchors one marker in each of its corners; the clamps below are its exact order.
		float Left = FMath::Min(TargetRect.Min.X - MarkerSize.X, TargetRect.Max.X);
		float Top = FMath::Min(TargetRect.Min.Y - MarkerSize.Y, TargetRect.Max.Y);
		float Right = TargetRect.Max.X;
		float Bottom = TargetRect.Max.Y;
		Left = FMath::Max(Left, Margin);
		Top = FMath::Max(Top, Margin);
		Right = FMath::Max(Right, MarkerSize.X + Margin);
		Bottom = FMath::Max(Bottom, MarkerSize.Y + Margin);
		Left = FMath::Min(Left, ScreenSize.X - 2.0f * MarkerSize.X - Margin);
		Top = FMath::Min(Top, ScreenSize.Y - 2.0f * MarkerSize.Y - Margin);
		Right = FMath::Min(Right, ScreenSize.X - MarkerSize.X - Margin);
		Bottom = FMath::Min(Bottom, ScreenSize.Y - MarkerSize.Y - Margin);

		FCorners Corners;
		Corners.TopLeft = FVector2f(Left, Top);
		Corners.TopRight = FVector2f(Right, Top);
		Corners.BottomLeft = FVector2f(Left, Bottom);
		Corners.BottomRight = FVector2f(Right, Bottom);
		return Corners;
	}

	void PointCornersInward(const FCorners& Corners, const FVector2f& MarkerSize,
		FVector2f (&OutDirections)[4])
	{
		const FVector2f Half = MarkerSize * 0.5f;
		const FVector2f Centers[4] = { Corners.TopLeft + Half, Corners.TopRight + Half,
			Corners.BottomLeft + Half, Corners.BottomRight + Half };
		const FVector2f Middle = (Centers[0] + Centers[1] + Centers[2] + Centers[3]) * 0.25f;
		// The diagonal each corner points along when the markers coincide.
		const FVector2f Diagonals[4] = { FVector2f(1.0f, 1.0f), FVector2f(-1.0f, 1.0f),
			FVector2f(1.0f, -1.0f), FVector2f(-1.0f, -1.0f) };
		for (int32 Index = 0; Index < 4; ++Index)
		{
			const FVector2f Toward = Middle - Centers[Index];
			OutDirections[Index] = Toward.IsNearlyZero()
				? Diagonals[Index].GetSafeNormal() : Toward.GetSafeNormal();
		}
	}

	FBox2f PlaceLockBrackets(const FCorners& Corners, const FVector2f& MarkerSize, float LockedOn)
	{
		constexpr float Tighter = 0.82f;
		constexpr float SmallestHalf = 14.0f;
		const FVector2f End = Corners.BottomRight + MarkerSize;
		const FVector2f Middle = (Corners.TopLeft + End) * 0.5f;
		const FVector2f Open = (End - Corners.TopLeft) * 0.5f;
		const FVector2f Closed(FMath::Max(Open.X * Tighter, SmallestHalf), FMath::Max(Open.Y * Tighter, SmallestHalf));
		const FVector2f Half = FMath::Lerp(Open, Closed, LockedOn);
		return FBox2f(Middle - Half, Middle + Half);
	}

	FVector2f PlaceArrow(float AngleDegrees, const FVector2f& ArrowSize, const FVector2f& ScreenSize,
		float Margin)
	{
		const float Radians = FMath::DegreesToRadians(AngleDegrees);
		const FVector2f Direction(FMath::Sin(Radians), -FMath::Cos(Radians));
		const FVector2f Center = ScreenSize * 0.5f;
		const FVector2f Reach(
			FMath::Max(Center.X - Margin - ArrowSize.X * 0.5f, 0.0f),
			FMath::Max(Center.Y - Margin - ArrowSize.Y * 0.5f, 0.0f));
		float Scale = TNumericLimits<float>::Max();
		if (!FMath::IsNearlyZero(Direction.X))
		{
			Scale = FMath::Min(Scale, Reach.X / FMath::Abs(Direction.X));
		}
		if (!FMath::IsNearlyZero(Direction.Y))
		{
			Scale = FMath::Min(Scale, Reach.Y / FMath::Abs(Direction.Y));
		}
		return Center + Direction * Scale;
	}

	FRetailArrow PlaceRetailArrow(float AngleDegrees, const FVector2f& ArrowSize, const FVector2f& ScreenSize)
	{
		static constexpr uint32 Images[] = {6, 7, 9, 12, 11, 10, 8, 5};
		const int32 Octant = (FMath::FloorToInt(AngleDegrees + 22.0f) / 45) % static_cast<int32>(UE_ARRAY_COUNT(Images));
		const FVector2f Center = ScreenSize * 0.5f;
		const FVector2f HalfArrow = ArrowSize * 0.5f;
		const FVector2f Margin(8.0f);
		const FVector2f Last = ScreenSize - ArrowSize - Margin;
		FVector2f Point = Margin;
		if (AngleDegrees <= 45.0f || AngleDegrees > 315.0f)
		{
			const float Offset = AngleDegrees <= 45.0f ? AngleDegrees : AngleDegrees - 360.0f;
			Point.X = Center.X + Center.Y * FMath::Tan(FMath::DegreesToRadians(Offset)) - HalfArrow.X;
		}
		else if (AngleDegrees <= 135.0f)
		{
			Point.X = Last.X;
			Point.Y = Center.Y + Center.X * FMath::Tan(FMath::DegreesToRadians(AngleDegrees - 90.0f)) - HalfArrow.Y;
		}
		else if (AngleDegrees <= 225.0f)
		{
			Point.X = Center.X - Center.Y * FMath::Tan(FMath::DegreesToRadians(AngleDegrees - 180.0f)) - HalfArrow.X;
			Point.Y = Last.Y;
		}
		else
		{
			Point.Y = Center.Y - Center.X * FMath::Tan(FMath::DegreesToRadians(AngleDegrees - 270.0f)) - HalfArrow.Y;
		}
		return {Images[Octant], FVector2f(FMath::TruncToFloat(FMath::Clamp(Point.X, Margin.X, Last.X)),
			FMath::TruncToFloat(FMath::Clamp(Point.Y, Margin.Y, Last.Y)))};
	}

	FColor TintRetailPixel(FColor Pixel, const FLinearColor& RadarTint)
	{
		const auto Modulate = [](uint8 Channel, float Multiplier)
		{
			return static_cast<uint8>(Channel * FMath::Clamp(Multiplier, 0.0f, 1.0f));
		};
		return FColor(Modulate(Pixel.R, RadarTint.R), Modulate(Pixel.G, RadarTint.G),
			Modulate(Pixel.B, RadarTint.B), Pixel.A);
	}

	float OffscreenAngleDegrees(double Right, double Up, double Forward)
	{
		if (Forward <= 0.0)
		{
			return Right >= 0.0 ? 90.0f : 270.0f;
		}
		if (Right == 0.0 && Up == 0.0)
		{
			return 0.0f;
		}
		const float Degrees = static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(Right, Up)));
		return Degrees < 0.0f ? Degrees + 360.0f : Degrees;
	}
}
