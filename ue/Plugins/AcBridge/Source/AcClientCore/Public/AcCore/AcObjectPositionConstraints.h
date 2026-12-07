#pragma once

#include "AcCore/AcMoveToManager.h"
#include "AcCore/AcObjectUpdate.h"

namespace AcCore
{
	struct FStickyTargetChange
	{
		std::optional<uint32_t> TrackTarget;
		std::optional<uint32_t> CancelMoveTo;
		bool bClearTarget = false;
	};

	using FStickyTargetChanges = std::function<void(const FStickyTargetChange&)>;

	class FObjectPositionConstraints final
	{
	public:
		explicit FObjectPositionConstraints(FStickyTargetChanges OnChanges = {});

		void StickTo(const FMoveToStickyTarget& Target, double Now);
		void UpdateTarget(uint32_t ObjectId, const std::optional<FTransitionPosition>& Sample);
		void Unstick();
		bool HasStickyTarget() const { return StickyId != 0; }
		uint32_t GetStickyId() const { return StickyId; }

		void ConstrainTo(const FObjectUpdateState& State, const FTransitionPosition& Reference);
		void Unconstrain() { bConstrained = false; }
		bool IsFullyConstrained() const;

		void AdjustOffset(const FObjectUpdateState& State, const FStickyTargetLookup& FindTarget, float Radius,
			float MaxMotionSpeed, float Seconds, FDatFrame& InOutOffset);
		void FinishSubstep(double Now);
		void OnTeleport();

	private:
		void ApplyStickyOffset(const FObjectUpdateState& State, const FTransitionPosition& Target, float Radius,
			float MaxMotionSpeed, float Seconds, FDatFrame& InOutOffset) const;
		void Report(const FStickyTargetChange& Change) const;

		FStickyTargetChanges OnChanges;
		std::optional<FTransitionPosition> TargetSample;
		uint32_t StickyId = 0;
		float StickyRadius = 0.0f;
		double StickyDeadline = 0.0;
		float ConstraintDistance = 0.0f;
		float StartDistance = 0.0f;
		float MaximumDistance = 0.0f;
		bool bConstrained = false;
	};
}
