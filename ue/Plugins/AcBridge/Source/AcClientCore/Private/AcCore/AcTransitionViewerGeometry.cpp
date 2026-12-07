#include "AcTransitionGeometry.h"

#include <cmath>

namespace AcCore::TransitionGeometry
{
	static double ViewerPlaneFraction(const FDatPlane& Plane, FDatVector Start, FDatVector Displacement, float Radius)
	{
		const float StartDistance = static_cast<float>(Distance(Plane, Start));
		if (std::abs(StartDistance) < Radius)
		{
			return 1;
		}
		const double AlongNormal = Dot(Plane.Normal, Displacement);
		if (std::abs(AlongNormal) < Epsilon)
		{
			return 0;
		}
		return ((StartDistance > 0 ? Radius : -Radius) - StartDistance) / AlongNormal;
	}

	std::optional<FDatVector> ClipViewerSphere(const FPhysicsBsp& Shape, const FDatSphere& Sphere,
		FDatVector Start, FDatPlane Plane)
	{
		constexpr int MaximumAttempts = 15;
		const FDatVector Displacement = Subtract(Sphere.Center, Start);
		const auto Position = [&](double Fraction) { return Add(Start, Scale(Displacement, Fraction)); };
		const auto Probe = [&](double Fraction)
		{
			return FindCollision(Shape, {Position(Fraction), Sphere.Radius}, Displacement);
		};
		double Clear = 0;
		double Blocked = 1;
		int Attempt = 0;
		for (; Attempt < MaximumAttempts; ++Attempt)
		{
			const double Fraction = ViewerPlaneFraction(Plane, Start, Displacement, Sphere.Radius);
			if (Fraction == 1)
			{
				break;
			}
			const FSpherePolygonHit Hit = Probe(Fraction);
			if (!Hit.bForward)
			{
				Clear = Fraction;
				break;
			}
			Blocked = Fraction;
			Plane = *Hit.Plane;
		}
		if (Attempt == MaximumAttempts)
		{
			return std::nullopt;
		}
		do
		{
			const double Fraction = (Clear + Blocked) * 0.5;
			if (Probe(Fraction).bForward)
			{
				Blocked = Fraction;
			}
			else
			{
				Clear = Fraction;
			}
		} while (Blocked - Clear >= 0.02 && ++Attempt < MaximumAttempts);
		return Position(Clear);
	}
}
