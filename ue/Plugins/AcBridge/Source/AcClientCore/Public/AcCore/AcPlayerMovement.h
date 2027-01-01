#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcAnimationParticles.h"
#include "AcCore/AcMotionInterpreter.h"
#include "AcCore/AcMotionSequence.h"
#include "AcCore/AcObjectUpdate.h"
#include "AcCore/AcPartPoses.h"
#include "AcCore/AcServerSound.h"
#include "AcCore/AcSphereTransition.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>

namespace AcCore
{
	class FRemoteMovementScene;
	class FShadowState;
	struct FInboundMessage;
	struct FPlayScriptType;
	struct FCombatMotionState;
	struct FCreateObject;
	using FHouseRestrictionEffectSink = std::function<void(const FPlayScriptType&)>;

	struct FPlayerMovementInput
	{
		int8_t Forward = 0;
		int8_t Turn = 0;
		int8_t Sidestep = 0;
		bool bRun = false;
		bool bJump = false;
		bool bEnabled = false;
		std::optional<float> Heading;
		float TurnSpeed = 1.0f;
		/** A heading that differs is no new control: it waits while the server has the character. */
		bool bHeadingYields = false;
	};

	enum class EPlayerMovementInputResult : uint8_t
	{
		None,
		JumpBlockedByBurden,
		JumpBlockedInAir,
		JumpBlockedByPosition,
	};

	struct FPlayerMovementSnapshot
	{
		uint32_t ObjectId = 0;
		FObjectPosition Position;
		FVector3 Velocity;
		FMotionMovement Movement;
		std::optional<FMotionCursor> Cursor;
		uint32_t PlaybackGeneration = 0;
		uint16_t TeleportStamp = 0;
		float LastServerDistance = 0.0f;
		float MaximumServerDistance = 0.0f;
		uint32_t ForceCorrections = 0;
		bool bGrounded = false;
		std::optional<FTransitionContact> Contact;
		bool bWalkable = false;
		bool bInEnclosedCell = false;
		// Falling or jumping: nothing touched. As in retail, contact with a slope too steep to stand on is contact,
		// so a player stuck on one is not in mid-air. Never while dead or in a portal.
		bool bInMidAir = false;
		// #5728: the player's parts as CPartArray keeps them that the world frame carries.
		FRetainedParts Parts;
		// #5803: how many times the server has taken the player's movement (a movement that is not autonomous, as
		// retail's LoseControlToServer sees it), so a reader can end what a takeover ends.
		uint32_t ServerTakeovers = 0;
		uint32_t MoveToTarget = 0;
		bool bMoveToActive = false;
		bool bServerControlled = false;
		// #7283: the object the player is stuck to (a server MoveTo's StickAfterMove or an action's sticky target), or 0.
		uint32_t StickyTargetId = 0;
		FObjectPosition ViewerResetPosition;
		uint32_t ViewerResetSequence = 0;
		// #8100: the physics state the player's update runs with (Hidden 0x4000 skips its motion, as retail's does).
		uint32_t PhysicsState = 0;
		// #8100: the gate the last update met; anything but Stepped is why the player's motion did not advance.
		EMotionStepGate StepGate = EMotionStepGate::NotUpdated;
		float RunRate = 1.0f;
	};

	struct FPlayerTeleportState
	{
		uint16_t Stamp = 0;
		uint32_t DestinationCell = 0;
		// Counts the teleports waited for: a notice's stamp and its arrival's can differ, so the stamp cannot name one.
		uint32_t Trip = 0;
	};

	// One character's player prediction. Called only by the transport owner.
	class FPlayerMovement final
	{
	public:
		explicit AC_CORE_API FPlayerMovement(bool bInDeferTeleportCompletion = false);
		AC_CORE_API ~FPlayerMovement();

		AC_CORE_API bool Open(const std::filesystem::path& DatDirectory, bool bRecordedDrive = false);
		AC_CORE_API void Reset();
		/**
		 * Reads the destination's collision ahead of Observe when Message (its raw bytes) will place the player somewhere
		 * new. A dungeon takes tens of milliseconds, and Observe runs under a lock that the game thread waits for (#9462).
		 */
		AC_CORE_API void PrepareArrival(const uint8_t* Message, size_t Size);
		// Returns the target of a newly accepted server MoveToObject, or zero.
		AC_CORE_API uint32_t Observe(const FShadowState& World, const FInboundMessage& Message, double Now);
		/** Read the animations the player would play for this motion. */
		void PrepareMotion(const FMovementData& Data);
		/** Read what colliding with this object and playing its sounds and scripts need. */
		void PrepareCollisionObject(const FCreateObject& Description);
		void UpdateCollisionObject(uint32_t ObjectId, const FCreateObject* Description,
			const FObjectPosition* Pose = nullptr, const FMotionCursor* Cursor = nullptr);
		AC_CORE_API EPlayerMovementInputResult ApplyInput(const FPlayerMovementInput& Input, double Now);
		AC_CORE_API bool JumpToHeading(float Heading, float Extent, float ForwardRate, float SidestepRate, double Now);
		AC_CORE_API void TurnToRelativeHeading(float Degrees, double Now);
		/** Turn on the local movement lane toward a compass heading in degrees clockwise from north. bRunRate turns at
		 *  the run rate (1.5x, the Run hold key), else at the walk rate, whatever the player's own run state (#6901). */
		AC_CORE_API bool TurnToHeading(float Degrees, bool bRunRate, double Now);
		AC_CORE_API void CancelRelativeTurn(double Now);
		/** #5771: hold a stance (Ready, Crouch, Sitting or Sleeping) as retail's posture keys do; bToggle returns a
		 *  player already holding Command to Ready (the Sit key). Refused, returning false, while airborne, in portal
		 *  travel, or (for anything but Ready) outside the peace style. Movement stands the player back up. */
		AC_CORE_API bool SetStance(uint32_t Command, double Now, bool bToggle = false);
		AC_CORE_API bool PlayAnimationEmote(uint32_t Command, double Now);
		void ApplyRecordedInput(const FPlayerMovementInput& Input, double Now, bool bRunOnTakeover, bool bHoldRunEvent);
		AC_CORE_API void Advance(const FShadowState& World, double Now, bool bEndBeforeSmartBox = false,
			const FHouseRestrictionEffectSink& PlayHouseRestrictionEffect = {});
		/** #7283 A/B: how much of its ground motion the player keeps for 0.3 s after a server MoveTo stops its forward
		 *  motion on arrival, 0-1. 1 (the default) is retail's slide past the arrival point; 0 stops it dead. */
		AC_CORE_API void SetArrivalSlideScale(float Scale);
		void AdvanceRecorded(const FShadowState& World, double Now, double PreviousUpdateTime,
			const std::optional<FMotionCursor>& Cursor);
		void SeedStartupAnimation(const FShadowState& World, double UpdateTime, const std::optional<FMotionCursor>& Cursor,
			uint32_t MotionState = 0, uint32_t AuxiliaryMotion = 0);
		AC_CORE_API FPlayerMovementSnapshot GetSnapshot() const;
		// Run on the movement owner. An empty result calls for the player-pose viewer fallback.
		AC_CORE_API std::optional<FTransitionPosition> ResolveViewer(const FTransitionPosition& Pivot,
			const FTransitionPosition& Sought) const;
		AC_CORE_API std::vector<FMotionCursor> CopyQueuedClips() const;
		AC_CORE_API uint32_t GetCurrentHoldKey() const;
		// The active jump's release extent; absent when no jump is being charged.
		AC_CORE_API std::optional<float> GetJumpCharge(double Now) const;
		// An active teleport has no destination until a matching position has resolved locally.
		AC_CORE_API std::optional<FPlayerTeleportState> GetPendingTeleport() const;
		AC_CORE_API bool CompleteTeleport(uint16_t Stamp, double Now);
		// The last accepted teleport stamp, as GetSnapshot().TeleportStamp, without building a snapshot.
		AC_CORE_API uint16_t GetTeleportStamp() const;
		// Determine the visible body's primitive shadow cells from its current predicted pose.
		AC_CORE_API std::vector<uint32_t> FindShadowCells(uint32_t SetupId, uint16_t Instance);
		// A Setup's selection sphere in its own frame, read from the opened portal DAT; nothing for a
		// Setup without one (or a bare GfxObj), where retail falls back to a 0.1 m sphere.
		AC_CORE_API std::optional<FDatSphere> FindSelectionSphere(uint32_t SetupId);
		AC_CORE_API bool IsWithinObjectRange(const FShadowState& World, const FPlayerMovementSnapshot& Player,
			uint32_t TargetId, double Range);
		AC_CORE_API FCombatMotionState GetCombatMotion(const FShadowState& World) const;
		AC_CORE_API std::vector<uint8_t> TakeAction(uint32_t Sequence);
		/** #5818: the PhysicsScript a PlayScriptType plays on an object, as retail's play_script_type finds it: the
		 *  object's PhysicsScriptTable (else its Setup's default table) for the type at Intensity; 0 when unknown. */
		AC_CORE_API uint32_t ResolveScript(const FShadowState& World, uint32_t ObjectId, uint32_t ScriptType,
			float Intensity);
		AC_CORE_API bool LoadScriptSounds(uint32_t ScriptId, FDatSoundScript& OutScript);
		AC_CORE_API uint32_t FindSetupDefaultScript(uint32_t SetupId);
		/** #5819: the sound a SoundEvent plays on an object, as retail's play_sound picks it: the object's SoundTable
		 *  (from its physics description; retail has no Setup fallback) for the type, entry by Roll. */
		AC_CORE_API bool ResolveSound(const FShadowState& World, uint32_t ObjectId, uint32_t SoundType, float Roll,
			FDatSound& OutSound);
		AC_CORE_API bool SelectSound(uint32_t TableId, uint32_t SoundType, float Roll, FDatSound& OutSound);
		AC_CORE_API bool CopyResidentSoundPlacements(uint32_t CellId, std::vector<FDatPlacedSound>& Out) const;
		/** The cells retail keeps around a resident enclosed cell (CEnvCell::grab_visible_cells), or false. */
		AC_CORE_API bool CopyEnclosedVisibleCells(uint32_t CellId, std::vector<uint16_t>& Out) const;
		/** #9103: the objects the player's collision holds passable until the player is clear of them, in id order. */
		AC_CORE_API void CopyHeldEthereal(std::vector<uint32_t>& Out) const;
		/** The height of the land under an outdoor position; empty indoors and where the land is not resident. */
		AC_CORE_API std::optional<float> FindTerrainHeight(const FObjectPosition& Position) const;
		AC_CORE_API std::vector<FTerrainAmbientPlay> TickTerrainAmbience(const FObjectPosition& Listener,
			double Now, const std::function<float()>& Draw);
		/** #5848: the sounds the player's animation hooks played since the last take (footsteps, swings). */
		AC_CORE_API std::vector<FHookSound> TakeHookSounds();
		AC_CORE_API std::vector<FHookParticle> TakeHookParticles();

	private:
		friend class FRemoteMovementScene;
		class FState;
		FRemoteMovementScene* RemoteScene = nullptr;
		const bool bDeferTeleportCompletion = false;
		std::unique_ptr<FState> State;
	};
}
