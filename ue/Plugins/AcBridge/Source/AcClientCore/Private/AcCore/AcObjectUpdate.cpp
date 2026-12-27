#include "AcCore/AcObjectUpdate.h"

#include "AcCore/AcObjectPositionConstraints.h"
#include "AcCore/AcRemotePositionManager.h"
#include "AcObjectFrame.h"
#include <cmath>
#include <iterator>

namespace AcCore
{
	static constexpr uint32_t StaticPhysics = 0x1;
	static constexpr uint32_t FaceDisplacement = 0x100;
	static constexpr uint32_t PathClipped = 0x200;
	static constexpr uint32_t Gravity = 0x400;
	static constexpr uint32_t DisableMotionIntegration = 0x4000;
	static constexpr uint32_t Inelastic = 1u << 17;
	static constexpr uint32_t EdgeSlide = 1u << 22;
	static constexpr uint32_t SlidingPhysics = 1u << 23;
	static constexpr uint32_t SkipObjectUpdate = 1u << 24;

	using ObjectFrame::GetOffset;
	using ObjectFrame::LengthSquared;
	using ObjectFrame::ScaleVector;

	static bool AreOriginsEqual(const FDatVector& Left, const FDatVector& Right)
	{
		return std::abs(static_cast<double>(Left.X) - Right.X) <= ObjectFrame::Epsilon
			&& std::abs(static_cast<double>(Left.Y) - Right.Y) <= ObjectFrame::Epsilon
			&& std::abs(static_cast<double>(Left.Z) - Right.Z) <= ObjectFrame::Epsilon;
	}

	static bool IsGrounded(const FObjectUpdateState& State)
	{
		return State.Contact && State.bWalkable && (State.PhysicsFlags & SlidingPhysics) == 0;
	}

	static void ApplyFriction(FObjectUpdateState& State, const FObjectUpdateBody& Body, float SpeedSquared,
		float Seconds)
	{
		if (!State.bWalkable || !State.Contact)
		{
			return;
		}
		const FDatVector& Normal = State.Contact->Plane.Normal;
		FDatVector& Velocity = State.Velocity;
		const float NormalSpeed = static_cast<float>(static_cast<double>(Normal.X) * Velocity.X
			+ static_cast<double>(Normal.Y) * Velocity.Y + static_cast<double>(Normal.Z) * Velocity.Z);
		if (NormalSpeed >= 0.25f)
		{
			return;
		}
		Velocity = {
			static_cast<float>(Velocity.X - static_cast<double>(NormalSpeed) * Normal.X),
			static_cast<float>(Velocity.Y - static_cast<double>(NormalSpeed) * Normal.Y),
			static_cast<float>(Velocity.Z - static_cast<double>(NormalSpeed) * Normal.Z),
		};
		float Friction = Body.Friction;
		if (State.PhysicsFlags & SlidingPhysics)
		{
			if (SpeedSquared < 1.5625f)
			{
				Friction = 1.0f;
			}
			else if (SpeedSquared >= 6.25f && Normal.Z < 0.984807753012208)
			{
				Friction = 0.2f;
			}
		}
		Velocity = ScaleVector(Velocity, std::pow(1.0 - Friction, static_cast<double>(Seconds)));
	}

	static void Integrate(FObjectUpdateState& State, const FObjectUpdateBody& Body, float Seconds,
		FDatFrame& Target)
	{
		const double Time = Seconds;
		const float GravityAcceleration = (State.PhysicsFlags & Gravity) && !IsGrounded(State) ? -9.8f : 0.0f;
		float SpeedSquared = static_cast<float>(LengthSquared(State.Velocity));
		if (SpeedSquared > 0.0f)
		{
			if (SpeedSquared > 2500.0f)
			{
				State.Velocity = ScaleVector(State.Velocity, 50.0 / std::sqrt(LengthSquared(State.Velocity)));
				SpeedSquared = 2500.0f;
			}
			ApplyFriction(State, Body, SpeedSquared, Seconds);
			if (static_cast<double>(SpeedSquared) - 0.0625 < ObjectFrame::Epsilon)
			{
				State.Velocity = {};
			}
			Target.Origin.X = static_cast<float>(State.Velocity.X * Time + Target.Origin.X);
			Target.Origin.Y = static_cast<float>(State.Velocity.Y * Time + Target.Origin.Y);
			Target.Origin.Z = static_cast<float>(State.Velocity.Z * Time + 0.5 * GravityAcceleration * Time * Time
				+ Target.Origin.Z);
		}
		else if (State.bWalkable && !State.bHasMovementManager)
		{
			State.bActive = false;
		}
		State.Velocity.Z = static_cast<float>(State.Velocity.Z + GravityAcceleration * Time);
		ObjectFrame::RotateWorld(Target, ScaleVector(State.Omega, Time));
	}

	static FDatSphere OrientSphere(const FDatSphere& Sphere, const FDatFrame& Frame, float Scale)
	{
		return {ObjectFrame::Rotate(Frame, ScaleVector(Sphere.Center, Scale)), Sphere.Radius * Scale};
	}

	static double NormalSpeed(const FDatVector& Velocity, const FDatVector& Normal)
	{
		return (static_cast<double>(Velocity.Z) * Normal.Z + static_cast<double>(Velocity.Y) * Normal.Y)
			+ static_cast<double>(Velocity.X) * Normal.X;
	}

	static void ApplyCollisionFeedback(FObjectUpdateState& State, const FObjectUpdateBody& Body,
		const FSphereTransitionResult& Sweep, bool bWasWalkable)
	{
		State.SlidingNormal = Sweep.SlidingNormal;
		State.StationaryFallFrames = Sweep.StationaryFallFrames < 3 ? Sweep.StationaryFallFrames : 0;
		if (Sweep.bClearedVelocity)
		{
			if (!AreOriginsEqual(State.Velocity, {}))
			{
				State.Velocity = {};
			}
			if ((State.PhysicsFlags & StaticPhysics) == 0)
			{
				State.bActive = true;
			}
		}
		if (Sweep.StationaryFallFrames >= 2)
		{
			State.Velocity = {};
		}
		else if (Sweep.CollisionNormal && (!bWasWalkable || !Sweep.bWalkable || (State.PhysicsFlags & SlidingPhysics)))
		{
			if (State.PhysicsFlags & Inelastic)
			{
				State.Velocity = {};
				return;
			}
			const FDatVector& Normal = *Sweep.CollisionNormal;
			FDatVector& Velocity = State.Velocity;
			const double Along = NormalSpeed(Velocity, Normal);
			if (Along < 0)
			{
				const double Correction = -(1.0 + Body.Elasticity) * Along;
				Velocity.X = static_cast<float>(Velocity.X + Correction * Normal.X);
				Velocity.Y += static_cast<float>(Correction * Normal.Y);
				Velocity.Z += static_cast<float>(Correction * Normal.Z);
			}
		}
	}

	/**
	 * #7283 motion debug: the object a collision at Position resolved against, the nearest one on the far side of
	 * the collision normal. The sweep does not report it; this is for the debug view, not for physics.
	 */
	static const FTransitionCollisionObject* FindCollisionObject(const FSphereTransitionWorld& World,
		const FTransitionPosition& Position, const FDatVector& Normal, uint32_t MovingObjectId)
	{
		const std::vector<FTransitionCollisionObject>* Objects = World.FindCollisionObjects(Position.CellId);
		if (!Objects)
		{
			return nullptr;
		}
		const FTransitionCollisionObject* Nearest = nullptr;
		double NearestDistance = 3.0;
		for (const FTransitionCollisionObject& Object : *Objects)
		{
			if (!Object.ObjectId || Object.ObjectId == MovingObjectId)
			{
				continue;
			}
			const FDatVector Offset = GetOffset(Position, {Object.CellId, Object.Position.Origin});
			const double Distance = std::hypot(static_cast<double>(Offset.X), static_cast<double>(Offset.Y));
			const double Facing = static_cast<double>(Offset.X) * Normal.X + static_cast<double>(Offset.Y) * Normal.Y;
			if (Facing < 0.0 && Distance < NearestDistance)
			{
				Nearest = &Object;
				NearestDistance = Distance;
			}
		}
		return Nearest;
	}

	static void RecordCollisionPush(const FSphereTransitionWorld& World, const FObjectUpdateBody& Body,
		const FTransitionPosition& Intended, const FTransitionPosition& Resolved, const FDatVector& Normal,
		FObjectUpdateResult& OutResult)
	{
		const FDatVector Push = GetOffset(Intended, Resolved);
		OutResult.CollisionPush.X += Push.X;
		OutResult.CollisionPush.Y += Push.Y;
		// A grazing contact (ground, a step) barely moves it; name an object only for a real push.
		if (const FTransitionCollisionObject* Object = std::hypot(static_cast<double>(Push.X),
			static_cast<double>(Push.Y)) > 0.01 ? FindCollisionObject(World, Resolved, Normal, Body.ObjectId) : nullptr)
		{
			OutResult.CollisionObjectId = Object->ObjectId;
		}
	}

	/**
	 * #7283 ServerGuided: a block by a creature that is not a player, pushing the object away from where the server
	 * has it, is the client fighting the server's path; such a sweep is run again passing through creatures.
	 */
	static bool IsBlockAgainstServer(const FSphereTransitionWorld& World, const FObjectUpdateBody& Body,
		const FTransitionPosition& Start, const FTransitionPosition& Intended, const FSphereTransitionResult& Sweep,
		const FTransitionPosition& Server)
	{
		const FTransitionPosition Resolved = Sweep.bSucceeded ? Sweep.Position : Start;
		const FDatVector Push = GetOffset(Intended, Resolved);
		if (!Sweep.CollisionNormal || std::hypot(static_cast<double>(Push.X), static_cast<double>(Push.Y)) <= 0.005)
		{
			return false;
		}
		const FTransitionCollisionObject* Object = FindCollisionObject(World, Resolved, *Sweep.CollisionNormal,
			Body.ObjectId);
		const FDatVector ToServer = GetOffset(Start, Server);
		return Object && IsNonPlayerCreature(*Object) &&
			static_cast<double>(Push.X) * ToServer.X + static_cast<double>(Push.Y) * ToServer.Y < 0.0;
	}

	static void CommitFrame(FObjectUpdateState& State, const FObjectUpdateBody& Body,
		const FSphereTransitionWorld& World, float Seconds, FDatFrame Target,
		const FObjectUpdateInput& UpdateInput, FObjectUpdateResult& OutResult)
	{
		const FTransitionPosition Start{State.CellId, State.Frame.Origin};
		Target.Origin.X += UpdateInput.SeparationVelocity.X * Seconds;
		Target.Origin.Y += UpdateInput.SeparationVelocity.Y * Seconds;
		const FDatVector PreviousVelocity = State.CachedVelocity;
		State.CachedVelocity = {};
		if (Body.Sphere && !AreOriginsEqual(Start.Origin, Target.Origin))
		{
			const FTransitionPosition End{State.CellId, Target.Origin};
			if (State.PhysicsFlags & FaceDisplacement)
			{
				ObjectFrame::SetFacing(Target, GetOffset(Start, End));
			}
			else if ((State.PhysicsFlags & SlidingPhysics) && !AreOriginsEqual({}, State.Velocity))
			{
				const float Up = ObjectFrame::Rotate(Target, {0, 1, 0}).Z;
				const double Direction = std::atan2(static_cast<double>(State.Velocity.Y),
					static_cast<double>(State.Velocity.X));
				ObjectFrame::SetFacing(Target, {static_cast<float>(std::cos(Direction)),
					static_cast<float>(std::sin(Direction)), Up});
			}
			FSphereTransitionInput Input{};
			Input.MovingObjectId = Body.ObjectId;
			Input.MovingDescriptionFlags = Body.DescriptionFlags;
			Input.Start = Start;
			Input.Target = End;
			Input.Sphere = OrientSphere(*Body.Sphere, Target, Body.Scale);
			if (Body.SecondarySphere)
			{
				Input.SecondarySphere = OrientSphere(*Body.SecondarySphere, Target, Body.Scale);
			}
			if (State.Contact && NormalSpeed(State.Velocity, State.Contact->Plane.Normal) > ObjectFrame::Epsilon)
			{
				Input.LastContact = State.Contact;
			}
			else
			{
				Input.Contact = State.Contact;
			}
			Input.StepUpHeight = Body.StepUpHeight * Body.Scale;
			Input.StepDownHeight = Body.StepDownHeight * Body.Scale;
			Input.SlidingNormal = State.SlidingNormal;
			Input.StationaryFallFrames = State.StationaryFallFrames;
			Input.bGravity = (State.PhysicsFlags & Gravity) != 0;
			Input.bMissile = (State.PhysicsFlags & ObjectPhysics::Missile) != 0;
			Input.bMovingEthereal = (State.PhysicsFlags & ObjectPhysics::Ethereal) != 0;
			Input.bAllowStepDown = !Input.bMissile;
			Input.bAllowEntireWater = Input.bMissile;
			Input.bAvoidCliffs = (State.PhysicsFlags & EdgeSlide) != 0;
			Input.CheckHouseEntry = UpdateInput.CheckHouseEntry ? &UpdateInput.CheckHouseEntry : nullptr;
			Input.PreviousVelocity = PreviousVelocity;
			Input.bIgnoreNonPlayerCreatures = UpdateInput.CreatureCollision == ECreatureCollision::Ignore;
			FSphereTransitionResult Sweep = World.Sweep(Input);
			if (UpdateInput.CreatureCollision == ECreatureCollision::ServerGuided && UpdateInput.ServerHint &&
				IsBlockAgainstServer(World, Body, Start, End, Sweep, *UpdateInput.ServerHint))
			{
				Input.bIgnoreNonPlayerCreatures = true;
				Sweep = World.Sweep(Input);
			}
			if (Sweep.CollisionNormal)
			{
				RecordCollisionPush(World, Body, End, Sweep.bSucceeded ? Sweep.Position : Start, *Sweep.CollisionNormal,
					OutResult);
			}
			if (Sweep.bSucceeded)
			{
				const bool bWasWalkable = State.bWalkable;
				State.CellId = Sweep.Position.CellId;
				State.Contact = Sweep.Contact;
				State.bWalkable = Sweep.bWalkable;
				State.CachedVelocity = ScaleVector(GetOffset(Start, Sweep.Position), 1.0f / Seconds);
				if (IsGrounded(State))
				{
					State.Omega = {};
				}
				Target.Origin = Sweep.Position.Origin;
				State.Frame = Target;
				if (bWasWalkable != State.bWalkable && UpdateInput.WalkabilityChanged)
				{
					UpdateInput.WalkabilityChanged();
				}
				if (Sweep.bMissileImpact)
				{
					State.PhysicsFlags &= ~(ObjectPhysics::Missile | FaceDisplacement | PathClipped);
				}
				ApplyCollisionFeedback(State, Body, Sweep, bWasWalkable);
				return;
			}
		}
		else if (!Body.Sphere && State.bWalkable && !State.bHasMovementManager)
		{
			State.bActive = false;
		}
		Target.Origin = Start.Origin;
		State.Frame = Target;
	}

	FObjectUpdateResult AdvanceObject(FObjectUpdateState& State, const FObjectUpdateBody& Body,
		const FSphereTransitionWorld& World, double Now, const FObjectUpdateInput& Input)
	{
		FObjectUpdateResult Result{};
		if (State.bParented || !State.bCellResolved || (State.PhysicsFlags & SkipObjectUpdate))
		{
			State.bActive = false;
			Result.Gate = State.bParented ? EMotionStepGate::Parented
				: (!State.bCellResolved ? EMotionStepGate::CellUnresolved : EMotionStepGate::Frozen);
			return Result;
		}
		if (Input.Player)
		{
			const FDatVector Offset = GetOffset(*Input.Player, {State.CellId, State.Frame.Origin});
			if (Input.bDistanceGated && LengthSquared(Offset) > 96.0 * 96.0)
			{
				State.bActive = false;
			}
			else if (!State.bActive && (State.PhysicsFlags & StaticPhysics) == 0)
			{
				State.bActive = true;
				State.UpdateTime = Now;
			}
		}
		double Remaining = Now - State.UpdateTime;
		if (!std::isfinite(Remaining) || Remaining < ObjectFrame::Epsilon || Remaining > 2.0)
		{
			State.UpdateTime = Now;
			Result.Gate = EMotionStepGate::TimeGap;
			return Result;
		}
		const auto AdvanceStep = [&](double Step)
		{
			State.UpdateTime += Step;
			if (!State.bActive)
			{
				Result.Gate = EMotionStepGate::Inactive;
				return;
			}
			++Result.Substeps;
			Result.Gate = (State.PhysicsFlags & DisableMotionIntegration) ? EMotionStepGate::Hidden : EMotionStepGate::Stepped;
			const float Seconds = static_cast<float>(Step);
			FDatFrame Local = ObjectFrame::Identity;
			if (Input.Motion && (State.PhysicsFlags & DisableMotionIntegration) == 0)
			{
				std::vector<FMotionAdvanceEvent> Events = Input.Motion->Advance(Seconds, Input.FindAnimation, &Local);
				Result.MotionEvents.insert(Result.MotionEvents.end(), std::make_move_iterator(Events.begin()),
					std::make_move_iterator(Events.end()));
				Local.Origin = State.bWalkable ? ScaleVector(Local.Origin, Body.Scale) : FDatVector{};
				if (Input.MotionOriginScale)
				{
					const float Share = Input.MotionOriginScale();
					Local.Origin.X *= Share;
					Local.Origin.Y *= Share;
				}
			}
			if (Input.RemotePosition)
			{
				Input.RemotePosition->AdjustOffset(State, Seconds, Input.AdjustedMaxMotionSpeed.value_or(Input.MaxMotionSpeed),
					Input.Constraints && Input.Constraints->HasStickyTarget(), Local);
			}
			if (Input.Constraints)
			{
				Input.Constraints->AdjustOffset(State, Input.FindStickyTarget, Body.Radius * Body.Scale,
					Input.MaxMotionSpeed, Seconds, Local);
			}
			FDatFrame Target = ObjectFrame::Combine(State.Frame, Local);
			if ((State.PhysicsFlags & DisableMotionIntegration) == 0)
			{
				Integrate(State, Body, Seconds, Target);
			}
				CommitFrame(State, Body, World, Seconds, Target, Input, Result);
			if (Input.AdvanceMovement)
			{
				Input.AdvanceMovement();
			}
			if (Input.RemotePosition)
			{
				const bool bWasWalkable = State.bWalkable;
				Input.RemotePosition->FinishSubstep(State);
				if (bWasWalkable != State.bWalkable && Input.WalkabilityChanged)
				{
					Input.WalkabilityChanged();
				}
			}
			if (Input.Constraints)
			{
				Input.Constraints->FinishSubstep(Now);
			}
		};
		constexpr double Quantum = 0.2;
		if (Remaining >= Quantum)
		{
			do
			{
				AdvanceStep(Quantum);
				Remaining -= Quantum;
			} while (Remaining > Quantum);
			if (Remaining <= 1.0 / 30.0)
			{
				return Result;
			}
		}
		AdvanceStep(Remaining);
		return Result;
	}
}
