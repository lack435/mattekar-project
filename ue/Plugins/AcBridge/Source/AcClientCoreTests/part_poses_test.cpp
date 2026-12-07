#include "AcCore/AcPartPoses.h"

#include <cassert>
#include <cmath>
#include <vector>

// Each part's final pose as retail's CPartArray::UpdateParts leaves it (#5715): the parts the current animation
// frame authors (the placement frame while nothing plays) follow the object, combined and origin-scaled; the
// rest keep their last frame, and every part follows the object's cell.

using AcCore::FDatFrame;
using AcCore::FPartPose;
using AcCore::FPartPoses;

static FDatFrame At(float X, float Y, float Z)
{
	return {{X, Y, Z}, 1.0f, 0.0f, 0.0f, 0.0f};
}

static bool Near(float Value, float Expected)
{
	return std::abs(Value - Expected) < 0.0001f;
}

int main()
{
	constexpr uint32_t Cell = 0xA9B40017u;
	constexpr uint32_t NextCell = 0xA9B40018u;
	// A three-part Setup whose placement frame authors every part.
	FPartPoses Poses;
	Poses.Reset({At(0.0f, 0.0f, 1.0f), At(0.0f, 0.0f, 2.0f), At(0.0f, 0.0f, 3.0f)}, 3);
	assert(Poses.GetLiveParts() == 3 && Poses.GetAuthoredParts() == 0);

	// Nothing plays: the placement frame places every part, scaled, at the object.
	Poses.Update(Cell, At(10.0f, 20.0f, 0.0f), 2.0f, nullptr);
	assert(Poses.GetAuthoredParts() == 3);
	const std::vector<FPartPose>& Parts = Poses.GetParts();
	assert(Parts[2].CellId == Cell && Near(Parts[2].Frame.Origin.X, 10.0f) && Near(Parts[2].Frame.Origin.Z, 6.0f));

	// An animation frame that authors two parts moves them with the object; the third keeps its frame.
	const std::vector<FDatFrame> TwoParts{At(1.0f, 0.0f, 0.0f), At(2.0f, 0.0f, 0.0f)};
	Poses.Update(NextCell, At(30.0f, 20.0f, 0.0f), 1.0f, &TwoParts);
	assert(Poses.GetAuthoredParts() == 2);
	assert(Near(Parts[0].Frame.Origin.X, 31.0f) && Near(Parts[1].Frame.Origin.X, 32.0f));
	assert(Near(Parts[2].Frame.Origin.X, 10.0f) && Near(Parts[2].Frame.Origin.Z, 6.0f));
	assert(Parts[0].CellId == NextCell && Parts[2].CellId == NextCell);

	// The object's rotation turns each authored part's offset: a half turn about Z.
	const FDatFrame HalfTurn{{0.0f, 0.0f, 0.0f}, 0.0f, 0.0f, 0.0f, 1.0f};
	Poses.Update(Cell, HalfTurn, 1.0f, &TwoParts);
	assert(Near(Parts[1].Frame.Origin.X, -2.0f) && Near(std::abs(Parts[1].Frame.Z), 1.0f));

	// An animation frame authoring more parts than the Setup has places only the Setup's.
	const std::vector<FDatFrame> FourParts(4, At(0.0f, 0.0f, 0.0f));
	Poses.Update(Cell, At(0.0f, 0.0f, 0.0f), 1.0f, &FourParts);
	assert(Poses.GetAuthoredParts() == 3);

	// Sampling gives the poses an update would leave, from a part on, and leaves the poses as they were.
	{
		FPartPoses Sampled;
		Sampled.Reset({At(0.0f, 0.0f, 1.0f), At(0.0f, 0.0f, 2.0f), At(0.0f, 0.0f, 3.0f)}, 3);
		Sampled.Update(Cell, At(10.0f, 0.0f, 0.0f), 1.0f, nullptr);
		std::vector<FPartPose> Suffix;
		assert(Sampled.CountAuthored(&TwoParts) == 2);
		Sampled.Sample(1, NextCell, At(20.0f, 0.0f, 0.0f), 1.0f, &TwoParts, Suffix);
		assert(Suffix.size() == 2 && Suffix[0].CellId == NextCell);
		assert(Near(Suffix[0].Frame.Origin.X, 22.0f) && Near(Suffix[1].Frame.Origin.X, 10.0f));
		assert(Near(Sampled.GetParts()[1].Frame.Origin.X, 10.0f) && Sampled.GetParts()[1].CellId == Cell);
		FPartPoses Updated = Sampled;
		Updated.Update(NextCell, At(20.0f, 0.0f, 0.0f), 1.0f, &TwoParts);
		assert(Near(Updated.GetParts()[1].Frame.Origin.X, Suffix[0].Frame.Origin.X));
		assert(Near(Updated.GetParts()[2].Frame.Origin.Z, Suffix[1].Frame.Origin.Z));
	}

	// A placement frame naming fewer parts than the Setup has starts the rest at the object, then keeps them.
	FPartPoses Short;
	Short.Reset({At(0.0f, 0.0f, 1.0f)}, 2);
	Short.Update(Cell, At(5.0f, 0.0f, 0.0f), 1.0f, nullptr);
	assert(Short.GetAuthoredParts() == 1 && Near(Short.GetParts()[1].Frame.Origin.X, 5.0f));
	Short.Update(Cell, At(9.0f, 0.0f, 0.0f), 1.0f, nullptr);
	assert(Near(Short.GetParts()[0].Frame.Origin.X, 9.0f) && Near(Short.GetParts()[1].Frame.Origin.X, 5.0f));

	// A later instance of the same object keeps the poses; one with another part count starts over.
	Poses.Update(Cell, At(5.0f, 5.0f, 5.0f), 1.0f, &TwoParts);
	FPartPoses Same;
	Same.Reset({}, 3);
	Same.KeepFrom(Poses);
	assert(Same.GetAuthoredParts() == 2 && Near(Same.GetParts()[0].Frame.Origin.X, 6.0f));
	FPartPoses Other;
	Other.Reset({}, 2);
	Other.KeepFrom(Poses);
	assert(Other.GetAuthoredParts() == 0 && Other.GetParts()[0].CellId == 0);

	// The placement frame a description selects: Resting (0x65) for a moving object, its own animation frame
	// when it names one, the default otherwise.
	AcCore::FDatSetup Setup;
	Setup.Parts = {0x01000001u, 0x01000002u};
	Setup.Placements[0] = {At(0.0f, 0.0f, 1.0f), At(0.0f, 0.0f, 2.0f)};
	Setup.Placements[0x65] = {At(0.0f, 0.0f, 5.0f), At(0.0f, 0.0f, 6.0f)};
	AcCore::FPhysicsDesc Moving;
	Moving.Flags = AcCore::PhysicsDescFlags::HasMovement;
	FPartPoses Resting;
	Resting.ResetFor(Setup, Moving);
	Resting.Update(Cell, At(0.0f, 0.0f, 0.0f), 1.0f, nullptr);
	assert(Resting.GetLiveParts() == 2 && Near(Resting.GetParts()[1].Frame.Origin.Z, 6.0f));
	AcCore::FPhysicsDesc Still;
	FPartPoses Default;
	Default.ResetFor(Setup, Still);
	Default.Update(Cell, At(0.0f, 0.0f, 0.0f), 1.0f, nullptr);
	assert(Near(Default.GetParts()[1].Frame.Origin.Z, 2.0f));

	// What a world frame carries: every part while held, the suffix the clip does not author while it plays.
	AcCore::FDatAnimation Clip;
	Clip.Id = 0x03000001u;
	Clip.Frames.resize(2);
	Clip.Frames[1].Parts = {At(1.0f, 0.0f, 0.0f)};
	const AcCore::FRetainedParts Held = Default.SampleRetained(std::nullopt, nullptr, Cell, At(0.0f, 0.0f, 0.0f), 1.0f);
	assert(Held.bHeld && Held.PartCount == 2 && Held.FirstRetainedPart == 0 && Held.Poses.size() == 2);
	AcCore::FMotionCursor Playing{{Clip.Id, 0, 1, 30.0f}, 1.5, true};
	const AcCore::FRetainedParts Suffix = Default.SampleRetained(Playing, &Clip, Cell, At(0.0f, 0.0f, 0.0f), 1.0f);
	assert(!Suffix.bHeld && Suffix.FirstRetainedPart == 1 && Suffix.Poses.size() == 1);
	assert(Near(Suffix.Poses[0].Frame.Origin.Z, 2.0f));
	Playing.Clip.FrameRate = 0.0f;
	assert(Default.SampleRetained(Playing, &Clip, Cell, At(0.0f, 0.0f, 0.0f), 1.0f).bHeld);
	return 0;
}
