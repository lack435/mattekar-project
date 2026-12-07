#include "AcOriginalViewProjection.h"

namespace AcOriginalViewProjection
{
	FVector2D GetPixelScale(double ProjectionXX, double ProjectionYY, const FIntPoint& Viewport, const FIntRect& ViewBox)
	{
		const FIntPoint Size = ViewBox.Size();
		const double ScaleY = ProjectionYY * Size.Y * 0.5;
		// The scene keeps the viewport's projection when the box fills it, and otherwise sets the horizontal term to
		// ProjectionYY * height / width, which makes a pixel as wide as it is tall.
		const double ScaleX = Size == Viewport ? ProjectionXX * Size.X * 0.5 : ScaleY;
		return FVector2D(ScaleX, ScaleY);
	}

	TOptional<FVector2D> ProjectToBox(double Right, double Up, double Forward, const FVector2D& PixelScale,
		const FIntRect& ViewBox)
	{
		if (Forward <= 0.0)
		{
			return {};
		}
		const FVector2D Size(ViewBox.Size());
		// The scene shifts its image half a pixel right and down to D3D9's pixel centres (AcOriginalView::FScene).
		return Size * 0.5 + FVector2D(0.5, 0.5) + FVector2D(Right * PixelScale.X, -Up * PixelScale.Y) / Forward;
	}

	FVector2D GetBoxCenterFraction(const FIntPoint& Viewport, const FIntRect& ViewBox)
	{
		if (Viewport.X <= 0 || Viewport.Y <= 0)
		{
			return FVector2D(0.5, 0.5);
		}
		const FVector2D Center = (FVector2D(ViewBox.Min) + FVector2D(ViewBox.Max)) * 0.5;
		return Center / FVector2D(Viewport);
	}
}
