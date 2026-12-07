#include "AcCore/AcDatAnimation.h"
#include "AcCore/AcMotionInterpreter.h"
#include "AcCore/AcMotionSequence.h"
#include "AcCore/AcPresentationLocomotion.h"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>

using AcCore::FAnimationFrameCount;
using AcCore::FAnimationLookup;
using AcCore::FDatMotion;
using AcCore::FDatMotionTable;
using AcCore::FMotionMovement;
using AcCore::FMotionSequence;
using AcCore::FPresentationDrawnMotion;
using AcCore::FPresentationLocomotion;

static constexpr uint32_t NonCombat = 0x8000003Du;
static constexpr uint32_t Ready = 0x41000003u;
static constexpr uint32_t Walk = 0x45000005u;
static constexpr uint32_t Run = 0x44000007u;
static constexpr uint32_t Attack = 0x10000058u;
static constexpr uint32_t ReadyClip = 0x03000001u;
static constexpr uint32_t WalkClip = 0x03000002u;
static constexpr uint32_t RunClip = 0x03000003u;
static constexpr uint32_t AttackClip = 0x03000004u;

static constexpr uint32_t Key(uint32_t Style, uint32_t Command)
{
	return (Style << 16) | (Command & 0xFFFFFFu);
}

static FDatMotion WithClip(uint32_t Animation)
{
	FDatMotion Motion;
	Motion.Clips.push_back({Animation, 0, -1, 30.0f});
	return Motion;
}

// Cycles only, no links, so a choice shows at once as its cycle.
static FDatMotionTable MakeTable()
{
	FDatMotionTable Table;
	Table.DefaultStyle = NonCombat;
	Table.StyleDefaults = {{NonCombat, Ready}};
	Table.Cycles.emplace(Key(NonCombat, Ready), WithClip(ReadyClip));
	Table.Cycles.emplace(Key(NonCombat, Walk), WithClip(WalkClip));
	Table.Cycles.emplace(Key(NonCombat, Run), WithClip(RunClip));
	Table.Links[Key(NonCombat, Ready)].emplace(Attack, WithClip(AttackClip));
	return Table;
}

struct FFixture
{
	FDatMotionTable Table = MakeTable();
	FAnimationFrameCount Frames = [](uint32_t) { return 30u; };
	FAnimationLookup Animations = [](uint32_t) { return nullptr; };
	FMotionSequence Simulation;
	FMotionMovement SimulationMovement;
	FPresentationLocomotion Presentation;
	double Time = 0.0;

	FFixture()
	{
		assert(Simulation.Initialize(Table, Frames).bAccepted);
		SimulationMovement.Style = NonCombat;
	}

	void Step(const std::optional<FPresentationDrawnMotion>& Drawn, double Seconds)
	{
		for (double Done = 0.0; Done < Seconds - 1.0e-9; Done += 0.05)
		{
			Time += 0.05;
			Simulation.Advance(0.05, Animations);
			Presentation.Update(Table, Frames, Animations, Simulation, SimulationMovement, Drawn, Time);
		}
	}

	uint32_t DrawnClip() const
	{
		const std::optional<AcCore::FMotionCursor> Cursor = Presentation.GetCursor();
		return Cursor ? Cursor->Clip.AnimationId : Simulation.GetCursor()->Clip.AnimationId;
	}
};

static void TestFollowsTheSimulationWithoutDrawnMotion()
{
	FFixture Fixture;
	Fixture.Step({}, 0.5);
	assert(!Fixture.Presentation.GetCursor() && Fixture.DrawnClip() == ReadyClip);
}

static void TestDrawnSpeedPicksTheGaitAfterTheDwell()
{
	FFixture Fixture;
	const FPresentationDrawnMotion Walking{2.0f, 0.0f, 0.0f};
	Fixture.Step(Walking, 0.1);
	// Not held long enough yet: still Ready.
	assert(Fixture.Presentation.IsPresenting() && Fixture.DrawnClip() == ReadyClip);
	Fixture.Step(Walking, 0.2);
	assert(Fixture.DrawnClip() == WalkClip);
	const float WalkRate = Fixture.Presentation.GetMovement().Forward.Rate;
	assert(std::abs(WalkRate - 2.0f / 3.12f) < 1.0e-4f);
	assert(std::abs(Fixture.Presentation.GetCursor()->Clip.FrameRate - 30.0f * WalkRate) < 1.0e-3f);
	// The simulation never moved: only the drawn clip changed.
	assert(Fixture.Simulation.GetCursor()->Clip.AnimationId == ReadyClip && Fixture.Simulation.GetSubstate() == Ready);

	// A small speed change keeps the playing rate; a run past the run speed switches clip.
	Fixture.Step(FPresentationDrawnMotion{2.1f, 0.0f, 0.0f}, 0.1);
	assert(Fixture.Presentation.GetMovement().Forward.Rate == WalkRate);
	Fixture.Step(FPresentationDrawnMotion{6.0f, 0.0f, 0.0f}, 0.3);
	assert(Fixture.DrawnClip() == RunClip && std::abs(Fixture.Presentation.GetMovement().Forward.Rate - 1.5f) < 1.0e-4f);

	// Backing off plays the walk backwards; stopping returns to Ready.
	Fixture.Step(FPresentationDrawnMotion{-1.5f, 0.0f, 0.0f}, 0.3);
	assert(Fixture.DrawnClip() == WalkClip && Fixture.Presentation.GetCursor()->Clip.FrameRate < 0.0f);
	Fixture.Step(FPresentationDrawnMotion{0.1f, 0.0f, 0.0f}, 0.3);
	assert(Fixture.DrawnClip() == ReadyClip);
}

static void TestABriefMoveDoesNotChangeTheClip()
{
	FFixture Fixture;
	Fixture.Step(FPresentationDrawnMotion{3.0f, 0.0f, 0.0f}, 0.15);
	Fixture.Step(FPresentationDrawnMotion{}, 0.5);
	assert(Fixture.DrawnClip() == ReadyClip && Fixture.Presentation.GetMovement().Forward.Command == Ready);
}

static void TestAnActionPlaysAsTheSimulationPlaysIt()
{
	FFixture Fixture;
	const FPresentationDrawnMotion Walking{2.0f, 0.0f, 0.0f};
	Fixture.Step(Walking, 0.3);
	assert(Fixture.DrawnClip() == WalkClip);
	assert(Fixture.Simulation.Select(Fixture.Table, Attack, 1.0f, Fixture.Frames).bAccepted);
	Fixture.Step(Walking, 0.05);
	assert(!Fixture.Presentation.GetCursor() && Fixture.DrawnClip() == AttackClip);
	// #7283: the legs keep walking under the attack, and the walk carries on, unbroken, once it ends.
	const std::optional<AcCore::FMotionCursor> Legs = Fixture.Presentation.GetLowerBodyCursor();
	assert(Legs && Legs->Clip.AnimationId == WalkClip);
	assert(Fixture.Presentation.GetSplit() == AcCore::EPresentationSplit::Engaged);
	const double LegsFrame = Legs->Frame;
	Fixture.Step(Walking, 0.1);
	assert(Fixture.Presentation.GetLowerBodyCursor()->Frame != LegsFrame);
	Fixture.Step(Walking, 1.3);
	assert(Fixture.Simulation.GetCursor()->Clip.AnimationId == ReadyClip);
	assert(Fixture.DrawnClip() == WalkClip && !Fixture.Presentation.GetLowerBodyCursor());
	assert(Fixture.Presentation.GetSplit() == AcCore::EPresentationSplit::None);
}

static void TestAnAttackStandingStillPlaysWhole()
{
	FFixture Fixture;
	Fixture.Step(FPresentationDrawnMotion{}, 0.3);
	assert(Fixture.Presentation.IsPresenting());
	assert(Fixture.Simulation.Select(Fixture.Table, Attack, 1.0f, Fixture.Frames).bAccepted);
	Fixture.Step(FPresentationDrawnMotion{}, 0.1);
	assert(Fixture.DrawnClip() == AttackClip && !Fixture.Presentation.GetLowerBodyCursor());
	assert(Fixture.Presentation.GetSplit() == AcCore::EPresentationSplit::Standing);
	// Nor does an attack begun without drawn motion start a lower body later.
	FFixture Undrawn;
	assert(Undrawn.Simulation.Select(Undrawn.Table, Attack, 1.0f, Undrawn.Frames).bAccepted);
	Undrawn.Step({}, 0.1);
	Undrawn.Step(FPresentationDrawnMotion{2.0f, 0.0f, 0.0f}, 0.3);
	assert(!Undrawn.Presentation.GetLowerBodyCursor() && Undrawn.DrawnClip() == AttackClip);
	assert(Undrawn.Presentation.GetSplit() == AcCore::EPresentationSplit::NotPresenting);
}

static void TestALungeUnderAnAttackMovesTheLegsAtOnce()
{
	// #7283: a creature standing when its attack starts and then lunging: the legs set off within the short gait dwell,
	// not the full one, or the lunge is over before they move.
	FFixture Fixture;
	Fixture.Step(FPresentationDrawnMotion{}, 0.3);
	assert(Fixture.Simulation.Select(Fixture.Table, Attack, 1.0f, Fixture.Frames).bAccepted);
	Fixture.Step(FPresentationDrawnMotion{}, 0.05);
	assert(Fixture.Presentation.GetSplit() == AcCore::EPresentationSplit::Standing);
	const FPresentationDrawnMotion Lunging{2.0f, 0.0f, 0.0f};
	Fixture.Step(Lunging, 0.03);
	Fixture.Step(Lunging, 0.03);
	Fixture.Step(Lunging, 0.03);
	assert(Fixture.Presentation.GetSplit() == AcCore::EPresentationSplit::Engaged);
	assert(Fixture.DrawnClip() == AttackClip);
}

static void TestTheCreaturesOwnStrideSetsTheGait()
{
	FFixture Fixture;
	// A creature whose walk covers 1.5 m per unit rate and whose run covers 4 m.
	Fixture.Table.Cycles.at(Key(NonCombat, Walk)).Velocity.Y = 1.5f;
	Fixture.Table.Cycles.at(Key(NonCombat, Run)).Velocity.Y = 4.0f;
	Fixture.Step(FPresentationDrawnMotion{1.2f, 0.0f, 0.0f}, 0.3);
	assert(Fixture.DrawnClip() == WalkClip);
	assert(std::abs(Fixture.Presentation.GetMovement().Forward.Rate - 0.8f) < 1.0e-4f);
	assert(std::abs(Fixture.Presentation.GetClipForwardSpeed() - 1.2f) < 1.0e-3f);
	// 2.8 m/s is fast enough for that run near its own rate: it runs, at the rate its feet match.
	Fixture.Step(FPresentationDrawnMotion{2.8f, 0.0f, 0.0f}, 0.1);
	assert(Fixture.DrawnClip() == RunClip);
	assert(std::abs(Fixture.Presentation.GetClipForwardSpeed() - 2.8f) < 1.0e-3f);
}

static void TestAcceleratingAroundTheCrossoverStillRuns()
{
	FFixture Fixture;
	Fixture.Step(FPresentationDrawnMotion{2.0f, 0.0f, 0.0f}, 0.3);
	assert(Fixture.DrawnClip() == WalkClip);
	// Speed dithering across the crossover while it speeds up must not hold the walk.
	const float Speeds[] = {2.3f, 2.2f, 2.5f, 2.25f, 2.9f, 3.2f};
	for (const float Speed : Speeds)
	{
		Fixture.Step(FPresentationDrawnMotion{Speed, 0.0f, 0.0f}, 0.05);
	}
	assert(Fixture.DrawnClip() == RunClip);
}

static void TestArrivingWalksNeverASlowMotionRun()
{
	FFixture Fixture;
	// The simulation chases at a run; the drawn body runs, then slows as it reaches its target.
	Fixture.SimulationMovement.Forward = {Run, 2.2f};
	assert(Fixture.Simulation.Select(Fixture.Table, Run, 2.2f, Fixture.Frames).bAccepted);
	Fixture.Step(FPresentationDrawnMotion{6.0f, 0.0f, 0.0f}, 0.1);
	assert(Fixture.DrawnClip() == RunClip);
	// 1.8 m/s would be the run at under half its own rate: a walk instead, its feet matched.
	Fixture.Step(FPresentationDrawnMotion{1.8f, 0.0f, 0.0f}, 0.1);
	assert(Fixture.DrawnClip() == WalkClip);
	assert(std::abs(Fixture.Presentation.GetClipForwardSpeed() - 1.8f) < 1.0e-3f);
	// Nearly still: Ready, not a crawl.
	Fixture.Step(FPresentationDrawnMotion{0.3f, 0.0f, 0.0f}, 0.2);
	assert(Fixture.DrawnClip() == ReadyClip);
}

static void TestTheClipsRootMotionSetsTheCadence()
{
	// A drudge's table gives its cycles no velocity; their root frames say how far the feet carry the body: here a walk
	// of 0.9 m/s and a run of 2.7 m/s at rate 1 (30 frames at 30 fps).
	std::map<uint32_t, AcCore::FDatAnimation> Clips;
	for (const auto& [Clip, Metres] : {std::pair{WalkClip, 0.03f}, std::pair{RunClip, 0.09f}, std::pair{ReadyClip, 0.0f}})
	{
		AcCore::FDatAnimation& Animation = Clips[Clip];
		Animation.Id = Clip;
		Animation.Frames.resize(30);
		Animation.RootFrames.resize(30);
		for (AcCore::FDatFrame& Root : Animation.RootFrames)
		{
			Root.Origin.Y = Metres;
			Root.W = 1.0f;
		}
	}
	FFixture Fixture;
	Fixture.Animations = [&Clips](uint32_t Id) -> const AcCore::FDatAnimation*
	{
		const auto Found = Clips.find(Id);
		return Found == Clips.end() ? nullptr : &Found->second;
	};
	Fixture.Step(FPresentationDrawnMotion{0.7f, 0.0f, 0.0f}, 0.3);
	assert(Fixture.DrawnClip() == WalkClip);
	assert(std::abs(Fixture.Presentation.GetMovement().Forward.Rate - 0.7f / 0.9f) < 1.0e-3f);
	// 2 m/s is more than twice that walk's stride: a run, at the cadence its feet cover it.
	Fixture.Step(FPresentationDrawnMotion{2.0f, 0.0f, 0.0f}, 0.1);
	assert(Fixture.DrawnClip() == RunClip);
	assert(std::abs(Fixture.Presentation.GetMovement().Forward.Rate - 2.0f / 2.7f) < 1.0e-3f);
	assert(std::abs(Fixture.Presentation.GetClipForwardSpeed() - 2.0f) < 1.0e-3f);
}

static void TestAGaitChangeSkipsTheTransitionLink()
{
	// Retail plays a Ready -> walk link (an in-place clip whose feet do not travel) before the walk cycle. The drawn gait
	// changes often, and the creature skated through those links: it goes straight to the cycle.
	constexpr uint32_t LinkClip = 0x03000005u;
	FFixture Fixture;
	Fixture.Table.Links[Key(NonCombat, Ready)].emplace(Walk, WithClip(LinkClip));
	Fixture.Step(FPresentationDrawnMotion{2.0f, 0.0f, 0.0f}, 0.3);
	assert(Fixture.DrawnClip() == WalkClip);
	// The simulation still plays retail's link.
	assert(Fixture.Simulation.Select(Fixture.Table, Walk, 1.0f, Fixture.Frames).bAccepted);
	assert(Fixture.Simulation.GetCursor()->Clip.AnimationId == LinkClip);
}

int main()
{
	TestAGaitChangeSkipsTheTransitionLink();
	TestTheClipsRootMotionSetsTheCadence();
	TestFollowsTheSimulationWithoutDrawnMotion();
	TestDrawnSpeedPicksTheGaitAfterTheDwell();
	TestABriefMoveDoesNotChangeTheClip();
	TestAnActionPlaysAsTheSimulationPlaysIt();
	TestAnAttackStandingStillPlaysWhole();
	TestALungeUnderAnAttackMovesTheLegsAtOnce();
	TestTheCreaturesOwnStrideSetsTheGait();
	TestAcceleratingAroundTheCrossoverStillRuns();
	TestArrivingWalksNeverASlowMotionRun();
	return 0;
}
