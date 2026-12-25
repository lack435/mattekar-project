#include "AcPhysicsShadowRemote.h"

#include "AcObjectFrame.h"
#include "AcRemoteMovementScene.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace AcCore
{
	static constexpr double RadiansPerDegree = 0.017453292519943295;
	static constexpr uint32_t Gravity = 0x400;
	static constexpr uint32_t CreatureItemType = 0x10;
	static constexpr uint32_t MotionActionBit = 0x10000000;

	static FDatVector ToDat(const FVector3& Vector)
	{
		return {Vector.X, Vector.Y, Vector.Z};
	}

	static FRawMotionState ToRawMoveToMotion(const FMoveToMotionChange& Change, bool bTurn)
	{
		FRawMotionState Raw{};
		Raw.CurrentHoldKey = Change.HoldKey;
		Raw.ForwardCommand = bTurn ? MotionCommand::Ready : Change.Command;
		Raw.ForwardSpeed = Change.Rate;
		Raw.TurnCommand = bTurn ? Change.Command : 0u;
		Raw.TurnSpeed = Change.Rate;
		return Raw;
	}

	static bool IsNewer(uint16_t Candidate, uint16_t Current)
	{
		const int32_t Delta = static_cast<int32_t>(Candidate) - Current;
		return std::abs(Delta) < 32768 ? Delta > 0 : Delta < 0;
	}

	FPhysicsShadowRemote::FPhysicsShadowRemote(FPlayerMovementDat& InDat, const FCreateObject& Description, double Time,
		FRemoteMovementScene& InScene)
		: Dat(InDat), Scene(InScene), Position({}, {})
	{
		const FPhysicsDesc& Physics = Description.Physics;
		Id = Description.ObjectId;
		SetupId = Physics.SetupId;
		Instance = Physics.Timestamps[8];
		MovementStamp = Physics.Timestamps[1];
		StateStamp = Physics.Timestamps[2];
		ServerControlStamp = Physics.Timestamps[5];
		Object.PhysicsFlags = Physics.State;
		bLightingRequested = (Physics.State & ObjectPhysics::LightingOn) != 0;
		bHasBeenMissile = (Physics.State & ObjectPhysics::Missile) != 0;
		bIsCreature = (Description.Weenie.ItemType & CreatureItemType) != 0;
		bDescriptionSetsScale = (Physics.Flags & PhysicsDescFlags::HasScale) != 0;
		Object.UpdateTime = Time;
		Object.bParented = Physics.Parent.ObjectId != 0;
		Object.bHasMovementManager = Physics.DecodedMovement.has_value();
		Object.Velocity = ToDat(Physics.Velocity);
		Object.Omega = ToDat(Physics.Omega);
		Object.CellId = Physics.Position.CellId;
		bAwaitedInitialCell = !Dat.HasResidentCell(Object.CellId) || Object.bParented;
		const FQuaternion& Rotation = Physics.Position.Rotation;
		Object.Frame = {ToDat(Physics.Position.Origin), Rotation.W, Rotation.X, Rotation.Y, Rotation.Z};
		uint32_t DefaultAnimationId = 0;
		uint32_t PartCount = 0;
		bHasSetup = Dat.LoadObjectBody(Physics, Body, Height, Table, &DefaultAnimationId, &PartCount, &bSetupHasLights);
		PartTranslucency.Reset(PartCount, Physics.Translucency);
		if (const FDatSetup* Setup = bHasSetup ? Dat.FindSetup(SetupId) : nullptr)
		{
			PartPoses.ResetFor(*Setup, Physics);
		}
		Body.ObjectId = Id;
		Body.DescriptionFlags = Description.Weenie.DescriptionFlags;
		Body.Elasticity = Physics.Elasticity;
		bForcePlacement = ShouldForceObjectPlacement(Description.Weenie, 0);
		FindAnimation = [this](uint32_t Animation) { return Dat.FindAnimation(Animation); };
		FindFrameCount = [this](uint32_t Animation)
		{
			const FDatAnimation* Record = Dat.FindAnimation(Animation);
			return Record ? static_cast<uint32_t>(Record->Frames.size()) : 0u;
		};
		if (Sequence.Initialize(*Table, FindFrameCount, DefaultAnimationId).bAccepted)
		{
			Movement.Style = Sequence.GetStyle();
			Movement.Forward = {Sequence.GetSubstate(), Sequence.GetSubstateRate()};
		}
		SampleParts(Time);
		InitialMovement = Physics.DecodedMovement;
		if (bAwaitedInitialCell && InitialMovement)
		{
			const FMoveToMotion* Move = std::get_if<FMoveToMotion>(&InitialMovement->Motion);
			if (Move && !Move->TargetObjectId)
			{
				UnplacedMoveToPosition = *Move;
			}
		}
		Position = FRemotePositionManager({Instance, Physics.Timestamps[0], Physics.Timestamps[4], Physics.Timestamps[3]},
			[this](const FObjectLocation& Target)
			{
				const FSphereTransitionWorld* World = Dat.GetResidentWorld();
				return World ? ResolveObjectPlacement(*World, Target, Body, Object.PhysicsFlags, bForcePlacement)
					: FSphereTransitionResult{};
			});
		Position.bForcePlacement = bForcePlacement;
	}

	const FDatAnimation* FPhysicsShadowRemote::FindCursorAnimation() const
	{
		const std::optional<FMotionCursor> Cursor = Sequence.GetCursor();
		return Cursor ? Dat.FindAnimation(Cursor->Clip.AnimationId) : nullptr;
	}

	void FPhysicsShadowRemote::SampleParts(double Time)
	{
		// The parts' translucency and poses, as of the object's frame at Time. A snapshot taken before the next
		// advance (a predictor made or refreshed during dispatch) still shows them.
		PartTranslucencyTime = Time;
		PartTranslucencyNow = PartTranslucency.Sample(Time, (Object.PhysicsFlags & ObjectPhysics::Cloaked) != 0);
		PartPoses.Update(Object.CellId, Object.Frame, Body.Scale,
			FPartPoses::FindCursorParts(Sequence.GetCursor(), FindCursorAnimation()));
	}

	bool FPhysicsShadowRemote::CarryPlaybackFrom(FPhysicsShadowRemote& Previous)
	{
		if (SetupId != Previous.SetupId || Table->Id != Previous.Table->Id)
		{
			return false;
		}
		Sequence = std::move(Previous.Sequence);
		Movement = Previous.Movement;
		bAirborneFromGround = Previous.bAirborneFromGround;
		LastActionStamp = Previous.LastActionStamp;
		bEnteredAnimationWorld = Previous.bEnteredAnimationWorld;
		bObservedActivation = Previous.bObservedActivation;
		InitialRecordedCursor = Previous.InitialRecordedCursor;
		bHasBeenMissile |= Previous.bHasBeenMissile;
		ScaleHooks = std::move(Previous.ScaleHooks);
		LightHooks = std::move(Previous.LightHooks);
		PhysicsStateScriptEnd = Previous.PhysicsStateScriptEnd;
		// The carried sequence may be past its NoDraw or SetLight hook. A newer server state supersedes those bits.
		const bool bKeepPreviousState = !IsNewer(StateStamp, Previous.StateStamp);
		PartTranslucency.KeepHooksFrom(Previous.PartTranslucency, bKeepPreviousState);
		if (bKeepPreviousState)
		{
			HookEthereal = Previous.HookEthereal;
			Object.PhysicsFlags = ApplyHookState(Object.PhysicsFlags);
		}
		PartPoses.KeepFrom(Previous.PartPoses);
		if (bHasBeenMissile && !bDescriptionSetsScale)
		{
			Body.Scale = Previous.Body.Scale;
		}
		// After the carried scale, so the authored parts are placed at the size the object keeps.
		SampleParts(std::max(PartTranslucencyTime, Previous.PartTranslucencyTime));
		if (bKeepPreviousState)
		{
			bLightingRequested = Previous.bLightingRequested;
			if (bHasBeenMissile)
			{
				Object.PhysicsFlags = Previous.Object.PhysicsFlags;
				StateStamp = Previous.StateStamp;
			}
		}
		Object.bHasMovementManager |= Previous.Object.bHasMovementManager;
		if (!bAwaitedInitialCell && Previous.Object.bActive && Previous.Object.bCellResolved &&
			Object.CellId == Previous.Object.CellId)
		{
			Object.UpdateTime = Previous.Object.UpdateTime;
		}
		if (!IsNewer(MovementStamp, Previous.MovementStamp) ||
			IsNewer(Previous.ServerControlStamp, ServerControlStamp))
		{
			InitialMovement = std::move(Previous.InitialMovement);
			MovementStamp = Previous.MovementStamp;
			ServerControlStamp = Previous.ServerControlStamp;
			UnplacedSequence = std::move(Previous.UnplacedSequence);
			UnplacedMoveToPosition = std::move(Previous.UnplacedMoveToPosition);
			StartupPose = std::move(Previous.StartupPose);
		}
		return true;
	}

	void FPhysicsShadowRemote::ObserveActivation(double Time, const std::optional<FMotionCursor>& Cursor)
	{
		Object.UpdateTime = Time;
		UnplacedSequence.reset();
		StartupPose.reset();
		if (!bObservedActivation)
		{
			InitialRecordedCursor = Cursor;
			bObservedActivation = true;
		}
	}

	void FPhysicsShadowRemote::SeedStartupAnimation(double UpdateTime, const std::optional<FMotionCursor>& Cursor,
		const std::optional<FPhysicsShadowPose>& Pose)
	{
		Object.UpdateTime = UpdateTime;
		if (bEnteredAnimationWorld)
		{
			if (Cursor)
			{
				Sequence.SeedMatchingCursor(*Cursor);
			}
		}
		else
		{
			InitialRecordedCursor = Cursor;
			StartupPose = Cursor ? Pose : std::nullopt;
		}
	}

	bool FPhysicsShadowRemote::RestoreStartupLink()
	{
		const uint32_t MotionState = (Movement.Style << 16) | (Movement.Forward.Command & 0xFFFFFu);
		const uint32_t AuxiliaryMotion = ((Movement.Sidestep.Command & 0xFFFFu) << 16) | (Movement.Turn.Command & 0xFFFFu);
		if (!StartupPose || !InitialRecordedCursor || InitialRecordedCursor->bCyclic || !UnplacedSequence ||
			StartupPose->CellId != Object.CellId || StartupPose->MotionState != MotionState ||
			StartupPose->AuxiliaryMotion != AuxiliaryMotion ||
			!UnplacedSequence->SeedMatchingCursor(*InitialRecordedCursor))
		{
			return false;
		}
		Sequence = std::move(*UnplacedSequence);
		InitialRecordedCursor.reset();
		RestoreStartupPose();
		return true;
	}

	bool FPhysicsShadowRemote::RestoreStartupMoveTo(double Time)
	{
		if (!UnplacedMoveToPosition || !StartupPose || !InitialRecordedCursor || !InitialRecordedCursor->bCyclic ||
			StartupPose->CellId != Object.CellId || !StartupPose->Contact || !StartupPose->bWalkable ||
			StartupPose->AuxiliaryMotion ||
			ExpandMotionCommand(static_cast<uint16_t>(StartupPose->MotionState >> 16)) != Movement.Style)
		{
			return false;
		}
		const FMoveToMotion& Motion = *UnplacedMoveToPosition;
		FMoveToActor Actor = MakeActor(Time);
		Actor.Origin = InMoveFrame({StartupPose->CellId, StartupPose->Origin});
		Actor.bHasContact = true;
		FMoveToManager ResumedMove;
		const FMoveToStep Step = ResumedMove.ResumePosition(Motion, Actor,
			InMoveFrame({Motion.CellId, ToDat(Motion.Origin)}));
		if (!ResumedMove.IsActive() || Step.MotionChanges.empty() ||
			Step.MotionChanges.back().Type != EMoveToMotionChange::Start)
		{
			return false;
		}
		FMotionInterpreter ResumedInterpreter = Interpreter;
		const float ResumedRunRate = Step.FallbackRunRate.value_or(RunRate);
		ResumedInterpreter.SetFallbackRunRate(ResumedRunRate);
		const FMotionCommandRate Forward = ResumedInterpreter.InterpretRawMovement(
			ToRawMoveToMotion(Step.MotionChanges.back(), false), FMotionWeenie{}).Forward;
		if (Forward.Command != ExpandMotionCommand(static_cast<uint16_t>(StartupPose->MotionState)))
		{
			return false;
		}
		FMotionSequence ResumedSequence = Sequence;
		ResumedSequence.CancelLinks();
		if (!ResumedSequence.Select(*Table, Forward.Command, Forward.Rate, FindFrameCount).bAccepted)
		{
			return false;
		}
		ResumedSequence.CancelLinks();
		if (!ResumedSequence.SeedMatchingCursor(*InitialRecordedCursor))
		{
			return false;
		}

		MoveTo = std::move(ResumedMove);
		Movement.Forward = Forward;
		Movement.Sidestep = {};
		Movement.Turn = {};
		Interpreter = ResumedInterpreter;
		RunRate = ResumedRunRate;
		Sequence = std::move(ResumedSequence);
		InitialRecordedCursor.reset();
		RestoreStartupPose();
		return true;
	}

	void FPhysicsShadowRemote::RestoreStartupPose()
	{
		Object.Frame.Origin = StartupPose->Origin;
		Object.bWalkable = StartupPose->bWalkable;
		Object.Contact.reset();
		if (StartupPose->Contact)
		{
			Object.Contact = FTransitionContact{StartupPose->ContactCellId, *StartupPose->Contact, StartupPose->bWaterContact};
		}
	}

	void FPhysicsShadowRemote::ApplyInitialPlayback(const FShadowState& World, double Time)
	{
		if (bAwaitedInitialCell)
		{
			Object.UpdateTime = Time;
			bAwaitedInitialCell = false;
		}
		if (InitialMovement)
		{
			StartMovement(*InitialMovement, World, Time);
			InitialMovement.reset();
		}
		if (!bEnteredAnimationWorld)
		{
			if (!RestoreStartupLink() && !RestoreStartupMoveTo(Time))
			{
				Sequence.CancelLinks();
			}
			UnplacedSequence.reset();
			UnplacedMoveToPosition.reset();
			StartupPose.reset();
			bEnteredAnimationWorld = true;
		}
		if (InitialRecordedCursor)
		{
			Sequence.SeedMatchingCursor(*InitialRecordedCursor);
			InitialRecordedCursor.reset();
		}
	}

	void FPhysicsShadowRemote::PlaceInitialPose()
	{
		if (!bHasSetup || !bInitialPlacement || !Dat.HasResidentCell(Object.CellId) || Object.bParented)
		{
			return;
		}
		bInitialPlacement = false;
		const FObjectLocation Location{Object.CellId, Object.Frame};
		const FSphereTransitionResult Placement =
			ResolveObjectPlacement(Dat.GetWorld(), Location, Body, Object.PhysicsFlags, bForcePlacement);
		if (Placement.bSucceeded)
		{
			bPlacementAccepted = true;
			bPlacementParked = false;
			Object.bCellResolved = true;
			Object.bActive = (Object.PhysicsFlags & 1u) == 0;
			Object.CellId = Placement.Position.CellId;
			Object.Frame.Origin = Placement.Position.Origin;
			Object.Contact = Placement.Contact;
			Object.bWalkable = Placement.bWalkable;
		}
	}

	void FPhysicsShadowRemote::QueuePhysicsStateScript(const FPhysicsDesc& Physics, const FInboundMessage& Message,
		double Time)
	{
		uint32_t ScriptId = 0;
		if (const FPlayScriptType* TypedScript = std::get_if<FPlayScriptType>(&Message.Payload))
		{
			uint32_t TableId = Physics.PhysicsScriptTableId;
			if (!TableId)
			{
				if (const FDatSetup* Setup = Dat.FindSetup(SetupId))
				{
					TableId = Setup->DefaultScriptTableId;
				}
			}
			ScriptId = Dat.ResolveScript(TableId, TypedScript->ScriptType, TypedScript->Intensity);
		}
		else if (const FPlayScriptId* DirectScript = std::get_if<FPlayScriptId>(&Message.Payload))
		{
			ScriptId = DirectScript->ScriptDataId;
		}
		FDatPhysicsStateScript Script{};
		if (!ScriptId || !Dat.LoadPhysicsStateScript(ScriptId, Script))
		{
			return;
		}

		const double Start = std::max(Time, PhysicsStateScriptEnd);
		PhysicsStateScriptEnd = Start + Script.Length;
		if (bHasBeenMissile)
		{
			for (const FDatScaleHook& Hook : Script.ScaleHooks)
			{
				ScaleHooks.push_back({Start + Hook.Time, Hook.Scale});
			}
		}
		if (bSetupHasLights)
		{
			for (const FDatLightHook& Hook : Script.LightHooks)
			{
				LightHooks.push_back({Start + Hook.Time, Hook.bEnabled});
			}
		}
	}

	void FPhysicsShadowRemote::AdvanceLightScripts(double WorldTime)
	{
		while (!LightHooks.empty() && LightHooks.front().Time <= WorldTime)
		{
			bLightingRequested = LightHooks.front().bEnabled;
			LightHooks.pop_front();
		}
	}

	void FPhysicsShadowRemote::ApplyAnimationLightHooks(const std::vector<FMotionAdvanceEvent>& Events)
	{
		for (const FMotionAdvanceEvent& Event : Events)
		{
			const FAnimationHookEvent* Hook = std::get_if<FAnimationHookEvent>(&Event);
			if (Hook && Hook->Hook.Type == EAnimationHookType::SetLight)
			{
				const auto& Bytes = Hook->Hook.Payload;
				bLightingRequested = (Bytes[0] | Bytes[1] | Bytes[2] | Bytes[3]) != 0;
			}
		}
	}

	void FPhysicsShadowRemote::ApplyAnimationEtherealHooks(const std::vector<FMotionAdvanceEvent>& Events)
	{
		// Retail's EtherealHook::Execute calls CPhysicsObj::set_ethereal on the client: a door's open and close
		// animations make it passable and solid again with no SetState from the server (GDLE sends none; ACE does).
		for (const FMotionAdvanceEvent& Event : Events)
		{
			const FAnimationHookEvent* Hook = std::get_if<FAnimationHookEvent>(&Event);
			if (Hook && Hook->Hook.Type == EAnimationHookType::Ethereal)
			{
				const auto& Bytes = Hook->Hook.Payload;
				HookEthereal = (Bytes[0] | Bytes[1] | Bytes[2] | Bytes[3]) != 0;
				Object.PhysicsFlags = ApplyHookState(Object.PhysicsFlags);
			}
		}
	}

	uint32_t FPhysicsShadowRemote::ApplyHookState(uint32_t State) const
	{
		if (!HookEthereal)
		{
			return State;
		}
		return *HookEthereal ? State | ObjectPhysics::Ethereal : State & ~ObjectPhysics::Ethereal;
	}

	void FPhysicsShadowRemote::AdvanceScaleScripts(double WorldTime)
	{
		while (!ScaleHooks.empty() && ScaleHooks.front().Time <= WorldTime)
		{
			Body.Scale = ScaleHooks.front().Scale;
			ScaleHooks.pop_front();
		}
	}

	void FPhysicsShadowRemote::Observe(const FShadowObject& Description, const FInboundMessage& Message,
		const FShadowState& World, const std::optional<FTransitionPosition>& Player, double Time, bool bAfterPhysics)
	{
		const FPhysicsDesc& Physics = Description.Description.Physics;
		Body.DescriptionFlags = Description.Description.Weenie.DescriptionFlags;
		bHasBeenMissile |= (Physics.State & ObjectPhysics::Missile) != 0;
		if (IsNewer(Physics.Timestamps[2], StateStamp))
		{
			// Retail's set_state rewrites the no-draw state from the server's word, which the description carries.
			PartTranslucency.ClearNoDraw();
			// ...and its ethereal bit, which an animation's Ethereal hook set until then.
			HookEthereal.reset();
		}
		if (!bHasBeenMissile || IsNewer(Physics.Timestamps[2], StateStamp))
		{
			Object.PhysicsFlags = ApplyHookState(Physics.State);
			StateStamp = Physics.Timestamps[2];
		}
		Object.bParented = Physics.Parent.ObjectId != 0;
		if (const FSetState* Update = std::get_if<FSetState>(&Message.Payload);
			Update && Update->InstanceTimestamp == Instance && Update->StateTimestamp == Physics.Timestamps[2])
		{
			bLightingRequested = (Physics.State & ObjectPhysics::LightingOn) != 0;
		}
		if ((bHasBeenMissile || bSetupHasLights) && Physics.Position.CellId && !Object.bParented)
		{
			QueuePhysicsStateScript(Physics, Message, Time);
		}
		const FPositionPack* Pack = nullptr;
		if (const FUpdatePosition* Update = std::get_if<FUpdatePosition>(&Message.Payload))
		{
			Pack = &Update->Position;
		}
		else if (const FUpdatePositionAndMovement* Combined = std::get_if<FUpdatePositionAndMovement>(&Message.Payload))
		{
			Pack = &Combined->Position;
		}
		if (Pack)
		{
			const std::optional<FObjectPosition> PreviousServerPosition = LastServerPosition;
			LastServerPosition = FObjectPosition{Pack->CellId, Pack->Origin, Pack->Rotation};
			LastServerPositionTime = Time;
			++ServerPositionCount;
			ObserveServerStall(PreviousServerPosition, World, Time);
			const float Distance = Player && Object.CellId ? static_cast<float>(std::sqrt(ObjectFrame::LengthSquared(
				ObjectFrame::GetOffset(*Player, {Object.CellId, Object.Frame.Origin})))) : 100.0f;
			const bool bNewTeleport = IsNewer(Pack->TeleportTimestamp, Position.Timestamps.Teleport);
			const bool bTeleport = !Object.bCellResolved || bNewTeleport;
			const bool bWasWalkable = Object.bWalkable;
			const ERemotePositionUpdate Result = Position.ApplyPosition(Object, *Pack, Distance, MoveTo.IsActive(), &Constraints);
			if (Pack->bHasContact && Result != ERemotePositionUpdate::Stale)
			{
				GroundPositionStamp = Pack->PositionTimestamp;
				LastGroundServerPosition = FTransitionPosition{Pack->CellId, ToDat(Pack->Origin)};
			}
			if (bTeleport && Result != ERemotePositionUpdate::Stale)
			{
				const bool bRestoreGroundPlayback = bAirborneFromGround && Object.bCellResolved && Object.bWalkable;
				bAirborneFromGround = false;
				ApplyMoveTo(MoveTo.Cancel(0x3C), World, Time);
				if (bRestoreGroundPlayback)
				{
					Sequence.CancelLinks();
					SelectMovement(Movement, EMovementSelection::WalkabilityEdge);
				}
				if (bNewTeleport)
				{
					UnplacedMoveToPosition.reset();
				}
			}
			else if (!bTeleport && Object.bCellResolved && bWasWalkable != Object.bWalkable)
			{
				UpdateGroundMotion(World, Time);
			}
			if (Result == ERemotePositionUpdate::Placed || Result == ERemotePositionUpdate::Teleported)
			{
				bInitialPlacement = false;
				bPlacementAccepted = true;
				bPlacementParked = false;
			}
			else if (Result == ERemotePositionUpdate::AwaitingCell)
			{
				bInitialPlacement = false;
				bPlacementAccepted = false;
				bPlacementParked = true;
			}
			else if (Result == ERemotePositionUpdate::PlacementFailed && !Dat.HasResidentCell(Pack->CellId))
			{
				Object.CellId = Pack->CellId;
				Object.Frame = {ToDat(Pack->Origin), Pack->Rotation.W, Pack->Rotation.X, Pack->Rotation.Y, Pack->Rotation.Z};
				Object.bCellResolved = false;
				bInitialPlacement = true;
				bPlacementAccepted = false;
				bPlacementParked = true;
			}
		}
		if (const FVectorUpdate* Vector = std::get_if<FVectorUpdate>(&Message.Payload))
		{
			Position.ApplyVector(Object, *Vector, Time);
		}
		if (Physics.DecodedMovement && IsNewer(Physics.Timestamps[1], MovementStamp) &&
			!IsNewer(ServerControlStamp, Physics.Timestamps[5]))
		{
			// Placement can enter the animation world immediately. Discard the superseded route first.
			UnplacedMoveToPosition.reset();
			StartupPose.reset();
			PlaceInitialPose();
			if (Object.bCellResolved && !Object.bParented)
			{
				ApplyInitialPlayback(World, Time);
			}
			MovementStamp = Physics.Timestamps[1];
			ServerControlStamp = Physics.Timestamps[5];
			InitialMovement.reset();
			if (bAfterPhysics)
			{
				Object.UpdateTime = Time;
			}
			StartMovement(*Physics.DecodedMovement, World, Time);
		}
		if (!Physics.Position.CellId)
		{
			Object.bCellResolved = false;
			Object.CellId = 0;
			bPlacementAccepted = false;
			bPlacementParked = false;
			Position.StopInterpolating();
		}
	}

	FMoveToActor FPhysicsShadowRemote::MakeActor(double Time) const
	{
		const FDatVector Forward = ObjectFrame::Rotate(Object.Frame, {0, 1, 0});
		const float Heading = static_cast<float>(std::fmod(360.0 + std::atan2(Forward.X, Forward.Y) / RadiansPerDegree, 360.0));
		const FDatVector& Velocity = Object.CachedVelocity;
		return {Id, InMoveFrame({Object.CellId, Object.Frame.Origin}), {Velocity.X, Velocity.Y, Velocity.Z}, Heading,
			Body.Radius * Body.Scale, Height * Body.Scale, Time, Quantum, Object.Contact.has_value(),
			Sequence.HasPendingMotions(), Position.IsInterpolating()};
	}

	FVector3 FPhysicsShadowRemote::InMoveFrame(const FTransitionPosition& PositionInWorld) const
	{
		const FDatVector Origin = ObjectFrame::GetOffset({MoveOriginCell, {}}, PositionInWorld);
		return {Origin.X, Origin.Y, Origin.Z};
	}

	std::optional<FShadowTargetKinematics> FPhysicsShadowRemote::GetTargetKinematics() const
	{
		if (!Object.bCellResolved || Object.bParented)
		{
			return {};
		}
		return FShadowTargetKinematics{{Object.CellId, Object.Frame.Origin}, Object.CachedVelocity};
	}

	std::optional<FObjectPosition> FPhysicsShadowRemote::GetCollisionPose() const
	{
		if (!Object.bCellResolved || Object.bParented)
		{
			return {};
		}
		const FDatFrame& Frame = Object.Frame;
		return FObjectPosition{Object.CellId, {Frame.Origin.X, Frame.Origin.Y, Frame.Origin.Z},
			{Frame.W, Frame.X, Frame.Y, Frame.Z}};
	}

	std::optional<FRemoteMotionProbe> FPhysicsShadowRemote::GetMotionProbe() const
	{
		const std::optional<FObjectPosition> Pose = GetCollisionPose();
		if (!Pose)
		{
			return {};
		}
		FRemoteMotionProbe Probe;
		Probe.ObjectId = Id;
		Probe.bCreature = bIsCreature;
		Probe.bPlayer = IsPlayer();
		Probe.Simulated = *Pose;
		Probe.LastServer = LastServerPosition;
		Probe.LastServerTime = LastServerPositionTime;
		Probe.ServerPositions = ServerPositionCount;
		Probe.QueuedPositions = static_cast<uint32_t>(Position.Queue.size());
		if (Object.bHasMovementManager)
		{
			Probe.Movement = Movement;
		}
		if (Presentation.IsPresenting())
		{
			Probe.Presented = Presentation.GetMovement();
			Probe.PresentedDrawn = Presentation.GetLastDrawn();
			Probe.PresentedClipSpeed = Presentation.GetClipForwardSpeed();
		}
		Probe.LowerBody = Presentation.GetLowerBodyCursor();
		Probe.Split = Presentation.GetSplit();
		Probe.bMoveToActive = MoveTo.IsActive();
		Probe.MoveTargetId = MoveTarget.value_or(0u);
		if (Probe.bMoveToActive)
		{
			Probe.MoveToPoint = FObjectPosition{MoveOriginCell, MoveTo.GetActualTarget()};
		}
		Probe.StickyTargetId = Constraints.GetStickyId();
		Probe.Velocity = {Object.CachedVelocity.X, Object.CachedVelocity.Y, Object.CachedVelocity.Z};
		Probe.CollisionPush = {LastCollisionPush.X, LastCollisionPush.Y, 0.0f};
		Probe.CollisionObjectId = LastCollisionObjectId;
		return Probe;
	}

	std::optional<FMotionCursor> FPhysicsShadowRemote::GetPresentedCursor() const
	{
		if (std::optional<FMotionCursor> Presented = Presentation.GetCursor())
		{
			return Presented;
		}
		return Sequence.GetCursor();
	}

	void FPhysicsShadowRemote::UpdatePresentation(const std::optional<FPresentationDrawnMotion>& Drawn, double Time,
		const FPresentationTuning& Tuning)
	{
		if (!Drawn && !Presentation.IsPresenting() && !Presentation.GetLowerBodyCursor())
		{
			return;
		}
		// Accurate Creature Paths draw creatures only: another player keeps the simulation's own clip (#7283).
		const bool bCanPresent = Drawn && bHasSetup && Table->Id && bIsCreature && !IsPlayer() && Object.bHasMovementManager;
		Presentation.Update(*Table, FindFrameCount, FindAnimation, Sequence, Movement,
			bCanPresent ? Drawn : std::nullopt, Time, Body.Scale, Tuning);
	}

	std::optional<FRemoteMovementSnapshot> FPhysicsShadowRemote::GetMovementSnapshot(uint32_t PlaybackGeneration,
		bool bHasResidentPlayerCell) const
	{
		if (bPlacementParked && !Object.bParented)
		{
			FRemoteMovementSnapshot Parked{};
			Parked.ObjectId = Id;
			Parked.Instance = Instance;
			Parked.bPlacementParked = true;
			return Parked;
		}
		const std::optional<FObjectPosition> Pose = GetCollisionPose();
		if (!bHasResidentPlayerCell || !Pose || !bHasSetup)
		{
			return {};
		}
		const FDatVector& Velocity = Object.CachedVelocity;
		FRemoteMovementSnapshot Snapshot{Id, Instance, *Pose, {Velocity.X, Velocity.Y, Velocity.Z},
			Object.bHasMovementManager ? std::optional<FMotionMovement>{Movement} : std::nullopt,
			GetPresentedCursor(), PlaybackGeneration};
		Snapshot.Translucency = PartTranslucencyNow;
		Snapshot.bHookNoDraw = PartTranslucency.IsNoDraw() ||
			(PartTranslucencyNow.NoDrawParts != 0 && PartTranslucencyNow.NoDrawParts == PartTranslucencyNow.LiveParts);
		Snapshot.HookEthereal = HookEthereal;
		Snapshot.bLightsActive = bSetupHasLights && bLightingRequested;
		Snapshot.GroundPositionStamp = GroundPositionStamp;
		if (LastGroundServerPosition)
		{
			const FDatVector ToServer = ObjectFrame::GetOffset({Object.CellId, Object.Frame.Origin}, *LastGroundServerPosition);
			Snapshot.GroundServerOffset = FVector3{ToServer.X, ToServer.Y, ToServer.Z};
		}
		Snapshot.TeleportStamp = Position.Timestamps.Teleport;
		Snapshot.MotionStamp = MovementStamp;
		Snapshot.bGrounded = Object.Contact.has_value() && Object.bWalkable;
		Snapshot.VerticalVelocity = Object.Velocity.Z;
		// Retail's set_frame updates the authored parts whenever the object moves, so a server move since the
		// last advance shows at once; the retained parts stay as the advances left them.
		Snapshot.Parts = PartPoses.SampleRetained(Sequence.GetCursor(), FindCursorAnimation(), Object.CellId, Object.Frame,
			Body.Scale);
		return Snapshot;
	}

	std::optional<FShadowTargetKinematics> FPhysicsShadowRemote::FindTargetKinematics(
		const FShadowState& World, uint32_t TargetId) const
	{
		if (const std::optional<FShadowTargetKinematics> Live = Scene.FindTargetKinematics(TargetId))
		{
			return Live;
		}
		const auto Target = World.GetObjects().find(TargetId);
		if (Target == World.GetObjects().end() || !Target->second.Description.Physics.Position.CellId)
		{
			return {};
		}
		const FObjectPosition& Location = Target->second.Description.Physics.Position;
		return FShadowTargetKinematics{{Location.CellId, ToDat(Location.Origin)}, {}};
	}

	FMoveToTargetSample FPhysicsShadowRemote::MakeTargetSample(
		const FShadowTargetKinematics& Target, double Lookahead) const
	{
		const float Seconds = static_cast<float>(Lookahead);
		const FDatVector& Origin = Target.Position.Origin;
		const FDatVector& Velocity = Target.Velocity;
		const FDatVector Predicted{
			static_cast<float>(Origin.X + static_cast<double>(Seconds) * Velocity.X),
			static_cast<float>(Origin.Y + static_cast<double>(Seconds) * Velocity.Y),
			Origin.Z + Seconds * Velocity.Z,
		};
		return {InMoveFrame(Target.Position), InMoveFrame({Target.Position.CellId, Predicted})};
	}

	std::optional<FMoveToTarget> FPhysicsShadowRemote::FindTarget(const FShadowState& World, uint32_t TargetId,
		bool bSticky) const
	{
		const auto Target = World.GetObjects().find(TargetId);
		if (Target == World.GetObjects().end())
		{
			return {};
		}
		const FPhysicsDesc& Physics = Target->second.Description.Physics;
		const uint32_t TopLevelId = Physics.Parent.ObjectId ? Physics.Parent.ObjectId : TargetId;
		const auto TopLevel = World.GetObjects().find(TopLevelId);
		if (TopLevel == World.GetObjects().end())
		{
			return {};
		}
		FMoveToTarget Result{TopLevelId};
		FObjectUpdateBody TargetBody{};
		const FDatMotionTable* UnusedTable = nullptr;
		Dat.LoadObjectBody(bSticky ? TopLevel->second.Description.Physics : Physics,
			TargetBody, Result.Height, UnusedTable);
		Result.Radius = TargetBody.Radius * TargetBody.Scale;
		Result.Height *= TargetBody.Scale;
		if (const std::optional<FShadowTargetKinematics> Location = FindTargetKinematics(World, TopLevelId))
		{
			Result.Sample = MakeTargetSample(*Location, 0.0);
		}
		return Result;
	}

	void FPhysicsShadowRemote::StartMovement(const FMovementData& Data, const FShadowState& World, double Time)
	{
		UnplacedSequence.reset();
		Object.bHasMovementManager = true;
		StalledMoveTo.reset();
		StillServerPositions = 0;
		LastMoveTo.reset();
		if (std::holds_alternative<FMoveToMotion>(Data.Motion))
		{
			LastMoveTo = Data;
		}
		ApplyMoveTo(MoveTo.Cancel(0x36), World, Time);
		Constraints.Unstick();
		MoveOriginCell = Object.CellId;
		FMotionMovement Next = Movement;
		Next.Style = ExpandMotionCommand(Data.StyleIndex);
		const bool bOuterStyleChanged = Next.Style != Movement.Style;
		if (bOuterStyleChanged)
		{
			Sequence.Select(*Table, Next.Style, 1.0f, FindFrameCount);
			Movement.Style = Next.Style;
		}
		if (const FInterpretedMotionState* State = std::get_if<FInterpretedMotionState>(&Data.Motion))
		{
			Next.Style = ExpandMotionCommand(State->StyleIndex);
			Next.Forward = {ExpandMotionCommand(State->ForwardCommandIndex), State->ForwardSpeed};
			if (Next.Forward.Command == MotionCommand::RunForward)
			{
				RunRate = Next.Forward.Rate;
				Interpreter.SetFallbackRunRate(RunRate);
			}
			Next.Sidestep = {State->SidestepCommandIndex ? ExpandMotionCommand(State->SidestepCommandIndex) : 0u,
				State->SidestepSpeed};
			Next.Turn = {State->TurnCommandIndex ? ExpandMotionCommand(State->TurnCommandIndex) : 0u, State->TurnSpeed};
			SelectMovement(Next, EMovementSelection::InterpretedUpdate, bOuterStyleChanged);
			if (!Object.bCellResolved)
			{
				// Keep the latest wire-derived link available until the startup sample can match it.
				if (const std::optional<FMotionCursor> Cursor = Sequence.GetCursor();
					!bEnteredAnimationWorld && State->Actions.empty() && Cursor && !Cursor->bCyclic)
				{
					UnplacedSequence = Sequence;
				}
				Sequence.CancelLinks();
			}
			if (State->StickyTargetId && *State->StickyTargetId)
			{
				if (const std::optional<FMoveToTarget> Target = FindTarget(World, *State->StickyTargetId, true))
				{
					StickTo({Target->TopLevelObjectId, Target->Radius, Target->Height}, World, Time);
				}
			}
			for (const FMotionAction& Action : State->Actions)
			{
				// Double the stamps so the 16-bit comparison wraps at the action counter's 15-bit boundary.
				if (!LastActionStamp || IsNewer(static_cast<uint16_t>(Action.Stamp << 1),
					static_cast<uint16_t>(*LastActionStamp << 1)))
				{
					LastActionStamp = Action.Stamp;
					if (const uint32_t Command = ExpandMotionCommand(Action.CommandIndex))
					{
						Sequence.Select(*Table, Command, Action.Speed, FindFrameCount);
						if (!Object.bCellResolved)
						{
							Sequence.CancelLinks();
						}
					}
				}
			}
		}
		else if (const FMoveToMotion* Move = std::get_if<FMoveToMotion>(&Data.Motion))
		{
			const std::optional<FMoveToTarget> Target = Move->TargetObjectId ? FindTarget(World, *Move->TargetObjectId) : std::nullopt;
			FMoveToActor Actor = MakeActor(Time);
			// Apply the stop before deciding whether its motion queue blocks the first turn.
			Actor.bMotionsPending = true;
			ApplyMoveTo(MoveTo.Start(*Move, Actor, InMoveFrame({Move->CellId, ToDat(Move->Origin)}), Target), World, Time);
			Sequence.TakeImmediateCompletions();
			ApplyMoveTo(MoveTo.StartPendingTurn(MakeActor(Time)), World, Time);
			if (!bEnteredAnimationWorld && !Object.bCellResolved && !Move->TargetObjectId && MoveTo.IsActive())
			{
				UnplacedMoveToPosition = *Move;
			}
		}
		else if (const FTurnToMotion* Turn = std::get_if<FTurnToMotion>(&Data.Motion))
		{
			const std::optional<FMoveToTarget> Target = Turn->Target ? FindTarget(World, Turn->Target->ObjectId) : std::nullopt;
			FMoveToActor Actor = MakeActor(Time);
			constexpr uint32_t StopBeforeTurn = 0x10000;
			const bool bStopBeforeTurn = (Turn->Flags & StopBeforeTurn) != 0;
			Actor.bMotionsPending |= bStopBeforeTurn;
			ApplyMoveTo(MoveTo.Start(*Turn, Actor, Target), World, Time);
			if (bStopBeforeTurn)
			{
				Sequence.TakeImmediateCompletions();
				ApplyMoveTo(MoveTo.StartPendingTurn(MakeActor(Time)), World, Time);
			}
		}
	}

	void FPhysicsShadowRemote::ObserveServerStall(const std::optional<FObjectPosition>& Previous,
		const FShadowState& World, double Time)
	{
		if (!Scene.bServerStallHold && StalledMoveTo)
		{
			// The switch went off while a move was held: run it again, as retail would have kept running it.
			const FMovementData Resume = *StalledMoveTo;
			StalledMoveTo.reset();
			StillServerPositions = 0;
			StartMovement(Resume, World, Time);
			return;
		}
		if (!Scene.bServerStallHold || !Previous || !LastServerPosition)
		{
			StalledMoveTo.reset();
			StillServerPositions = 0;
			return;
		}
		constexpr float StillMetres = 0.03f;
		const FDatVector Step = ObjectFrame::GetOffset({Previous->CellId, ToDat(Previous->Origin)},
			{LastServerPosition->CellId, ToDat(LastServerPosition->Origin)});
		const bool bStill = Step.X * Step.X + Step.Y * Step.Y < StillMetres * StillMetres;
		if (StalledMoveTo)
		{
			if (!bStill)
			{
				// The server let it go: run the move it is on again, from where it now is.
				const FMovementData Resume = *StalledMoveTo;
				StartMovement(Resume, World, Time);
			}
			return;
		}
		StillServerPositions = bStill ? static_cast<uint8_t>(std::min(StillServerPositions + 1, 255)) : 0;
		// Two still positions in a row (about 0.4 s) while a move to somewhere runs: the server is not moving it.
		if (StillServerPositions >= 2 && LastMoveTo && MoveTo.IsActive())
		{
			StalledMoveTo = LastMoveTo;
			ApplyMoveTo(MoveTo.Cancel(0x36), World, Time);
		}
	}

	void FPhysicsShadowRemote::StickTo(const FMoveToStickyTarget& Target, const FShadowState& World, double Time)
	{
		Scene.EnableTargetManagers(Id, Target.ObjectId);
		Constraints.StickTo(Target, Time);
		if (const std::optional<FShadowTargetKinematics> Sample = FindTargetKinematics(World, Target.ObjectId))
		{
			Constraints.UpdateTarget(Target.ObjectId, Sample->Position);
		}
	}

	void FPhysicsShadowRemote::StopMovement()
	{
		Sequence.StopCompletely(*Table, FindFrameCount);
		Movement.Forward = {MotionCommand::Ready, 1.0f};
		Movement.Sidestep = {};
		Movement.Turn = {};
	}

	void FPhysicsShadowRemote::SelectMovement(const FMotionMovement& Next, EMovementSelection Selection,
		bool bOuterStyleChanged)
	{
		const bool bStyleChanged = Movement.Style != Next.Style;
		if (bStyleChanged)
		{
			Sequence.Select(*Table, Next.Style, 1.0f, FindFrameCount);
		}
		const uint32_t Forward = Next.Forward.Command;
		if (bIsCreature && Forward == MotionCommand::Dead && Movement.Forward.Command != MotionCommand::Dead)
		{
			// The death link preempts queued fidgets, actions and stance transitions.
			Sequence.CancelLinks();
		}
		const bool bReapplyLanes = bOuterStyleChanged || bStyleChanged || Selection == EMovementSelection::WalkabilityEdge;
		const auto Select = [&](const FMotionCommandRate& Previous, const FMotionCommandRate& Desired,
			bool bRedispatch = false)
		{
			if (Desired.Command &&
				(bRedispatch || bReapplyLanes ||
					Previous.Command != Desired.Command || Previous.Rate != Desired.Rate))
			{
				Sequence.Select(*Table, Desired.Command, Desired.Rate, FindFrameCount);
			}
			else if (Previous.Command && !Desired.Command)
			{
				Sequence.Stop(*Table, Previous.Command, FindFrameCount);
			}
		};
		if (bAirborneFromGround && !Object.bWalkable && (Object.PhysicsFlags & Gravity) &&
			Forward != MotionCommand::Dead && Forward != MotionCommand::Falling &&
			Forward != MotionCommand::TurnRight && Forward != MotionCommand::TurnLeft)
		{
			Select({Sequence.GetSubstate(), Sequence.GetSubstateRate()}, {MotionCommand::Falling, 1.0f});
		}
		else
		{
			const bool bNewInterpretedAction = (Forward & MotionActionBit) && Selection == EMovementSelection::InterpretedUpdate;
			Select(Movement.Forward, Next.Forward, bNewInterpretedAction);
			Select(Movement.Sidestep, Next.Sidestep);
		}
		Select(Movement.Turn, Next.Turn);
		Movement = Next;
	}

	void FPhysicsShadowRemote::UpdateGroundMotion(const FShadowState& World, double Time)
	{
		const bool bApplyGroundMotion = bIsCreature && (Object.PhysicsFlags & Gravity) && Object.bHasMovementManager;
		bAirborneFromGround = bApplyGroundMotion && !Object.bWalkable;
		if (bApplyGroundMotion)
		{
			if (bAirborneFromGround)
			{
				const FVector3 Launch = GetGroundMotionVelocity(Movement, RunRate);
				if (std::abs(Launch.X) >= ObjectFrame::Epsilon || std::abs(Launch.Y) >= ObjectFrame::Epsilon)
				{
					Object.Velocity = ObjectFrame::Rotate(Object.Frame, ToDat(Launch));
				}
			}
			Sequence.CancelLinks();
			SelectMovement(Movement, EMovementSelection::WalkabilityEdge);
		}
		if (Object.bWalkable && MoveTo.IsActive())
		{
			ApplyMoveTo(MoveTo.HitGround(MakeActor(Time)), World, Time);
		}
	}

	void FPhysicsShadowRemote::ClearMoveToTarget()
	{
		if (MoveTarget)
		{
			Scene.TargetNotifications.Untrack(Id, *MoveTarget);
			MoveTarget.reset();
			LastPredictedTarget.reset();
		}
	}

	void FPhysicsShadowRemote::ApplyMoveTo(const FMoveToStep& Step, const FShadowState& World, double Time)
	{
		if (Step.bClearTarget || Step.TrackTarget)
		{
			ClearMoveToTarget();
		}
		if (Step.TrackTarget)
		{
			MoveTarget = Step.TrackTarget;
			Quantum = 0.0;
			Scene.TargetNotifications.Track(Id, *MoveTarget);
			if (const auto Target = FindTargetKinematics(World, *MoveTarget))
			{
				LastPredictedTarget = MakeTargetSample(*Target, 0.0).PredictedOrigin;
			}
		}
		if (Step.Heading)
		{
			const double Half = -*Step.Heading * RadiansPerDegree * 0.5;
			ObjectFrame::CopyHeading(Object.Frame, {{}, static_cast<float>(std::cos(Half)), 0, 0,
				static_cast<float>(std::sin(Half))});
		}
		if (Step.TargetQuantum)
		{
			Quantum = *Step.TargetQuantum;
		}
		if (Step.FallbackRunRate)
		{
			RunRate = *Step.FallbackRunRate;
			Interpreter.SetFallbackRunRate(RunRate);
		}
		for (const FMoveToMotionChange& Change : Step.MotionChanges)
		{
			if (Change.Type == EMoveToMotionChange::StopCompletely)
			{
				StopMovement();
				continue;
			}
			FMotionMovement Next = Movement;
			const bool bTurn = Change.Command == MotionCommand::TurnRight || Change.Command == MotionCommand::TurnLeft;
			FMotionCommandRate& Lane = bTurn ? Next.Turn : Next.Forward;
			if (Change.Type == EMoveToMotionChange::Stop)
			{
				Sequence.Stop(*Table, Lane.Command, FindFrameCount);
				Lane = {bTurn ? 0u : MotionCommand::Ready, 1.0f};
				Movement = Next;
			}
			else
			{
				const FMotionMovement Interpreted = Interpreter.InterpretRawMovement(ToRawMoveToMotion(Change, bTurn),
					FMotionWeenie{});
				Lane = bTurn ? Interpreted.Turn : Interpreted.Forward;
				SelectMovement(Next);
			}
		}
		if (Step.StickyTarget)
		{
			StickTo(*Step.StickyTarget, World, Time);
		}
	}

	void FPhysicsShadowRemote::ReceiveTarget(const FShadowState& World, uint32_t TargetId,
		const std::optional<FShadowTargetKinematics>& Target, double Time)
	{
		if (Target)
		{
			const FMoveToTargetSample Sample = MakeTargetSample(*Target, Quantum);
			const FVector3& Origin = Sample.PredictedOrigin;
			if (!LastPredictedTarget || ObjectFrame::LengthSquared(
				{Origin.X - LastPredictedTarget->X, Origin.Y - LastPredictedTarget->Y,
					Origin.Z - LastPredictedTarget->Z}) > 0.25)
			{
				LastPredictedTarget = Origin;
				ApplyMoveTo(MoveTo.UpdateTarget(TargetId, Sample, MakeActor(Time)), World, Time);
			}
		}
		else
		{
			ApplyMoveTo(MoveTo.UpdateTarget(TargetId, std::nullopt, MakeActor(Time)), World, Time);
		}
	}

	void FPhysicsShadowRemote::ObserveTargetTeleport(const FShadowState& World, uint32_t TargetId, double Time)
	{
		// Retail's teleport_hook: a mover to the object stops, and one stuck to it lets go (#9637).
		Constraints.UpdateTarget(TargetId, std::nullopt);
		if (MoveTarget == TargetId)
		{
			ReceiveTarget(World, TargetId, std::nullopt, Time);
		}
	}

	bool FPhysicsShadowRemote::IsTeleportNewerThan(uint16_t Stamp) const
	{
		return IsNewer(Position.Timestamps.Teleport, Stamp);
	}

	void FPhysicsShadowRemote::AdvanceMovement(const FShadowState& World, double Time)
	{
		const FMoveToStep Step = MoveTo.Advance(MakeActor(Time));
		ApplyMoveTo(Step, World, Time);
		if (Step.Continuation != EMoveToContinuation::None)
		{
			if (Step.Continuation == EMoveToContinuation::AfterForwardStop)
			{
				Sequence.TakeImmediateCompletions();
			}
			// A turn stop queues Ready before the next turn checks pending motions.
			ApplyMoveTo(MoveTo.ContinueAfterStops(MakeActor(Time)), World, Time);
		}
	}

	void FPhysicsShadowRemote::Advance(const FShadowState& World, const FTransitionPosition& Player, double Time,
		bool bAdvancePhysics, std::optional<double> PreviousUpdateTime, bool bStaticAnimation)
	{
		PlaceInitialPose();
		if (!Dat.HasResidentCell(Object.CellId) || Object.bParented)
		{
			Object.bActive = false;
			Object.bCellResolved = false;
			return;
		}
		if (const std::optional<ERemotePositionUpdate> Retry = Position.RetryLostPosition(Object, Time))
		{
			bPlacementAccepted = *Retry == ERemotePositionUpdate::Placed;
			if (bPlacementAccepted)
			{
				bPlacementParked = false;
			}
		}
		if (!bPlacementAccepted)
		{
			return;
		}
		Object.bCellResolved = true;
		ApplyInitialPlayback(World, Time);
		if (!bAdvancePhysics)
		{
			SampleParts(Time);
			return;
		}
		if (PreviousUpdateTime)
		{
			Object.UpdateTime = *PreviousUpdateTime;
		}
		if (bStaticAnimation)
		{
			const double Elapsed = Time - Object.UpdateTime;
			if ((Object.PhysicsFlags & 0x40000u) && Elapsed >= 1.0 / 30.0 && Elapsed <= 2.0)
			{
				const std::vector<FMotionAdvanceEvent> Events = Sequence.Advance(static_cast<float>(Elapsed), FindAnimation);
				PartTranslucency.Apply(Events, Time);
				ApplyAnimationEtherealHooks(Events);
				ApplyAnimationLightHooks(Events);
				CollectHookSounds(Id, Events, Scene.HookSounds);
				CollectHookParticles(Id, Instance, Events, Scene.HookParticles);
			}
			SampleParts(Time);
			AdvanceLightScripts(Time);
			return;
		}
		const bool bHasSequence = Table->Id || Sequence.GetClipCount();
		FObjectUpdateInput Input{bHasSequence ? &Sequence : nullptr, FindAnimation, Player, &Position, &Constraints,
			[&](uint32_t TargetId) -> std::optional<FTransitionPosition>
			{
				const std::optional<FShadowTargetKinematics> Sample = FindTargetKinematics(World, TargetId);
				return Sample ? std::optional<FTransitionPosition>{Sample->Position} : std::nullopt;
			}, Object.bHasMovementManager ? 4.0f * RunRate : 0.0f};
		if (Movement.Forward.Command == MotionCommand::RunForward)
		{
			Input.AdjustedMaxMotionSpeed = 4.0f * Movement.Forward.Rate;
		}
		Input.WalkabilityChanged = [&]() { UpdateGroundMotion(World, Time); };
		ApplyCreatureSeparation(Input);
		Input.AdvanceMovement = [&, PendingActions = Sequence.GetPendingActionCount()]() mutable
		{
			Scene.NotifyTargetSubstep(World, Id, {{Object.CellId, Object.Frame.Origin}, Object.CachedVelocity},
				Object.UpdateTime, Time);
			AdvanceMovement(World, Time);
			// The script manager checks the world tick after each sweep, even during catch-up.
			AdvanceScaleScripts(Time);
			Sequence.TakeImmediateCompletions();
			const size_t RemainingActions = Sequence.GetPendingActionCount();
			if (RemainingActions < PendingActions)
			{
				Constraints.Unstick();
			}
			PendingActions = RemainingActions;
			Input.AdjustedMaxMotionSpeed = Movement.Forward.Command == MotionCommand::RunForward
				? std::optional<float>{4.0f * Movement.Forward.Rate} : std::nullopt;
		};
		const FObjectUpdateResult Result = AdvanceObject(Object, Body, Dat.GetWorld(), Time, Input);
		LastCollisionPush = Result.CollisionPush;
		LastCollisionObjectId = Result.CollisionObjectId;
		PartTranslucency.Apply(Result.MotionEvents, Time);
		ApplyAnimationEtherealHooks(Result.MotionEvents);
		CollectHookSounds(Id, Result.MotionEvents, Scene.HookSounds);
		CollectHookParticles(Id, Instance, Result.MotionEvents, Scene.HookParticles);
		SampleParts(Time);
		if (bSetupHasLights)
		{
			ApplyAnimationLightHooks(Result.MotionEvents);
			AdvanceLightScripts(Time);
		}
	}

	bool FPhysicsShadowRemote::IsSeparatedCreature() const
	{
		return bIsCreature && !IsPlayer() && Object.bHasMovementManager;
	}

	bool FPhysicsShadowRemote::IsPlayer() const
	{
		constexpr uint32_t PlayerDescriptionFlag = 0x8u;
		return (Body.DescriptionFlags & PlayerDescriptionFlag) != 0;
	}

	std::optional<FSeparationBody> FPhysicsShadowRemote::GetSeparationBody() const
	{
		if (!IsSeparatedCreature() || !Object.bCellResolved || Object.bParented || !Body.Sphere)
		{
			return {};
		}
		const bool bMoving = MoveTo.IsActive() || Movement.Forward.Command != MotionCommand::Ready ||
			Movement.Sidestep.Command != 0;
		return FSeparationBody{Id, {Object.CellId, Object.Frame.Origin}, Body.Radius * Body.Scale, bMoving};
	}

	void FPhysicsShadowRemote::ApplyCreatureSeparation(FObjectUpdateInput& Input) const
	{
		if (!IsSeparatedCreature())
		{
			return;
		}
		switch (Scene.CreatureSeparation)
		{
		case ERemoteCreatureSeparation::PassThrough:
		case ERemoteCreatureSeparation::Soft:
			Input.CreatureCollision = ECreatureCollision::Ignore;
			break;
		case ERemoteCreatureSeparation::ServerGuided:
		case ERemoteCreatureSeparation::SoftServerGuided:
			Input.CreatureCollision = ECreatureCollision::ServerGuided;
			if (LastServerPosition)
			{
				Input.ServerHint = FTransitionPosition{LastServerPosition->CellId, ToDat(LastServerPosition->Origin)};
			}
			break;
		default:
			break;
		}
		if (const auto Found = Scene.SeparationVelocities.find(Id); Found != Scene.SeparationVelocities.end())
		{
			Input.SeparationVelocity = Found->second;
		}
	}

	std::optional<FPhysicsShadowPose> FPhysicsShadowRemote::GetPose() const
	{
		if (!Object.bCellResolved || Object.bParented || !bHasSetup)
		{
			return {};
		}
		FPhysicsShadowPose Pose{};
		Pose.CellId = Object.CellId;
		Pose.Origin = Object.Frame.Origin;
		Pose.bWalkable = Object.bWalkable;
		if (Object.Contact)
		{
			Pose.ContactCellId = Object.Contact->CellId;
			Pose.Contact = Object.Contact->Plane;
			Pose.bWaterContact = Object.Contact->bIsWater;
		}
		if (Object.bHasMovementManager)
		{
			Pose.MotionState = (Movement.Style << 16) | (Movement.Forward.Command & 0xFFFFFu);
			Pose.AuxiliaryMotion = ((Movement.Sidestep.Command & 0xFFFFu) << 16) | (Movement.Turn.Command & 0xFFFFu);
		}
		if (const std::optional<FMotionCursor> Cursor = Sequence.GetCursor())
		{
			Pose.AnimationId = Cursor->Clip.AnimationId;
			Pose.AnimationFrame = Cursor->Frame;
			Pose.bCyclic = Cursor->bCyclic;
		}
		return Pose;
	}
}
