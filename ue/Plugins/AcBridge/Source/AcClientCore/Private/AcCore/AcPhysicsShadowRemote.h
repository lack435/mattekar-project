#pragma once

#include "AcCore/AcMoveToManager.h"
#include "AcCreatureSeparation.h"
#include "AcCore/AcMotionInterpreter.h"
#include "AcCore/AcObjectPositionConstraints.h"
#include "AcCore/AcPartPoses.h"
#include "AcCore/AcPartTranslucency.h"
#include "AcCore/AcPresentationLocomotion.h"
#include "AcCore/AcPhysicsShadow.h"
#include "AcCore/AcRemotePositionManager.h"
#include "AcCore/AcRemoteMovement.h"
#include "AcCore/AcShadowState.h"
#include "AcPlayerMovementDat.h"

#include <deque>

namespace AcCore
{
	class FRemoteMovementScene;

	struct FShadowTargetKinematics
	{
		FTransitionPosition Position;
		FDatVector Velocity{};
	};

	class FPhysicsShadowRemote final
	{
	public:
		FPhysicsShadowRemote(FPlayerMovementDat& Dat, const FCreateObject& Object, double Time,
			FRemoteMovementScene& InScene);
		bool CarryPlaybackFrom(FPhysicsShadowRemote& Previous);
		void Observe(const FShadowObject& Object, const FInboundMessage& Message,
			const FShadowState& World, const std::optional<FTransitionPosition>& Player, double Time, bool bAfterPhysics);
		void Advance(const FShadowState& World, const FTransitionPosition& Player, double Time, bool bAdvancePhysics,
			std::optional<double> PreviousUpdateTime = {}, bool bStaticAnimation = false);
		void ObserveActivation(double Time, const std::optional<FMotionCursor>& Cursor);
		void SeedStartupAnimation(double UpdateTime, const std::optional<FMotionCursor>& Cursor,
			const std::optional<FPhysicsShadowPose>& Pose);
		std::optional<FPhysicsShadowPose> GetPose() const;
		std::optional<FObjectPosition> GetCollisionPose() const;
		std::optional<FShadowTargetKinematics> GetTargetKinematics() const;
		std::optional<FMotionCursor> GetPlaybackCursor() const { return Sequence.GetCursor(); }
		/** #7283 option A: the clip to draw, which the drawn motion may choose; collision keeps the playback cursor. */
		std::optional<FMotionCursor> GetPresentedCursor() const;
		void UpdatePresentation(const std::optional<FPresentationDrawnMotion>& Drawn, double Time,
			const FPresentationTuning& Tuning);
		std::optional<FRemoteMovementSnapshot> GetMovementSnapshot(uint32_t PlaybackGeneration,
			bool bHasResidentPlayerCell) const;
		uint16_t GetInstance() const { return Instance; }
		uint16_t GetTeleportStamp() const { return Position.Timestamps.Teleport; }
		bool IsTeleportNewerThan(uint16_t Stamp) const;
		void ObserveTargetTeleport(const FShadowState& World, uint32_t TargetId, double Time);
		std::optional<FRemoteMotionProbe> GetMotionProbe() const;
		/** #7283: a placed, moving creature that is not a player, for the Modern separation; else nothing. */
		std::optional<FSeparationBody> GetSeparationBody() const;

	private:
		friend class FRemoteMovementScene;

		enum class EMovementSelection
		{
			ChangedLanes,
			InterpretedUpdate,
			WalkabilityEdge,
		};

		void ApplyInitialPlayback(const FShadowState& World, double Time);
		bool RestoreStartupLink();
		bool RestoreStartupMoveTo(double Time);
		void RestoreStartupPose();
		void QueuePhysicsStateScript(const FPhysicsDesc& Physics, const FInboundMessage& Message, double Time);
		void AdvanceScaleScripts(double WorldTime);
		void AdvanceLightScripts(double WorldTime);
		bool IsSeparatedCreature() const;
		/** Another player: its public description carries the player flag. */
		bool IsPlayer() const;
		void ApplyCreatureSeparation(FObjectUpdateInput& Input) const;
		void ApplyAnimationLightHooks(const std::vector<FMotionAdvanceEvent>& Events);
		void ApplyAnimationEtherealHooks(const std::vector<FMotionAdvanceEvent>& Events);
		/** The physics state with the last Ethereal hook's bit, which holds until the server's next state. */
		uint32_t ApplyHookState(uint32_t State) const;
		void StartMovement(const FMovementData& Data, const FShadowState& World, double Time);
		void AdvanceMovement(const FShadowState& World, double Time);
		void ApplyMoveTo(const FMoveToStep& Step, const FShadowState& World, double Time);
		void ClearMoveToTarget();
		void ReceiveTarget(const FShadowState& World, uint32_t TargetId,
			const std::optional<FShadowTargetKinematics>& Target, double Time);
		void StopMovement();
		void StickTo(const FMoveToStickyTarget& Target, const FShadowState& World, double Time);
		void SelectMovement(const FMotionMovement& Next,
			EMovementSelection Selection = EMovementSelection::ChangedLanes, bool bOuterStyleChanged = false);
		void UpdateGroundMotion(const FShadowState& World, double Time);
		void PlaceInitialPose();
		FMoveToActor MakeActor(double Time) const;
		FVector3 InMoveFrame(const FTransitionPosition& Position) const;
		std::optional<FShadowTargetKinematics> FindTargetKinematics(const FShadowState& World, uint32_t TargetId) const;
		FMoveToTargetSample MakeTargetSample(const FShadowTargetKinematics& Target, double Lookahead) const;
		std::optional<FMoveToTarget> FindTarget(const FShadowState& World, uint32_t TargetId,
			bool bSticky = false) const;

		FPlayerMovementDat& Dat;
		FRemoteMovementScene& Scene;
		FObjectUpdateState Object;
		FObjectUpdateBody Body;
		const FDatMotionTable* Table = &EmptyMotionTable; // Owned by Dat.
		FMotionSequence Sequence;
		// #7283 option A: presentation only; never feeds the simulation, its hooks or collision.
		FPresentationLocomotion Presentation;
		FMotionInterpreter Interpreter;
		FMoveToManager MoveTo;
		FObjectPositionConstraints Constraints;
		FRemotePositionManager Position;
		FAnimationFrameCount FindFrameCount;
		FAnimationLookup FindAnimation;
		FMotionMovement Movement;
		std::optional<FMovementData> InitialMovement;
		std::optional<FMoveToMotion> UnplacedMoveToPosition;
		std::optional<FMotionCursor> InitialRecordedCursor;
		std::optional<FMotionSequence> UnplacedSequence;
		std::optional<FPhysicsShadowPose> StartupPose;
		std::optional<uint32_t> MoveTarget;
		std::optional<FVector3> LastPredictedTarget;
		std::optional<uint16_t> LastActionStamp;
		// #7283 motion capture: the newest server position and its arrival.
		std::optional<FObjectPosition> LastServerPosition;
		double LastServerPositionTime = 0.0;
		uint32_t ServerPositionCount = 0;
		// #7283 server stall hold: the MoveTo the server last sent, how many of its positions in a row stayed put,
		// and the move set aside while the server holds the creature still.
		std::optional<FMovementData> LastMoveTo;
		std::optional<FMovementData> StalledMoveTo;
		uint8_t StillServerPositions = 0;
		void ObserveServerStall(const std::optional<FObjectPosition>& Previous, const FShadowState& World, double Time);
		FDatVector LastCollisionPush{};
		uint32_t LastCollisionObjectId = 0;
		// #7283 remote running jump: the newest accepted server position with ground contact.
		std::optional<FTransitionPosition> LastGroundServerPosition;
		std::deque<FDatScaleHook> ScaleHooks;
		std::deque<FDatLightHook> LightHooks;
		// The last Ethereal animation hook's word, until a newer server state replaces it.
		std::optional<bool> HookEthereal;
		// #5673: the animation's TransparentPart, Transparent and NoDraw hooks, sampled at the last advance.
		FPartTranslucency PartTranslucency;
		FPartTranslucencySample PartTranslucencyNow;
		double PartTranslucencyTime = 0.0;
		void SampleParts(double Time);
		// #5715: each part's final pose, as CPartArray::UpdateParts leaves it after the object's last frame.
		FPartPoses PartPoses;
		const FDatAnimation* FindCursorAnimation() const;
		uint32_t Id = 0;
		uint32_t SetupId = 0;
		uint32_t MoveOriginCell = 0;
		uint16_t Instance = 0;
		uint16_t MovementStamp = 0;
		uint16_t GroundPositionStamp = 0;
		uint16_t StateStamp = 0;
		uint16_t ServerControlStamp = 0;
		float Height = 0.0f;
		float RunRate = 1.0f;
		double Quantum = 0.0;
		double PhysicsStateScriptEnd = 0.0;
		bool bHasSetup = false;
		bool bSetupHasLights = false;
		bool bLightingRequested = false;
		bool bForcePlacement = false;
		bool bInitialPlacement = true;
		bool bPlacementAccepted = false;
		bool bPlacementParked = false;
		bool bAwaitedInitialCell = false;
		bool bEnteredAnimationWorld = false;
		bool bObservedActivation = false;
		bool bHasBeenMissile = false;
		bool bDescriptionSetsScale = false;
		bool bIsCreature = false;
		bool bAirborneFromGround = false;
	};
}
