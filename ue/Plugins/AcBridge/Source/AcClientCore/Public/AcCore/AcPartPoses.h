#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcCreateObject.h"
#include "AcCore/AcMotionSequence.h"
#include "AcCore/AcPhysicsDat.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace AcCore
{
	// One part's final pose: a frame in its cell's landblock space, already combined with the object.
	struct FPartPose
	{
		uint32_t CellId = 0;
		FDatFrame Frame{{}, 1.0f};
	};

	// The parts a world frame carries for one object: from FirstRetainedPart of PartCount, the ones the current
	// animation frame does not author; every part while playback is held (no clip, or one at a zero rate).
	struct FRetainedParts
	{
		uint32_t PartCount = 0;
		uint32_t FirstRetainedPart = 0;
		bool bHeld = false;
		std::vector<FPartPose> Poses;
	};

	// What retail's CPartArray keeps of each part's pose (#5715). CPartArray::UpdateParts sets the parts the
	// current animation frame authors (the Setup's placement frame while nothing plays) to the object's frame
	// combined with that part frame, its origin scaled; a later part keeps the frame it last had. Every part
	// follows the object's cell (CPartArray::SetCellID).
	class FPartPoses
	{
	public:
		/** Placement is the Setup's placement frame for the object (one frame per part it authors). */
		AC_CORE_API void Reset(std::vector<FDatFrame> Placement, uint32_t Parts);
		/** Reset for an object of this Setup, with the placement frame its description selects: the description's
		 *  own animation frame, Resting (0x65, CPhysicsObj::InitObjectEnd) for a moving object without one, and the
		 *  Setup's default placement when it has neither (as the collision source picks it). */
		AC_CORE_API void ResetFor(const FDatSetup& Setup, const FPhysicsDesc& Physics);
		/** The current animation frame's part frames for this cursor, or null while nothing plays. */
		AC_CORE_API static const std::vector<FDatFrame>* FindCursorParts(const std::optional<FMotionCursor>& Cursor,
			const FDatAnimation* Animation);
		/** What a world frame carries for the object now: the parts as an update with these inputs would leave them. */
		AC_CORE_API FRetainedParts SampleRetained(const std::optional<FMotionCursor>& Cursor, const FDatAnimation* Animation,
			uint32_t CellId, const FDatFrame& Owner, float Scale) const;
		/** Keep the poses another instance of the same object reached (an object update keeps its parts). */
		AC_CORE_API void KeepFrom(const FPartPoses& Previous);
		/** AnimationParts is the current animation frame's part frames, or null while nothing plays. */
		AC_CORE_API void Update(uint32_t CellId, const FDatFrame& Owner, float Scale,
			const std::vector<FDatFrame>* AnimationParts);
		/** The poses from First on as Update with these inputs would leave them, into Out, leaving this as it is. */
		AC_CORE_API void Sample(uint32_t First, uint32_t CellId, const FDatFrame& Owner, float Scale,
			const std::vector<FDatFrame>* AnimationParts, std::vector<FPartPose>& Out) const;
		/** How many leading parts an update with these part frames would author. */
		AC_CORE_API uint32_t CountAuthored(const std::vector<FDatFrame>* AnimationParts) const;
		uint32_t GetLiveParts() const { return static_cast<uint32_t>(Parts.size()); }
		/** How many leading parts the last update authored; the rest are retained. */
		uint32_t GetAuthoredParts() const { return AuthoredParts; }
		const std::vector<FPartPose>& GetParts() const { return Parts; }

	private:
		FPartPose Place(size_t Index, uint32_t CellId, const FDatFrame& Owner, float Scale,
			const std::vector<FDatFrame>& Frames) const;

		std::vector<FDatFrame> Placement;
		std::vector<FPartPose> Parts;
		uint32_t AuthoredParts = 0;
	};
}
