#include "AcCore/AcRemotePositionManager.h"

#include "AcCore/AcCreateObject.h"
#include "AcCore/AcObjectPositionConstraints.h"
#include "AcObjectFrame.h"
#include <cmath>
#include <utility>

namespace AcCore
{
	static constexpr float NearDistance = 0.05f;
	static constexpr uint32_t SnapAfterFailures = 4;
	static constexpr uint32_t StaticPhysics = 0x1;

	bool ShouldForceObjectPlacement(const FPublicWeenieDesc& Description, uint32_t StorageClassId)
	{
		constexpr uint32_t CorpseFlag = 0x2000;
		return (Description.HookType != 0 && Description.HookItemTypes != 0)
			|| (StorageClassId != 0 && Description.WeenieClassId == StorageClassId)
			|| (Description.DescriptionFlags & CorpseFlag) != 0;
	}

	static bool IsNewerStamp(uint16_t Stamp, uint16_t Previous)
	{
		const int32_t Delta = static_cast<int32_t>(Stamp) - Previous;
		return std::abs(Delta) < 32768 ? Delta > 0 : Delta < 0;
	}

	static float Distance(const FObjectLocation& Start, const FObjectLocation& End)
	{
		return static_cast<float>(std::sqrt(ObjectFrame::LengthSquared(
			ObjectFrame::GetOffset({Start.CellId, Start.Frame.Origin}, {End.CellId, End.Frame.Origin}))));
	}

	FRemotePositionManager::FRemotePositionManager(FRemotePositionTimestamps InTimestamps,
		FObjectPlacementResolver InResolvePlacement)
		: Timestamps(InTimestamps)
	{
		if (InResolvePlacement)
		{
			ResolvePlacement = [Resolver = std::move(InResolvePlacement)](const FObjectLocation& Target,
				const FObjectUpdateState&) { return Resolver(Target); };
		}
	}

	FRemotePositionManager::FRemotePositionManager(FRemotePositionTimestamps InTimestamps,
		const FSphereTransitionWorld& World, FObjectUpdateBody Body, bool bInForcePlacement)
		: FRemotePositionManager(InTimestamps, [&World]() { return &World; }, Body, bInForcePlacement)
	{
	}

	FRemotePositionManager::FRemotePositionManager(FRemotePositionTimestamps InTimestamps,
		FResidentWorldLookup FindWorld, FObjectUpdateBody Body, bool bInForcePlacement)
		: Timestamps(InTimestamps), ResolvePlacement([FindWorld = std::move(FindWorld), Body, bInForcePlacement]
			(const FObjectLocation& Target, const FObjectUpdateState& State)
		{
			const FSphereTransitionWorld* World = FindWorld();
			return World ? ResolveObjectPlacement(*World, Target, Body, State.PhysicsFlags, bInForcePlacement)
				: FSphereTransitionResult{};
		}), bForcePlacement(bInForcePlacement)
	{
	}

	FSphereTransitionResult ResolveObjectPlacement(const FSphereTransitionWorld& World, const FObjectLocation& Target,
		const FObjectUpdateBody& Body, uint32_t PhysicsFlags, bool bForcePlacement)
	{
		FSpherePlacementInput Placement{};
		Placement.MovingObjectId = Body.ObjectId;
		Placement.MovingDescriptionFlags = Body.DescriptionFlags;
		Placement.Destination = {Target.CellId, Target.Frame.Origin};
		Placement.bAllowStepDown = (PhysicsFlags & ObjectPhysics::Missile) == 0;
		Placement.bEtherealMissile = !Placement.bAllowStepDown && (PhysicsFlags & ObjectPhysics::Ethereal) != 0;
		Placement.StepDownHeight = Body.StepDownHeight * Body.Scale;
		const auto OrientSphere = [&](const FDatSphere& Sphere)
		{
			return FDatSphere{ObjectFrame::Rotate(Target.Frame,
				ObjectFrame::ScaleVector(Sphere.Center, Body.Scale)), Sphere.Radius * Body.Scale};
		};
		if (Body.Sphere)
		{
			Placement.Sphere = OrientSphere(*Body.Sphere);
			if (Body.SecondarySphere)
			{
				Placement.SecondarySphere = OrientSphere(*Body.SecondarySphere);
			}
		}
		else
		{
			Placement.Sphere.Center = ObjectFrame::Rotate(Target.Frame, Placement.Sphere.Center);
		}
		if (bForcePlacement)
		{
			FSphereTransitionResult Result{};
			Result.Position = World.ResolvePlacementDestination(Placement.Destination, Placement.Sphere.Center,
				&Result.MissingDestination);
			Result.bSucceeded = Result.Position.CellId != 0;
			return Result;
		}
		return World.Place(Placement);
	}

	void FRemotePositionManager::StopInterpolating()
	{
		Queue.clear();
		FailedTarget.reset();
		Frames = 0;
		ProgressTime = 0.0f;
		FailedNodes = 0;
		OriginalDistance = 999999.0f;
	}

	FSphereTransitionResult FRemotePositionManager::Place(FObjectUpdateState& State,
		const FObjectLocation& Target) const
	{
		if (!ResolvePlacement)
		{
			return {};
		}
		const FSphereTransitionResult Result = ResolvePlacement(Target, State);
		if (!Result.bSucceeded)
		{
			return Result;
		}
		if (Result.Position.CellId == 0)
		{
			return {};
		}
		State.CellId = Result.Position.CellId;
		State.bCellResolved = true;
		State.Frame = Target.Frame;
		State.Frame.Origin = Result.Position.Origin;
		if (bForcePlacement)
		{
			return Result;
		}
		State.Contact = Result.Contact;
		State.bWalkable = Result.bWalkable;
		State.SlidingNormal = Result.SlidingNormal;
		State.StationaryFallFrames = 0;
		if (State.Contact && State.bWalkable && (State.PhysicsFlags & (1u << 23)) == 0)
		{
			State.Omega = {};
		}
		return Result;
	}

	ERemotePositionUpdate FRemotePositionManager::PlaceDirect(FObjectUpdateState& State,
		const FObjectLocation& Target, bool bTeleport)
	{
		const FSphereTransitionResult Result = Place(State, Target);
		bAwaitingCell = Result.MissingDestination.has_value();
		if (bAwaitingCell)
		{
			State.CellId = Result.MissingDestination->CellId;
			State.Frame = Target.Frame;
			State.Frame.Origin = Result.MissingDestination->Origin;
			State.bCellResolved = false;
			State.bActive = false;
			return ERemotePositionUpdate::AwaitingCell;
		}
		if (!Result.bSucceeded)
		{
			return ERemotePositionUpdate::PlacementFailed;
		}
		return bTeleport ? ERemotePositionUpdate::Teleported : ERemotePositionUpdate::Placed;
	}

	std::optional<ERemotePositionUpdate> FRemotePositionManager::RetryLostPosition(FObjectUpdateState& State, double Now)
	{
		if (!bAwaitingCell)
		{
			return std::nullopt;
		}
		const ERemotePositionUpdate Result = PlaceDirect(State, {State.CellId, State.Frame}, false);
		if (Result != ERemotePositionUpdate::AwaitingCell)
		{
			State.UpdateTime = Now;
			State.bActive = (State.PhysicsFlags & StaticPhysics) == 0;
		}
		return Result;
	}

	ERemotePositionUpdate FRemotePositionManager::ApplyPosition(FObjectUpdateState& State,
		const FPositionPack& Pack, float PlayerDistance, bool bMovingTo, FObjectPositionConstraints* Constraints)
	{
		if (Pack.InstanceTimestamp != Timestamps.Instance || !IsNewerStamp(Pack.PositionTimestamp, Timestamps.Position)
			|| IsNewerStamp(Timestamps.Teleport, Pack.TeleportTimestamp))
		{
			return ERemotePositionUpdate::Stale;
		}
		Timestamps.Position = Pack.PositionTimestamp;
		bAwaitingCell = false;
		State.bParented = false;
		const FObjectLocation Target{Pack.CellId, {{Pack.Origin.X, Pack.Origin.Y, Pack.Origin.Z},
			Pack.Rotation.W, Pack.Rotation.X, Pack.Rotation.Y, Pack.Rotation.Z}};
		const bool bTeleport = IsNewerStamp(Pack.TeleportTimestamp, Timestamps.Teleport) || !State.bCellResolved;
		if (!bTeleport && !Pack.bHasContact)
		{
			return ERemotePositionUpdate::NoCorrection;
		}
		if (bTeleport)
		{
			Timestamps.Teleport = Pack.TeleportTimestamp;
			if (Constraints)
			{
				Constraints->OnTeleport();
			}
		}

		ERemotePositionUpdate Result = ERemotePositionUpdate::PlacementFailed;
		if (!bTeleport && PlayerDistance < 96.0f)
		{
			Result = QueuePosition(State, Target, bMovingTo);
		}
		else
		{
			StopInterpolating();
			Result = PlaceDirect(State, Target, bTeleport);
		}
		if (Constraints && (State.bCellResolved || Result == ERemotePositionUpdate::AwaitingCell))
		{
			Constraints->ConstrainTo(State, {State.CellId, State.Frame.Origin});
		}
		return Result;
	}

	bool FRemotePositionManager::ApplyVector(FObjectUpdateState& State, const FVectorUpdate& Message, double Now)
	{
		if (Message.InstanceTimestamp != Timestamps.Instance || !IsNewerStamp(Message.VectorTimestamp, Timestamps.Vector))
		{
			return false;
		}
		Timestamps.Vector = Message.VectorTimestamp;
		State.Velocity = {Message.Velocity.X, Message.Velocity.Y, Message.Velocity.Z};
		const double SpeedSquared = ObjectFrame::LengthSquared(State.Velocity);
		if (SpeedSquared > 2500.0)
		{
			State.Velocity = ObjectFrame::ScaleVector(State.Velocity, 50.0 / std::sqrt(SpeedSquared));
		}
		State.Omega = {Message.AngularVelocity.X, Message.AngularVelocity.Y, Message.AngularVelocity.Z};
		if (!State.bActive && (State.PhysicsFlags & StaticPhysics) == 0)
		{
			State.bActive = true;
			State.UpdateTime = Now;
		}
		return true;
	}

	ERemotePositionUpdate FRemotePositionManager::QueuePosition(FObjectUpdateState& State, FObjectLocation Target,
		bool bMovingTo)
	{
		const FObjectLocation Current{State.CellId, State.Frame};
		const float SnapDistance = (State.CellId & 0xffffu) < 0x100u ? 100.0f : 20.0f;
		if (Distance(Queue.empty() ? Current : Queue.back(), Target) > SnapDistance)
		{
			FailedNodes = SnapAfterFailures;
		}
		else
		{
			if (Distance(Current, Target) <= NearDistance)
			{
				if (!bMovingTo)
				{
					ObjectFrame::CopyHeading(State.Frame, Target.Frame);
				}
				StopInterpolating();
				return bMovingTo ? ERemotePositionUpdate::NoCorrection : ERemotePositionUpdate::Heading;
			}
			while (!Queue.empty() && Distance(Queue.back(), Target) < NearDistance)
			{
				Queue.pop_back();
			}
			while (Queue.size() >= 20u)
			{
				Queue.pop_front();
			}
			bKeepHeading = bMovingTo;
		}
		if (bKeepHeading)
		{
			ObjectFrame::CopyHeading(Target.Frame, State.Frame);
		}
		Queue.push_back(Target);
		return ERemotePositionUpdate::Queued;
	}

	void FRemotePositionManager::CompleteHead(const FObjectUpdateState& State, bool bSucceeded)
	{
		const FObjectLocation Departing = Queue.front();
		Queue.pop_front();
		Frames = 0;
		ProgressTime = 0.0f;
		if (!Queue.empty())
		{
			OriginalDistance = Distance({State.CellId, State.Frame}, Queue.front());
		}
		else if (bSucceeded)
		{
			StopInterpolating();
		}
		else
		{
			OriginalDistance = 999999.0f;
			FailedTarget = Departing;
		}
	}

	void FRemotePositionManager::AdjustOffset(const FObjectUpdateState& State, float Seconds, float MaxMotionSpeed,
		bool bTrackingStickyTarget, FDatFrame& OutOffset)
	{
		if (Queue.empty() || !State.Contact)
		{
			return;
		}
		const FObjectLocation Current{State.CellId, State.Frame};
		const FObjectLocation& Target = Queue.front();
		const float Remaining = Distance(Current, Target);
		if (Remaining < NearDistance)
		{
			CompleteHead(State, true);
			return;
		}

		float Speed = MaxMotionSpeed * 2.0f;
		if (Speed < ObjectFrame::Epsilon)
		{
			Speed = 7.5f;
		}
		ProgressTime += Seconds;
		if (++Frames > 4)
		{
			const float Progress = OriginalDistance - Remaining;
			if (!bTrackingStickyTarget && (Progress < ObjectFrame::Epsilon || (Progress / ProgressTime) / Speed < 0.3f))
			{
				const bool bCloseEnough = Remaining < 0.2f;
				FailedNodes += bCloseEnough ? 0u : 1u;
				CompleteHead(State, bCloseEnough);
				return;
			}
			Frames = 0;
			ProgressTime = 0.0f;
			OriginalDistance = Remaining;
		}

		const FDatVector Offset = ObjectFrame::GetOffset({Current.CellId, Current.Frame.Origin},
			{Target.CellId, Target.Frame.Origin});
		FDatFrame Local = ObjectFrame::Relative(Current.Frame, Target.Frame, Offset);
		const float Distance = static_cast<float>(std::sqrt(ObjectFrame::LengthSquared(Local.Origin)));
		if (Distance <= NearDistance)
		{
			CompleteHead(State, true);
		}
		const float Step = Speed * Seconds;
		if (Step < Distance)
		{
			Local.Origin = ObjectFrame::ScaleVector(Local.Origin, Step / Distance);
		}
		if (bKeepHeading)
		{
			ObjectFrame::CopyHeading(Local, ObjectFrame::Identity);
		}
		OutOffset = Local;
	}

	void FRemotePositionManager::FinishSubstep(FObjectUpdateState& State)
	{
		const FObjectLocation* Target = nullptr;
		if (FailedNodes >= SnapAfterFailures && !Queue.empty())
		{
			Target = &Queue.back();
		}
		else if (FailedNodes > 0 && Queue.empty() && FailedTarget)
		{
			Target = &*FailedTarget;
		}
		if (Target && Place(State, *Target).bSucceeded)
		{
			StopInterpolating();
		}
	}
}
