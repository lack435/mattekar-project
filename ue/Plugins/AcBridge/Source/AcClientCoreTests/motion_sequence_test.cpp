#include "AcCore/AcMotionMessages.h"
#include "AcCore/AcMotionInterpreter.h"
#include "AcCore/AcMotionSequence.h"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

using AcCore::DecodeDatMotionTable;
using AcCore::FAnimationFrameCount;
using AcCore::FDatMotion;
using AcCore::FDatMotionTable;
using AcCore::FMotionSelection;
using AcCore::FMotionSequence;

static constexpr uint32_t NonCombat = 0x8000003Du;
static constexpr uint32_t Combat = 0x80000043u;
static constexpr uint32_t Ready = 0x41000003u;
static constexpr uint32_t Walk = 0x45000005u;
static constexpr uint32_t Turn = 0x6500000Du;
static constexpr uint32_t Sidestep = 0x6500000Fu;
static constexpr uint32_t Action = 0x10000060u;

static constexpr uint32_t Key(uint32_t Style, uint32_t Command)
{
	return (Style << 16) | (Command & 0xFFFFFFu);
}

static void PutU32(std::vector<uint8_t>& Bytes, uint32_t Value)
{
	for (unsigned Shift = 0; Shift < 32; Shift += 8)
	{
		Bytes.push_back(static_cast<uint8_t>(Value >> Shift));
	}
}

static void PutFloat(std::vector<uint8_t>& Bytes, float Value)
{
	uint32_t Bits = 0;
	std::memcpy(&Bits, &Value, sizeof(Bits));
	PutU32(Bytes, Bits);
}

static void TestMotionTableRecord()
{
	std::vector<uint8_t> Bytes;
	for (const uint32_t Word : {0x09000001u, NonCombat, 1u, NonCombat, Ready, 1u, Key(NonCombat, Ready)})
	{
		PutU32(Bytes, Word);
	}
	Bytes.insert(Bytes.end(), {1, 0x43, 0x83, 0xC3}); // count, behavior, presence, padding
	for (const uint32_t Word : {0x03000001u, 7u, 0xFFFFFFFFu})
	{
		PutU32(Bytes, Word);
	}
	PutFloat(Bytes, -30.0f);
	for (const float Component : {1.5f, 2.5f, 3.5f, 4.5f, 5.5f, 6.5f})
	{
		PutFloat(Bytes, Component);
	}
	// No modifiers. One link from Ready to Walk, with an empty clip list.
	for (const uint32_t Word : {0u, 1u, Key(NonCombat, Ready), 1u, Walk, 0u})
	{
		PutU32(Bytes, Word);
	}
	FDatMotionTable Decoded;
	assert(DecodeDatMotionTable(Bytes.data(), Bytes.size(), Decoded));
	assert(Decoded.DefaultStyle == NonCombat && Decoded.StyleDefaults.at(NonCombat) == Ready);
	const FDatMotion& Cycle = Decoded.Cycles.at(Key(NonCombat, Ready));
	assert(Cycle.Behavior == 0x43 && Cycle.Presence == 0x83);
	assert(Cycle.Clips.size() == 1 && Cycle.Clips[0].AnimationId == 0x03000001u);
	assert(Cycle.Clips[0].LowFrame == 7 && Cycle.Clips[0].HighFrame == -1 && Cycle.Clips[0].FrameRate == -30.f);
	assert(Cycle.Velocity.X == 1.5f && Cycle.Velocity.Y == 2.5f && Cycle.Velocity.Z == 3.5f);
	assert(Cycle.Omega.X == 4.5f && Cycle.Omega.Y == 5.5f && Cycle.Omega.Z == 6.5f);
	assert(Decoded.Modifiers.empty() && Decoded.Links.at(Key(NonCombat, Ready)).at(Walk).Clips.empty());
	for (size_t Size = 0; Size < Bytes.size(); ++Size)
	{
		assert(!DecodeDatMotionTable(Bytes.data(), Size, Decoded));
		assert(Decoded.Id == 0 && Decoded.Cycles.empty() && Decoded.Links.empty());
	}
	Bytes[3] = 8;
	assert(!DecodeDatMotionTable(Bytes.data(), Bytes.size(), Decoded));
}

static FDatMotion WithClip(uint32_t Animation, float Rate = 30.0f)
{
	FDatMotion Motion;
	Motion.Clips.push_back({Animation, 0, -1, Rate});
	return Motion;
}

static FDatMotionTable MakeTable()
{
	FDatMotionTable Table;
	Table.DefaultStyle = NonCombat;
	Table.StyleDefaults = {{NonCombat, Ready}, {Combat, Ready}};
	Table.Cycles.emplace(Key(NonCombat, Ready), WithClip(0x03000001u));
	Table.Cycles.emplace(Key(NonCombat, Walk), WithClip(0x03000002u));
	Table.Cycles.at(Key(NonCombat, Walk)).Velocity.Y = 3.12f;
	Table.Cycles.emplace(Key(Combat, Ready), WithClip(0x03000003u));
	Table.Links[Key(NonCombat, Ready)].emplace(Walk, WithClip(0x03000004u, 12.0f));
	Table.Links[Key(NonCombat, Walk)].emplace(Ready, WithClip(0x03000005u, 13.0f));
	Table.Links[Key(NonCombat, Ready)].emplace(Action, WithClip(0x03000006u, 14.0f));
	Table.Links[Key(NonCombat, Ready)].emplace(Combat, WithClip(0x03000007u, 15.0f));
	Table.Modifiers[Turn & 0xFFFFFFu].Omega.Z = 2.0f;
	Table.Modifiers[Sidestep & 0xFFFFFFu].Velocity.X = 3.0f;
	return Table;
}

static void TestCommandStream()
{
	const FDatMotionTable Table = MakeTable();
	const FAnimationFrameCount Frames = [](uint32_t) { return 8u; };
	FMotionSequence Sequence;
	assert(!Sequence.Select(Table, Walk, 1.0f, Frames).bAccepted);
	assert(Sequence.Initialize(Table, Frames).bAccepted && Sequence.GetSubstate() == Ready);
	assert(Sequence.GetCursor()->Clip.AnimationId == 0x03000001u && Sequence.GetCursor()->bCyclic);

	assert(Sequence.Select(Table, Turn, -0.5f, Frames).bAccepted);
	assert(Sequence.Select(Table, Sidestep, 1.0f, Frames).bAccepted);
	assert(Sequence.GetVelocity().X == 3.0f && Sequence.GetOmega().Z == -1.0f);
	assert(Sequence.GetClipCount() == 1);

	const FMotionSelection WalkResult = Sequence.Select(Table, Walk, 1.0f, Frames);
	assert(WalkResult.bAccepted && WalkResult.TransitionCount == 1);
	assert(Sequence.GetCursor()->Clip.AnimationId == 0x03000004u && !Sequence.GetCursor()->bCyclic);
	assert(Sequence.FindClip(1)->AnimationId == 0x03000002u && Sequence.FindClip(1)->HighFrame == 7);
	assert(Sequence.GetOmega().Z == 0.0f && Sequence.GetVelocity().X == 6.0f);

	assert(Sequence.Select(Table, Walk, 0.5f, Frames).TransitionCount == 0);
	assert(Sequence.GetClipCount() == 2 && Sequence.GetCursor()->Frame == 0.0);
	assert(Sequence.FindClip(1)->FrameRate == 15.0f && Sequence.GetVelocity().Y == 1.56f);
	assert(Sequence.Stop(Table, Sidestep, Frames).bAccepted);
	assert(Sequence.GetVelocity().X == 3.0f);

	const FMotionSelection ActionResult = Sequence.Select(Table, Action, 2.0f, Frames);
	assert(ActionResult.bAccepted && ActionResult.TransitionCount == 3);
	assert(Sequence.GetPendingActionCount() == 1 && Sequence.GetClipCount() == 5);
	assert(Sequence.FindClip(1)->AnimationId == 0x03000005u);
	assert(Sequence.FindClip(2)->AnimationId == 0x03000006u && Sequence.FindClip(2)->FrameRate == 28.0f);
	assert(Sequence.FindClip(3)->AnimationId == 0x03000004u);
	assert(Sequence.FindClip(4)->FrameRate == 15.0f && Sequence.GetSubstate() == Walk);

	const FMotionSelection StyleResult = Sequence.Select(Table, Combat, 1.0f, Frames);
	assert(StyleResult.bAccepted && StyleResult.TransitionCount == 2);
	assert(Sequence.GetStyle() == Combat && Sequence.GetSubstate() == Ready);
	assert(Sequence.FindClip(4)->AnimationId == 0x03000005u);
	assert(Sequence.FindClip(5)->AnimationId == 0x03000007u);
	assert(Sequence.FindClip(6)->AnimationId == 0x03000003u);
	assert(!Sequence.FindClip(7));
}

static void TestReverseAndMissingClips()
{
	FDatMotionTable Table = MakeTable();
	// The reverse transition resolves to a link whose asset is unavailable.
	Table.Links[Key(NonCombat, Walk)].at(Ready) = WithClip(0x03000005u);
	FMotionSequence Sequence;
	const FAnimationFrameCount Frames = [](uint32_t Id) { return Id == 0x03000005u ? 0u : 8u; };
	assert(Sequence.Initialize(Table, Frames).bAccepted);
	const FMotionSelection Reversed = Sequence.Select(Table, Walk, -2.0f, Frames);
	assert(Reversed.bAccepted && Reversed.TransitionCount == 1);
	assert(Sequence.GetClipCount() == 1 && Sequence.GetCursor()->bCyclic);
	assert(Sequence.GetCursor()->Clip.FrameRate == -60.0f);
	assert(std::abs(Sequence.GetCursor()->Frame - 7.9998) < 0.000001);
}

static void TestDoorOpening()
{
	// Tavern frame 481714: the link and the held cycle use the same asset.
	constexpr uint32_t Animation = 0x03000C20u;
	constexpr uint32_t Closed = 0x4000000Cu;
	constexpr uint32_t Open = 0x4000000Bu;
	FDatMotionTable Table;
	Table.DefaultStyle = NonCombat;
	Table.StyleDefaults.emplace(NonCombat, Closed);
	Table.Cycles.emplace(Key(NonCombat, Closed), WithClip(Animation, 0.0f));
	FDatMotion& OpenCycle = Table.Cycles[Key(NonCombat, Open)];
	OpenCycle.Clips.push_back({Animation, 29, -1, 0.0f});
	Table.Links[Key(NonCombat, Closed)].emplace(Open, WithClip(Animation));
	const FAnimationFrameCount Frames = [](uint32_t) { return 30u; };
	FMotionSequence Sequence;
	assert(Sequence.Initialize(Table, Frames).bAccepted);
	assert(Sequence.GetCursor()->bCyclic && Sequence.GetCursor()->Frame == 0.0);
	assert(AcCore::ExpandMotionCommand(0x0C) == Closed && AcCore::ExpandMotionCommand(0x19C) == 0);
	assert(Sequence.Select(Table, AcCore::ExpandMotionCommand(0x0B), 1.0f, Frames).TransitionCount == 1);
	assert(Sequence.GetCursor()->Clip.AnimationId == Animation && !Sequence.GetCursor()->bCyclic);
	assert(Sequence.GetCursor()->Frame == 0.0);

	Sequence.Advance(1.07346654 / 30.0, {});
	assert(!Sequence.GetCursor()->bCyclic && std::floor(Sequence.GetCursor()->Frame) == 1.0);
	Sequence.Advance(1.0, {});
	assert(Sequence.GetCursor()->bCyclic && Sequence.GetCursor()->Frame == 29.0);
}

static void TestIdlePhaseAndSetupDefault()
{
	// Outdoor frame 473419 has a 33-frame idle clip already running at the capture boundary.
	FDatMotionTable Table = MakeTable();
	const FAnimationFrameCount Frames = [](uint32_t) { return 33u; };
	FMotionSequence Sequence;
	assert(Sequence.Initialize(Table, Frames).bAccepted);
	assert(Sequence.GetCursor()->Frame == 0.0);
	Sequence.Advance(static_cast<float>(16.573787681758404 / 30.0), {});
	const double Phase = Sequence.GetCursor()->Frame;
	assert(std::floor(Phase) == 16.0);
	assert(Sequence.Select(Table, Ready, 0.5f, Frames).TransitionCount == 0);
	Sequence.CancelLinks();
	assert(Sequence.GetCursor()->bCyclic && Sequence.GetCursor()->Frame == Phase);
	assert(Sequence.GetCursor()->Clip.FrameRate == 15.0f);

	static constexpr uint32_t ProjectileAnimation = 0x03000624u;
	const FAnimationFrameCount ProjectileFrames = [](uint32_t Id) { return Id == ProjectileAnimation ? 30u : 0u; };
	assert(!Sequence.Initialize({}, ProjectileFrames, ProjectileAnimation).bAccepted);
	assert(Sequence.GetCursor()->Clip.AnimationId == ProjectileAnimation && Sequence.GetCursor()->bCyclic);
	assert(Sequence.GetCursor()->Frame == 0.0 && Sequence.GetCursor()->Clip.HighFrame == 29);
	Sequence.Advance(0.5, {});
	assert(Sequence.GetCursor()->Frame == 15.0);

	assert(Sequence.Initialize(Table, ProjectileFrames, ProjectileAnimation).bAccepted);
	assert(Sequence.GetSubstate() == Ready);
	assert(Sequence.GetCursor()->Clip.AnimationId == ProjectileAnimation && Sequence.GetCursor()->Frame == 0.0);

	Table.Cycles.at(Key(NonCombat, Ready)).Clips.clear();
	const FMotionSelection Selection = Sequence.Initialize(Table, ProjectileFrames, ProjectileAnimation);
	assert(Selection.bAccepted && Selection.TransitionCount == 0);
	const std::vector<AcCore::FMotionDone> Completions = Sequence.TakeImmediateCompletions();
	assert(Completions.size() == 1 && Completions.front().Command == Ready && Completions.front().bSucceeded);
}

static void TestCompleteStopQueuesReady()
{
	const FDatMotionTable Table = MakeTable();
	const FAnimationFrameCount Frames = [](uint32_t) { return 8u; };
	FMotionSequence Sequence;
	assert(Sequence.Initialize(Table, Frames).bAccepted);
	assert(Sequence.Select(Table, Turn, -0.5f, Frames).bAccepted);
	Sequence.TakeImmediateCompletions();
	assert(!Sequence.HasPendingMotions() && Sequence.GetOmega().Z == -1.0f);
	Sequence.StopCompletely(Table, Frames);
	assert(Sequence.HasPendingMotions() && Sequence.GetOmega().Z == 0.0f);
	const std::vector<AcCore::FMotionDone> Stopped = Sequence.TakeImmediateCompletions();
	assert(Stopped.size() == 1 && Stopped.front().Command == Ready);

	assert(Sequence.Select(Table, Walk, 1.0f, Frames).bAccepted);
	Sequence.Advance(0.7, {});
	Sequence.StopCompletely(Table, Frames);
	assert(Sequence.HasPendingMotions() && Sequence.TakeImmediateCompletions().empty());
	assert(Sequence.GetCursor()->Clip.AnimationId == 0x03000005u);
	Sequence.Advance(0.7, {});
	assert(!Sequence.HasPendingMotions() && Sequence.GetCursor()->bCyclic);
}

static void TestActiveClipKeepsItsCommand()
{
	constexpr uint32_t Dead = AcCore::MotionCommand::Dead;
	FDatMotionTable Table = MakeTable();
	Table.Cycles.emplace(Key(NonCombat, Dead), WithClip(0x03000008u, 0.0f));
	Table.Links[Key(NonCombat, Ready)].emplace(Dead, WithClip(0x03000008u));
	const FAnimationFrameCount Frames = [](uint32_t) { return 8u; };
	FMotionSequence Sequence;
	assert(Sequence.Initialize(Table, Frames).bAccepted);
	assert(Sequence.Select(Table, Action, 1.0f, Frames).bAccepted);
	assert(Sequence.Select(Table, Dead, 1.0f, Frames).bAccepted);
	assert(Sequence.GetSubstate() == Dead && Sequence.GetCursor()->Command == Action);
	Sequence.Advance(0.6, {});
	assert(Sequence.GetCursor()->Command == Dead && !Sequence.GetCursor()->bCyclic);
	Sequence.Advance(0.3, {});
	assert(Sequence.GetCursor()->Command == Dead && Sequence.GetCursor()->bCyclic);
}

/** #10665: a few retail tables (0x090001FE, the Frozen Gearknight's) let two turns take the cycle from each other. */
static void TestFreeTurnCyclesDoNotSwapForever()
{
	static constexpr uint32_t TurnLeft = AcCore::MotionCommand::TurnLeft;
	const FAnimationFrameCount Frames = [](uint32_t) { return 8u; };
	const auto MakeFreeTable = [](uint8_t LeftBehavior)
	{
		FDatMotionTable Table = MakeTable();
		Table.Cycles[Key(NonCombat, Turn)] = WithClip(0x0300000Du);
		Table.Cycles[Key(NonCombat, TurnLeft)] = WithClip(0x0300000Eu);
		Table.Cycles[Key(NonCombat, TurnLeft)].Behavior = LeftBehavior;
		Table.Cycles[Key(NonCombat, Sidestep)] = WithClip(0x0300000Fu);
		for (const uint32_t Command : {Turn, TurnLeft, Sidestep})
		{
			Table.Modifiers[Key(0, Command)] = {};
		}
		return Table;
	};
	const FDatMotionTable Table = MakeFreeTable(0);
	FMotionSequence Sequence;
	assert(Sequence.Initialize(Table, Frames).bAccepted);
	// The last one chosen has the cycle, in every order and with all three at once.
	for (const uint32_t Command : {Turn, TurnLeft, Sidestep, Turn, Sidestep, TurnLeft})
	{
		assert(Sequence.Select(Table, Command, 1.0f, Frames).bAccepted);
		assert(Sequence.GetSubstate() == Command);
	}
	Sequence.StopCompletely(Table, Frames);
	assert(Sequence.GetSubstate() == Ready);

	// Only one of the two is free: retail ends, with the free one in the cycle.
	const FDatMotionTable Guarded = MakeFreeTable(2);
	assert(Sequence.Initialize(Guarded, Frames).bAccepted);
	assert(Sequence.Select(Guarded, TurnLeft, 1.0f, Frames).bAccepted && Sequence.GetSubstate() == TurnLeft);
	assert(Sequence.Select(Guarded, Turn, 1.0f, Frames).bAccepted && Sequence.GetSubstate() == Turn);
	assert(Sequence.Select(Guarded, TurnLeft, 1.0f, Frames).bAccepted && Sequence.GetSubstate() == Turn);
}

int main()
{
	TestMotionTableRecord();
	TestCommandStream();
	TestReverseAndMissingClips();
	TestDoorOpening();
	TestIdlePhaseAndSetupDefault();
	TestCompleteStopQueuesReady();
	TestActiveClipKeepsItsCommand();
	TestFreeTurnCyclesDoNotSwapForever();
}
