#include "AcCore/AcObjectPositionConstraints.h"

#include "AcObjectFrame.h"
#include <cmath>
#include <utility>

namespace AcCore
{
	static constexpr double DegreesPerRadian = 57.29577951308232;

	static float HeadingOf(const FDatVector& Vector)
	{
		return static_cast<float>(std::fmod(450.0 - std::atan2(static_cast<double>(Vector.Y),
			static_cast<double>(Vector.X)) * DegreesPerRadian, 360.0));
	}

	FObjectPositionConstraints::FObjectPositionConstraints(FStickyTargetChanges InOnChanges)
		: OnChanges(std::move(InOnChanges))
	{
	}

	void FObjectPositionConstraints::Report(const FStickyTargetChange& Change) const
	{
		if (OnChanges)
		{
			OnChanges(Change);
		}
	}

	void FObjectPositionConstraints::StickTo(const FMoveToStickyTarget& Target, double Now)
	{
		Unstick();
		StickyId = Target.ObjectId;
		StickyRadius = Target.Radius;
		StickyDeadline = Now + 1.0;
		if (StickyId)
		{
			Report({StickyId, {}, false});
		}
	}

	void FObjectPositionConstraints::UpdateTarget(uint32_t ObjectId, const std::optional<FTransitionPosition>& Sample)
	{
		if (!StickyId || ObjectId != StickyId)
		{
			return;
		}
		if (Sample)
		{
			TargetSample = Sample;
		}
		else
		{
			Unstick();
		}
	}

	void FObjectPositionConstraints::Unstick()
	{
		if (StickyId)
		{
			StickyId = 0;
			TargetSample.reset();
			Report({{}, 0x36u, true});
		}
	}

	void FObjectPositionConstraints::ConstrainTo(const FObjectUpdateState& State, const FTransitionPosition& Reference)
	{
		const bool bOutdoors = (State.CellId & 0xffffu) < 0x100u;
		StartDistance = bOutdoors ? 10.0f : 5.0f;
		MaximumDistance = bOutdoors ? 50.0f : 20.0f;
		ConstraintDistance = static_cast<float>(std::sqrt(ObjectFrame::LengthSquared(
			ObjectFrame::GetOffset(Reference, {State.CellId, State.Frame.Origin}))));
		bConstrained = true;
	}

	bool FObjectPositionConstraints::IsFullyConstrained() const
	{
		return MaximumDistance * 0.9 < ConstraintDistance;
	}

	void FObjectPositionConstraints::ApplyStickyOffset(const FObjectUpdateState& State, const FTransitionPosition& Target,
		float Radius, float MaxMotionSpeed, float Seconds, FDatFrame& InOutOffset) const
	{
		const FDatVector World = ObjectFrame::GetOffset({State.CellId, State.Frame.Origin}, Target);
		const FDatFrame Inverse{{}, State.Frame.W, -State.Frame.X, -State.Frame.Y, -State.Frame.Z};
		FDatVector Local = ObjectFrame::Rotate(Inverse, World);
		Local.Z = 0.0f;
		const double Horizontal = std::sqrt(ObjectFrame::LengthSquared(Local));
		const float Distance = static_cast<float>(
			std::sqrt(ObjectFrame::LengthSquared(World)) - (static_cast<double>(Radius) + StickyRadius) - 0.3f);
		double Speed = static_cast<double>(MaxMotionSpeed) * 5.0;
		if (Speed < ObjectFrame::Epsilon)
		{
			Speed = 15.0;
		}
		const double Step = Speed * Seconds;
		const double Amount = Step < std::abs(Distance) ? Step : Distance;
		InOutOffset.Origin = Horizontal >= ObjectFrame::Epsilon
			? ObjectFrame::ScaleVector(ObjectFrame::ScaleVector(Local, 1.0 / Horizontal), Amount) : FDatVector{};

		const FDatVector WorldHorizontal{World.X, World.Y, 0};
		const double WorldLength = std::sqrt(ObjectFrame::LengthSquared(WorldHorizontal));
		const float TargetHeading = WorldLength >= ObjectFrame::Epsilon ? HeadingOf(WorldHorizontal) : 0.0f;
		const float ObjectHeading = HeadingOf(ObjectFrame::Rotate(State.Frame, {0, 1, 0}));
		const double Difference = static_cast<double>(TargetHeading) - ObjectHeading;
		float Delta = std::abs(Difference) < ObjectFrame::Epsilon ? 0.0f : static_cast<float>(Difference);
		if (Delta < -ObjectFrame::Epsilon)
		{
			Delta += 360.0f;
		}
		const double Radians = Delta / DegreesPerRadian;
		const float Up = ObjectFrame::Rotate(InOutOffset, {0, 1, 0}).Z;
		ObjectFrame::SetFacing(InOutOffset, {static_cast<float>(std::sin(Radians)),
			static_cast<float>(std::cos(Radians)), Up});
	}

	void FObjectPositionConstraints::AdjustOffset(const FObjectUpdateState& State, const FStickyTargetLookup& FindTarget,
		float Radius, float MaxMotionSpeed, float Seconds, FDatFrame& InOutOffset)
	{
		if (TargetSample)
		{
			const std::optional<FTransitionPosition> LiveTarget = FindTarget ? FindTarget(StickyId) : std::nullopt;
			ApplyStickyOffset(State, LiveTarget ? *LiveTarget : *TargetSample, Radius, MaxMotionSpeed, Seconds, InOutOffset);
		}
		if (!bConstrained)
		{
			return;
		}
		if (State.Contact)
		{
			if (ConstraintDistance >= MaximumDistance)
			{
				InOutOffset.Origin = {};
			}
			else if (ConstraintDistance > StartDistance)
			{
				const float Factor = static_cast<float>((static_cast<double>(MaximumDistance) - ConstraintDistance)
					/ (static_cast<double>(MaximumDistance) - StartDistance));
				InOutOffset.Origin = ObjectFrame::ScaleVector(InOutOffset.Origin, Factor);
			}
		}
		ConstraintDistance = static_cast<float>(ConstraintDistance + std::sqrt(ObjectFrame::LengthSquared(InOutOffset.Origin)));
	}

	void FObjectPositionConstraints::FinishSubstep(double Now)
	{
		if (StickyId && Now > StickyDeadline)
		{
			Unstick();
		}
	}

	void FObjectPositionConstraints::OnTeleport()
	{
		Report({{}, 0x3cu, false});
		Unstick();
		Unconstrain();
	}
}
