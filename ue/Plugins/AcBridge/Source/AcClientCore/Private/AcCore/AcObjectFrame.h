#pragma once

#include "AcCore/AcSphereTransition.h"

namespace AcCore::ObjectFrame
{
	inline constexpr FDatFrame Identity{{}, 1.0f};
	inline constexpr float Epsilon = 0.0002f;

	FDatVector Rotate(const FDatFrame& Frame, const FDatVector& Vector);
	FDatFrame Combine(const FDatFrame& Parent, const FDatFrame& Local);
	FDatFrame Relative(const FDatFrame& Parent, const FDatFrame& Target, const FDatVector& WorldOffset);
	FDatFrame Remove(const FDatFrame& Combined, const FDatFrame& Local);
	void RotateWorld(FDatFrame& Frame, const FDatVector& AxisAngle);
	FDatVector GetOffset(const FTransitionPosition& Start, const FTransitionPosition& End);
	double LengthSquared(const FDatVector& Vector);
	FDatVector ScaleVector(const FDatVector& Vector, double Scale);
	void SetFacing(FDatFrame& Frame, const FDatVector& Direction);
	void CopyHeading(FDatFrame& Frame, const FDatFrame& HeadingSource);
}
