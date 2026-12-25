#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcCreatureSeparationTuning.h"
#include "AcCore/AcAnimationParticles.h"
#include "AcCore/AcMotionInterpreter.h"
#include "AcCore/AcMotionSequence.h"
#include "AcCore/AcPartPoses.h"
#include "AcCore/AcPartTranslucency.h"
#include "AcCore/AcPhysicsMessages.h"
#include "AcCore/AcPresentationLocomotion.h"
#include "AcCore/AcServerSound.h"

#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace AcCore
{
	class FPlayerMovement;
	class FRemoteMovementScene;
	class FShadowState;
	struct FInboundMessage;
	struct FObjectShadowCells;

	struct FRemoteMovementSnapshot
	{
		uint32_t ObjectId = 0;
		uint16_t Instance = 0;
		FObjectPosition Position{};
		FVector3 Velocity{};
		std::optional<FMotionMovement> Movement;
		std::optional<FMotionCursor> Cursor;
		uint32_t PlaybackGeneration = 0;
		// The current instance left visibility on a direct correction.
		bool bPlacementParked = false;
		// #5673: the part translucency the object's own and its animation's hooks give it, and whether a NoDraw
		// hook has it undrawn, at the last advance.
		FPartTranslucencySample Translucency;
		bool bHookNoDraw = false;
		// Set when an animation's Ethereal hook (a door's open or close, which GDLE sends with no SetState) last
		// decided the object's ethereal bit; empty while the server's own state stands.
		std::optional<bool> HookEthereal;
		bool bLightsActive = false;
		// #5715: the parts' final poses CPartArray keeps that the world frame carries.
		FRetainedParts Parts;
		// Read-only inputs for the native renderer's remote landing presentation.
		uint16_t GroundPositionStamp = 0;
		// From the simulated position to the newest grounded server position, in world metres.
		std::optional<FVector3> GroundServerOffset;
		uint16_t TeleportStamp = 0;
		uint16_t MotionStamp = 0;
		bool bGrounded = false;
		float VerticalVelocity = 0.0f;
	};

	/**
	 * #7283 motion capture: why a remote object stands where it does, read only by the diagnostics capture.
	 * Positions are cell-relative, as on the wire.
	 */
	struct FRemoteMotionProbe
	{
		uint32_t ObjectId = 0;
		bool bCreature = false;
		/** Another player (its description's player flag): Accurate Creature Paths leave it to the smoother. */
		bool bPlayer = false;
		FObjectPosition Simulated{};
		/** The newest UpdatePosition, its arrival on the Observe clock, and how many have arrived. */
		std::optional<FObjectPosition> LastServer;
		double LastServerTime = 0.0;
		uint32_t ServerPositions = 0;
		/** Server positions the client is still interpolating toward. */
		uint32_t QueuedPositions = 0;
		std::optional<FMotionMovement> Movement;
		/** #7283 option A: the locomotion the drawn clip plays instead of the simulation's, while it does. */
		std::optional<FMotionMovement> Presented;
		FPresentationDrawnMotion PresentedDrawn;
		/** The ground speed the presented forward clip's cadence covers (m/s). */
		float PresentedClipSpeed = 0.0f;
		/** #7283: the locomotion the legs keep playing under an action while the body moves on screen. */
		std::optional<FMotionCursor> LowerBody;
		/** #7283 diagnostics: whether the legs split off an action this update, or why not. */
		EPresentationSplit Split = EPresentationSplit::None;
		bool bMoveToActive = false;
		uint32_t MoveTargetId = 0;
		/** Where an active move-to steers, cell-relative. */
		std::optional<FObjectPosition> MoveToPoint;
		uint32_t StickyTargetId = 0;
		/** Velocity over the last substep, m/s. */
		FVector3 Velocity{};
		/** How far collision moved it off its path in the last advance (horizontal, m), and against what. */
		FVector3 CollisionPush{};
		uint32_t CollisionObjectId = 0;
	};

	struct FRemoteObjectAttachment
	{
		uint32_t ObjectId = 0;
		uint16_t Instance = 0;
		uint32_t ParentId = 0;
		uint32_t ParentPart = 0;
		uint32_t LocationId = 0;
		FDatFrame PartRelative{};
		FObjectPosition Position{};
		uint16_t ParentInstance = 0;
		// The child's Setup-resolved placement, after a missing request falls back to Default.
		uint32_t PlacementId = 0;
		uint16_t PositionTimestamp = 0;
		FRetainedParts ParticleMountParts{};
	};

	struct FRemoteCreatureDeathSnapshot
	{
		FRemoteMovementSnapshot Motion;
		// Absolute poses at each remaining authored frame, in playback order.
		std::vector<FObjectPosition> FramePoses;
	};

	/** #7283: how remote creatures that are not players treat each other in the client simulation. */
	enum class ERemoteCreatureSeparation : uint8_t
	{
		Retail,           // block, as retail
		PassThrough,      // no creature-vs-creature collision
		Soft,             // pass through, eased apart while overlapping
		ServerGuided,     // block, unless the block pushes away from the newest server position
		SoftServerGuided, // ServerGuided, eased apart while overlapping
	};

	class FRemoteMovement final
	{
	public:
		AC_CORE_API FRemoteMovement();
		AC_CORE_API ~FRemoteMovement();
		AC_CORE_API bool Open(const std::filesystem::path& Directory, FPlayerMovement& Player,
			const FShadowState& World, double Time);
		AC_CORE_API void Reset();
		/** Read all that observing this object's creation needs, so that Observe, which the caller locks, reads nothing. */
		AC_CORE_API void PrepareObject(const FCreateObject& Object);
		/** Likewise the script an object is about to play. */
		AC_CORE_API void PrepareScript(uint32_t ScriptId);
		/** Likewise the animations of a raw message that starts a motion, the player's own included. */
		AC_CORE_API void PrepareMotion(const uint8_t* Message, size_t Size);
		AC_CORE_API void Observe(const FShadowState& World, const FInboundMessage& Message,
			double Time, bool bAfterPhysics);
		AC_CORE_API void ForgetObject(const FShadowState& World, uint32_t Id, double Time);
		// Capture the placed corpse's held pose after Observe, even between physics ticks.
		AC_CORE_API std::optional<FRemoteMovementSnapshot> InitializeCorpsePose(
			const FShadowState& World, const FInboundMessage& Message, double Time);
		AC_CORE_API void Advance(const FShadowState& World, double Time);
		/** #5848: the sounds the objects' animation hooks played since the last take (footsteps, attacks, doors). */
		AC_CORE_API std::vector<FHookSound> TakeHookSounds();
		AC_CORE_API std::vector<FHookParticle> TakeHookParticles();
		// The native writer matches these by object id and instance, in object-id order.
		AC_CORE_API void CollectSnapshots(std::vector<FRemoteMovementSnapshot>& Out) const;
		AC_CORE_API std::vector<FMotionCursor> CopyQueuedClips(uint32_t ObjectId) const;
		/** #7283: one probe per placed remote object, for the motion capture. */
		AC_CORE_API void CollectMotionProbes(std::vector<FRemoteMotionProbe>& Out) const;
		/**
		 * #7283 (ADR 0060 gameplay.modern.server_path): a creature whose server position stays put through a MoveTo
		 * (ACE re-sends MoveTo to a monster the pack blocks) stands in Ready instead of running in place.
		 */
		AC_CORE_API void SetServerStallHold(bool bEnabled);
		/** #7283 (ADR 0060 gameplay.modern.creature_separation). Client simulation only. */
		AC_CORE_API void SetCreatureSeparation(ERemoteCreatureSeparation Mode);
		/**
		 * #7283 option A: how the renderer draws each creature it draws along the server's path, by object id, for the
		 * presentation-only locomotion clip. Replaces the last set; an absent creature draws its simulated clip.
		 */
		AC_CORE_API void SetDrawnMotions(std::map<uint32_t, FPresentationDrawnMotion> Motions);
		/** #7283: how the legs' locomotion is chosen (ac.Crowd.Locomotion.*, live). */
		AC_CORE_API void SetPresentationTuning(const FPresentationTuning& Tuning);
		/** #7283: the soft creature separation's ease (ac.Crowd.Separation.*, live). */
		AC_CORE_API void SetSeparationTuning(const FCreatureSeparationTuning& Tuning);
		// Read before Observe consumes the accepted delete. This does not retain an actor.
		AC_CORE_API std::optional<FRemoteCreatureDeathSnapshot> FindDyingCreature(uint32_t Id, uint16_t Instance) const;
		AC_CORE_API void CollectAttachments(const FShadowState& World, std::vector<FRemoteObjectAttachment>& Out);
		// Borrowed from the transport-owned collision scene until the next world update.
		AC_CORE_API FObjectShadowCells FindObjectShadowCells(uint32_t ObjectId) const;

	private:
		std::unique_ptr<FRemoteMovementScene> Scene;
		bool bServerStallHold = false;
		ERemoteCreatureSeparation CreatureSeparation = ERemoteCreatureSeparation::Retail;
		FPresentationTuning PresentationTuning;
		FCreatureSeparationTuning SeparationTuning;
	};
}
