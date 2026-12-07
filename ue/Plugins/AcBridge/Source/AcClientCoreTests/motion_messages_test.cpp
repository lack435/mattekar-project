// Motion fixtures built from re/wire/motion-messages.md.
#include "AcCore/AcMotionMessages.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <vector>

using AcCore::DecodeAutonomousPosition;
using AcCore::DecodeJump;
using AcCore::DecodeMoveToState;
using AcCore::DecodeNonAutonomousJump;
using AcCore::DecodeUpdateMotion;
using AcCore::DecodeUpdatePositionAndMovement;
using AcCore::EncodeAutonomousPosition;
using AcCore::EncodeJump;
using AcCore::EncodeMoveToState;
using AcCore::EncodeNonAutonomousJump;
using AcCore::FAutonomousPosition;
using AcCore::FInterpretedMotionState;
using AcCore::FJump;
using AcCore::FMotionAction;
using AcCore::FMotionTimestamps;
using AcCore::FMoveToMotion;
using AcCore::FMoveToState;
using AcCore::FMovementUpdate;
using AcCore::FNonAutonomousJump;
using AcCore::FObjectPosition;
using AcCore::FRawMotionState;
using AcCore::FTurnToMotion;
using AcCore::FUpdateMotion;
using AcCore::FUpdatePositionAndMovement;

static void PutU16(std::vector<uint8_t>& Bytes, uint16_t Value)
{
	Bytes.push_back(static_cast<uint8_t>(Value));
	Bytes.push_back(static_cast<uint8_t>(Value >> 8));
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

static void PutMotionPrefix(std::vector<uint8_t>& Bytes, uint16_t TypeAndFlags)
{
	PutU16(Bytes, 0x8901);
	PutU16(Bytes, 0x4567);
	Bytes.push_back(0x82);
	while (Bytes.size() % 4 != 0)
	{
		Bytes.push_back(0xA5);
	}
	PutU16(Bytes, TypeAndFlags);
	PutU16(Bytes, 0x003D);
}

static std::vector<uint8_t> MakeUpdateMotion(uint16_t TypeAndFlags)
{
	std::vector<uint8_t> Bytes;
	PutU32(Bytes, 0xF74C);
	PutU32(Bytes, 0x81234567u);
	PutU16(Bytes, 0x1234);
	PutMotionPrefix(Bytes, TypeAndFlags);
	return Bytes;
}

static void PutAction(std::vector<uint8_t>& Bytes, uint16_t Command, uint16_t StampAndFlags, float Speed)
{
	PutU16(Bytes, Command);
	PutU16(Bytes, StampAndFlags);
	PutFloat(Bytes, Speed);
}

static void AssertAction(const FMotionAction& Action, uint16_t Command, uint16_t Stamp, bool bAutonomous, float Speed)
{
	assert(Action.CommandIndex == Command && Action.Stamp == Stamp &&
		Action.bAutonomous == bAutonomous && Action.Speed == Speed);
}

static void AssertReset(const FUpdateMotion& Message)
{
	assert(Message.ObjectId == 0 && Message.InstanceTimestamp == 0);
	assert(Message.Update.MovementTimestamp == 0 && Message.Update.ServerControlTimestamp == 0 &&
		Message.Update.AutonomousMovement == 0 && Message.Update.Movement.WireTypeAndFlags == 0);
	assert(std::get<FInterpretedMotionState>(Message.Update.Movement.Motion).Actions.empty());
}

static void AssertReset(const FUpdatePositionAndMovement& Message)
{
	assert(Message.ObjectId == 0 && Message.Position.CellId == 0 && Message.Update.MovementTimestamp == 0);
	assert(Message.Update.Movement.StyleIndex == 0);
}

static void AssertReset(const FMoveToState& Message)
{
	assert(Message.Sequence == 0 && Message.State.WireFlags == 0 && Message.State.Actions.empty() &&
		Message.State.ForwardSpeed == 1.0f && Message.Position.CellId == 0 &&
		Message.Timestamps.ForcePosition == 0 && Message.WireFlags == 0 &&
		!Message.bHasContact && !Message.bLongJumpMode);
}

static void AssertReset(const FAutonomousPosition& Message)
{
	assert(Message.Sequence == 0 && Message.Position.CellId == 0 && Message.Timestamps.ForcePosition == 0 &&
		Message.WireContact == 0 && !Message.bHasContact);
}

static void AssertReset(const FJump& Message)
{
	assert(Message.Sequence == 0 && Message.Extent == 0.0f && Message.Velocity.Z == 0.0f &&
		Message.Position.CellId == 0 && Message.Timestamps.ForcePosition == 0);
}

static void AssertReset(const FNonAutonomousJump& Message)
{
	assert(Message.Sequence == 0 && Message.Extent == 0.0f);
}

template <typename MessageType>
static MessageType CheckMessage(const std::vector<uint8_t>& Bytes,
	bool (*Decode)(const uint8_t*, size_t, MessageType&), size_t TypeOffset = 0)
{
	MessageType Message{};
	for (size_t Length = 0; Length < Bytes.size(); ++Length)
	{
		assert(Decode(Bytes.data(), Bytes.size(), Message));
		assert(!Decode(Bytes.data(), Length, Message));
		AssertReset(Message);
	}

	std::vector<uint8_t> WithTrailing{0xD7}; // Start the decoder at an unaligned address.
	WithTrailing.insert(WithTrailing.end(), Bytes.begin(), Bytes.end());
	WithTrailing.insert(WithTrailing.end(), {0xB2, 0xC3, 0xD4});
	assert(Decode(WithTrailing.data() + 1, WithTrailing.size() - 1, Message));
	WithTrailing[1 + TypeOffset] ^= 0x80u;
	assert(!Decode(WithTrailing.data() + 1, WithTrailing.size() - 1, Message));
	AssertReset(Message);
	assert(!Decode(nullptr, Bytes.size(), Message));
	AssertReset(Message);

	assert(Decode(Bytes.data(), Bytes.size(), Message));
	return Message;
}

static void AssertUpdate(const FMovementUpdate& Update, uint16_t ExpectedTypeAndFlags)
{
	assert(Update.MovementTimestamp == 0x8901 && Update.ServerControlTimestamp == 0x4567 &&
		Update.AutonomousMovement == 0x82);
	assert(Update.Movement.WireTypeAndFlags == ExpectedTypeAndFlags && Update.Movement.StyleIndex == 0x003D);
}

static void TestInterpretedMotion()
{
	std::vector<uint8_t> Bytes = MakeUpdateMotion(0x8300);
	PutU32(Bytes, 0x8F00017Fu); // All optional fields and two actions.
	for (const uint16_t Command : std::initializer_list<uint16_t>{0x003E, 0x0005, 0x000F, 0x0007})
	{
		PutU16(Bytes, Command);
	}
	PutFloat(Bytes, 1.25f);
	PutFloat(Bytes, -2.5f);
	PutFloat(Bytes, 3.75f);
	PutAction(Bytes, 0x1234, 0xFFFF, 0.5f); // Keep the whole u16 index and a 15-bit stamp.
	PutAction(Bytes, 0x0015, 0x7654, 2.5f);
	PutU32(Bytes, 0x80001023u);

	FUpdateMotion Message = CheckMessage(Bytes, DecodeUpdateMotion);
	assert(Message.ObjectId == 0x81234567u && Message.InstanceTimestamp == 0x1234);
	AssertUpdate(Message.Update, 0x8300);
	const FInterpretedMotionState& FullState = std::get<FInterpretedMotionState>(Message.Update.Movement.Motion);
	assert(FullState.WireFlags == 0x8F00017Fu && FullState.StyleIndex == 0x003E &&
		FullState.ForwardCommandIndex == 5 && FullState.SidestepCommandIndex == 0xF &&
		FullState.TurnCommandIndex == 7);
	assert(FullState.ForwardSpeed == 1.25f && FullState.SidestepSpeed == -2.5f && FullState.TurnSpeed == 3.75f);
	assert(FullState.bStandingLongJump && FullState.StickyTargetId == 0x80001023u && FullState.Actions.size() == 2);
	AssertAction(FullState.Actions[0], 0x1234, 0x7FFF, true, 0.5f);
	AssertAction(FullState.Actions[1], 0x0015, 0x7654, false, 2.5f);

	Bytes = MakeUpdateMotion(0x0100);
	PutU32(Bytes, 0x20); // Turn index alone forces the alignment gap before the sticky id.
	PutU16(Bytes, 0x0008);
	PutU16(Bytes, 0xDADA);
	PutU32(Bytes, 0);
	Message = CheckMessage(Bytes, DecodeUpdateMotion);
	const FInterpretedMotionState& SparseState = std::get<FInterpretedMotionState>(Message.Update.Movement.Motion);
	assert(!SparseState.bStandingLongJump && SparseState.StickyTargetId == 0u && SparseState.Actions.empty());
	assert(SparseState.StyleIndex == 0x003D && SparseState.ForwardCommandIndex == 3 &&
		SparseState.SidestepCommandIndex == 0 && SparseState.TurnCommandIndex == 8);
	assert(SparseState.ForwardSpeed == 1.0f && SparseState.SidestepSpeed == 1.0f && SparseState.TurnSpeed == 1.0f);

	Bytes = MakeUpdateMotion(0x0200);
	PutU32(Bytes, 0);
	Message = CheckMessage(Bytes, DecodeUpdateMotion);
	const FInterpretedMotionState& StandingState = std::get<FInterpretedMotionState>(Message.Update.Movement.Motion);
	assert(StandingState.bStandingLongJump && !StandingState.StickyTargetId);

	for (const uint16_t InvalidType : std::initializer_list<uint16_t>{1, 2, 3, 4, 5, 10, 255})
	{
		Bytes = MakeUpdateMotion(InvalidType);
		PutU32(Bytes, 0);
		assert(!DecodeUpdateMotion(Bytes.data(), Bytes.size(), Message));
		AssertReset(Message);
	}
}

static void TestMoveToMotion()
{
	for (const uint16_t Type : std::initializer_list<uint16_t>{6, 7})
	{
		const uint16_t TypeAndFlags = Type | 0x0300u; // These flags are specific to type zero.
		std::vector<uint8_t> Bytes = MakeUpdateMotion(TypeAndFlags);
		if (Type == 6)
		{
			PutU32(Bytes, 0x80000234u);
		}
		PutU32(Bytes, 0xA9B40021u);
		for (const float Value : {1.25f, 2.5f, 3.75f})
		{
			PutFloat(Bytes, Value);
		}
		PutU32(Bytes, 0x12345678u);
		for (const float Value : {4.125f, 5.25f, 6.5f, 7.75f, 15.5f, 8.875f, 9.5f})
		{
			PutFloat(Bytes, Value);
		}

		const FUpdateMotion Message = CheckMessage(Bytes, DecodeUpdateMotion);
		AssertUpdate(Message.Update, TypeAndFlags);
		const FMoveToMotion& Motion = std::get<FMoveToMotion>(Message.Update.Movement.Motion);
		assert(Motion.TargetObjectId.has_value() == (Type == 6));
		assert(Type != 6 || Motion.TargetObjectId == 0x80000234u);
		assert(Motion.CellId == 0xA9B40021u && Motion.Origin.X == 1.25f && Motion.Origin.Y == 2.5f &&
			Motion.Origin.Z == 3.75f);
		assert(Motion.Flags == 0x12345678u && Motion.DistanceToObject == 4.125f &&
			Motion.MinimumDistance == 5.25f && Motion.FailDistance == 6.5f && Motion.Speed == 7.75f &&
			Motion.WalkRunThreshold == 15.5f && Motion.DesiredHeading == 8.875f && Motion.RunRate == 9.5f);
	}
}

static void TestTurnToMotion()
{
	for (const uint16_t Type : std::initializer_list<uint16_t>{8, 9})
	{
		std::vector<uint8_t> Bytes = MakeUpdateMotion(Type);
		if (Type == 8)
		{
			PutU32(Bytes, 0x80000345u);
			PutFloat(Bytes, 15.25f);
		}
		PutU32(Bytes, 0x87654321u);
		PutFloat(Bytes, 2.25f);
		PutFloat(Bytes, 225.5f);

		const FUpdateMotion Message = CheckMessage(Bytes, DecodeUpdateMotion);
		AssertUpdate(Message.Update, Type);
		const FTurnToMotion& Motion = std::get<FTurnToMotion>(Message.Update.Movement.Motion);
		assert(Motion.Target.has_value() == (Type == 8));
		assert(!Motion.Target || (Motion.Target->ObjectId == 0x80000345u && Motion.Target->FallbackHeading == 15.25f));
		assert(Motion.Flags == 0x87654321u && Motion.Speed == 2.25f && Motion.DesiredHeading == 225.5f);
	}
}

static void TestPositionAndMovement()
{
	std::vector<uint8_t> Bytes;
	PutU32(Bytes, 0xF619);
	PutU32(Bytes, 0x80001234u);
	PutU32(Bytes, 0x77); // Velocity, placement, contact and omit quaternion xyz.
	PutU32(Bytes, 0xA9B40021u);
	for (const float Value : {12.25f, 13.5f, -14.75f, 1.0f, 2.25f, 3.5f, -4.75f})
	{
		PutFloat(Bytes, Value);
	}
	PutU32(Bytes, 0x80005678u);
	PutU16(Bytes, 0x1234);
	PutU16(Bytes, 0x2345);
	PutU16(Bytes, 0x3456);
	PutU16(Bytes, 0x4567);
	PutMotionPrefix(Bytes, 9);
	PutU32(Bytes, 0x1357);
	PutFloat(Bytes, 2.5f);
	PutFloat(Bytes, 123.75f);

	const FUpdatePositionAndMovement Message = CheckMessage(Bytes, DecodeUpdatePositionAndMovement);
	assert(Message.ObjectId == 0x80001234u && Message.Position.CellId == 0xA9B40021u);
	assert(Message.Position.bHasContact && Message.Position.bHasWireVelocity &&
		Message.Position.WireVelocity.X == 2.25f && Message.Position.WireVelocity.Y == 3.5f &&
		Message.Position.WireVelocity.Z == -4.75f);
	assert(Message.Position.Origin.Z == -14.75f && Message.Position.Rotation.W == 1.0f &&
		Message.Position.Rotation.X == 0.0f && Message.Position.PlacementId == 0x80005678u);
	assert(Message.Position.InstanceTimestamp == 0x1234 && Message.Position.PositionTimestamp == 0x2345 &&
		Message.Position.TeleportTimestamp == 0x3456 && Message.Position.ForcePositionTimestamp == 0x4567);
	AssertUpdate(Message.Update, 9);
	const FTurnToMotion& Motion = std::get<FTurnToMotion>(Message.Update.Movement.Motion);
	assert(!Motion.Target && Motion.Flags == 0x1357 && Motion.Speed == 2.5f && Motion.DesiredHeading == 123.75f);
}

static std::vector<uint8_t> MakeGameAction(uint32_t ActionType)
{
	std::vector<uint8_t> Bytes;
	PutU32(Bytes, 0xF7B1);
	PutU32(Bytes, 0x89ABCDEFu);
	PutU32(Bytes, ActionType);
	return Bytes;
}

static void PutPositionAndTimestamps(std::vector<uint8_t>& Bytes)
{
	PutU32(Bytes, 0xA9B40021u);
	for (const float Value : {-16.25f, 17.5f, 18.75f, -0.5f, 0.5f, -0.5f, 0.5f})
	{
		PutFloat(Bytes, Value);
	}
	for (const uint16_t Timestamp : std::initializer_list<uint16_t>{0x3210, 0x4321, 0x5432, 0x6543})
	{
		PutU16(Bytes, Timestamp);
	}
}

static void AssertPositionAndTimestamps(const FObjectPosition& Position, const FMotionTimestamps& Timestamps)
{
	assert(Position.CellId == 0xA9B40021u && Position.Origin.X == -16.25f && Position.Origin.Y == 17.5f &&
		Position.Origin.Z == 18.75f);
	assert(Position.Rotation.W == -0.5f && Position.Rotation.X == 0.5f &&
		Position.Rotation.Y == -0.5f && Position.Rotation.Z == 0.5f);
	assert(Timestamps.Instance == 0x3210 && Timestamps.ServerControl == 0x4321 &&
		Timestamps.Teleport == 0x5432 && Timestamps.ForcePosition == 0x6543);
}

static void TestMoveToState()
{
	std::vector<uint8_t> Bytes = MakeGameAction(0xF61C);
	PutU32(Bytes, 0xABCD17FFu); // Two actions, all presence bits and a nonzero upper half.
	PutU32(Bytes, 2);
	PutU32(Bytes, 0x8000003Eu);
	PutU32(Bytes, 0x45000005u);
	PutU32(Bytes, 1);
	PutFloat(Bytes, 3.25f);
	PutU32(Bytes, 0x6500000Fu);
	PutU32(Bytes, 2);
	PutFloat(Bytes, 4.5f);
	PutU32(Bytes, 0x44000007u);
	PutU32(Bytes, 1);
	PutFloat(Bytes, -5.75f);
	PutAction(Bytes, 0x0004, 0x8ABC, 7.25f);
	PutAction(Bytes, 0x0015, 0x7FFF, 8.5f);
	PutPositionAndTimestamps(Bytes);
	Bytes.insert(Bytes.end(), {0xA3, 0xA5, 0xA6, 0xA7});

	FMoveToState Message = CheckMessage(Bytes, DecodeMoveToState, 8);
	assert(Message.Sequence == 0x89ABCDEFu && Message.WireFlags == 0xA3 && Message.bHasContact &&
		Message.bLongJumpMode);
	AssertPositionAndTimestamps(Message.Position, Message.Timestamps);
	const FRawMotionState& State = Message.State;
	assert(State.WireFlags == 0xABCD17FFu && State.CurrentHoldKey == 2 && State.Style == 0x8000003Eu &&
		State.ForwardCommand == 0x45000005u && State.ForwardHoldKey == 1 && State.ForwardSpeed == 3.25f);
	assert(State.SidestepCommand == 0x6500000Fu && State.SidestepHoldKey == 2 && State.SidestepSpeed == 4.5f &&
		State.TurnCommand == 0x44000007u && State.TurnHoldKey == 1 && State.TurnSpeed == -5.75f);
	assert(State.Actions.size() == 2);
	AssertAction(State.Actions[0], 0x0004, 0x0ABC, true, 7.25f);
	AssertAction(State.Actions[1], 0x0015, 0x7FFF, false, 8.5f);

	// The writer uses the defined bits, zero padding, and the low 15 stamp bits.
	Bytes[14] = 0;
	Bytes[15] = 0;
	Bytes[Bytes.size() - 4] = 3;
	Bytes[Bytes.size() - 3] = 0;
	Bytes[Bytes.size() - 2] = 0;
	Bytes[Bytes.size() - 1] = 0;
	Message.State.Actions[1].Stamp = 0xFFFF;
	assert(EncodeMoveToState(Message) == Bytes);
	assert(DecodeMoveToState(Bytes.data(), Bytes.size(), Message));
	assert(Message.State.WireFlags == 0x17FF && Message.State.Actions[1].Stamp == 0x7FFF);

	Message.State.Actions.resize(31);
	Bytes = EncodeMoveToState(Message);
	assert(DecodeMoveToState(Bytes.data(), Bytes.size(), Message) && Message.State.Actions.size() == 31);
	Message.State.Actions.resize(32);
	assert(EncodeMoveToState(Message).empty());

	Bytes = MakeGameAction(0xF61C);
	PutU32(Bytes, 0);
	PutPositionAndTimestamps(Bytes);
	Bytes.insert(Bytes.end(), {2, 0, 0, 0}); // Long jump with no contact.
	Message = CheckMessage(Bytes, DecodeMoveToState, 8);
	assert(Message.State.WireFlags == 0 && Message.State.CurrentHoldKey == 1 && Message.State.Style == 0x8000003Du &&
		Message.State.ForwardCommand == 0x41000003u && Message.State.ForwardHoldKey == 0 &&
		Message.State.ForwardSpeed == 1.0f && Message.State.SidestepSpeed == 1.0f &&
		Message.State.TurnSpeed == 1.0f && Message.State.Actions.empty());
	assert(!Message.bHasContact && Message.bLongJumpMode && EncodeMoveToState(Message) == Bytes);
}

static void TestAutonomousPosition()
{
	std::vector<uint8_t> Bytes = MakeGameAction(0xF753);
	PutPositionAndTimestamps(Bytes);
	Bytes.insert(Bytes.end(), {0x80, 0xA1, 0xA2, 0xA3});
	const FAutonomousPosition Message = CheckMessage(Bytes, DecodeAutonomousPosition, 8);
	assert(Message.Sequence == 0x89ABCDEFu && Message.WireContact == 0x80 && Message.bHasContact);
	AssertPositionAndTimestamps(Message.Position, Message.Timestamps);

	Bytes.resize(Bytes.size() - 4);
	Bytes.insert(Bytes.end(), {1, 0, 0, 0});
	assert(EncodeAutonomousPosition(Message) == Bytes);
	assert(CheckMessage(Bytes, DecodeAutonomousPosition).bHasContact);
	Bytes[Bytes.size() - 4] = 0;
	const FAutonomousPosition WithoutContact = CheckMessage(Bytes, DecodeAutonomousPosition, 8);
	assert(!WithoutContact.bHasContact && EncodeAutonomousPosition(WithoutContact) == Bytes);
}

static void TestJump()
{
	std::vector<uint8_t> Bytes = MakeGameAction(0xF61B);
	PutFloat(Bytes, 0.375f);
	PutFloat(Bytes, 9.25f);
	PutFloat(Bytes, -10.5f);
	PutFloat(Bytes, 11.75f);
	PutPositionAndTimestamps(Bytes);
	const FJump Message = CheckMessage(Bytes, DecodeJump, 8);
	assert(Message.Sequence == 0x89ABCDEFu && Message.Extent == 0.375f);
	assert(Message.Velocity.X == 9.25f && Message.Velocity.Y == -10.5f && Message.Velocity.Z == 11.75f);
	AssertPositionAndTimestamps(Message.Position, Message.Timestamps);
	assert(EncodeJump(Message) == Bytes);

	Bytes = MakeGameAction(0xF7C9);
	PutFloat(Bytes, 2.5f);
	const FNonAutonomousJump NonAutonomous = CheckMessage(Bytes, DecodeNonAutonomousJump, 8);
	assert(NonAutonomous.Sequence == 0x89ABCDEFu && NonAutonomous.Extent == 2.5f);
	assert(EncodeNonAutonomousJump(NonAutonomous) == Bytes);
}

int main()
{
	TestInterpretedMotion();
	TestMoveToMotion();
	TestTurnToMotion();
	TestPositionAndMovement();
	TestMoveToState();
	TestAutonomousPosition();
	TestJump();
	std::puts("motion messages: PASS");
}
