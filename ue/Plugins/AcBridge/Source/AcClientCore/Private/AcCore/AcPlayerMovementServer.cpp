#include "AcPlayerMovementState.h"
#include "AcRemoteMovementScene.h"

#include "AcCore/AcShadowState.h"
#include "AcObjectFrame.h"

#include <algorithm>
#include <cmath>

namespace AcCore
{
	static bool IsNewerPlayerStamp(uint16_t Candidate, uint16_t Current)
	{
		const int32_t Difference = static_cast<int32_t>(Candidate) - Current;
		return std::abs(Difference) < 32768 ? Difference > 0 : Difference < 0;
	}

	static constexpr double RadiansPerDegree = 0.017453292519943295;

	FVector3 FPlayerMovement::FState::InMoveFrame(uint32_t CellId, const FVector3& Origin) const
	{
		const FDatVector Offset = ObjectFrame::GetOffset({MoveOriginCell, {}},
			{CellId, {Origin.X, Origin.Y, Origin.Z}});
		return {Offset.X, Offset.Y, Offset.Z};
	}

	uint32_t FPlayerMovement::FState::Observe(const FShadowState& World, const FInboundMessage& Message, double Now)
	{
		const FParentEvent* Parent = std::get_if<FParentEvent>(&Message.Payload);
		const uint32_t ChangedId = Parent ? Parent->ChildId : Message.ObjectId;
		if (!bRecordedDrive && ChangedId && ChangedId != World.GetPlayerId())
		{
			// A departed object has left the world (#8244): a later message for it must not put its collision back,
			// or it blocks the player as an invisible wall until it expires (#8813). It returns with its object.
			const auto Found = World.GetObjects().find(ChangedId);
			const bool bInWorld = Found != World.GetObjects().end() && !Found->second.VisibilityExpiry;
			Dat.ObserveObject(ChangedId, bInWorld ? &Found->second.Description : nullptr);
		}
		if (!ObjectId)
		{
			return 0;
		}
		if (const FPlayerTeleport* Teleport = std::get_if<FPlayerTeleport>(&Message.Payload);
			Teleport && !IsNewerPlayerStamp(Timestamps.Teleport, Teleport->TeleportTimestamp) &&
			(!WaitingForTeleport || IsNewerPlayerStamp(Teleport->TeleportTimestamp, *WaitingForTeleport)))
		{
			// As retail's HandlePlayerTeleport, the player's current stamp counts too: GDLE announces a
			// portal with it, and only the arrival's position carries a newer one (#9637).
			WaitingForTeleport = Teleport->TeleportTimestamp;
			bAwaitingArrival = true;
			++TeleportTrip;
			ResetRelativeTurn();
			Stance = MotionCommand::Ready;
			if (!LocalMotion.Actions.empty())
			{
				Sequence.CancelLinks();
				LocalMotion.Actions.clear();
			}
			JumpStarted.reset();
			bStandingJump = false;
		}
		const FQualityDelta* QualityDelta = std::get_if<FQualityDelta>(&Message.Payload);
		const FPrivateQualityUpdate* PrivateQuality = std::get_if<FPrivateQualityUpdate>(&Message.Payload);
		// Private quality messages apply to the local player even without a GameEvent envelope.
		const bool bPrivatePlayerQuality = ObjectId == World.GetPlayerId() &&
			((PrivateQuality && !PrivateQuality->ObjectId) || (QualityDelta && !QualityDelta->ObjectId));
		if (Message.ObjectId != ObjectId && !bPrivatePlayerQuality)
		{
			if (Message.DeletedObject)
			{
				Constraints.UpdateTarget(Message.ObjectId, std::nullopt);
			}
			else
			{
				ObserveTargetTeleport(World, ChangedId, Now);
			}
			return 0;
		}
		const auto Player = World.GetObjects().find(ObjectId);
		if (Player != World.GetObjects().end())
		{
			Body.DescriptionFlags = Player->second.Description.Weenie.DescriptionFlags;
		}
		const uint16_t PreviousTeleport = Timestamps.Teleport;
		uint32_t MoveTarget = 0;
		if (const FUpdatePosition* Position = std::get_if<FUpdatePosition>(&Message.Payload))
		{
			ApplyPosition(Position->Position, Now);
		}
		else if (const FUpdateMotion* Motion = std::get_if<FUpdateMotion>(&Message.Payload))
		{
			MoveTarget = ApplyMovement(Motion->Update, Motion->InstanceTimestamp, World, Now);
		}
		else if (const FUpdatePositionAndMovement* Combined = std::get_if<FUpdatePositionAndMovement>(&Message.Payload))
		{
			ApplyPosition(Combined->Position, Now);
			MoveTarget = ApplyMovement(Combined->Update, Combined->Position.InstanceTimestamp, World, Now);
		}
		else if (const FVectorUpdate* Vector = std::get_if<FVectorUpdate>(&Message.Payload);
			Vector && Vector->InstanceTimestamp == Timestamps.Instance &&
			IsNewerPlayerStamp(Vector->VectorTimestamp, VectorStamp))
		{
			// The local player uses retail autonomy 2. Consume the stamp while
			// keeping the current inertial motion, including during a server move-to.
			VectorStamp = Vector->VectorTimestamp;
		}
		else if (const FSetState* Update = std::get_if<FSetState>(&Message.Payload);
			Update && Update->InstanceTimestamp == Timestamps.Instance)
		{
			if (Player != World.GetObjects().end())
			{
				const uint32_t NextFlags = Player->second.Description.Physics.State;
				const bool bWasEthereal = (Object.PhysicsFlags & ObjectPhysics::Ethereal) != 0;
				const bool bNextEthereal = (NextFlags & ObjectPhysics::Ethereal) != 0;
				Object.PhysicsFlags = NextFlags;
				if (bNextEthereal)
				{
					bPendingEtherealClear = false;
					if (!bWasEthereal)
					{
						Object.SlidingNormal.reset();
					}
				}
				else if (bWasEthereal || bPendingEtherealClear)
				{
					// #9861: keep Ethereal until the player is clear of any non-Static solid object (as #9103 does for doors).
					bPendingEtherealClear = true;
					Object.PhysicsFlags |= ObjectPhysics::Ethereal;
					if (Object.bCellResolved && Dat.FlushCollisionRows(Object.CellId) && !bRecordedDrive)
					{
						Object.SlidingNormal.reset();
					}
					SettlePendingEtherealClear();
				}
			}
			const bool bAccepted = Player != World.GetObjects().end() &&
				Player->second.Description.Physics.Timestamps[2] == Update->StateTimestamp;
			if (bAwaitingArrival && bAccepted && !(Update->StateFlags & PhysicsStateFlags::Hidden))
			{
				// Retail's DoSetState: a player shown again is no longer waiting for the teleport.
				WaitingForTeleport.reset();
				bAwaitingArrival = false;
				Object.UpdateTime = Now;
				if (!bServerControlled && Object.bCellResolved)
				{
					UpdateLocalMotion(HeldInput);
					PublishMotion(Now);
				}
			}
		}
		else if (std::holds_alternative<FMagicCombatEvent>(Message.Payload) ||
			std::holds_alternative<FPlayerDescription>(Message.Payload) ||
			std::holds_alternative<FPrivateQualityUpdate>(Message.Payload) ||
			std::holds_alternative<FQualityDelta>(Message.Payload))
		{
			UpdateQualities(World);
		}
		if (RemoteScene && IsNewerPlayerStamp(Timestamps.Teleport, PreviousTeleport))
		{
			RemoteScene->NotifyTargetTeleport(World, ObjectId, Now);
		}
		// After any position the message applied, so the poses start from the player's final frame (#5728).
		if (Player != World.GetObjects().end())
		{
			ObservePartDescription(Player->second.Description.Physics);
		}
		if (std::holds_alternative<FUpdatePosition>(Message.Payload) ||
			std::holds_alternative<FUpdatePositionAndMovement>(Message.Payload))
		{
			UpdatePartPoses();
		}
		return MoveTarget;
	}

	void FPlayerMovement::FState::ObserveTargetTeleport(const FShadowState& World, uint32_t Id, double Now)
	{
		if (!Id || (MovingToTarget != Id && Constraints.GetStickyId() != Id))
		{
			return;
		}
		const auto Target = World.GetObjects().find(Id);
		if (Target == World.GetObjects().end())
		{
			return;
		}
		const FPhysicsDesc& Physics = Target->second.Description.Physics;
		if (Physics.Timestamps[8] == TargetInstance && !IsNewerPlayerStamp(Physics.Timestamps[4], TargetTeleportStamp))
		{
			return;
		}
		// Retail's teleport_hook tells whoever follows the object, and they stop. Only a newer teleport
		// stamp runs it: a target that merely jumps far is still followed (#9637). A new instance means the object
		// followed has left the world, which ends the follow as well.
		TargetInstance = Physics.Timestamps[8];
		TargetTeleportStamp = Physics.Timestamps[4];
		Constraints.UpdateTarget(Id, std::nullopt);
		if (MovingToTarget == Id)
		{
			ApplyMoveTo(MoveTo.UpdateTarget(Id, std::nullopt, MakeMoveToActor(Now)), Now);
		}
	}

	void FPlayerMovement::FState::PrepareArrival(uint32_t Id, const FPositionPack& Packet)
	{
		// Only for a packet ApplyPosition will place the player from: PrepareCell drops the cells it moves away from.
		if (!ObjectId || Id != ObjectId || Packet.InstanceTimestamp != Timestamps.Instance || !Packet.CellId ||
			IsNewerPlayerStamp(Timestamps.Teleport, Packet.TeleportTimestamp))
		{
			return;
		}
		const bool bRelocates = !Object.bCellResolved || IsNewerPlayerStamp(Packet.TeleportTimestamp, Timestamps.Teleport);
		if (IsNewerPlayerStamp(Packet.ForcePositionTimestamp, Timestamps.ForcePosition) ||
			(bRelocates && IsNewerPlayerStamp(Packet.PositionTimestamp, PositionStamp)))
		{
			Dat.PrepareCell(Packet.CellId);
		}
	}

	void FPlayerMovement::FState::ApplyPosition(const FPositionPack& Packet, double Now)
	{
		if (Packet.InstanceTimestamp != Timestamps.Instance || !Packet.CellId)
		{
			return;
		}
		const bool bNewForce = IsNewerPlayerStamp(Packet.ForcePositionTimestamp, Timestamps.ForcePosition);
		if (bNewForce)
		{
			Timestamps.ForcePosition = Packet.ForcePositionTimestamp;
		}
		if (IsNewerPlayerStamp(Timestamps.Teleport, Packet.TeleportTimestamp) ||
			(!bNewForce && !IsNewerPlayerStamp(Packet.PositionTimestamp, PositionStamp)))
		{
			return;
		}
		PositionStamp = Packet.PositionTimestamp;
		const FTransitionPosition Server{Packet.CellId, {Packet.Origin.X, Packet.Origin.Y, Packet.Origin.Z}};
		const bool bTeleport = IsNewerPlayerStamp(Packet.TeleportTimestamp, Timestamps.Teleport);
		if (!bTeleport)
		{
			LastServerDistance = static_cast<float>(std::sqrt(ObjectFrame::LengthSquared(
				ObjectFrame::GetOffset({Object.CellId, Object.Frame.Origin}, Server))));
			MaximumServerDistance = std::max(MaximumServerDistance, LastServerDistance);
		}
		FObjectPosition Position{Packet.CellId, Packet.Origin, Packet.Rotation};
		if (bNewForce && !bTeleport)
		{
			++ForceCorrections;
			FDatFrame Rotation{{}, Packet.Rotation.W, Packet.Rotation.X, Packet.Rotation.Y, Packet.Rotation.Z};
			ObjectFrame::CopyHeading(Rotation, Object.Frame);
			Position.Rotation = {Rotation.W, Rotation.X, Rotation.Y, Rotation.Z};
			SetPosition(Position, Now);
			const float BlipDistance = (Object.CellId & 0xffffu) < 0x0100u ? 100.0f : 25.0f;
			if (Object.bCellResolved && LastServerDistance > BlipDistance)
			{
				ResetViewerPosition();
			}
			if (IsGrounded())
			{
				Reports.PositionChanged(Now, GetPosition(), Timestamps, Object.Contact->Plane);
			}
			return;
		}
		if (bTeleport || !Object.bCellResolved)
		{
			ResetRelativeTurn();
			Timestamps.Teleport = Packet.TeleportTimestamp;
			if (bTeleport && (!WaitingForTeleport || !IsNewerPlayerStamp(*WaitingForTeleport, Timestamps.Teleport)))
			{
				WaitingForTeleport = Timestamps.Teleport;
				if (!bAwaitingArrival)
				{
					++TeleportTrip; // A teleport no notice announced.
				}
				bAwaitingArrival = false;
			}
			ApplyMoveTo(MoveTo.Cancel(0x3C), Now);
			Constraints.OnTeleport();
			Object.Velocity = {};
			bStandingJump = false;
			JumpStarted.reset();
			SetPosition(Position, Now);
			if (Object.bCellResolved)
			{
				ResetViewerPosition();
			}
			if (!bDeferTeleportCompletion && WaitingForTeleport)
			{
				CompleteTeleport(Timestamps.Teleport, Now);
			}
			else if (!bServerControlled && Object.bCellResolved && !WaitingForTeleport)
			{
				// A press or release during portal space only updates the held input.
				UpdateLocalMotion(HeldInput);
				PublishMotion(Now);
			}
		}
		Constraints.ConstrainTo(Object, Server);
	}

	std::optional<FPlayerTeleportState> FPlayerMovement::FState::GetPendingTeleport() const
	{
		if (!WaitingForTeleport)
		{
			return std::nullopt;
		}
		return FPlayerTeleportState{*WaitingForTeleport,
			Object.bCellResolved && !bAwaitingArrival ? Object.CellId : 0u, TeleportTrip};
	}

	bool FPlayerMovement::FState::CompleteTeleport(uint16_t Stamp, double Now)
	{
		if (!Object.bCellResolved || bAwaitingArrival || WaitingForTeleport != Stamp || Timestamps.Teleport != Stamp)
		{
			return false;
		}
		WaitingForTeleport.reset();
		Object.UpdateTime = Now;
		Reports.TeleportComplete();
		if (!bServerControlled)
		{
			UpdateLocalMotion(HeldInput);
			PublishMotion(Now);
		}
		else
		{
			// Stock reports its motion state on every arrival, still under the server's control after a recall's
			// motion. The server echoes it back as the player's Ready motion (#7276).
			Reports.MotionChanged(Now, ServerMotion, GetPosition(), Timestamps, IsGrounded(), bStandingJump);
		}
		return true;
	}

	uint32_t FPlayerMovement::FState::ApplyMovement(const FMovementUpdate& Update, uint16_t Instance,
		const FShadowState& World, double Now)
	{
		if (Instance != Timestamps.Instance || !IsNewerPlayerStamp(Update.MovementTimestamp, MovementStamp))
		{
			return 0;
		}
		MovementStamp = Update.MovementTimestamp;
		if (IsNewerPlayerStamp(Timestamps.ServerControl, Update.ServerControlTimestamp))
		{
			return 0;
		}
		Timestamps.ServerControl = Update.ServerControlTimestamp;
		if (!Update.AutonomousMovement)
		{
			// The shadow model owns the decoded movement block after Consume.
			const auto Player = World.GetObjects().find(ObjectId);
			if (Player != World.GetObjects().end())
			{
				const FPhysicsDesc& Physics = Player->second.Description.Physics;
				if (Physics.Timestamps[1] == MovementStamp && Physics.DecodedMovement)
				{
					StartServerMovement(*Physics.DecodedMovement, World, Now);
					const FMoveToMotion* Move = std::get_if<FMoveToMotion>(&Physics.DecodedMovement->Motion);
					return Move ? Move->TargetObjectId.value_or(0) : 0;
				}
			}
		}
		return 0;
	}

	std::optional<FMoveToTarget> FPlayerMovement::FState::FindMoveToTarget(const FShadowState& World, uint32_t Id)
	{
		const auto Target = World.GetObjects().find(Id);
		if (Target == World.GetObjects().end())
		{
			return {};
		}
		const FPhysicsDesc& Physics = Target->second.Description.Physics;
		const uint32_t TopLevelId = Physics.Parent.ObjectId ? Physics.Parent.ObjectId : Id;
		const std::optional<FMoveToTargetSample> Sample = FindMoveToSample(World, TopLevelId);
		if (!Sample)
		{
			return {};
		}
		const FPhysicsDesc& TopLevelPhysics = World.GetObjects().at(TopLevelId).Description.Physics;
		TargetInstance = TopLevelPhysics.Timestamps[8];
		TargetTeleportStamp = TopLevelPhysics.Timestamps[4];
		FObjectUpdateBody TargetBody{};
		const FDatMotionTable* UnusedTable = nullptr;
		float TargetHeight = 0.0f;
		Dat.LoadObjectBody(TopLevelPhysics, TargetBody, TargetHeight, UnusedTable);
		return FMoveToTarget{TopLevelId, TargetBody.Radius * TargetBody.Scale, TargetHeight * TargetBody.Scale, Sample};
	}

	std::optional<FMoveToTargetSample> FPlayerMovement::FState::FindMoveToSample(const FShadowState& World,
		uint32_t Id) const
	{
		const auto Target = World.GetObjects().find(Id);
		if (Target == World.GetObjects().end() || !Target->second.Description.Physics.Position.CellId)
		{
			return {};
		}
		const FObjectPosition& Position = Target->second.Description.Physics.Position;
		const FVector3 Origin = InMoveFrame(Position.CellId, Position.Origin);
		return FMoveToTargetSample{Origin, Origin};
	}

	std::optional<FTransitionPosition> FPlayerMovement::FState::FindStickyTargetPosition(
		const FShadowState& World, uint32_t Id) const
	{
		const auto Found = World.GetObjects().find(Id);
		if (Found == World.GetObjects().end())
		{
			return std::nullopt;
		}
		if (const std::optional<FTransitionPosition> Resident = Dat.FindObjectPosition(Id))
		{
			return Resident;
		}
		const FObjectPosition& Position = Found->second.Description.Physics.Position;
		if (!Position.CellId)
		{
			return std::nullopt;
		}
		return FTransitionPosition{Position.CellId, {Position.Origin.X, Position.Origin.Y, Position.Origin.Z}};
	}

	FMoveToActor FPlayerMovement::FState::MakeMoveToActor(double Now) const
	{
		const FDatVector Forward = ObjectFrame::Rotate(Object.Frame, {0, 1, 0});
		const float Heading = static_cast<float>(std::fmod(360.0 + std::atan2(Forward.X, Forward.Y) / RadiansPerDegree, 360.0));
		const FObjectPosition Position = GetPosition();
		return {ObjectId, InMoveFrame(Position.CellId, Position.Origin),
			{Object.CachedVelocity.X, Object.CachedVelocity.Y, Object.CachedVelocity.Z},
			Heading, Body.Radius * Body.Scale, Height * Body.Scale, Now, 0.0, IsGrounded(),
			Sequence.GetPendingActionCount() != 0, false, Sequence.HasPendingMotions()};
	}

	void FPlayerMovement::FState::StartServerMovement(const FMovementData& Data, const FShadowState& World, double Now)
	{
		ResetRelativeTurn();
		bControlChanged = true;
		bServerControlled = true;
		++ServerTakeovers;
		LocalMotion.Actions.clear();
		bStandingJump = false;
		JumpStarted.reset();
		ServerInterpreted.reset();
		MoveToRunRate.reset();
		Constraints.Unstick();
		ServerMotion.Style = 0x80000000u | Data.StyleIndex;
		MoveOriginCell = Object.CellId;
		const FMoveToActor Actor = MakeMoveToActor(Now);
		const FInterpretedMotionState* Interpreted = std::get_if<FInterpretedMotionState>(&Data.Motion);
		if (const FMoveToMotion* Move = std::get_if<FMoveToMotion>(&Data.Motion))
		{
			const std::optional<FMoveToTarget> Target = Move->TargetObjectId
				? FindMoveToTarget(World, *Move->TargetObjectId) : std::nullopt;
			ApplyMoveTo(MoveTo.Start(*Move, Actor, InMoveFrame(Move->CellId, Move->Origin), Target), Now);
		}
		else if (const FTurnToMotion* Turn = std::get_if<FTurnToMotion>(&Data.Motion))
		{
			const std::optional<FMoveToTarget> Target = Turn->Target
				? FindMoveToTarget(World, Turn->Target->ObjectId) : std::nullopt;
			ApplyMoveTo(MoveTo.Start(*Turn, Actor, Target), Now);
		}
		else if (Interpreted)
		{
			const uint32_t Forward = ExpandMotionCommand(Interpreted->ForwardCommandIndex);
		const FMoveToStep Stop = MoveTo.Cancel(0x36);
		ApplyMoveTo(Stop, Now);
		if (!Stop.MotionChanges.empty())
			{
			// Apply the stop before the new action can use the approach gait as its return cycle.
				SelectMotion();
			}
			ServerInterpreted = FMotionMovement{0x80000000u | Interpreted->StyleIndex,
				{Forward ? Forward : MotionCommand::Ready, Interpreted->ForwardSpeed},
				{Interpreted->SidestepCommandIndex ? MotionCommand::SidestepRight : 0u, Interpreted->SidestepSpeed},
				{Interpreted->TurnCommandIndex ? MotionCommand::TurnRight : 0u, Interpreted->TurnSpeed}};
			bStandingJump = Interpreted->bStandingLongJump;
		}
		SelectMotion(Interpreted != nullptr);
		if (Interpreted && Interpreted->StickyTargetId && *Interpreted->StickyTargetId)
		{
			if (const std::optional<FMoveToTarget> Sticky = FindMoveToTarget(World, *Interpreted->StickyTargetId))
			{
				EnableTargetManagers(Sticky->TopLevelObjectId);
				Constraints.StickTo({Sticky->TopLevelObjectId, Sticky->Radius, Sticky->Height}, Now);
				Constraints.UpdateTarget(Sticky->TopLevelObjectId,
					FindStickyTargetPosition(World, Sticky->TopLevelObjectId));
			}
		}
		if (Interpreted && Object.bCellResolved)
		{
			const FAnimationFrameCount FindFrames = [this](uint32_t Id)
			{
				const FDatAnimation* Animation = Dat.FindAnimation(Id);
				return Animation ? static_cast<uint32_t>(Animation->Frames.size()) : 0u;
			};
			for (const FMotionAction& Action : Interpreted->Actions)
			{
				// Interpreted updates repeat active actions. Compare in the 15-bit wire counter.
				if (!ServerActionStamp || IsNewerPlayerStamp(static_cast<uint16_t>(Action.Stamp << 1),
					static_cast<uint16_t>(*ServerActionStamp << 1)))
				{
					ServerActionStamp = Action.Stamp;
					if (const uint32_t Command = ExpandMotionCommand(Action.CommandIndex))
					{
						Sequence.Select(*Table, Command, Action.Speed, FindFrames);
					}
				}
			}
		}
		RefreshPlayback();
	}

	void FPlayerMovement::FState::EnableTargetManagers(uint32_t TargetId)
	{
		if (RemoteScene)
		{
			RemoteScene->EnableTargetManagers(ObjectId, TargetId);
		}
	}

	void FPlayerMovement::FState::ApplyMoveTo(const FMoveToStep& Step, double Now)
	{
		if (Step.bClearTarget)
		{
			MovingToTarget.reset();
		}
		if (Step.TrackTarget)
		{
			MovingToTarget = Step.TrackTarget;
			EnableTargetManagers(*MovingToTarget);
		}
		if (Step.FallbackRunRate)
		{
			MoveToRunRate = Step.FallbackRunRate;
			Interpreter.SetFallbackRunRate(*Step.FallbackRunRate);
		}
		if (Step.Heading)
		{
			SetHeading(*Step.Heading);
		}
		if (Step.StickyTarget)
		{
			EnableTargetManagers(Step.StickyTarget->ObjectId);
			Constraints.StickTo(*Step.StickyTarget, Now);
		}
		for (const FMoveToMotionChange& Change : Step.MotionChanges)
		{
			if (Change.Type == EMoveToMotionChange::StopCompletely)
			{
				const uint32_t Style = ServerMotion.Style;
				ServerMotion = {};
				ServerMotion.Style = Style;
				continue;
			}
			const bool bStart = Change.Type == EMoveToMotionChange::Start;
			// An inherited hold key is resolved when MoveTo dispatches the lane.
			const uint32_t HoldKey = Change.HoldKey ? Change.HoldKey : InheritedMoveToHoldKey;
			if (Change.Command == MotionCommand::TurnLeft || Change.Command == MotionCommand::TurnRight)
			{
				ServerMotion.TurnCommand = bStart ? Change.Command : 0u;
				ServerMotion.TurnHoldKey = HoldKey;
				ServerMotion.TurnSpeed = Change.Rate;
			}
			else
			{
				ServerMotion.ForwardCommand = bStart ? Change.Command : MotionCommand::Ready;
				ServerMotion.ForwardHoldKey = HoldKey;
				ServerMotion.ForwardSpeed = Change.Rate;
			}
		}
	}

	bool FPlayerMovement::FState::TurnToHeading(float Degrees, double Now, bool bRelative, std::optional<bool> bRunRate)
	{
		if (!Object.bCellResolved || WaitingForTeleport || IsDead() || HeldInput.Turn || HeldInput.Heading ||
			!std::isfinite(Degrees))
		{
			return false;
		}
		TakeLocalControl(Now);
		if (bReportTurnMotion != bRelative)
		{
			CancelRelativeTurn(Now);
		}
		// The Decal compass turn is published through the normal position updates.
		bReportTurnMotion = bRelative;
		const FMoveToActor Actor = MakeMoveToActor(Now);
		const double OriginHeading = bRelative ? Actor.Heading : 0.0;
		const double Heading = std::fmod(OriginHeading + std::fmod(Degrees, 360.0) + 360.0, 360.0);
		const FTurnToMotion Goal{{}, 0, 1.0f, static_cast<float>(Heading)};
		// #6901: Decal's FaceHeading flag picks the turn rate, the Run hold key's 1.5x or the walk rate
		// (re/wire/decal-face-heading.md).
		RelativeTurnHoldKey = bRunRate ? (*bRunRate ? RunHoldKey : NoHoldKey) : 0u;
		ApplyRelativeTurn(RelativeTurn.Start(Goal, Actor), Now);
		return true;
	}

	void FPlayerMovement::FState::ApplyRelativeTurn(const FMoveToStep& Step, double Now)
	{
		if (Step.Heading)
		{
			SetHeading(*Step.Heading);
		}
		if (!Step.MotionChanges.empty())
		{
			const FMoveToMotionChange& Change = Step.MotionChanges.back();
			RelativeTurnCommand = Change.Type == EMoveToMotionChange::Start ? Change.Command : 0u;
			if (UpdateLocalMotion(HeldInput) && bReportTurnMotion)
			{
				PublishMotion(Now);
			}
		}
	}

	void FPlayerMovement::FState::CancelRelativeTurn(double Now)
	{
		ApplyRelativeTurn(RelativeTurn.Cancel(0x36), Now);
	}

	void FPlayerMovement::FState::ResetRelativeTurn()
	{
		if (RelativeTurn.IsActive())
		{
			RelativeTurn = {};
			RelativeTurnCommand = 0;
		}
	}

	void FPlayerMovement::FState::SetHeading(float Degrees)
	{
		const double Radians = Degrees * RadiansPerDegree;
		const float ForwardZ = ObjectFrame::Rotate(Object.Frame, {0, 1, 0}).Z;
		ObjectFrame::SetFacing(Object.Frame,
			{static_cast<float>(std::sin(Radians)), static_cast<float>(std::cos(Radians)), ForwardZ});
	}

	void FPlayerMovement::FState::TakeLocalControl(double Now)
	{
		// The player's own movement is never damped by a MoveTo arrival's slide window.
		ArrivalSettleUntil = 0.0;
		if (!bServerControlled || IsDead())
		{
			return;
		}
		ApplyMoveTo(MoveTo.Cancel(0x36), Now);
		// Local input replaces MoveTo, but the in-flight action keeps its sticky target until MotionDone.
		if (Sequence.GetPendingActionCount() == 0)
		{
			Constraints.Unstick();
		}
		bServerControlled = false;
		bControlChanged = true;
		bStandingJump = false;
		// The lanes restart, but the stock interpreter's current hold key outlives a server takeover (#7254).
		const uint32_t HoldKey = LocalMotion.CurrentHoldKey;
		LocalMotion = {};
		LocalMotion.CurrentHoldKey = HoldKey;
		LocalMotion.Style = Sequence.GetStyle();
	}
}
