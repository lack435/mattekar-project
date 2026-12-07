#include "AcCore/AcMotionSequence.h"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

using AcCore::DecodeDatAnimation;
using AcCore::EAnimationHookType;
using AcCore::FAnimationHookEvent;
using AcCore::FAnimationLookup;
using AcCore::FDatAnimation;
using AcCore::FDatAnimationHook;
using AcCore::FDatMotionTable;
using AcCore::FMotionDone;
using AcCore::FMotionSequence;

static constexpr uint32_t Style = 0x8000003Du;
static constexpr uint32_t Ready = 0x41000003u;
static constexpr uint32_t Action = 0x10000060u;
static constexpr uint32_t LoopAnimation = 0x03000001u;
static constexpr uint32_t ActionAnimation = 0x03000002u;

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

static void PutTransform(std::vector<uint8_t>& Bytes, float Offset)
{
	for (const float Value : {Offset, 2.0f, 3.0f, 1.0f, 0.0f, 0.0f, 0.0f})
	{
		PutFloat(Bytes, Value);
	}
}

static void TestAnimationRecord()
{
	std::vector<uint8_t> Bytes;
	for (const uint32_t Word : {LoopAnimation, 3u, 1u, 1u})
	{
		PutU32(Bytes, Word);
	}
	PutTransform(Bytes, 7.0f); // Root position chunk.
	PutTransform(Bytes, 9.0f); // Frame's one part.
	PutU32(Bytes, 3);
	PutU32(Bytes, 5);
	PutU32(Bytes, 0xFFFFFFFFu);
	Bytes.insert(Bytes.end(), {2, 1, 0, 0xA5}); // ReplaceObject, short ID.
	PutU32(Bytes, 5);
	PutU32(Bytes, 1);
	Bytes.insert(Bytes.end(), {3, 1, 0x80, 2, 0, 0xA5, 0xA5, 0xA5}); // Long ID and padding.
	PutU32(Bytes, 4);
	PutU32(Bytes, 0);

	FDatAnimation Animation;
	assert(DecodeDatAnimation(Bytes.data(), Bytes.size(), Animation));
	assert(Animation.Id == LoopAnimation && Animation.Flags == 3 && Animation.PartCount == 1);
	assert(Animation.RootFrames[0].Origin.X == 7.0f && Animation.RootFrames[0].W == 1.0f);
	assert(Animation.Frames[0].Parts[0].Origin.X == 9.0f);
	const auto& Hooks = Animation.Frames[0].Hooks;
	assert(Hooks.size() == 3 && Hooks[0].Type == EAnimationHookType::ReplaceObject);
	assert(Hooks[0].PayloadSize == 3 && Hooks[0].Payload[0] == 2 && Hooks[0].Direction == -1);
	assert(Hooks[1].PayloadSize == 5 && Hooks[1].Payload[4] == 0 && Hooks[1].Direction == 1);
	assert(Hooks[2].Type == EAnimationHookType::AnimDone && Hooks[2].PayloadSize == 0);
	for (size_t Size = 0; Size < Bytes.size(); ++Size)
	{
		assert(!DecodeDatAnimation(Bytes.data(), Size, Animation) && Animation.Frames.empty());
	}
	Bytes[Bytes.size() - 8] = 27;
	assert(!DecodeDatAnimation(Bytes.data(), Bytes.size(), Animation));
}

static FDatMotionTable MakeTable(float Rate)
{
	const uint32_t Key = (Style << 16) | (Ready & 0xFFFFFFu);
	FDatMotionTable Table;
	Table.DefaultStyle = Style;
	Table.StyleDefaults[Style] = Ready;
	Table.Cycles[Key].Clips.push_back({LoopAnimation, 0, -1, Rate});
	Table.Links[Key][Action].Clips.push_back({ActionAnimation, 0, -1, 2.0f});
	return Table;
}

static void TestAdvanceAndComplete()
{
	const FDatMotionTable Table = MakeTable(1.0f);
	FDatAnimation Animation;
	Animation.Frames.resize(4);
	Animation.Frames[0].Hooks = {{EAnimationHookType::Sound, 0, 0, {}}, {EAnimationHookType::NoDraw, -1, 0, {}}};
	Animation.Frames[1].Hooks = {{EAnimationHookType::NoDraw, 1, 0, {}}, {EAnimationHookType::AnimDone, 0, 0, {}}};
	Animation.Frames[3].Hooks = {{EAnimationHookType::SetLight, 0, 0, {}}};
	const FAnimationLookup FindAnimation = [&Animation](uint32_t) { return &Animation; };
	const auto FindFrameCount = [](uint32_t) { return 4u; };
	FMotionSequence Sequence;
	assert(Sequence.Initialize(Table, FindFrameCount).bAccepted);
	const auto Initial = Sequence.TakeImmediateCompletions();
	assert(Initial.size() == 1 && Initial[0].Command == Ready && Initial[0].bSucceeded);
	assert(Sequence.Select(Table, Action, 1.0f, FindFrameCount).TransitionCount == 1);
	assert(Sequence.Select(Table, Style, 1.0f, FindFrameCount).bAccepted);
	assert(Sequence.TakeImmediateCompletions().empty());

	const auto First = Sequence.Advance(0.75, FindAnimation);
	assert(First.size() == 1 && Sequence.GetCursor()->Frame == 1.5);
	const FAnimationHookEvent& Sound = std::get<FAnimationHookEvent>(First[0]);
	assert(Sound.Hook.Type == EAnimationHookType::Sound && Sound.AnimationId == ActionAnimation && Sound.Frame == 0);
	assert(Sound.PlaybackDirection == 1 && !Sound.bSynthetic);

	const auto End = Sequence.Advance(1.5, FindAnimation);
	assert(End.size() == 4);
	assert(std::get<FAnimationHookEvent>(End[0]).Frame == 1);
	assert(std::get<FAnimationHookEvent>(End[1]).bSynthetic);
	assert(std::get<FMotionDone>(End[2]).Command == Action && std::get<FMotionDone>(End[2]).bSucceeded);
	assert(std::get<FMotionDone>(End[3]).Command == Style);
	assert(Sequence.GetPendingActionCount() == 0 && Sequence.GetClipCount() == 1);
	assert(Sequence.GetCursor()->Clip.AnimationId == LoopAnimation && Sequence.GetCursor()->Frame == 0.25);
}

static void TestReverseAndHold()
{
	FDatAnimation Animation;
	Animation.Frames.resize(4);
	Animation.Frames[3].Hooks = {{EAnimationHookType::Sound, -1, 0, {}}, {EAnimationHookType::NoDraw, 1, 0, {}}};
	const FAnimationLookup FindAnimation = [&Animation](uint32_t) { return &Animation; };
	const auto FindFrameCount = [](uint32_t) { return 4u; };
	FMotionSequence Sequence;
	FDatMotionTable Table = MakeTable(-4.0f);
	assert(Sequence.Initialize(Table, FindFrameCount).bAccepted);
	const auto Reverse = Sequence.Advance(0.25, FindAnimation);
	assert(Reverse.size() == 1 && std::get<FAnimationHookEvent>(Reverse[0]).PlaybackDirection == -1);
	assert(std::get<FAnimationHookEvent>(Reverse[0]).Frame == 3);
	assert(std::abs(Sequence.GetCursor()->Frame - 2.9998) < 0.000001);

	Table = MakeTable(0.0f);
	assert(Sequence.Initialize(Table, FindFrameCount).bAccepted);
	assert(Sequence.Advance(2.0, FindAnimation).empty() && Sequence.GetCursor()->Frame == 0.0);
	assert(Sequence.Select(Table, Action, 1.0f, FindFrameCount).bAccepted);
	const auto Cancelled = Sequence.CancelLinks();
	assert(Cancelled.size() == 2 && !Cancelled[0].bSucceeded && !Cancelled[1].bSucceeded);
	assert(Cancelled[1].Command == Action && Sequence.GetPendingActionCount() == 0);
	assert(Sequence.GetCursor()->Clip.AnimationId == LoopAnimation && Sequence.GetCursor()->Frame == 0.0);
}

int main()
{
	TestAnimationRecord();
	TestAdvanceAndComplete();
	TestReverseAndHold();
}
