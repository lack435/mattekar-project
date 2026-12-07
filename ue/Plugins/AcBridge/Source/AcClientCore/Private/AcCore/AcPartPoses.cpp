#include "AcCore/AcPartPoses.h"

#include "AcObjectFrame.h"

#include <algorithm>
#include <utility>

namespace AcCore
{
	void FPartPoses::Reset(std::vector<FDatFrame> InPlacement, uint32_t InParts)
	{
		Placement = std::move(InPlacement);
		Parts.assign(InParts, FPartPose{});
		AuthoredParts = 0;
	}

	void FPartPoses::ResetFor(const FDatSetup& Setup, const FPhysicsDesc& Physics)
	{
		constexpr uint32_t RestingPlacement = 0x65;
		const uint32_t PlacementId = (Physics.Flags & PhysicsDescFlags::HasMovement) && !Physics.AnimationFrameId
			? RestingPlacement : Physics.AnimationFrameId;
		auto Found = Setup.Placements.find(PlacementId);
		if (Found == Setup.Placements.end())
		{
			Found = Setup.Placements.find(0);
		}
		Reset(Found != Setup.Placements.end() ? Found->second : std::vector<FDatFrame>{},
			static_cast<uint32_t>(Setup.Parts.size()));
	}

	const std::vector<FDatFrame>* FPartPoses::FindCursorParts(const std::optional<FMotionCursor>& Cursor,
		const FDatAnimation* Animation)
	{
		if (!Cursor || !Animation || Cursor->Frame < 0.0 || Cursor->Frame >= static_cast<double>(Animation->Frames.size()))
		{
			return nullptr;
		}
		return &Animation->Frames[static_cast<size_t>(Cursor->Frame)].Parts;
	}

	FRetainedParts FPartPoses::SampleRetained(const std::optional<FMotionCursor>& Cursor, const FDatAnimation* Animation,
		uint32_t CellId, const FDatFrame& Owner, float Scale) const
	{
		const std::vector<FDatFrame>* AnimationParts = FindCursorParts(Cursor, Animation);
		FRetainedParts Out;
		Out.PartCount = GetLiveParts();
		Out.bHeld = !Cursor || Cursor->Clip.FrameRate == 0.0f;
		Out.FirstRetainedPart = Out.bHeld ? 0u : CountAuthored(AnimationParts);
		Sample(Out.FirstRetainedPart, CellId, Owner, Scale, AnimationParts, Out.Poses);
		return Out;
	}

	void FPartPoses::KeepFrom(const FPartPoses& Previous)
	{
		if (Previous.Parts.size() == Parts.size())
		{
			Parts = Previous.Parts;
			AuthoredParts = Previous.AuthoredParts;
		}
	}

	uint32_t FPartPoses::CountAuthored(const std::vector<FDatFrame>* AnimationParts) const
	{
		const std::vector<FDatFrame>& Frames = AnimationParts ? *AnimationParts : Placement;
		return static_cast<uint32_t>(std::min(Frames.size(), Parts.size()));
	}

	FPartPose FPartPoses::Place(size_t Index, uint32_t CellId, const FDatFrame& Owner, float Scale,
		const std::vector<FDatFrame>& Frames) const
	{
		FPartPose Pose{CellId, Parts[Index].Frame};
		if (Index < Frames.size())
		{
			FDatFrame Local = Frames[Index];
			Local.Origin = {Local.Origin.X * Scale, Local.Origin.Y * Scale, Local.Origin.Z * Scale};
			Pose.Frame = ObjectFrame::Combine(Owner, Local);
		}
		else if (!Parts[Index].CellId)
		{
			// A part no frame has placed yet starts at the object, as the collision source places a part its
			// placement frame does not name; after that it keeps its pose.
			Pose.Frame = Owner;
		}
		return Pose;
	}

	void FPartPoses::Update(uint32_t CellId, const FDatFrame& Owner, float Scale,
		const std::vector<FDatFrame>* AnimationParts)
	{
		const std::vector<FDatFrame>& Frames = AnimationParts ? *AnimationParts : Placement;
		for (size_t Index = 0; Index < Parts.size(); ++Index)
		{
			Parts[Index] = Place(Index, CellId, Owner, Scale, Frames);
		}
		AuthoredParts = CountAuthored(AnimationParts);
	}

	void FPartPoses::Sample(uint32_t First, uint32_t CellId, const FDatFrame& Owner, float Scale,
		const std::vector<FDatFrame>* AnimationParts, std::vector<FPartPose>& Out) const
	{
		const std::vector<FDatFrame>& Frames = AnimationParts ? *AnimationParts : Placement;
		Out.clear();
		Out.reserve(Parts.size() - std::min<size_t>(First, Parts.size()));
		for (size_t Index = First; Index < Parts.size(); ++Index)
		{
			Out.push_back(Place(Index, CellId, Owner, Scale, Frames));
		}
	}
}
