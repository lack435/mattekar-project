#pragma once

#include "AcCore/AcMotionSequence.h"
#include "AcCore/AcSphereTransition.h"

namespace AcCore
{
	namespace ObjectPhysics
	{
		inline constexpr uint32_t Ethereal = 0x4;
		inline constexpr uint32_t Missile = 0x40;
		inline constexpr uint32_t LightingOn = 0x800;
		inline constexpr uint32_t HasPhysicsBsp = 0x10000;
		inline constexpr uint32_t Cloaked = 0x100000;
	}

	class FObjectPositionConstraints;
	class FRemotePositionManager;

	using FStickyTargetLookup = std::function<std::optional<FTransitionPosition>(uint32_t)>;

	struct FObjectUpdateState
	{
		uint32_t CellId = 0;
		FDatFrame Frame{{}, 1.0f};
		std::optional<FTransitionContact> Contact;
		FDatVector Velocity{};
		FDatVector Omega{};
		FDatVector CachedVelocity{}; // Observed displacement over the preceding substep.
		uint32_t PhysicsFlags = 0;
		double UpdateTime = 0.0;
		bool bCellResolved = false;
		bool bParented = false;
		bool bWalkable = false;
		bool bActive = false;
		bool bHasMovementManager = false;
		std::optional<FDatVector> SlidingNormal;
		uint8_t StationaryFallFrames = 0;
	};

	struct FObjectUpdateBody
	{
		std::optional<FDatSphere> Sphere;
		std::optional<FDatSphere> SecondarySphere;
		float Scale = 1.0f;
		float Radius = 0.0f; // Setup radius before scaling.
		float Friction = 0.0f;
		float StepUpHeight = 0.0f;
		float StepDownHeight = 0.0f;
		float Elasticity = 0.05f;
		uint32_t ObjectId = 0;
		uint32_t DescriptionFlags = 0;
	};

	struct FObjectUpdateResult
	{
		uint32_t Substeps = 0;
		std::vector<FMotionAdvanceEvent> MotionEvents;
		/**
		 * #7283 motion debug: how far collision moved the object off its intended path this update (horizontal,
		 * summed over substeps), and the nearest object it was resolved against (zero: terrain, walls, scenery).
		 */
		FDatVector CollisionPush{};
		uint32_t CollisionObjectId = 0;
	};

	/** #7283: how a remote creature's sweep treats other creatures that are not players. */
	enum class ECreatureCollision : uint8_t
	{
		Retail,       // block, as retail
		Ignore,       // pass through
		ServerGuided, // block, unless the block pushes it away from its newest server position
	};

	struct FObjectUpdateInput
	{
		FMotionSequence* Motion = nullptr;
		FAnimationLookup FindAnimation;
		std::optional<FTransitionPosition> Player;
		FRemotePositionManager* RemotePosition = nullptr;
		FObjectPositionConstraints* Constraints = nullptr;
		FStickyTargetLookup FindStickyTarget;
		float MaxMotionSpeed = 0.0f;
		std::optional<float> AdjustedMaxMotionSpeed;
		bool bDistanceGated = true;
		// MoveTo uses the committed pose before interpolation finishes the substep.
		std::function<void()> AdvanceMovement = {};
		// The movement interpreter can set velocity before the sweep responds to collisions.
		std::function<void()> WalkabilityChanged = {};
		FHouseEntryCheck CheckHouseEntry = {};
		ECreatureCollision CreatureCollision = ECreatureCollision::Retail;
		// ServerGuided: the newest server position.
		std::optional<FTransitionPosition> ServerHint;
		// Added to each substep's motion (m/s, horizontal), through the sweep: a soft push apart from neighbours.
		FDatVector SeparationVelocity{};
		// #7283 A/B: when set, the share of its motion's ground offset each substep keeps (asked after the substep's
		// clock advances). Unset is retail's: all of it.
		std::function<float()> MotionOriginScale = {};
	};

	/** Advance an object's state and selected motion on the same clock. All times are in seconds. */
	FObjectUpdateResult AdvanceObject(FObjectUpdateState& State, const FObjectUpdateBody& Body,
		const FSphereTransitionWorld& World, double Now, const FObjectUpdateInput& Input = {});
}
