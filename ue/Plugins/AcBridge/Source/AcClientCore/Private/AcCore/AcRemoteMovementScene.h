#pragma once

#include "AcCore/AcRemoteMovement.h"
#include "AcPhysicsShadowRemote.h"
#include "AcMoveToTargetNotifications.h"

#include <map>

namespace AcCore
{
	class FRemoteMovementScene final
	{
	public:
		explicit FRemoteMovementScene(FPlayerMovement& InPlayer);
		~FRemoteMovementScene();
		bool Open(const std::filesystem::path& Directory) { return Dat.Open(Directory); }
		void Reset();
		void Seed(const FShadowState& World, double Time);
		void Observe(const FShadowState& World, const FInboundMessage& Message, double Time, bool bAfterPhysics = false);
		void PrepareObject(const FCreateObject& Object);
		void PrepareScript(uint32_t ScriptId) { Dat.PrepareScript(ScriptId); }
		void PrepareMotion(uint32_t Id, const FMovementData& Data);
		void ForgetObject(const FShadowState& World, uint32_t Id, double Time);
		std::optional<FRemoteMovementSnapshot> InitializeCorpsePose(
			const FShadowState& World, const FInboundMessage& Message, double Time);
		bool Prepare(const FShadowState& World);
		void AdvanceActors(const FShadowState& World, double Time, bool bAdvancePhysics, bool bFlushCollisionEach);
		void AdvanceRecordedActor(const FShadowState& World, uint32_t Id, double Time,
			double PreviousUpdateTime, bool bStaticAnimation);
		void ObserveActivation(const FShadowState& World, uint32_t Id, double Time, const std::optional<FMotionCursor>& Cursor);
		void SeedStartupAnimation(uint32_t Id, double Time, const std::optional<FMotionCursor>& Cursor,
			const std::optional<FPhysicsShadowPose>& Pose);
		std::optional<FPhysicsShadowPose> FindPose(uint32_t Id) const;
		void CollectSnapshots(std::vector<FRemoteMovementSnapshot>& Out) const;
		std::vector<FMotionCursor> CopyQueuedClips(uint32_t ObjectId) const;
		void CollectMotionProbes(std::vector<FRemoteMotionProbe>& Out) const;
		std::optional<FRemoteCreatureDeathSnapshot> FindDyingCreature(uint32_t Id, uint16_t Instance) const;
		void CollectAttachments(const FShadowState& World, std::vector<FRemoteObjectAttachment>& Out);
		std::vector<FHookSound> TakeHookSounds() { return std::exchange(HookSounds, {}); }
		std::vector<FHookParticle> TakeHookParticles() { return std::exchange(HookParticles, {}); }
		FObjectShadowCells FindObjectShadowCells(uint32_t Id) const { return Dat.FindObjectShadowCells(Id); }
		void EnableTargetManagers(uint32_t ObserverId, uint32_t TargetId);
		void SeedTargetNotificationClock(uint32_t ObjectId, double LastCheck)
		{
			TargetNotifications.SeedClock(ObjectId, LastCheck);
		}
		void NotifyTargetSubstep(const FShadowState& World, uint32_t Id, const FShadowTargetKinematics& Target,
			double SubstepTime, double FrameTime);
		void NotifyTargetTeleport(const FShadowState& World, uint32_t Id, double Time);
		void SetServerStallHold(bool bEnabled) { bServerStallHold = bEnabled; }
		void SetCreatureSeparation(ERemoteCreatureSeparation Mode) { CreatureSeparation = Mode; }
		void SetDrawnMotions(std::map<uint32_t, FPresentationDrawnMotion>&& Motions) { DrawnMotions = std::move(Motions); }
		void SetPresentationTuning(const FPresentationTuning& Tuning) { PresentationTuning = Tuning; }
		void SetSeparationTuning(const FCreatureSeparationTuning& Tuning) { SeparationTuning = Tuning; }

	private:
		friend class FPhysicsShadowRemote;
		struct FActor
		{
			std::unique_ptr<FPhysicsShadowRemote> Predictor;
			std::optional<FMotionCursor> Cursor;
			uint32_t PlaybackGeneration = 0;
		};

		FActor MakeActor(const FCreateObject& Object, double Time);
		void UpdatePlayback(FActor& Actor, bool bDispatch);
		void UpdateCollision(const FShadowState& World, uint32_t Id, const FPhysicsShadowRemote& Actor);
		void UpdateCollision(const FCreateObject& Object, const FPhysicsShadowRemote& Actor);
		std::optional<FShadowTargetKinematics> FindTargetKinematics(uint32_t Id) const;
		void RemoveTarget(const FShadowState& World, uint32_t Id, double Time);
		void UpdateSeparationVelocities();

		FPlayerMovement& Player;
		FPlayerMovementDat Dat;
		std::map<uint32_t, FActor> Actors;
		FMoveToTargetNotifications TargetNotifications;
		std::optional<FTransitionPosition> LastPlayerPose;
		// #5848: the sounds the actors' animation hooks played since the last take.
		std::vector<FHookSound> HookSounds;
		std::vector<FHookParticle> HookParticles;
		uint32_t PlayerId = 0;
		uint32_t PlaybackGeneration = 0;
		bool bServerStallHold = false;
		ERemoteCreatureSeparation CreatureSeparation = ERemoteCreatureSeparation::Retail;
		std::map<uint32_t, FDatVector> SeparationVelocities;
		// #7283 option A: how the renderer draws each creature it draws along the server's path.
		std::map<uint32_t, FPresentationDrawnMotion> DrawnMotions;
		FPresentationTuning PresentationTuning;
		FCreatureSeparationTuning SeparationTuning;
	};
}
