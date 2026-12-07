#pragma once

#include "AcCore/AcObjectUpdate.h"
#include "AcCore/AcPhysicsMessages.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <optional>

namespace AcCore
{
	struct FPublicWeenieDesc;

	// StorageClassId comes from the installed enum-to-id table, or is zero if unavailable.
	bool ShouldForceObjectPlacement(const FPublicWeenieDesc& Description, uint32_t StorageClassId);

	struct FObjectLocation
	{
		uint32_t CellId = 0;
		FDatFrame Frame{{}, 1.0f};
	};

	// The world owner distinguishes unavailable geometry from a rejected placement.
	using FObjectPlacementResolver = std::function<FSphereTransitionResult(const FObjectLocation&)>;
	using FResidentWorldLookup = std::function<const FSphereTransitionWorld*()>;

	FSphereTransitionResult ResolveObjectPlacement(const FSphereTransitionWorld& World, const FObjectLocation& Target,
		const FObjectUpdateBody& Body, uint32_t PhysicsFlags, bool bForcePlacement);

	struct FRemotePositionTimestamps
	{
		uint16_t Instance = 0;
		uint16_t Position = 0;
		uint16_t Teleport = 0;
		uint16_t Vector = 0;
	};

	enum class ERemotePositionUpdate
	{
		Stale,
		NoCorrection,
		Heading,
		Queued,
		Placed,
		Teleported,
		PlacementFailed,
		AwaitingCell,
	};

	class FRemotePositionManager final
	{
	public:
		FRemotePositionManager(FRemotePositionTimestamps Timestamps, FObjectPlacementResolver ResolvePlacement);
		// World must outlive the manager. Each attempt queries its current resident cells.
		FRemotePositionManager(FRemotePositionTimestamps Timestamps, const FSphereTransitionWorld& World,
			FObjectUpdateBody Body, bool bInForcePlacement = false);
		FRemotePositionManager(FRemotePositionTimestamps Timestamps, FResidentWorldLookup FindWorld,
			FObjectUpdateBody Body, bool bInForcePlacement);

		/** The object registry routes packets for this instance. Distance is from the latest object update. */
		ERemotePositionUpdate ApplyPosition(FObjectUpdateState& State, const FPositionPack& Pack,
			float PlayerDistance, bool bMovingTo, FObjectPositionConstraints* Constraints = nullptr);
		bool ApplyVector(FObjectUpdateState& State, const FVectorUpdate& Message, double Now);
		bool IsInterpolating() const { return !Queue.empty(); }
		void StopInterpolating();

		void AdjustOffset(const FObjectUpdateState& State, float Seconds, float MaxMotionSpeed,
			bool bTrackingStickyTarget, FDatFrame& OutOffset);
		void FinishSubstep(FObjectUpdateState& State);

	private:
		friend class FNativeObjectRegistry;
		friend class FPhysicsShadowRemote;

		ERemotePositionUpdate QueuePosition(FObjectUpdateState& State, FObjectLocation Target, bool bMovingTo);
		void CompleteHead(const FObjectUpdateState& State, bool bSucceeded);
		FSphereTransitionResult Place(FObjectUpdateState& State, const FObjectLocation& Target) const;
		ERemotePositionUpdate PlaceDirect(FObjectUpdateState& State, const FObjectLocation& Target, bool bTeleport);
		std::optional<ERemotePositionUpdate> RetryLostPosition(FObjectUpdateState& State, double Now);

		FRemotePositionTimestamps Timestamps;
		std::function<FSphereTransitionResult(const FObjectLocation&, const FObjectUpdateState&)> ResolvePlacement;
		std::deque<FObjectLocation> Queue;
		std::optional<FObjectLocation> FailedTarget;
		float OriginalDistance = 999999.0f;
		float ProgressTime = 0.0f;
		uint32_t Frames = 0;
		uint32_t FailedNodes = 0;
		bool bKeepHeading = false;
		bool bForcePlacement = false;
		bool bAwaitingCell = false;
	};
}
