#pragma once

#include "AcCore/AcMotionMessages.h"

#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

namespace AcCore
{
	struct FMoveToMotionChoice
	{
		uint32_t Command = 0;
		uint32_t HoldKey = 1;
		bool bMovingAway = false;
	};

	FMoveToMotionChoice ChooseMoveToMotion(const FMoveToMotion& Motion, float Distance);

	struct FMoveToActor
	{
		uint32_t ObjectId = 0;
		FVector3 Origin;
		FVector3 Velocity;
		float Heading = 0.0f;
		float Radius = 0.0f;
		float Height = 0.0f;
		double Time = 0.0;
		double TargetQuantum = 0.0;
		bool bHasContact = true;
		bool bMotionsPending = false;
		bool bInterpolating = false;
		/** The full animation queue for a turn that follows a stop. */
		bool bSequenceMotionPending = false;
	};

	struct FMoveToTargetSample
	{
		FVector3 ActualOrigin;
		FVector3 PredictedOrigin;
	};

	struct FMoveToTarget
	{
		uint32_t TopLevelObjectId = 0;
		float Radius = 0.0f;
		float Height = 0.0f;
		std::optional<FMoveToTargetSample> Sample;
	};

	enum class EMoveToMotionChange
	{
		Start,
		Stop,
		StopCompletely,
	};

	struct FMoveToMotionChange
	{
		EMoveToMotionChange Type = EMoveToMotionChange::Start;
		uint32_t Command = 0;
		uint32_t HoldKey = 0;
		float Rate = 1.0f;
	};

	struct FMoveToStickyTarget
	{
		uint32_t ObjectId = 0;
		float Radius = 0.0f;
		float Height = 0.0f;
	};

	enum class EMoveToContinuation
	{
		None,
		AfterForwardStop,
		AfterTurnStop,
	};

	struct FMoveToStep
	{
		std::vector<FMoveToMotionChange> MotionChanges;
		std::optional<float> FallbackRunRate;
		std::optional<float> Heading;
		std::optional<double> TargetQuantum;
		/** Replace any current tracking subscription with this target. */
		std::optional<uint32_t> TrackTarget;
		std::optional<FMoveToStickyTarget> StickyTarget;
		std::optional<uint32_t> Completion;
		EMoveToContinuation Continuation = EMoveToContinuation::None;
		bool bClearTarget = false;
	};

	class FMoveToManager final
	{
	public:
		/** Actor and target origins must be in one metric frame. An unresolved object uses the wire fallback. */
		FMoveToStep Start(const FMoveToMotion& Motion, const FMoveToActor& Actor, const FVector3& FallbackOrigin,
			const std::optional<FMoveToTarget>& Target = {});
		FMoveToStep Start(const FTurnToMotion& Motion, const FMoveToActor& Actor,
			const std::optional<FMoveToTarget>& Target = {});
		FMoveToStep ResumePosition(const FMoveToMotion& Motion, const FMoveToActor& Actor, const FVector3& Waypoint);
		/** Recheck a turn deferred by the initial stop. */
		FMoveToStep StartPendingTurn(const FMoveToActor& Actor);
		/** Evaluate the next node against the motion state after applying the current node's stop. */
		FMoveToStep ContinueAfterStops(const FMoveToActor& Actor);
		FMoveToStep UpdateTarget(uint32_t TopLevelObjectId, const std::optional<FMoveToTargetSample>& Sample,
			const FMoveToActor& Actor);
		FMoveToStep Advance(const FMoveToActor& Actor);
		FMoveToStep HitGround(const FMoveToActor& Actor);
		FMoveToStep Cancel(uint32_t Error);
		bool IsActive() const { return bActive; }
		uint32_t GetFailedProgressTicks() const { return FailedProgressTicks; }
		/** Where the move steers, in the caller's move frame. */
		const FVector3& GetActualTarget() const { return ActualTarget; }

	private:
		struct FNode
		{
			bool bMove = false;
			float Heading = 0.0f;
			bool bFollowsStop = false;
		};

		void Reset(FMoveToStep& OutStep);
		void Complete(uint32_t Error, FMoveToStep& OutStep);
		void ReceiveTarget(const std::optional<FMoveToTargetSample>& Sample, const FMoveToActor& Actor, FMoveToStep& OutStep);
		void QueueMove(const FMoveToTargetSample& Sample, const FMoveToActor& Actor);
		void BeginNode(const FMoveToActor& Actor, FMoveToStep& OutStep, bool bAfterStop = false);
		void AdvanceTurn(const FMoveToActor& Actor, FMoveToStep& OutStep);
		void AdvanceMove(const FMoveToActor& Actor, FMoveToStep& OutStep);
		bool MadeProgress(float Distance, double Time);
		float GetDistance(const FMoveToActor& Actor) const;
		void EmitMotion(EMoveToMotionChange Type, uint32_t Command, float Rate, FMoveToStep& OutStep) const;

		FMoveToMotion Move;
		float Speed = 1.0f;
		uint32_t HoldKey = 0;
		std::optional<FMoveToTarget> TrackedTarget;
		FVector3 ActualTarget;
		FVector3 StartingOrigin;
		std::deque<FNode> Nodes;
		uint32_t Command = 0;
		uint32_t TurnCommand = 0;
		uint32_t FailedProgressTicks = 0;
		float PreviousHeading = 0.0f;
		float OriginalDistance = 0.0f;
		float PreviousDistance = 0.0f;
		double OriginalTime = 0.0;
		double PreviousTime = 0.0;
		bool bActive = false;
		bool bMovingAway = false;
		bool bTurningOnly = false;
		bool bInitializedTarget = false;
	};
}
