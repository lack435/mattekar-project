#include "AcPlayerMovementState.h"
#include "AcRemoteMovementScene.h"
#include "AcCore/AcCombatGameplay.h"
#include "AcCore/AcPhysicsMessages.h"
#include "AcCore/AcRemotePositionManager.h"

#include "AcCore/AcShadowState.h"
#include "AcObjectFrame.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace AcCore
{
	static constexpr uint32_t Gravity = 0x400;
	static constexpr uint32_t Fall = 0x40000015;
	static constexpr uint32_t MotionActionBit = 0x10000000u;
	static constexpr uint32_t MotionCycleBit = 0x40000000u;

	static FVector3 ToWire(const FDatVector& Value)
	{
		return {Value.X, Value.Y, Value.Z};
	}

	static FDatVector ToDat(const FVector3& Value)
	{
		return {Value.X, Value.Y, Value.Z};
	}

	FPlayerMovement::FPlayerMovement(bool bInDeferTeleportCompletion)
		: bDeferTeleportCompletion(bInDeferTeleportCompletion)
	{
	}
	FPlayerMovement::~FPlayerMovement() = default;

	bool FPlayerMovement::Open(const std::filesystem::path& DatDirectory, bool bRecordedDrive)
	{
		State = std::make_unique<FState>(bRecordedDrive, RemoteScene, bDeferTeleportCompletion);
		if (!State->Open(DatDirectory))
		{
			State.reset();
		}
		return State != nullptr;
	}

	void FPlayerMovement::Reset()
	{
		State.reset();
	}

	void FPlayerMovement::PrepareArrival(const uint8_t* Message, size_t Size)
	{
		if (!State)
		{
			return;
		}
		if (FUpdatePosition Update; DecodeUpdatePosition(Message, Size, Update))
		{
			State->PrepareArrival(Update.ObjectId, Update.Position);
		}
		else if (FUpdatePositionAndMovement Combined; DecodeUpdatePositionAndMovement(Message, Size, Combined))
		{
			State->PrepareArrival(Combined.ObjectId, Combined.Position);
		}
	}

	uint32_t FPlayerMovement::Observe(const FShadowState& World, const FInboundMessage& Message, double Now)
	{
		return State ? State->Observe(World, Message, Now) : 0;
	}

	std::optional<FPlayerTeleportState> FPlayerMovement::GetPendingTeleport() const
	{
		return State ? State->GetPendingTeleport() : std::nullopt;
	}

	bool FPlayerMovement::CompleteTeleport(uint16_t Stamp, double Now)
	{
		return State && State->CompleteTeleport(Stamp, Now);
	}

	uint16_t FPlayerMovement::GetTeleportStamp() const
	{
		return State ? State->GetTeleportStamp() : 0;
	}

	EPlayerMovementInputResult FPlayerMovement::ApplyInput(const FPlayerMovementInput& Input, double Now)
	{
		return State ? State->ApplyInput(Input, Now) : EPlayerMovementInputResult::None;
	}

	bool FPlayerMovement::JumpToHeading(float Heading, float Extent, float ForwardRate, float SidestepRate, double Now)
	{
		return State && State->JumpToHeading(Heading, Extent, ForwardRate, SidestepRate, Now);
	}

	void FPlayerMovement::TurnToRelativeHeading(float Degrees, double Now)
	{
		if (State)
		{
			State->TurnToHeading(Degrees, Now, true);
		}
	}

	bool FPlayerMovement::TurnToHeading(float Degrees, bool bRunRate, double Now)
	{
		return State && State->TurnToHeading(Degrees, Now, false, bRunRate);
	}

	void FPlayerMovement::CancelRelativeTurn(double Now)
	{
		if (State)
		{
			State->CancelRelativeTurn(Now);
		}
	}

	std::optional<float> FPlayerMovement::GetJumpCharge(double Now) const
	{
		return State ? State->GetJumpCharge(Now) : std::nullopt;
	}

	bool FPlayerMovement::SetStance(uint32_t Command, double Now, bool bToggle)
	{
		return State && State->SetStance(Command, Now, bToggle);
	}

	bool FPlayerMovement::PlayAnimationEmote(uint32_t Command, double Now)
	{
		return State && State->PlayAnimationEmote(Command, Now);
	}

	void FPlayerMovement::PrepareMotion(const FMovementData& Data)
	{
		if (State)
		{
			State->PrepareMotion(Data);
		}
	}

	void FPlayerMovement::PrepareCollisionObject(const FCreateObject& Description)
	{
		if (State)
		{
			State->PrepareCollisionObject(Description);
		}
	}

	void FPlayerMovement::UpdateCollisionObject(uint32_t ObjectId, const FCreateObject* Description,
		const FObjectPosition* Pose, const FMotionCursor* Cursor)
	{
		if (State)
		{
			State->UpdateCollisionObject(ObjectId, Description, Pose, Cursor);
		}
	}

	void FPlayerMovement::ApplyRecordedInput(const FPlayerMovementInput& Input, double Now,
		bool bRunOnTakeover, bool bHoldRunEvent)
	{
		if (State)
		{
			State->ApplyRecordedInput(Input, Now, bRunOnTakeover, bHoldRunEvent);
		}
	}

	void FPlayerMovement::Advance(const FShadowState& World, double Now, bool bEndBeforeSmartBox,
		const FHouseRestrictionEffectSink& PlayHouseRestrictionEffect)
	{
		if (State)
		{
			State->Advance(World, Now, {}, {}, bEndBeforeSmartBox, PlayHouseRestrictionEffect);
		}
	}

	void FPlayerMovement::SetArrivalSlideScale(float Scale)
	{
		if (State)
		{
			State->SetArrivalSlideScale(Scale);
		}
	}

	void FPlayerMovement::AdvanceRecorded(const FShadowState& World, double Now, double PreviousUpdateTime,
		const std::optional<FMotionCursor>& Cursor)
	{
		if (State)
		{
			State->Advance(World, Now, PreviousUpdateTime, Cursor);
		}
	}

	void FPlayerMovement::SeedStartupAnimation(const FShadowState& World, double UpdateTime,
		const std::optional<FMotionCursor>& Cursor, uint32_t MotionState, uint32_t AuxiliaryMotion)
	{
		if (State)
		{
			State->SeedStartupAnimation(World, UpdateTime, Cursor, MotionState, AuxiliaryMotion);
		}
	}

	uint32_t FPlayerMovement::ResolveScript(const FShadowState& World, uint32_t ObjectId, uint32_t ScriptType,
		float Intensity)
	{
		const auto Object = World.GetObjects().find(ObjectId);
		if (!State || Object == World.GetObjects().end())
		{
			return 0;
		}
		const FPhysicsDesc& Physics = Object->second.Description.Physics;
		uint32_t TableId = Physics.PhysicsScriptTableId;
		if (!TableId)
		{
			if (const FDatSetup* Setup = State->FindSetup(Physics.SetupId))
			{
				TableId = Setup->DefaultScriptTableId;
			}
		}
		return TableId ? State->ResolveScript(TableId, ScriptType, Intensity) : 0;
	}

	bool FPlayerMovement::LoadScriptSounds(uint32_t ScriptId, FDatSoundScript& OutScript)
	{
		OutScript = {};
		return State && State->LoadScriptSounds(ScriptId, OutScript);
	}

	uint32_t FPlayerMovement::FindSetupDefaultScript(uint32_t SetupId)
	{
		const FDatSetup* Setup = State && SetupId ? State->FindSetup(SetupId) : nullptr;
		return Setup ? Setup->DefaultScriptId : 0u;
	}

	bool FPlayerMovement::ResolveSound(const FShadowState& World, uint32_t ObjectId, uint32_t SoundType, float Roll,
		FDatSound& OutSound)
	{
		OutSound = {};
		const auto Object = World.GetObjects().find(ObjectId);
		return Object != World.GetObjects().end() &&
			SelectSound(Object->second.Description.Physics.SoundTableId, SoundType, Roll, OutSound);
	}

	bool FPlayerMovement::SelectSound(uint32_t TableId, uint32_t SoundType, float Roll, FDatSound& OutSound)
	{
		OutSound = {};
		return State && State->SelectSound(TableId, SoundType, Roll, OutSound);
	}

	bool FPlayerMovement::CopyResidentSoundPlacements(uint32_t CellId, std::vector<FDatPlacedSound>& Out) const
	{
		return State && State->CopyResidentSoundPlacements(CellId, Out);
	}

	void FPlayerMovement::CopyHeldEthereal(std::vector<uint32_t>& Out) const
	{
		Out.clear();
		if (State)
		{
			State->CopyHeldEthereal(Out);
		}
	}

	bool FPlayerMovement::CopyEnclosedVisibleCells(uint32_t CellId, std::vector<uint16_t>& Out) const
	{
		Out.clear();
		return State && State->CopyEnclosedVisibleCells(CellId, Out);
	}

	std::optional<float> FPlayerMovement::FindTerrainHeight(const FObjectPosition& Position) const
	{
		return State ? State->FindTerrainHeight(Position) : std::nullopt;
	}

	std::vector<FTerrainAmbientPlay> FPlayerMovement::TickTerrainAmbience(const FObjectPosition& Listener,
		double Now, const std::function<float()>& Draw)
	{
		return State ? State->TickTerrainAmbience(Listener, Now, Draw) : std::vector<FTerrainAmbientPlay>{};
	}

	std::vector<FHookSound> FPlayerMovement::TakeHookSounds()
	{
		return State ? State->TakeHookSounds() : std::vector<FHookSound>{};
	}

	std::vector<FHookParticle> FPlayerMovement::TakeHookParticles()
	{
		return State ? State->TakeHookParticles() : std::vector<FHookParticle>{};
	}

	FPlayerMovementSnapshot FPlayerMovement::GetSnapshot() const
	{
		return State ? State->GetSnapshot() : FPlayerMovementSnapshot{};
	}

	std::optional<FTransitionPosition> FPlayerMovement::ResolveViewer(const FTransitionPosition& Pivot,
		const FTransitionPosition& Sought) const
	{
		return State ? State->ResolveViewer(Pivot, Sought) : std::nullopt;
	}

	std::optional<FTransitionPosition> FPlayerMovement::FState::ResolveViewer(const FTransitionPosition& Pivot,
		const FTransitionPosition& Sought) const
	{
		const FSphereTransitionWorld* World = Object.bCellResolved ? Dat.GetResidentWorld() : nullptr;
		if (!World)
		{
			return std::nullopt;
		}
		const FSphereTransitionResult Viewer = World->SweepViewer(Pivot, Sought, ObjectId, Body.DescriptionFlags);
		if (Viewer.bSucceeded)
		{
			return Viewer.Position;
		}
		const FTransitionPosition Adjusted = World->ResolvePlacementDestination(Sought, {});
		return Adjusted.CellId ? std::optional<FTransitionPosition>(Adjusted) : std::nullopt;
	}

	std::vector<FMotionCursor> FPlayerMovement::CopyQueuedClips() const
	{
		return State ? State->CopyQueuedClips() : std::vector<FMotionCursor>{};
	}

	uint32_t FPlayerMovement::GetCurrentHoldKey() const
	{
		return State ? State->GetCurrentHoldKey() : FRawMotionState{}.CurrentHoldKey;
	}

	std::vector<uint32_t> FPlayerMovement::FindShadowCells(uint32_t SetupId, uint16_t Instance)
	{
		return State ? State->FindShadowCells(SetupId, Instance) : std::vector<uint32_t>{};
	}

	std::optional<FDatSphere> FPlayerMovement::FindSelectionSphere(uint32_t SetupId)
	{
		const FDatSetup* Setup = State && SetupId ? State->FindSetup(SetupId) : nullptr;
		if (!Setup || !(Setup->SelectionSphere.Radius > 0.0f))
		{
			return std::nullopt;
		}
		return Setup->SelectionSphere;
	}

	bool FPlayerMovement::IsWithinObjectRange(const FShadowState& World, const FPlayerMovementSnapshot& Player,
		uint32_t TargetId, double Range)
	{
		const auto Local = World.GetObjects().find(World.GetPlayerId());
		const auto Target = World.GetObjects().find(TargetId);
		if (Local == World.GetObjects().end() || Target == World.GetObjects().end())
		{
			return false;
		}
		const FPhysicsDesc& LocalBody = Local->second.Description.Physics;
		const FPhysicsDesc& TargetBody = Target->second.Description.Physics;
		const FObjectPosition& LocalPosition = Player.ObjectId == World.GetPlayerId() && Player.Position.CellId
			? Player.Position : LocalBody.Position;
		const FObjectPosition& TargetPosition = TargetBody.Position;
		if (!LocalPosition.CellId || !TargetPosition.CellId)
		{
			return false;
		}
		const FDatVector Offset = ObjectFrame::GetOffset(
			{LocalPosition.CellId, ToDat(LocalPosition.Origin)}, {TargetPosition.CellId, ToDat(TargetPosition.Origin)});
		const FDatSetup* LocalSetup = State ? State->FindSetup(LocalBody.SetupId) : nullptr;
		const FDatSetup* TargetSetup = State ? State->FindSetup(TargetBody.SetupId) : nullptr;
		const float LocalRadius = LocalSetup ? LocalSetup->Radius * LocalBody.Scale : 0.0f;
		const float TargetRadius = TargetSetup ? TargetSetup->Radius * TargetBody.Scale : 0.0f;
		const float LocalHeight = LocalSetup ? LocalSetup->Height * LocalBody.Scale : 0.0f;
		const float TargetHeight = TargetSetup ? TargetSetup->Height * TargetBody.Scale : 0.0f;
		// Retail cylinder distance subtracts the radii from the 3D origin distance.
		// It then combines any positive radial and vertical gaps.
		const double Radial = std::max(std::sqrt(ObjectFrame::LengthSquared(Offset)) - LocalRadius - TargetRadius, 0.0);
		const float Vertical = std::max(Offset.Z >= 0 ? Offset.Z - LocalHeight : -Offset.Z - TargetHeight, 0.0f);
		return std::isfinite(Radial) && Radial * Radial + static_cast<double>(Vertical) * Vertical <= Range * Range;
	}

	FCombatMotionState FPlayerMovement::GetCombatMotion(const FShadowState& World) const
	{
		return State ? State->GetCombatMotion(World) : FCombatMotionState{};
	}

	std::vector<uint8_t> FPlayerMovement::TakeAction(uint32_t Sequence)
	{
		return State ? State->TakeAction(Sequence) : std::vector<uint8_t>{};
	}

	FObjectPosition FPlayerMovement::FState::GetPosition() const
	{
		return {Object.CellId, ToWire(Object.Frame.Origin), {Object.Frame.W, Object.Frame.X, Object.Frame.Y, Object.Frame.Z}};
	}

	FPlayerMovementSnapshot FPlayerMovement::FState::GetSnapshot() const
	{
		if (!Object.bCellResolved)
		{
			return {};
		}
		FPlayerMovementSnapshot Snapshot{ObjectId, GetPosition(), ToWire(Object.CachedVelocity), SelectedMotion, LastCursor,
			PlaybackGeneration, Timestamps.Teleport, LastServerDistance, MaximumServerDistance,
			ForceCorrections, IsGrounded(), Object.Contact, Object.bWalkable,
			Dat.GetWorld().IsEnclosedCell(Object.CellId)};
		// A server move since the last advance places the authored parts at once, as retail's set_frame would.
		Snapshot.Parts = PartPoses.SampleRetained(LastCursor, PartAnimation, Object.CellId, Object.Frame, PartScale);
		Snapshot.bInMidAir = !Object.Contact && (Object.PhysicsFlags & Gravity) && !WaitingForTeleport && !IsDead();
		Snapshot.ServerTakeovers = ServerTakeovers;
		Snapshot.MoveToTarget = MovingToTarget.value_or(0);
		Snapshot.bMoveToActive = MoveTo.IsActive();
		Snapshot.bServerControlled = bServerControlled;
		Snapshot.StickyTargetId = Constraints.GetStickyId();
		Snapshot.ViewerResetPosition = ViewerResetPosition;
		Snapshot.ViewerResetSequence = ViewerResetSequence;
		Snapshot.PhysicsState = Object.PhysicsFlags;
		Snapshot.StepGate = StepGate;
		Snapshot.RunRate = RunRate;
		return Snapshot;
	}

	std::vector<uint32_t> FPlayerMovement::FState::FindShadowCells(uint32_t SetupId, uint16_t Instance)
	{
		if (!Object.bCellResolved || Timestamps.Instance != Instance)
		{
			return {};
		}
		const FDatSetup* Setup = Dat.FindSetup(SetupId);
		if (!Setup)
		{
			return {};
		}
		return Dat.GetWorld().FindObjectCells(Object.CellId,
			BuildPrimitiveShadowSpheres(*Setup, Object.Frame, false, true), {});
	}

	FCombatMotionState FPlayerMovement::FState::GetCombatMotion(const FShadowState& World) const
	{
		FCombatMotionState Motion;
		Motion.bAvailable = Object.bCellResolved;
		Motion.bInPortal = WaitingForTeleport.has_value();
		Motion.Style = SelectedMotion.Style;
		Motion.bForwardReady = SelectedMotion.Forward.Command == MotionCommand::Ready;
		Motion.PendingActionCount = static_cast<uint32_t>(Sequence.GetPendingActionCount());
		if (const auto& Qualities = World.GetQualities())
		{
			const auto& DataIds = Qualities->Properties.DataIds.Entries;
			constexpr uint32_t CombatManeuverTableQuality = 4;
			if (const auto Maneuver = DataIds.find(CombatManeuverTableQuality); Maneuver != DataIds.end())
			{
				Motion.bHasManeuverTable = Dat.HasManeuverTable(Maneuver->second);
			}
		}
		return Motion;
	}

	bool FPlayerMovement::FState::Initialize(const FShadowState& World, double Now)
	{
		const auto Player = World.GetObjects().find(World.GetPlayerId());
		if (Player == World.GetObjects().end())
		{
			return false;
		}
		const FPhysicsDesc& Physics = Player->second.Description.Physics;
		if (!(Physics.Flags & PhysicsDescFlags::HasPosition) || !Physics.Position.CellId ||
			!Dat.LoadBody(Physics, Body, Height, Table))
		{
			return false;
		}
		const FAnimationFrameCount FindFrames = [this](uint32_t Id)
		{
			const FDatAnimation* Animation = Dat.FindAnimation(Id);
			return Animation ? static_cast<uint32_t>(Animation->Frames.size()) : 0u;
		};
		if (!Sequence.Initialize(*Table, FindFrames).bAccepted)
		{
			return false;
		}
		ObjectId = Player->first;
		Body.ObjectId = ObjectId;
		ObservePartDescription(Physics);
		Body.DescriptionFlags = Player->second.Description.Weenie.DescriptionFlags;
		Dat.ObserveObject(ObjectId, nullptr);
		Object.PhysicsFlags = Physics.State;
		Object.bHasMovementManager = true;
		Object.Velocity = ToDat(Physics.Velocity);
		Object.Omega = ToDat(Physics.Omega);
		PositionStamp = Physics.Timestamps[0];
		MovementStamp = Physics.Timestamps[1];
		VectorStamp = Physics.Timestamps[3];
		Timestamps = {Physics.Timestamps[8], Physics.Timestamps[5], Physics.Timestamps[4], Physics.Timestamps[6]};
		SetPosition(Physics.Position, Now);
		UpdatePartPoses();
		LocalMotion.Style = Sequence.GetStyle();
		ServerMotion.Style = Sequence.GetStyle();
		bNeedsInitialMotion = true;
		UpdateQualities(World);
		if (bRecordedDrive && Physics.AutonomousMovement)
		{
			// The message backlog can acknowledge an earlier takeover before input recording began.
			bServerControlled = false;
		}
		if (Physics.DecodedMovement && !Physics.AutonomousMovement)
		{
			StartServerMovement(*Physics.DecodedMovement, World, Now);
		}
		return true;
	}

	void FPlayerMovement::FState::SetPosition(const FObjectPosition& Position, double Now)
	{
		Object.CellId = Position.CellId;
		Object.Frame = {ToDat(Position.Origin), Position.Rotation.W, Position.Rotation.X, Position.Rotation.Y, Position.Rotation.Z};
		Object.UpdateTime = Now;
		Object.Contact.reset();
		Object.SlidingNormal.reset();
		Object.CachedVelocity = {};
		Object.bWalkable = false;
		Object.bCellResolved = Dat.PrepareCell(Position.CellId);
		Object.bActive = Object.bCellResolved;
		Dat.FlushCollisionRows(Position.CellId);
		if (!Object.bCellResolved || !Body.Sphere)
		{
			return;
		}

		// Local teleports and force corrections use the same destination placement as a remote snap.
		const FSphereTransitionResult Placement = ResolveObjectPlacement(Dat.GetWorld(),
			{Object.CellId, Object.Frame}, Body, Object.PhysicsFlags, false);
		if (Placement.bSucceeded)
		{
			Object.CellId = Placement.Position.CellId;
			Object.Frame.Origin = Placement.Position.Origin;
			Object.Contact = Placement.Contact;
			Object.SlidingNormal = Placement.SlidingNormal;
			Object.bWalkable = Placement.bWalkable;
		}
		SettlePendingEtherealClear();
	}

	void FPlayerMovement::FState::SettlePendingEtherealClear()
	{
		if (!bPendingEtherealClear || !Object.bCellResolved)
		{
			return;
		}
		const std::optional<FResidentOccupant> Occupant = FindCollisionOccupant();
		if (!Occupant)
		{
			return;
		}
		if (Occupant->ObjectId && Dat.GetWorld().OverlapsNonStaticObject(Occupant->Position, Occupant->Sphere,
			Occupant->SecondarySphere, Occupant->ObjectId, Body.DescriptionFlags))
		{
			return;
		}
		Object.PhysicsFlags &= ~ObjectPhysics::Ethereal;
		bPendingEtherealClear = false;
	}

	std::optional<FResidentOccupant> FPlayerMovement::FState::FindCollisionOccupant() const
	{
		if (!ObjectId || !Object.CellId)
		{
			return std::nullopt;
		}
		if (!Body.Sphere)
		{
			// Placed, with no body to stand in anything.
			return FResidentOccupant{};
		}
		const auto Orient = [this](const FDatSphere& Sphere)
		{
			return FDatSphere{ObjectFrame::Rotate(Object.Frame, ObjectFrame::ScaleVector(Sphere.Center, Body.Scale)),
				Sphere.Radius * Body.Scale};
		};
		return FResidentOccupant{ObjectId, {Object.CellId, Object.Frame.Origin}, Orient(*Body.Sphere),
			Body.SecondarySphere ? std::optional<FDatSphere>(Orient(*Body.SecondarySphere)) : std::nullopt};
	}

	void FPlayerMovement::FState::UpdateQualities(const FShadowState& World)
	{
		if (const std::optional<FPlayerDescriptionQualities>& Qualities = World.GetQualities())
		{
			const FDerivedQualities Derived(*Qualities, World.GetEnchantmentRegistry(), Dat.GetQualities());
			const FBurden Load = Derived.GetBurden();
			Burden = Load.Load;
			RunRate = CalculateRunRate(static_cast<int32_t>(Derived.GetSkill(24).value_or(0)), Burden);
			bRunRateKnown = true;
			JumpSkill = Derived.GetSkill(22).value_or(0);
			bCanJump = Load.bCanJump;
		}
	}

	void FPlayerMovement::FState::SelectMotion(bool bDispatchInterpretedAction)
	{
		FMotionMovement Motion = bServerControlled
			? (ServerInterpreted ? *ServerInterpreted :
				Interpreter.InterpretRawMovement(ServerMotion,
					FMotionWeenie{true, bRunRateKnown ? std::optional<float>(RunRate) : MoveToRunRate}))
			: Interpreter.InterpretRawMovement(LocalMotion, FMotionWeenie{true, RunRate});
		if (!IsGrounded() && (Object.PhysicsFlags & Gravity))
		{
			Motion.Forward = {Fall, 1.0f};
			Motion.Sidestep = {};
		}
		else if (bStandingJump)
		{
			Motion.Forward = {MotionCommand::Ready, 1.0f};
			Motion.Sidestep = {};
		}
		const FAnimationFrameCount FindFrames = [this](uint32_t Id)
		{
			const FDatAnimation* Animation = Dat.FindAnimation(Id);
			return Animation ? static_cast<uint32_t>(Animation->Frames.size()) : 0u;
		};
		// A change of control out of a motion that forbids a jump keeps forbidding it until the change is through.
		Sequence.SetJumpPolicy(Motion.Forward.Command, bControlChanged && !MotionCommand::AllowsJump(SelectedMotion.Forward.Command));
		bControlChanged = false;
		const bool bStyleChanged = Sequence.GetStyle() != Motion.Style;
		if (bStyleChanged)
		{
			Sequence.Select(*Table, Motion.Style, 1.0f, FindFrames);
		}
		const auto SelectLane = [&](const FMotionCommandRate& Previous, const FMotionCommandRate& Next, bool bDispatch = false)
		{
			if (bDispatch || bNeedsInitialMotion || bStyleChanged || Previous.Command != Next.Command || Previous.Rate != Next.Rate)
			{
				if (!Next.Command && Previous.Command)
				{
					Sequence.Stop(*Table, Previous.Command, FindFrames);
				}
				else if (Next.Command)
				{
					Sequence.Select(*Table, Next.Command, Next.Rate, FindFrames);
				}
			}
		};
		const bool bDispatchForward = bDispatchInterpretedAction && (Motion.Forward.Command & MotionActionBit);
		SelectLane(SelectedMotion.Forward, Motion.Forward, bDispatchForward);
		SelectLane(SelectedMotion.Sidestep, Motion.Sidestep);
		SelectLane(SelectedMotion.Turn, Motion.Turn);
		Sequence.SetJumpPolicy(Motion.Forward.Command, false);
		SelectedMotion = Motion;
		bNeedsInitialMotion = false;
	}

	bool FPlayerMovement::FState::SetStance(uint32_t Command, double Now, bool bToggle)
	{
		// CMotionInterp::DoMotion refuses Crouch, Sitting and Sleeping outside the peace style; a stance needs the
		// player standing on the ground, in the world.
		constexpr uint32_t PeaceStyle = 0x8000003Du;
		if (!Object.bCellResolved || WaitingForTeleport || IsDead() || !IsGrounded() || bStandingJump ||
			(Command != MotionCommand::Ready && Sequence.GetStyle() != PeaceStyle))
		{
			return false;
		}
		if (bToggle && Stance == Command)
		{
			Command = MotionCommand::Ready;
		}
		// A keyboard command takes control from the server, as retail's HandleKeyboardCommand does.
		ResetRelativeTurn();
		TakeLocalControl(Now);
		Stance = Command;
		if (UpdateLocalMotion(HeldInput))
		{
			PublishMotion(Now);
		}
		return Stance == Command;
	}

	bool FPlayerMovement::FState::PlayAnimationEmote(uint32_t Command, double Now)
	{
		constexpr uint32_t PeaceStyle = 0x8000003Du;
		constexpr size_t MaxPendingActions = 6;
		const bool bHeldPose = (Command & MotionCycleBit) != 0;
		if (!MotionCommand::IsAnimationEmote(Command) || !Object.bCellResolved || WaitingForTeleport || IsDead() ||
			!IsGrounded() || bStandingJump || Sequence.GetStyle() != PeaceStyle ||
			(!bHeldPose && Sequence.GetPendingActionCount() >= MaxPendingActions))
		{
			return false;
		}

		CancelRelativeTurn(Now);
		TakeLocalControl(Now);
		if (bHeldPose)
		{
			const uint32_t PreviousForward = LocalMotion.ForwardCommand;
			LocalMotion.ForwardCommand = Command;
			SelectMotion();
			if (Sequence.GetSubstate() != Command)
			{
				LocalMotion.ForwardCommand = PreviousForward;
				SelectMotion();
				return false;
			}
			Stance = Command;
			PublishMotion(Now);
			RefreshPlayback();
			return true;
		}

		Stance = MotionCommand::Ready;
		FPlayerMovementInput Idle;
		Idle.bRun = HeldInput.bRun;
		UpdateLocalMotion(Idle);
		PublishMotion(Now);
		const FAnimationFrameCount FindFrames = [this](uint32_t Id)
		{
			const FDatAnimation* Animation = Dat.FindAnimation(Id);
			return Animation ? static_cast<uint32_t>(Animation->Frames.size()) : 0u;
		};
		if (!Sequence.Select(*Table, Command, 1.0f, FindFrames).bAccepted)
		{
			return false;
		}
		AnimationEmoteStamp = static_cast<uint16_t>((AnimationEmoteStamp + 1u) & 0x7fffu);
		LocalMotion.Actions.push_back({static_cast<uint16_t>(Command), AnimationEmoteStamp, true, 1.0f});
		PublishMotion(Now);
		RefreshPlayback();
		return true;
	}

	void FPlayerMovement::FState::PublishMotion(double Now)
	{
		// The wire list retains actions only while their animation links remain queued.
		std::vector<FMotionAction>& Actions = LocalMotion.Actions;
		const size_t Pending = Sequence.GetPendingActionCount();
		if (Actions.size() > Pending)
		{
			Actions.erase(Actions.begin(), Actions.end() - static_cast<std::ptrdiff_t>(Pending));
		}
		if (bLocalTurnIsRelative && !bReportTurnMotion)
		{
			// A compass turn (TurnToHeading) reports only through position updates: a motion published while it
			// runs, as when Run toggles under held forward, carries no turn lane (#6901).
			FRawMotionState Published = LocalMotion;
			Published.TurnCommand = 0;
			Published.TurnSpeed = 1.0f;
			Published.TurnHoldKey = 0;
			Reports.MotionChanged(Now, Published, GetPosition(), Timestamps, IsGrounded(), bStandingJump);
			return;
		}
		Reports.MotionChanged(Now, LocalMotion, GetPosition(), Timestamps, IsGrounded(), bStandingJump);
	}

	bool FPlayerMovement::FState::UpdateLocalMotion(const FPlayerMovementInput& Input)
	{
		if (Input.Heading && std::isfinite(*Input.Heading))
		{
			SetHeading(*Input.Heading);
		}
		if (Input.Forward || Input.Sidestep || Input.Turn || RelativeTurnCommand)
		{
			// Any locomotion stands a held stance back up, and stopping returns to Ready, not to the stance.
			Stance = MotionCommand::Ready;
		}
		const uint32_t Forward = Input.Forward > 0 ? MotionCommand::WalkForward :
			(Input.Forward < 0 ? MotionCommand::WalkBackwards : Stance);
		const uint32_t Side = Input.Sidestep > 0 ? MotionCommand::SidestepRight :
			(Input.Sidestep < 0 ? MotionCommand::SidestepLeft : 0u);
		const uint32_t Turn = Input.Turn > 0 ? MotionCommand::TurnRight :
			(Input.Turn < 0 ? MotionCommand::TurnLeft : RelativeTurnCommand);
		const float TurnSpeed = Input.Turn && std::isfinite(Input.TurnSpeed)
			? std::clamp(Input.TurnSpeed, 0.0f, 1.5f) : 1.0f;
		// The stock current hold key starts as None and only locomotion or a hold-run change sets it, so a
		// stance or attack made standing still keeps whatever the last movement left (#7254).
		const uint32_t Hold = (Input.Forward || Input.Sidestep || Input.Turn)
			? (Input.bRun ? RunHoldKey : NoHoldKey) : LocalMotion.CurrentHoldKey;
		// A turn RelativeTurn drives may carry its own hold key (TurnToHeading); 0 follows the current one.
		bLocalTurnIsRelative = !Input.Turn && RelativeTurnCommand;
		const uint32_t TurnHold = bLocalTurnIsRelative ? RelativeTurnHoldKey : 0u;
		const bool bLanesChanged = LocalMotion.ForwardCommand != Forward || LocalMotion.SidestepCommand != Side ||
			LocalMotion.TurnCommand != Turn || LocalMotion.TurnSpeed != TurnSpeed || LocalMotion.TurnHoldKey != TurnHold;
		const bool bGaitChanged = LocalMotion.CurrentHoldKey != Hold;
		LocalMotion.ForwardCommand = Forward;
		LocalMotion.SidestepCommand = Side;
		LocalMotion.TurnCommand = Turn;
		LocalMotion.TurnSpeed = TurnSpeed;
		LocalMotion.TurnHoldKey = TurnHold;
		LocalMotion.CurrentHoldKey = Hold;
		SelectMotion();
		return bLanesChanged || (bGaitChanged && (Input.Forward || Side || Turn));
	}

	EPlayerMovementInputResult FPlayerMovement::FState::ApplyInput(FPlayerMovementInput Input, double Now,
		std::optional<bool> RunOnTakeover, bool bHoldRunEvent)
	{
		if (RunOnTakeover)
		{
			if (Input.Heading)
			{
				CancelRelativeTurn(Now);
				if (Object.bCellResolved && !WaitingForTeleport && std::isfinite(*Input.Heading))
				{
					SetHeading(*Input.Heading);
				}
				return EPlayerMovementInputResult::None;
			}
			if (bHoldRunEvent && HeldInput.bEnabled && Input.bRun == HeldInput.bRun)
			{
				return EPlayerMovementInputResult::None;
			}
			if (!bHoldRunEvent)
			{
				Input.bRun = HeldInput.bRun;
			}
		}
		const bool bJumpPressed = Input.bJump && !HeldInput.bJump;
		const bool bJumpReleased = !Input.bJump && HeldInput.bJump;
		if (bJumpPressed)
		{
			Stance = MotionCommand::Ready;
		}
		const bool bRunChanged = Input.bRun != HeldInput.bRun;
		const bool bRefreshInterpretedAction = bRunChanged && (bHoldRunEvent || (!RunOnTakeover && Input.bEnabled)) &&
			bServerControlled && ServerInterpreted && (ServerInterpreted->Forward.Command & MotionActionBit);
		const bool bNewControl = Input.bEnabled && !bHoldRunEvent &&
			((Input.Forward && Input.Forward != HeldInput.Forward) || (Input.Turn && Input.Turn != HeldInput.Turn) ||
				(Input.Sidestep && Input.Sidestep != HeldInput.Sidestep) || bJumpPressed ||
				(Input.Heading && !Input.bHeadingYields && Input.Heading != HeldInput.Heading) ||
				(!RunOnTakeover && bRunChanged && HeldInput.bEnabled && !bRefreshInterpretedAction));
		if (RunOnTakeover && bNewControl && bServerControlled)
		{
			Input.bRun = *RunOnTakeover;
		}
		const bool bHasLocomotionInput = Input.Forward || Input.Sidestep || Input.Turn;
		const bool bHoldChanged = HeldInput.bEnabled && Input.bRun != HeldInput.bRun;
		HeldInput = Input;
		if (!Object.bCellResolved || WaitingForTeleport || IsDead())
		{
			return EPlayerMovementInputResult::None;
		}
		// An SDK compass turn can run while the game viewport has no keyboard focus.
		if (bNewControl || (!Input.bEnabled && bReportTurnMotion) || Input.Heading)
		{
			ResetRelativeTurn();
		}
		// The stock interpreter starts with no hold key. Manual locomotion and
		// modifier changes set it, and releasing movement or losing focus retains it.
		if (Input.bEnabled && (bHasLocomotionInput || bHoldRunEvent || bHoldChanged))
		{
			InheritedMoveToHoldKey = Input.bRun ? RunHoldKey : NoHoldKey;
		}
		if (bNewControl)
		{
			TakeLocalControl(Now);
		}
		// A run modifier change standing still sets the raw hold key too (#7254), after a takeover has reset the
		// local motion; with locomotion, UpdateLocalMotion takes it and republishes the gait.
		if (Input.bEnabled && bHoldChanged && !bHasLocomotionInput)
		{
			LocalMotion.CurrentHoldKey = InheritedMoveToHoldKey;
		}
		if (bServerControlled)
		{
			if (bRefreshInterpretedAction)
			{
				SelectMotion(true);
				RefreshPlayback();
			}
			return EPlayerMovementInputResult::None;
		}
		if (bHoldRunEvent)
		{
			// The bridge changes the hold key and reapplies the existing movement lanes.
			const uint32_t Hold = Input.bRun ? RunHoldKey : NoHoldKey;
			if (LocalMotion.CurrentHoldKey != Hold)
			{
				LocalMotion.CurrentHoldKey = Hold;
				SelectMotion();
				if (Input.Forward || Input.Sidestep || Input.Turn)
				{
					PublishMotion(Now);
				}
			}
			return EPlayerMovementInputResult::None;
		}
		if (UpdateLocalMotion(Input))
		{
			PublishMotion(Now);
		}
		if (!Input.bEnabled && JumpStarted)
		{
			JumpStarted.reset();
			if (bStandingJump)
			{
				bStandingJump = false;
				SelectMotion();
				PublishMotion(Now);
			}
		}
		else if (bJumpPressed)
		{
			return PressJump(Now);
		}
		else if (bJumpReleased)
		{
			return ReleaseJump(Now);
		}
		return EPlayerMovementInputResult::None;
	}

	void FPlayerMovement::FState::ApplyRecordedInput(const FPlayerMovementInput& Input, double Now,
		bool bRunOnTakeover, bool bHoldRunEvent)
	{
		ApplyInput(Input, Now, bRunOnTakeover, bHoldRunEvent);
		// A recorded publication can follow this edge before the next object tick.
		RefreshPlayback();
	}

	EPlayerMovementInputResult FPlayerMovement::FState::PressJump(double Now)
	{
		if (!bCanJump)
		{
			return Burden >= 2.0f ? EPlayerMovementInputResult::JumpBlockedByBurden : EPlayerMovementInputResult::None;
		}
		const uint32_t Forward = SelectedMotion.Forward.Command;
		if (Forward == 0x40000008u || (Forward >= 0x41000012u && Forward <= 0x41000014u))
		{
			return EPlayerMovementInputResult::JumpBlockedByPosition;
		}
		JumpStarted = Now;
		bStandingJump = IsGrounded() && Forward == MotionCommand::Ready &&
			!SelectedMotion.Sidestep.Command && !SelectedMotion.Turn.Command;
		SelectMotion();
		PublishMotion(Now);
		return EPlayerMovementInputResult::None;
	}

	std::optional<float> FPlayerMovement::FState::GetJumpCharge(double Now) const
	{
		if (!JumpStarted)
		{
			return std::nullopt;
		}
		const double FullCharge = SelectedMotion.Style == 0x80000046u ? 0.8 : 1.0;
		return static_cast<float>(std::clamp((Now - *JumpStarted) / FullCharge, 0.001, 1.0));
	}

	EPlayerMovementInputResult FPlayerMovement::FState::ReleaseJump(double Now)
	{
		ArrivalSettleUntil = 0.0;
		const std::optional<float> Charge = GetJumpCharge(Now);
		if (!Charge)
		{
			return EPlayerMovementInputResult::None;
		}
		JumpStarted.reset();
		bStandingJump = false;
		const FMotionMovement Ground = Interpreter.InterpretRawMovement(LocalMotion, FMotionWeenie{true, RunRate});
		const EPlayerMovementInputResult Refusal = FindJumpRefusal();
		LaunchJump(Ground, *Charge, Now);
		return Refusal;
	}

	EPlayerMovementInputResult FPlayerMovement::FState::FindJumpRefusal() const
	{
		if (!IsGrounded())
		{
			return EPlayerMovementInputResult::JumpBlockedInAir;
		}
		if (Constraints.IsFullyConstrained())
		{
			return EPlayerMovementInputResult::None; // Retail refuses this one without a word.
		}
		if (Sequence.IsJumpBlocked())
		{
			return EPlayerMovementInputResult::JumpBlockedByPosition;
		}
		if (!bCanJump && Burden >= 2.0f)
		{
			return EPlayerMovementInputResult::JumpBlockedByBurden;
		}
		return IsJumpHeldByMotion() ? EPlayerMovementInputResult::JumpBlockedByPosition : EPlayerMovementInputResult::None;
	}

	bool FPlayerMovement::FState::IsJumpHeldByMotion() const
	{
		// Retail tests both, one after the other: the oldest unfinished motion, then the forward command held now.
		return Sequence.IsJumpBlocked() || !MotionCommand::AllowsJump(SelectedMotion.Forward.Command);
	}

	bool FPlayerMovement::FState::JumpToHeading(float Heading, float Extent, float ForwardRate, float SidestepRate,
		double Now)
	{
		if (!std::isfinite(Heading) || !std::isfinite(Extent) || Extent < 0.0f || Extent > 1.0f ||
			!std::isfinite(ForwardRate) || std::abs(ForwardRate) > 4.5f ||
			!std::isfinite(SidestepRate) || std::abs(SidestepRate) > 3.0f)
		{
			return false;
		}
		FMotionMovement Ground{};
		Ground.Forward = {ForwardRate < 0.0f ? MotionCommand::WalkForward : MotionCommand::RunForward, ForwardRate};
		Ground.Sidestep = {MotionCommand::SidestepRight, SidestepRate};
		return LaunchJump(Ground, std::max(0.001f, Extent), Now, Heading);
	}

	bool FPlayerMovement::FState::LaunchJump(const FMotionMovement& Ground, float Extent, double Now,
		std::optional<float> Heading)
	{
		if (Heading && (!Object.bCellResolved || WaitingForTeleport || IsDead() || JumpStarted))
		{
			return false;
		}
		if (!bCanJump || !IsGrounded() || Constraints.IsFullyConstrained() || IsJumpHeldByMotion())
		{
			SelectMotion();
			return false;
		}
		if (Heading)
		{
			ArrivalSettleUntil = 0.0;
			Stance = MotionCommand::Ready;
			CancelRelativeTurn(Now);
			TakeLocalControl(Now);
			SetHeading(*Heading);
		}
		const FVector3 GroundVelocity = GetGroundMotionVelocity(Ground, RunRate);
		FDatVector Launch{GroundVelocity.X, GroundVelocity.Y, 0};
		const double Skill = JumpSkill;
		const float Load = Burden < 1.0f ? 1.0f : std::max(0.0f, 2.0f - Burden);
		const float HeightMetres = static_cast<float>(std::max(static_cast<double>(0.35f),
			(Skill / (Skill + 1300.0) * 22.2f + 0.05f) * Load * Extent));
		Launch.Z = static_cast<float>(std::sqrt(HeightMetres * 19.6));
		Object.Velocity = ObjectFrame::Rotate(Object.Frame, Launch);
		Object.bWalkable = false;
		// The jump must be able to leave the previous support plane.
		Object.Contact.reset();
		if (Sequence.GetPendingActionCount())
		{
			// The jump cuts an action short, a swing say, and with it the action's hold on its target.
			Constraints.Unstick();
		}
		Sequence.CancelLinks();
		SelectMotion();
		Reports.Jump(Extent, ToWire(Launch), GetPosition(), Timestamps);
		return true;
	}

	bool FPlayerMovement::FState::SeedSettledStartupMotion(uint32_t MotionState, uint32_t AuxiliaryMotion,
		const FMotionCursor& Cursor)
	{
		if (!bRecordedDrive || !MotionState || AuxiliaryMotion || !Cursor.bCyclic || MoveTo.IsActive() || bStandingJump)
		{
			return false;
		}
		const uint32_t Style = ExpandMotionCommand(static_cast<uint16_t>(MotionState >> 16));
		const uint32_t Forward = ExpandMotionCommand(static_cast<uint16_t>(MotionState));
		const auto StyleDefault = Table->StyleDefaults.find(Style);
		if (StyleDefault == Table->StyleDefaults.end() || (Forward != StyleDefault->second && !(Forward & MotionActionBit)))
		{
			return false;
		}

		const FAnimationFrameCount FindFrames = [this](uint32_t Id)
		{
			const FDatAnimation* Animation = Dat.FindAnimation(Id);
			return Animation ? static_cast<uint32_t>(Animation->Frames.size()) : 0u;
		};
		FMotionSequence Settled;
		if (!Settled.Initialize(*Table, FindFrames).bAccepted || !Settled.Select(*Table, Style, 1.0f, FindFrames).bAccepted)
		{
			return false;
		}
		Settled.CancelLinks();
		if (!Settled.SeedMatchingCursor(Cursor))
		{
			return false;
		}

		// A completed action can remain in the forward lane while the default cycle plays.
		Sequence = std::move(Settled);
		SelectedMotion = {Style, {Forward, 1.0f}, {}, {}};
		FRawMotionState& Motion = bServerControlled ? ServerMotion : LocalMotion;
		Motion.Style = Style;
		Motion.ForwardCommand = Forward;
		Motion.ForwardSpeed = 1.0f;
		Motion.SidestepCommand = 0;
		Motion.TurnCommand = 0;
		if (bServerControlled && ServerInterpreted)
		{
			ServerInterpreted = SelectedMotion;
		}
		return true;
	}

	void FPlayerMovement::FState::SeedStartupAnimation(const FShadowState& World, double UpdateTime,
		const std::optional<FMotionCursor>& Cursor, uint32_t MotionState, uint32_t AuxiliaryMotion)
	{
		if (!ObjectId && !Initialize(World, UpdateTime))
		{
			return;
		}
		SelectMotion();
		Object.UpdateTime = UpdateTime;
		if (Cursor && !SeedSettledStartupMotion(MotionState, AuxiliaryMotion, *Cursor))
		{
			Sequence.SeedMatchingCursor(*Cursor);
		}
		LastCursor = Sequence.GetCursor();
		UpdatePartPoses();
	}

	static bool IsAdmittedToHouse(const FPublicWeenieDesc& House, uint32_t MoverId, uint32_t MonarchId)
	{
		constexpr uint32_t OpenHouse = 1u;
		if (!House.HouseOwnerId || House.HouseOwnerId == MoverId || !House.Restrictions)
		{
			return true;
		}
		const FRestrictionDatabase& Restrictions = *House.Restrictions;
		return (Restrictions.Bitmask & OpenHouse) || (Restrictions.MonarchId && Restrictions.MonarchId == MonarchId) ||
			std::any_of(Restrictions.Entries.begin(), Restrictions.Entries.end(), [MoverId](const FRestrictionEntry& Entry)
			{
				return Entry.ObjectId == MoverId;
			});
	}

	void FPlayerMovement::FState::Advance(const FShadowState& World, double Now,
		std::optional<double> PreviousUpdateTime, const std::optional<FMotionCursor>& CursorSeed, bool bEndBeforeSmartBox,
		const FHouseRestrictionEffectSink& PlayHouseRestrictionEffect)
	{
		if (!ObjectId && !Initialize(World, Now))
		{
			return;
		}
		if (!Object.bCellResolved && Dat.PrepareCell(Object.CellId))
		{
			SetPosition(GetPosition(), Now);
			if (Object.bCellResolved && WaitingForTeleport)
			{
				ResetViewerPosition();
				if (!bDeferTeleportCompletion)
				{
					CompleteTeleport(*WaitingForTeleport, Now);
				}
			}
		}
		if (!Object.bCellResolved || WaitingForTeleport)
		{
			StepGate = WaitingForTeleport ? EMotionStepGate::WaitingForTeleport : EMotionStepGate::CellUnresolved;
			return;
		}
		if (!bRecordedDrive && bServerControlled && !IsDead() && !MoveTo.IsActive() && !Sequence.GetPendingActionCount() &&
			HeldInput.bEnabled && (HeldInput.Forward || HeldInput.Sidestep || HeldInput.Turn))
		{
			TakeLocalControl(Now);
			ApplyInput(HeldInput, Now);
		}
		SelectMotion();
		if (PreviousUpdateTime)
		{
			Object.UpdateTime = *PreviousUpdateTime;
		}
		if (CursorSeed)
		{
			Sequence.SeedMatchingCursor(*CursorSeed);
		}
		if (Dat.FlushCollisionRows(Object.CellId) && !PreviousUpdateTime)
		{
			// Live prediction may only learn a blocker was removed from its wire update.
			Object.SlidingNormal.reset();
		}
		SettlePendingEtherealClear();
		FObjectUpdateInput Input{&Sequence, [this](uint32_t Id) { return Dat.FindAnimation(Id); },
			FTransitionPosition{Object.CellId, Object.Frame.Origin},
			nullptr, &Constraints, [this, &World](uint32_t Id) { return FindStickyTargetPosition(World, Id); },
			RunRate * 4.0f, {}, false};
		if (ArrivalSlideScale < 1.0f)
		{
			Input.MotionOriginScale = [this]()
			{
				return Object.UpdateTime < ArrivalSettleUntil ? ArrivalSlideScale : 1.0f;
			};
		}
		constexpr uint32_t HouseBarrierBypassFlags = (1u << 20) | (1u << 22);
		if (const auto Mover = World.GetObjects().find(ObjectId); Mover != World.GetObjects().end() &&
			(Mover->second.Description.Weenie.DescriptionFlags & HouseBarrierBypassFlags) != HouseBarrierBypassFlags)
		{
			const uint32_t MonarchId = Mover->second.Description.Weenie.MonarchId;
			Input.CheckHouseEntry = [this, &World, MonarchId, &PlayHouseRestrictionEffect](uint32_t MarkerId, FDatVector Velocity)
			{
				const auto Marker = World.GetObjects().find(MarkerId);
				if (Marker == World.GetObjects().end())
				{
					return EHouseEntryResult::MarkerUnavailable;
				}
				const FPublicWeenieDesc& House = Marker->second.Description.Weenie;
				if (IsAdmittedToHouse(House, ObjectId, MonarchId))
				{
					return EHouseEntryResult::Allowed;
				}
				if (House.PhysicsScript && PlayHouseRestrictionEffect)
				{
					const float Speed = std::hypot(Velocity.X, Velocity.Y, Velocity.Z);
					PlayHouseRestrictionEffect({ObjectId, House.PhysicsScript, std::clamp(Speed * 0.1f, 0.0f, 1.0f)});
				}
				return EHouseEntryResult::Denied;
			};
		}
		// A server MoveTo's forward stop opens the arrival window; a forward start closes it.
		const auto NoteForwardChanges = [this](const FMoveToStep& MoveStep)
		{
			for (const FMoveToMotionChange& Change : MoveStep.MotionChanges)
			{
				if (Change.Command == MotionCommand::RunForward || Change.Command == MotionCommand::WalkForward)
				{
					ArrivalSettleUntil = Change.Type == EMoveToMotionChange::Start
						? 0.0 : Object.UpdateTime + ArrivalSettleSeconds;
				}
			}
		};
		Input.AdvanceMovement = [&, bWasGrounded = IsGrounded(), PendingActions = Sequence.GetPendingActionCount()]() mutable
		{
			if (RemoteScene)
			{
				RemoteScene->NotifyTargetSubstep(World, ObjectId,
					{{Object.CellId, Object.Frame.Origin}, Object.CachedVelocity}, Object.UpdateTime, Now);
			}
			const bool bGrounded = IsGrounded();
			const bool bGroundingChanged = bWasGrounded != bGrounded;
			const size_t RemainingActions = Sequence.GetPendingActionCount();
			if (RemainingActions < PendingActions || (bGroundingChanged && RemainingActions != 0))
			{
				// MotionDone releases stickiness after a completed or cancelled action.
				Constraints.Unstick();
			}
			if (bGroundingChanged)
			{
				Sequence.CancelLinks();
				SelectMotion();
				bWasGrounded = bGrounded;
			}
			if (MovingToTarget)
			{
				const FMoveToStep TargetStep = MoveTo.UpdateTarget(*MovingToTarget,
					FindMoveToSample(World, *MovingToTarget), MakeMoveToActor(Now));
				ApplyMoveTo(TargetStep, Now);
				NoteForwardChanges(TargetStep);
				if (!TargetStep.MotionChanges.empty())
				{
					SelectMotion();
				}
			}
			const FMoveToStep Step = MoveTo.Advance(MakeMoveToActor(Now));
			ApplyMoveTo(Step, Now);
			NoteForwardChanges(Step);
			if (!Step.MotionChanges.empty())
			{
				SelectMotion();
			}
			if (Step.Continuation != EMoveToContinuation::None)
			{
				const bool bForwardStop = Step.Continuation == EMoveToContinuation::AfterForwardStop;
				if (bForwardStop)
				{
					Sequence.TakeImmediateCompletions();
				}
				const FMoveToStep Next = MoveTo.ContinueAfterStops(MakeMoveToActor(Now));
				if (!bForwardStop)
				{
					// Finish zero-link stops after node admission, before the next substep.
					Sequence.TakeImmediateCompletions();
				}
				ApplyMoveTo(Next, Now);
				NoteForwardChanges(Next);
				if (!Next.MotionChanges.empty())
				{
					SelectMotion();
				}
			}
			if (RelativeTurn.IsActive())
			{
				ApplyRelativeTurn(RelativeTurn.Advance(MakeMoveToActor(Now)), Now);
			}
			PendingActions = Sequence.GetPendingActionCount();
		};
		Input.WalkabilityChanged = [this]()
		{
			// Retail's leave-ground (#7301): stepping off walkable ground without a jump (a jump leaves it in
			// ReleaseJump, outside the sweep) takes the held motion's ground velocity in place of the physical one, unless
			// the motion has none. The selection is still the grounded one here; the next substep reselects for the air.
			if (Object.bWalkable || !(Object.PhysicsFlags & Gravity))
			{
				return;
			}
			// Capped at the rate the selection was interpreted with.
			const float CapRate = bServerControlled && !ServerInterpreted && !bRunRateKnown
				? MoveToRunRate.value_or(Interpreter.GetFallbackRunRate())
				: RunRate;
			const FVector3 Launch = GetGroundMotionVelocity(SelectedMotion, CapRate);
			if (std::abs(Launch.X) >= ObjectFrame::Epsilon || std::abs(Launch.Y) >= ObjectFrame::Epsilon)
			{
				Object.Velocity = ObjectFrame::Rotate(Object.Frame, FDatVector{Launch.X, Launch.Y, 0.0f});
			}
			bStandingJump = false;
		};
		const FObjectUpdateResult Result = AdvanceObject(Object, Body, Dat.GetWorld(), Now, Input);
		StepGate = Result.Gate;
		CollectHookSounds(ObjectId, Result.MotionEvents, HookSounds);
		if (const auto Found = World.GetObjects().find(ObjectId); Found != World.GetObjects().end())
		{
			CollectHookParticles(ObjectId, Found->second.Description.Physics.Timestamps[8], Result.MotionEvents, HookParticles);
		}
		if (bEndBeforeSmartBox)
		{
			// A delayed physics step can leave a short remainder. A command dispatched after
			// this frame must only integrate subsequent time, even when that remainder was skipped.
			Object.UpdateTime = Now;
		}
		Dat.PrepareCell(Object.CellId);
		SettlePendingEtherealClear();
		RefreshPlayback();
		if (IsGrounded())
		{
			Reports.CheckPosition(Now, GetPosition(), Timestamps, Object.Contact->Plane, true);
		}
	}

	void FPlayerMovement::FState::RefreshPlayback()
	{
		const std::optional<FMotionCursor> Cursor = Sequence.GetCursor();
		if (Cursor && (!LastCursor || LastCursor->Clip.AnimationId != Cursor->Clip.AnimationId ||
			LastCursor->Clip.FrameRate != Cursor->Clip.FrameRate || LastCursor->Clip.LowFrame != Cursor->Clip.LowFrame ||
			LastCursor->Clip.HighFrame != Cursor->Clip.HighFrame || LastCursor->bCyclic != Cursor->bCyclic))
		{
			++PlaybackGeneration;
		}
		LastCursor = Cursor;
		UpdatePartPoses();
	}

	void FPlayerMovement::FState::UpdatePartPoses()
	{
		// CPartArray::UpdateParts with the frame LastCursor shows (the placement frame while nothing plays).
		PartAnimation = LastCursor ? Dat.FindAnimation(LastCursor->Clip.AnimationId) : nullptr;
		PartPoses.Update(Object.CellId, Object.Frame, PartScale, FPartPoses::FindCursorParts(LastCursor, PartAnimation));
	}

	void FPlayerMovement::FState::ObservePartDescription(const FPhysicsDesc& Physics)
	{
		// A new description (a morph, a scale change, an animation frame a position pack names) rebuilds the poses
		// for the Setup and placement it selects, as retail's CPhysicsObj does on set_description.
		const bool bMoving = (Physics.Flags & PhysicsDescFlags::HasMovement) != 0;
		const float Scale = std::isfinite(Physics.Scale) && Physics.Scale > 0.0f ? Physics.Scale : 1.0f;
		if (Physics.SetupId == PartSetupId && Physics.AnimationFrameId == PartPlacementId &&
			bMoving == bPartPlacementMoving && Scale == PartScale)
		{
			return;
		}
		PartSetupId = Physics.SetupId;
		PartPlacementId = Physics.AnimationFrameId;
		bPartPlacementMoving = bMoving;
		PartScale = Scale;
		if (const FDatSetup* Setup = Dat.FindSetup(Physics.SetupId))
		{
			PartPoses.ResetFor(*Setup, Physics);
		}
		UpdatePartPoses();
	}
}
