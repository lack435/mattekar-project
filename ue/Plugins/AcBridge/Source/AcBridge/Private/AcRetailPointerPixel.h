#pragma once

#include "Math/IntPoint.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"

namespace AcRetailPointer
{
	/**
	 * The retail-window pixel under a pointer, from its position local to the window's widget (Slate units) and the
	 * viewport's DPI scale. A pointer on a whole screen pixel comes back from the float unit round trip a hair under
	 * it (878.99997 for 879; 896.99992 for 897, about 1e-4 px), so the floor allows 1/1024 px -- ten times that error
	 * and far below any fraction a scaled window's geometry can meaningfully land on -- before it takes the pixel to
	 * the left (#6968).
	 */
	inline FIntPoint ToWindowPixel(const FVector2D& Local, float Scale)
	{
		constexpr double Tolerance = 1.0 / 1024.0;
		return FIntPoint(FMath::FloorToInt32(Local.X * Scale + Tolerance), FMath::FloorToInt32(Local.Y * Scale + Tolerance));
	}
}
