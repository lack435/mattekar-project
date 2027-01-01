#pragma once

#include "AcCore/AcMoveToManager.h"
#include "AcCore/AcObjectPositionConstraints.h"
#include "AcCore/AcPlayerMovement.h"
#include "AcPlayerMovementDat.h"
#include "AcPlayerMovementReports.h"
#include <algorithm>

namespace AcCore
{
	class FPlayerMovement::FState final
	{
	public:
		FState(bool bInRecordedDrive, FRemoteMovementScene* const& InRemoteScene, bool bInDeferTeleportCompletion)
			: RemoteScene(InRemoteScene), bRecordedDrive(bInRecordedDrive), bDeferTeleportCompletion(bInDeferTeleportCompletion)
		{
			Dat.SetCollisionOccupant([this]() { return FindCollisionOccupant(); });
		}
		bool Open(const std::filesystem::path& Directory) { return Dat.Open(Directory); }
		void ObserveTargetTeleport(const FShadowState& World, uint32_t Id, double Now);
		void PrepareArrival(uint32_t Id, const FPositionPack& Packet);
		uint32_t Observe(const FShadowState& World, const FInboundMessage& Message, double Now);
		void PrepareMotion(const FMovementData& Data) { Dat.PrepareMotion(Sequence, *Table, Data); }
		void PrepareCollisionObject(const FCreateObject& Description) { Dat.PrepareCollisionObject(Description); }
		void UpdateCollisionObject(uint32_t Id, const FCreateObject* Description,
			const FObjectPosition* Pose, const FMotionCursor* Cursor)
		{
			Dat.ObserveObject(Id, Description, Pose, Cursor);
		}
		bool SetStance(uint32_t Command, double Now, bool bToggle);
		bool PlayAnimationEmote(uint32_t Command, double Now);
		// Without bRunRate the turn follows the player's run state; with it the turn has its own hold key.
		bool TurnToHeading(float Degrees, double Now, bool bRelative, std::optional<bool> bRunRate = {});
		bool JumpToHeading(float Heading, float Extent, float ForwardRate, float SidestepRate, double Now);
		void CancelRelativeTurn(double Now);
		EPlayerMovementInputResult ApplyInput(FPlayerMovementInput Input, double Now, std::optional<bool> RunOnTakeover = {},
			bool bHoldRunEvent = false);
		void ApplyRecordedInput(const FPlayerMovementInput& Input, double Now, bool bRunOnTakeover, bool bHoldRunEvent);
		void Advance(const FShadowState& World, double Now, std::optional<double> PreviousUpdateTime = {},
			const std::optional<FMotionCursor>& CursorSeed = {}, bool bEndBeforeSmartBox = false,
			const FHouseRestrictionEffectSink& PlayHouseRestrictionEffect = {});
		void SeedStartupAnimation(const FShadowState& World, double UpdateTime, const std::optional<FMotionCursor>& Cursor,
			uint32_t MotionState, uint32_t AuxiliaryMotion);
		FPlayerMovementSnapshot GetSnapshot() const;
		void SetArrivalSlideScale(float Scale) { ArrivalSlideScale = std::clamp(Scale, 0.0f, 1.0f); }
		std::vector<FMotionCursor> CopyQueuedClips() const { return Sequence.CopyQueuedClips(); }
		uint32_t GetCurrentHoldKey() const { return LocalMotion.CurrentHoldKey; }
		std::optional<float> GetJumpCharge(double Now) const;
		std::optional<FPlayerTeleportState> GetPendingTeleport() const;
		bool CompleteTeleport(uint16_t Stamp, double Now);
		uint16_t GetTeleportStamp() const { return Timestamps.Teleport; }
		std::vector<uint32_t> FindShadowCells(uint32_t SetupId, uint16_t Instance);
		const FDatSetup* FindSetup(uint32_t Id) { return Dat.FindSetup(Id); }
		uint32_t ResolveScript(uint32_t TableId, uint32_t ScriptType, float Intensity)
		{
			return Dat.ResolveScript(TableId, ScriptType, Intensity);
		}
		bool LoadScriptSounds(uint32_t ScriptId, FDatSoundScript& OutScript)
		{
			FDatPhysicsStateScript Script;
			if (!Dat.LoadPhysicsStateScript(ScriptId, Script))
			{
				return false;
			}
			OutScript = {Script.Length, std::move(Script.SoundHooks)};
			return true;
		}
		bool SelectSound(uint32_t TableId, uint32_t SoundType, float Roll, FDatSound& OutSound)
		{
			return Dat.SelectSound(TableId, SoundType, Roll, OutSound);
		}
		std::optional<FTransitionPosition> ResolveViewer(const FTransitionPosition& Pivot,
			const FTransitionPosition& Sought) const;
		bool CopyResidentSoundPlacements(uint32_t CellId, std::vector<FDatPlacedSound>& Out) const
		{
			return Dat.CopyResidentSoundPlacements(CellId, Out);
		}
		void CopyHeldEthereal(std::vector<uint32_t>& Out) const
		{
			Dat.CopyHeldEthereal(Out);
			if (bPendingEtherealClear && ObjectId)
			{
				const auto Position = std::lower_bound(Out.begin(), Out.end(), ObjectId);
				if (Position == Out.end() || *Position != ObjectId)
				{
					Out.insert(Position, ObjectId);
				}
			}
		}
		bool CopyEnclosedVisibleCells(uint32_t CellId, std::vector<uint16_t>& Out) const
		{
			const FSphereTransitionWorld* World = Dat.GetResidentWorld();
			const std::vector<uint16_t>* Cells = World ? World->FindEnclosedVisibleCells(CellId) : nullptr;
			if (Cells)
			{
				Out = *Cells;
			}
			return Cells != nullptr;
		}
		std::optional<float> FindTerrainHeight(const FObjectPosition& Position) const
		{
			const FSphereTransitionWorld* World = Dat.GetResidentWorld();
			return World ? World->FindTerrainHeight({Position.CellId,
				{Position.Origin.X, Position.Origin.Y, Position.Origin.Z}}) : std::nullopt;
		}
		std::vector<FTerrainAmbientPlay> TickTerrainAmbience(const FObjectPosition& Listener,
			double Now, const std::function<float()>& Draw)
		{
			return Dat.TickTerrainAmbience(Listener, Now, Draw);
		}
		FCombatMotionState GetCombatMotion(const FShadowState& World) const;
		std::vector<uint8_t> TakeAction(uint32_t ActionSequence) { return Reports.TakeAction(ActionSequence); }
		std::vector<FHookSound> TakeHookSounds() { return std::exchange(HookSounds, {}); }
		std::vector<FHookParticle> TakeHookParticles() { return std::exchange(HookParticles, {}); }

	private:
		static constexpr uint32_t NoHoldKey = 1;
		static constexpr uint32_t RunHoldKey = 2;

		bool Initialize(const FShadowState& World, double Now);
		void SetPosition(const FObjectPosition& Position, double Now);
		// #9103: the player's body where it stands, which keeps a door closing on it passable until it has left.
		std::optional<FResidentOccupant> FindCollisionOccupant() const;
		// #9861: match retail's set_ethereal(0) so clearing Ethereal inside a door or creature does not trap the player.
		void SettlePendingEtherealClear();
		void SetHeading(float Degrees);
		void ApplyPosition(const FPositionPack& Position, double Now);
		uint32_t ApplyMovement(const FMovementUpdate& Update, uint16_t Instance, const FShadowState& World, double Now);
		void StartServerMovement(const FMovementData& Data, const FShadowState& World, double Now);
		void ApplyMoveTo(const FMoveToStep& Step, double Now);
		FMoveToActor MakeMoveToActor(double Now) const;
		FVector3 InMoveFrame(uint32_t CellId, const FVector3& Origin) const;
		std::optional<FMoveToTarget> FindMoveToTarget(const FShadowState& World, uint32_t Id);
		std::optional<FMoveToTargetSample> FindMoveToSample(const FShadowState& World, uint32_t Id) const;
		std::optional<FTransitionPosition> FindStickyTargetPosition(const FShadowState& World, uint32_t Id) const;
		void EnableTargetManagers(uint32_t TargetId);
		void TakeLocalControl(double Now);
		void ApplyRelativeTurn(const FMoveToStep& Step, double Now);
		void ResetRelativeTurn();
		bool UpdateLocalMotion(const FPlayerMovementInput& Input);
		void SelectMotion(bool bDispatchInterpretedAction = false);
		void RefreshPlayback();
		void UpdatePartPoses();
		void ObservePartDescription(const FPhysicsDesc& Physics);
		bool SeedSettledStartupMotion(uint32_t MotionState, uint32_t AuxiliaryMotion, const FMotionCursor& Cursor);
		void UpdateQualities(const FShadowState& World);
		EPlayerMovementInputResult PressJump(double Now);
		EPlayerMovementInputResult ReleaseJump(double Now);
		// Why a jump cannot leave the ground now, in the order retail tests it.
		EPlayerMovementInputResult FindJumpRefusal() const;
		bool IsJumpHeldByMotion() const;
		bool LaunchJump(const FMotionMovement& Ground, float Extent, double Now, std::optional<float> Heading = {});
		void PublishMotion(double Now);

		FObjectPosition GetPosition() const;
		void ResetViewerPosition()
		{
			ViewerResetPosition = GetPosition();
			++ViewerResetSequence;
		}
		bool IsGrounded() const { return Object.Contact && Object.bWalkable; }
		/** #7155: the server holds the player in the Dead motion. Retail's command interpreter neither takes control
		 *  from the server nor moves the player then, so no key stands a corpse up before the lifestone portal. */
		bool IsDead() const
		{
			return bServerControlled &&
				(ServerInterpreted ? ServerInterpreted->Forward.Command : ServerMotion.ForwardCommand) == MotionCommand::Dead;
		}

		FPlayerMovementDat Dat;
		FRemoteMovementScene* const& RemoteScene;
		FPlayerMovementReports Reports;
		const FDatMotionTable* Table = &EmptyMotionTable; // Owned by Dat.
		FMotionSequence Sequence;
		FMotionInterpreter Interpreter;
		FObjectUpdateState Object;
		FObjectUpdateBody Body;
		FObjectPositionConstraints Constraints;
		FMoveToManager MoveTo;
		FMoveToManager RelativeTurn;
		uint32_t RelativeTurnCommand = 0;
		// The hold key of the turn RelativeTurn drives (TurnToHeading's), 0 to follow the player's.
		uint32_t RelativeTurnHoldKey = 0;
		bool bReportTurnMotion = false;
		// LocalMotion's turn lane is RelativeTurn's, not the player's turn input.
		bool bLocalTurnIsRelative = false;
		FRawMotionState LocalMotion;
		FRawMotionState ServerMotion;
		std::optional<FMotionMovement> ServerInterpreted;
		FMotionMovement SelectedMotion;
		FPlayerMovementInput HeldInput;
		uint32_t InheritedMoveToHoldKey = NoHoldKey;
		FMotionTimestamps Timestamps;
		std::optional<FMotionCursor> LastCursor;
		// #5728: the player's part poses, and the animation LastCursor plays (kept beside it, for the snapshot).
		FPartPoses PartPoses;
		const FDatAnimation* PartAnimation = nullptr;
		// The description the poses were built for: its Setup, placement selection and scale.
		uint32_t PartSetupId = 0;
		uint32_t PartPlacementId = 0;
		bool bPartPlacementMoving = false;
		float PartScale = 1.0f;
		std::optional<double> JumpStarted;
		std::optional<uint32_t> MovingToTarget;
		/** The rate a server MoveTo brought: only for a player whose own is not known yet. */
		std::optional<float> MoveToRunRate;
		std::optional<uint16_t> WaitingForTeleport;
		// The notice came, the position it announces has not.
		bool bAwaitingArrival = false;
		uint32_t TeleportTrip = 0;
		// The server movement's target, as it was when the movement started: a new instance restarts its stamps.
		uint16_t TargetInstance = 0;
		uint16_t TargetTeleportStamp = 0;
		uint32_t ObjectId = 0;
		// #5848: the sounds the player's animation hooks played since the last take.
		std::vector<FHookSound> HookSounds;
		std::vector<FHookParticle> HookParticles;
		uint32_t MoveOriginCell = 0;
		uint32_t PlaybackGeneration = 0;
		EMotionStepGate StepGate = EMotionStepGate::NotUpdated;
		uint32_t ForceCorrections = 0;
		FObjectPosition ViewerResetPosition;
		uint32_t ViewerResetSequence = 0;
		uint16_t PositionStamp = 0;
		uint16_t MovementStamp = 0;
		uint16_t VectorStamp = 0;
		uint16_t AnimationEmoteStamp = 0;
		std::optional<uint16_t> ServerActionStamp;
		float Height = 0.0f;
		float RunRate = 1.0f;
		/** The player's qualities gave RunRate. */
		bool bRunRateKnown = false;
		float Burden = 0.0f;
		uint32_t JumpSkill = 0;
		float LastServerDistance = 0.0f;
		float MaximumServerDistance = 0.0f;
		bool bCanJump = false;
		const bool bRecordedDrive = false;
		const bool bDeferTeleportCompletion = false;
		bool bStandingJump = false;
		bool bServerControlled = true;
		// Control passed between the player and the server since the last motion selection.
		bool bControlChanged = false;
		// #7283 A/B (ac.Crowd.Melee.ArrivalSlide): the share of its motion's ground offset the player keeps for
		// ArrivalSettleSeconds after a server MoveTo stops its forward motion. 1 is retail's, where the stop's link
		// carries the player on past the arrival point and back.
		float ArrivalSlideScale = 1.0f;
		double ArrivalSettleUntil = 0.0;
		static constexpr double ArrivalSettleSeconds = 0.3;
		uint32_t ServerTakeovers = 0;
		bool bNeedsInitialMotion = false;
		// #9861: the server cleared Ethereal while the player overlapped a non-Static solid object; keep Ethereal until clear.
		bool bPendingEtherealClear = false;
		// #5771: the stance the player holds while not moving (Ready unless a posture key set one).
		uint32_t Stance = MotionCommand::Ready;
	};
}
