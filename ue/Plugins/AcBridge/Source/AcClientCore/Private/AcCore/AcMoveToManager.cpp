#include "AcCore/AcMoveToManager.h"

#include "AcCore/AcMotionInterpreter.h"
#include <cmath>
#include <limits>

namespace AcCore
{
	static constexpr uint32_t MayWalk = 0x001;
	static constexpr uint32_t MayRun = 0x002;
	static constexpr uint32_t MayCharge = 0x010;
	static constexpr uint32_t TurnAfterMove = 0x040;
	static constexpr uint32_t StickAfterMove = 0x080;
	static constexpr uint32_t MoveAway = 0x100;
	static constexpr uint32_t MoveTowards = 0x200;
	static constexpr uint32_t UseCylinders = 0x400;
	static constexpr uint32_t StopBeforeTurn = 0x10000;
	static constexpr uint32_t TargetUnavailable = 0x38;
	static constexpr uint32_t TargetLost = 0x37;
	static constexpr uint32_t FailDistanceExceeded = 0x3D;
	static constexpr float MoveToEpsilon = 0.0002f;

	FMoveToMotionChoice ChooseMoveToMotion(const FMoveToMotion& Motion, float Distance)
	{
		FMoveToMotionChoice Choice{};
		const uint32_t Direction = Motion.Flags & (MoveAway | MoveTowards);
		switch (Direction)
		{
		case MoveAway | MoveTowards:
			if (Distance > Motion.DistanceToObject)
			{
				Choice.Command = MotionCommand::WalkForward;
			}
			else if (static_cast<double>(Distance) - Motion.MinimumDistance < MoveToEpsilon)
			{
				Choice.Command = MotionCommand::WalkBackwards;
				Choice.bMovingAway = true;
			}
			break;
		case MoveAway:
			if (!(Distance >= Motion.MinimumDistance))
			{
				Choice.Command = MotionCommand::WalkForward;
				Choice.bMovingAway = true;
			}
			break;
		default:
			if (!(Distance <= Motion.DistanceToObject))
			{
				Choice.Command = MotionCommand::WalkForward;
			}
			break;
		}
		if ((Motion.Flags & MayCharge) || ((Motion.Flags & MayRun) &&
			(!(Motion.Flags & MayWalk) || static_cast<double>(Distance) - Motion.DistanceToObject > Motion.WalkRunThreshold)))
		{
			Choice.HoldKey = 2;
		}
		return Choice;
	}

	static FVector3 MoveToOffset(const FVector3& From, const FVector3& To)
	{
		return {To.X - From.X, To.Y - From.Y, To.Z - From.Z};
	}

	static double MoveToLength(const FVector3& Offset)
	{
		const double X = Offset.X;
		const double Y = Offset.Y;
		const double Z = Offset.Z;
		return std::sqrt(X * X + Y * Y + Z * Z);
	}

	static float Bearing(const FVector3& From, const FVector3& To)
	{
		const FVector3 Offset = MoveToOffset(From, To);
		if (std::hypot(Offset.X, Offset.Y) <= MoveToEpsilon)
		{
			return 0.0f;
		}
		const double Radians = std::atan2(static_cast<double>(Offset.Y), static_cast<double>(Offset.X));
		return static_cast<float>(std::fmod(450.0 - Radians * 57.29577951308232, 360.0));
	}

	static double HeadingDifference(float To, float From)
	{
		const double Delta = static_cast<double>(To) - From;
		if (std::abs(Delta) < MoveToEpsilon)
		{
			return 0.0;
		}
		return Delta < -MoveToEpsilon ? Delta + 360.0 : Delta;
	}

	static bool IsPastHeading(float Current, float Desired, uint32_t Turn)
	{
		const bool bPastRight = std::abs(static_cast<double>(Current) - Desired) > 180.0
			? Desired > Current : Current > Desired;
		return Turn == MotionCommand::TurnRight ? bPastRight : !bPastRight;
	}

	static float AddHeading(float Bearing, float Offset)
	{
		const double Sum = static_cast<double>(Bearing) + Offset;
		return static_cast<float>(Sum >= 360.0 ? Sum - 360.0 : Sum);
	}

	void FMoveToManager::EmitMotion(EMoveToMotionChange Type, uint32_t Motion, float Rate, FMoveToStep& OutStep) const
	{
		OutStep.MotionChanges.push_back({Type, Motion, HoldKey, Rate});
	}

	void FMoveToManager::Reset(FMoveToStep& OutStep)
	{
		if (Command)
		{
			EmitMotion(EMoveToMotionChange::Stop, Command, 1.0f, OutStep);
		}
		if (TurnCommand)
		{
			EmitMotion(EMoveToMotionChange::Stop, TurnCommand, 1.0f, OutStep);
		}
		OutStep.bClearTarget |= TrackedTarget.has_value();
		*this = {};
	}

	void FMoveToManager::Complete(uint32_t Error, FMoveToStep& OutStep)
	{
		if (Error == 0 && (Move.Flags & StickAfterMove) && TrackedTarget)
		{
			OutStep.StickyTarget = FMoveToStickyTarget{
				TrackedTarget->TopLevelObjectId, TrackedTarget->Radius, TrackedTarget->Height};
		}
		Reset(OutStep);
		OutStep.TrackTarget.reset();
		EmitMotion(EMoveToMotionChange::StopCompletely, 0, 1.0f, OutStep);
		OutStep.Completion = Error;
	}

	FMoveToStep FMoveToManager::Start(const FMoveToMotion& Motion, const FMoveToActor& Actor,
		const FVector3& FallbackOrigin, const std::optional<FMoveToTarget>& Target)
	{
		FMoveToStep Step;
		Reset(Step);
		EmitMotion(EMoveToMotionChange::StopCompletely, 0, 1.0f, Step);
		bActive = true;
		Move = Motion;
		Speed = Motion.Speed;
		StartingOrigin = Actor.Origin;
		Step.FallbackRunRate = Motion.RunRate;
		if (Motion.TargetObjectId && Target && Target->TopLevelObjectId)
		{
			if (Target->TopLevelObjectId == Actor.ObjectId)
			{
				Complete(0, Step);
			}
			else
			{
				TrackedTarget = Target;
				Step.TrackTarget = Target->TopLevelObjectId;
				Step.bClearTarget = false;
				if (Target->Sample)
				{
					ReceiveTarget(Target->Sample, Actor, Step);
				}
			}
		}
		else
		{
			Move.Flags &= ~StickAfterMove;
			QueueMove({FallbackOrigin, FallbackOrigin}, Actor);
			BeginNode(Actor, Step);
		}
		return Step;
	}

	FMoveToStep FMoveToManager::Start(const FTurnToMotion& Motion, const FMoveToActor& Actor,
		const std::optional<FMoveToTarget>& Target)
	{
		FMoveToStep Step;
		Reset(Step);
		bActive = true;
		bTurningOnly = true;
		Speed = Motion.Speed;
		if (Motion.Flags & StopBeforeTurn)
		{
			EmitMotion(EMoveToMotionChange::StopCompletely, 0, 1.0f, Step);
		}
		if (Motion.Target && Target && Target->TopLevelObjectId)
		{
			if (Target->TopLevelObjectId == Actor.ObjectId)
			{
				Complete(0, Step);
			}
			else
			{
				TrackedTarget = Target;
				Step.TrackTarget = Target->TopLevelObjectId;
				Step.bClearTarget = false;
				if (Target->Sample)
				{
					ReceiveTarget(Target->Sample, Actor, Step);
				}
			}
		}
		else
		{
			Nodes.push_back({false, Motion.Target ? Motion.Target->FallbackHeading : Motion.DesiredHeading});
			BeginNode(Actor, Step);
		}
		return Step;
	}

	FMoveToStep FMoveToManager::ResumePosition(const FMoveToMotion& Motion, const FMoveToActor& Actor,
		const FVector3& Waypoint)
	{
		if (Motion.TargetObjectId)
		{
			return {};
		}
		// Build the same queue while deferring entry into the initial turn.
		FMoveToActor Deferred = Actor;
		Deferred.bMotionsPending = true;
		FMoveToStep Step = Start(Motion, Deferred, Waypoint);
		if (Nodes.size() >= 2 && Nodes[1].bMove)
		{
			Nodes.pop_front();
			BeginNode(Actor, Step);
		}
		return Step;
	}

	void FMoveToManager::QueueMove(const FMoveToTargetSample& Sample, const FMoveToActor& Actor)
	{
		ActualTarget = Sample.ActualOrigin;
		const float Initial = Bearing(Actor.Origin, Sample.PredictedOrigin);
		// Position requests queue their initial turn before the new distance flags take effect.
		const float Distance = TrackedTarget ? GetDistance(Actor)
			: static_cast<float>(MoveToLength(MoveToOffset(Actor.Origin, ActualTarget)));
		if (ChooseMoveToMotion(Move, Distance).Command)
		{
			Nodes.push_back({false, Initial});
			Nodes.push_back({true, 0.0f});
		}
		if (Move.Flags & TurnAfterMove)
		{
			Nodes.push_back({false, TrackedTarget
				? AddHeading(Initial, Move.DesiredHeading) : Move.DesiredHeading});
		}
	}

	void FMoveToManager::ReceiveTarget(const std::optional<FMoveToTargetSample>& Sample, const FMoveToActor& Actor,
		FMoveToStep& OutStep)
	{
		if (!Sample)
		{
			Complete(bInitializedTarget ? TargetLost : TargetUnavailable, OutStep);
			return;
		}
		if (bInitializedTarget)
		{
			if (!bTurningOnly)
			{
				ActualTarget = Sample->ActualOrigin;
				PreviousDistance = std::numeric_limits<float>::max();
				OriginalDistance = PreviousDistance;
				PreviousTime = Actor.Time;
				OriginalTime = Actor.Time;
			}
			return;
		}
		bInitializedTarget = true;
		if (bTurningOnly)
		{
			Nodes.push_back({false, Bearing(Actor.Origin, Sample->ActualOrigin)});
		}
		else
		{
			QueueMove(*Sample, Actor);
		}
		BeginNode(Actor, OutStep);
	}

	FMoveToStep FMoveToManager::UpdateTarget(uint32_t TopLevelObjectId, const std::optional<FMoveToTargetSample>& Sample,
		const FMoveToActor& Actor)
	{
		FMoveToStep Step;
		if (TrackedTarget && TrackedTarget->TopLevelObjectId == TopLevelObjectId)
		{
			ReceiveTarget(Sample, Actor, Step);
		}
		return Step;
	}

	void FMoveToManager::BeginNode(const FMoveToActor& Actor, FMoveToStep& OutStep, bool bAfterStop)
	{
		while (!Nodes.empty())
		{
			FNode& Node = Nodes.front();
			if (Node.bMove)
			{
				const float Distance = GetDistance(Actor);
				const FMoveToMotionChoice Choice = ChooseMoveToMotion(Move, Distance);
				if (Choice.Command)
				{
					Command = Choice.Command;
					HoldKey = Choice.HoldKey;
					bMovingAway = Choice.bMovingAway;
					PreviousDistance = Distance;
					OriginalDistance = Distance;
					PreviousTime = Actor.Time;
					OriginalTime = Actor.Time;
					EmitMotion(EMoveToMotionChange::Start, Command, Speed, OutStep);
					return;
				}
			}
			else
			{
				Node.bFollowsStop |= bAfterStop;
				if (Actor.bMotionsPending || (Node.bFollowsStop && Actor.bSequenceMotionPending))
				{
					return;
				}
				const double Delta = HeadingDifference(Node.Heading, Actor.Heading);
				if (Delta > MoveToEpsilon && Delta + MoveToEpsilon < 360.0)
				{
					Command = Delta <= 180.0 ? MotionCommand::TurnRight : MotionCommand::TurnLeft;
					PreviousHeading = static_cast<float>(Delta);
					EmitMotion(EMoveToMotionChange::Start, Command, Speed, OutStep);
					return;
				}
			}
			Nodes.pop_front();
		}
		Complete(0, OutStep);
	}

	float FMoveToManager::GetDistance(const FMoveToActor& Actor) const
	{
		const double Distance = MoveToLength(MoveToOffset(Actor.Origin, ActualTarget));
		if (!(Move.Flags & UseCylinders))
		{
			return static_cast<float>(Distance);
		}

		const float TargetRadius = TrackedTarget ? TrackedTarget->Radius : 0.0f;
		const float TargetHeight = TrackedTarget ? TrackedTarget->Height : 0.0f;
		const float Radial = static_cast<float>(Distance - (static_cast<double>(Actor.Radius) + TargetRadius));
		const double ActorZ = Actor.Origin.Z;
		const double TargetZ = ActualTarget.Z;
		const double Vertical = ActorZ > TargetZ ? ActorZ - (TargetZ + TargetHeight) : TargetZ - (ActorZ + Actor.Height);
		if (Vertical <= 0.0)
		{
			return Radial > 0.0f ? Radial : static_cast<float>(-std::hypot(Vertical, static_cast<double>(Radial)));
		}
		return static_cast<float>(Radial > 0.0f ? std::hypot(Vertical, static_cast<double>(Radial)) : Vertical);
	}

	bool FMoveToManager::MadeProgress(float Distance, double Time)
	{
		const double Elapsed = Time - PreviousTime;
		if (!(Elapsed > 1.0))
		{
			return true;
		}
		const double Delta = static_cast<double>(PreviousDistance) - Distance;
		if ((bMovingAway ? -Delta : Delta) / Elapsed < 0.25)
		{
			return false;
		}
		PreviousDistance = Distance;
		PreviousTime = Time;
		const double OriginalDelta = static_cast<double>(OriginalDistance) - Distance;
		return !((bMovingAway ? -OriginalDelta : OriginalDelta) / (Time - OriginalTime) < 0.25);
	}

	void FMoveToManager::AdvanceTurn(const FMoveToActor& Actor, FMoveToStep& OutStep)
	{
		if (!Command)
		{
			BeginNode(Actor, OutStep);
			return;
		}
		const float Desired = Nodes.front().Heading;
		if (IsPastHeading(Actor.Heading, Desired, Command))
		{
			FailedProgressTicks = 0;
			OutStep.Heading = Desired;
			EmitMotion(EMoveToMotionChange::Stop, Command, 1.0f, OutStep);
			Command = 0;
			Nodes.pop_front();
			if (Nodes.empty())
			{
				Complete(0, OutStep);
			}
			else
			{
				OutStep.Continuation = EMoveToContinuation::AfterTurnStop;
			}
			return;
		}
		double Progress = HeadingDifference(Actor.Heading, PreviousHeading);
		if (Command == MotionCommand::TurnLeft && Progress > MoveToEpsilon)
		{
			Progress = 360.0 - Progress;
		}
		PreviousHeading = Actor.Heading;
		if (Progress > MoveToEpsilon && Progress < 180.0)
		{
			FailedProgressTicks = 0;
		}
		else if (!Actor.bInterpolating && !Actor.bMotionsPending)
		{
			++FailedProgressTicks;
		}
	}

	void FMoveToManager::AdvanceMove(const FMoveToActor& Actor, FMoveToStep& OutStep)
	{
		uint32_t Auxiliary = 0;
		if (!Actor.bMotionsPending)
		{
			const bool bFaceAway = Command == MotionCommand::WalkBackwards ? !bMovingAway : bMovingAway;
			const float Aim = AddHeading(Bearing(Actor.Origin, ActualTarget), bFaceAway ? 180.0f : 0.0f);
			const double Delta = HeadingDifference(Aim, Actor.Heading);
			if (Delta > 20.0 && Delta < 340.0)
			{
				Auxiliary = Delta < 180.0 ? MotionCommand::TurnRight : MotionCommand::TurnLeft;
			}
		}
		if (Auxiliary != TurnCommand)
		{
			EmitMotion(Auxiliary ? EMoveToMotionChange::Start : EMoveToMotionChange::Stop,
				Auxiliary ? Auxiliary : TurnCommand, Speed, OutStep);
			TurnCommand = Auxiliary;
		}
		const float Distance = GetDistance(Actor);
		if (MadeProgress(Distance, Actor.Time))
		{
			FailedProgressTicks = 0;
			const bool bInside = bMovingAway ? Distance >= Move.MinimumDistance : Distance <= Move.DistanceToObject;
			if (bInside)
			{
				EmitMotion(EMoveToMotionChange::Stop, Command, Speed, OutStep);
				Command = 0;
				if (TurnCommand)
				{
					EmitMotion(EMoveToMotionChange::Stop, TurnCommand, Speed, OutStep);
					TurnCommand = 0;
				}
				Nodes.pop_front();
				if (!Nodes.empty() && !Nodes.front().bMove)
				{
					OutStep.Continuation = EMoveToContinuation::AfterForwardStop;
				}
				else
				{
					BeginNode(Actor, OutStep);
				}
			}
			else if (MoveToLength(MoveToOffset(StartingOrigin, Actor.Origin)) > Move.FailDistance)
			{
				Complete(FailDistanceExceeded, OutStep);
			}
		}
		else if (!Actor.bInterpolating && !Actor.bMotionsPending)
		{
			++FailedProgressTicks;
		}
		if (TrackedTarget)
		{
			const double Velocity = MoveToLength(Actor.Velocity);
			if (Velocity > 0.1 && std::abs(Distance / Velocity - Actor.TargetQuantum) > 1.0)
			{
				OutStep.TargetQuantum = Distance / Velocity;
			}
		}
	}

	FMoveToStep FMoveToManager::Advance(const FMoveToActor& Actor)
	{
		FMoveToStep Step;
		if (Actor.bHasContact && !Nodes.empty())
		{
			if (Nodes.front().bMove)
			{
				AdvanceMove(Actor, Step);
			}
			else
			{
				AdvanceTurn(Actor, Step);
			}
		}
		return Step;
	}

	FMoveToStep FMoveToManager::StartPendingTurn(const FMoveToActor& Actor)
	{
		FMoveToStep Step;
		if (!Command && !Nodes.empty() && !Nodes.front().bMove)
		{
			BeginNode(Actor, Step);
		}
		return Step;
	}

	FMoveToStep FMoveToManager::ContinueAfterStops(const FMoveToActor& Actor)
	{
		FMoveToStep Step;
		if (!Command && !Nodes.empty())
		{
			BeginNode(Actor, Step, true);
		}
		return Step;
	}

	FMoveToStep FMoveToManager::HitGround(const FMoveToActor& Actor)
	{
		FMoveToStep Step;
		if (bActive)
		{
			BeginNode(Actor, Step);
		}
		return Step;
	}

	FMoveToStep FMoveToManager::Cancel(uint32_t Error)
	{
		FMoveToStep Step;
		if (bActive)
		{
			Complete(Error, Step);
		}
		return Step;
	}
}
