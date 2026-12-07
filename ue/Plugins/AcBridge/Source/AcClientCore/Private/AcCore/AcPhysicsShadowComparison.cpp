#include "AcCore/AcPhysicsShadow.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace AcCore
{
	static constexpr double MinimumPositionTolerance = 0.0001;
	static constexpr double MaximumPositionTolerance = 0.00025;
	static constexpr double ContactPlaneTolerance = 0.0001;

	static bool Within(double Predicted, double Retail, double Tolerance)
	{
		return std::isfinite(Predicted) && std::isfinite(Retail) &&
			std::abs(Predicted - Retail) <= Tolerance;
	}

	static double PositionTolerance(float Retail, uint32_t CommonSubsteps)
	{
		if (!CommonSubsteps || !std::isfinite(Retail))
		{
			return MinimumPositionTolerance;
		}
		const double Magnitude = std::abs(static_cast<double>(Retail));
		const double Spacing = Magnitude < std::numeric_limits<float>::min()
			? std::numeric_limits<float>::denorm_min()
			: std::ldexp(1.0, std::ilogb(Magnitude) - (std::numeric_limits<float>::digits - 1));
		return std::clamp(CommonSubsteps * Spacing, MinimumPositionTolerance, MaximumPositionTolerance);
	}

	static double BlockOffset(uint32_t Predicted, uint32_t Retail, uint32_t Shift)
	{
		const int32_t PredictedBlock = static_cast<int32_t>((Predicted >> Shift) & 0xFFu);
		const int32_t RetailBlock = static_cast<int32_t>((Retail >> Shift) & 0xFFu);
		return (PredictedBlock - RetailBlock) * 192.0;
	}

	uint32_t ComparePhysicsShadowPoses(const FPhysicsShadowPose& Predicted,
		const FPhysicsShadowPose& Retail, uint32_t CommonSubsteps)
	{
		uint32_t Differences = 0;
		const auto Check = [&Differences](bool bMatches, EPhysicsShadowDifference Difference)
		{
			if (!bMatches)
			{
				Differences |= static_cast<uint32_t>(Difference);
			}
		};
		Check(Predicted.CellId == Retail.CellId, EPhysicsShadowDifference::Cell);
		Check(Within(Predicted.Origin.X + BlockOffset(Predicted.CellId, Retail.CellId, 24),
				Retail.Origin.X, PositionTolerance(Retail.Origin.X, CommonSubsteps)) &&
			Within(Predicted.Origin.Y + BlockOffset(Predicted.CellId, Retail.CellId, 16),
				Retail.Origin.Y, PositionTolerance(Retail.Origin.Y, CommonSubsteps)) &&
			Within(Predicted.Origin.Z, Retail.Origin.Z, PositionTolerance(Retail.Origin.Z, CommonSubsteps)),
			EPhysicsShadowDifference::Position);
		Check(Predicted.bWalkable == Retail.bWalkable, EPhysicsShadowDifference::Walkability);
		Check(Predicted.Contact.has_value() == Retail.Contact.has_value(), EPhysicsShadowDifference::Contact);
		if (Predicted.Contact && Retail.Contact)
		{
			Check(Predicted.bWaterContact == Retail.bWaterContact, EPhysicsShadowDifference::Contact);
			Check(Predicted.ContactCellId == Retail.ContactCellId, EPhysicsShadowDifference::ContactCell);
			if (Predicted.ContactCellId == Retail.ContactCellId)
			{
				const FDatPlane& A = *Predicted.Contact;
				const FDatPlane& B = *Retail.Contact;
				Check(Within(A.Normal.X, B.Normal.X, ContactPlaneTolerance) &&
					Within(A.Normal.Y, B.Normal.Y, ContactPlaneTolerance) &&
					Within(A.Normal.Z, B.Normal.Z, ContactPlaneTolerance) &&
					Within(A.Distance, B.Distance, ContactPlaneTolerance), EPhysicsShadowDifference::ContactPlane);
			}
		}
		Check(Predicted.MotionState == Retail.MotionState && Predicted.AuxiliaryMotion == Retail.AuxiliaryMotion,
			EPhysicsShadowDifference::Motion);
		Check(Predicted.AnimationId == Retail.AnimationId && Predicted.bCyclic == Retail.bCyclic,
			EPhysicsShadowDifference::Animation);
		if (Predicted.AnimationId && Predicted.AnimationId == Retail.AnimationId)
		{
			Check(std::isfinite(Predicted.AnimationFrame) && std::isfinite(Retail.AnimationFrame) &&
				std::floor(Predicted.AnimationFrame) == std::floor(Retail.AnimationFrame),
				EPhysicsShadowDifference::AnimationFrame);
		}
		return Differences;
	}
}
