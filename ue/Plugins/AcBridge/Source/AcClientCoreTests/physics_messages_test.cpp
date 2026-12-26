// SmartBox messages and game envelopes against byte fixtures from re/wire/physics-messages.md.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <limits>
#include <vector>

#include "AcCore/AcByteReader.h"
#include "AcCore/AcGameEnvelopes.h"
#include "AcCore/AcPhysicsMessages.h"

using AcCore::DeleteObjectMessageType;
using AcCore::FDeleteObject;
using AcCore::FPositionPack;
using AcCore::FUpdatePosition;
using AcCore::UpdatePositionMessageType;
namespace PositionPackFlags = AcCore::PositionPackFlags;

static void PutU16(std::vector<uint8_t>& Bytes, uint16_t Value)
{
	Bytes.push_back(static_cast<uint8_t>(Value & 0xFFu));
	Bytes.push_back(static_cast<uint8_t>(Value >> 8));
}

static void PutU32(std::vector<uint8_t>& Bytes, uint32_t Value)
{
	for (int Shift = 0; Shift < 32; Shift += 8)
	{
		Bytes.push_back(static_cast<uint8_t>((Value >> Shift) & 0xFFu));
	}
}

static void PutF32(std::vector<uint8_t>& Bytes, float Value)
{
	uint32_t Raw = 0;
	memcpy(&Raw, &Value, sizeof(Raw));
	PutU32(Bytes, Raw);
}

static void SetF32(std::vector<uint8_t>& Bytes, size_t Offset, float Value)
{
	memcpy(Bytes.data() + Offset, &Value, sizeof(Value));
}

static void PutOptionalF32(std::vector<uint8_t>& Bytes, uint32_t Flags, uint32_t OmittedBit, float Value)
{
	if ((Flags & OmittedBit) == 0u)
	{
		PutF32(Bytes, Value);
	}
}

// An UpdatePosition as the spec lays it out, with every optional part that Flags asks for.
static std::vector<uint8_t> MakeUpdatePosition(uint32_t Flags)
{
	std::vector<uint8_t> Bytes;
	PutU32(Bytes, UpdatePositionMessageType);
	PutU32(Bytes, 0x80001234u); // object id
	PutU32(Bytes, Flags);
	PutU32(Bytes, 0xA9B40021u); // cell id
	PutF32(Bytes, 84.5f);
	PutF32(Bytes, 12.25f);
	PutF32(Bytes, 42.0f);
	PutOptionalF32(Bytes, Flags, PositionPackFlags::NoRotationW, 0.5f);
	PutOptionalF32(Bytes, Flags, PositionPackFlags::NoRotationX, -0.5f);
	PutOptionalF32(Bytes, Flags, PositionPackFlags::NoRotationY, 0.25f);
	PutOptionalF32(Bytes, Flags, PositionPackFlags::NoRotationZ, -0.75f);
	if ((Flags & PositionPackFlags::HasVelocity) != 0u)
	{
		PutF32(Bytes, 1.0f);
		PutF32(Bytes, 2.0f);
		PutF32(Bytes, 3.0f);
	}
	if ((Flags & PositionPackFlags::HasPlacement) != 0u)
	{
		PutU32(Bytes, 0x65u);
	}
	PutU16(Bytes, 7);   // instance
	PutU16(Bytes, 300); // position
	PutU16(Bytes, 2);   // teleport
	PutU16(Bytes, 9);   // force position
	return Bytes;
}

static void TestDeleteObject()
{
	std::vector<uint8_t> Bytes;
	PutU32(Bytes, DeleteObjectMessageType);
	PutU32(Bytes, 0x80000042u);
	PutU16(Bytes, 5);
	FDeleteObject Message;
	assert(AcCore::DecodeDeleteObject(Bytes.data(), Bytes.size(), Message));
	assert(Message.ObjectId == 0x80000042u && Message.InstanceSequence == 5);
	// Truncated by one byte, and the wrong type, are refused (retail reads without a size check).
	assert(!AcCore::DecodeDeleteObject(Bytes.data(), Bytes.size() - 1, Message));
	assert(Message.ObjectId == 0u);
	Bytes[0] = 0x48;
	assert(!AcCore::DecodeDeleteObject(Bytes.data(), Bytes.size(), Message));
	assert(!AcCore::DecodeDeleteObject(nullptr, 0, Message));
}

static void TestPositionWithEveryRotationComponent()
{
	const std::vector<uint8_t> Bytes = MakeUpdatePosition(0u);
	assert(Bytes.size() == 8u + 4u + 16u + 16u + 8u);
	FUpdatePosition Message;
	assert(AcCore::DecodeUpdatePosition(Bytes.data(), Bytes.size(), Message));
	const FPositionPack& Pack = Message.Position;
	assert(Message.ObjectId == 0x80001234u && Pack.CellId == 0xA9B40021u);
	assert(Pack.Origin.X == 84.5f && Pack.Origin.Y == 12.25f && Pack.Origin.Z == 42.0f);
	assert(Pack.Rotation.W == 0.5f && Pack.Rotation.X == -0.5f && Pack.Rotation.Y == 0.25f &&
		Pack.Rotation.Z == -0.75f);
	assert(!Pack.bHasWireVelocity && Pack.PlacementId == 0u && !Pack.bHasContact);
	assert(Pack.InstanceTimestamp == 7 && Pack.PositionTimestamp == 300 && Pack.TeleportTimestamp == 2 &&
		Pack.ForcePositionTimestamp == 9);
}

static void TestOmittedComponentsAndOptionalParts()
{
	const uint32_t Flags = PositionPackFlags::NoRotationX | PositionPackFlags::NoRotationY |
		PositionPackFlags::HasVelocity | PositionPackFlags::HasPlacement | PositionPackFlags::HasContact;
	const std::vector<uint8_t> Bytes = MakeUpdatePosition(Flags);
	FUpdatePosition Message;
	assert(AcCore::DecodeUpdatePosition(Bytes.data(), Bytes.size(), Message));
	const FPositionPack& Pack = Message.Position;
	assert(Pack.Rotation.W == 0.5f && Pack.Rotation.X == 0.0f && Pack.Rotation.Y == 0.0f &&
		Pack.Rotation.Z == -0.75f);
	assert(Pack.bHasWireVelocity && Pack.WireVelocity.X == 1.0f && Pack.WireVelocity.Z == 3.0f);
	assert(Pack.PlacementId == 0x65u && Pack.bHasContact);
	assert(Pack.ForcePositionTimestamp == 9);
}

// Every prefix shorter than the layout is refused, whatever optional parts it carries; bytes after
// the layout are ignored, as retail ignores them.
static void TestTruncationAndTrailingBytes()
{
	const uint32_t Variants[] = {0u, 0x7Fu, PositionPackFlags::HasVelocity, PositionPackFlags::NoRotationW};
	for (const uint32_t Flags : Variants)
	{
		std::vector<uint8_t> Bytes = MakeUpdatePosition(Flags);
		FUpdatePosition Message;
		for (size_t Length = 0; Length < Bytes.size(); ++Length)
		{
			assert(!AcCore::DecodeUpdatePosition(Bytes.data(), Length, Message));
		}
		Bytes.push_back(0xEE);
		assert(AcCore::DecodeUpdatePosition(Bytes.data(), Bytes.size(), Message));
		assert(Message.Position.ForcePositionTimestamp == 9);
	}
}

// ACE sends a rotation that is not a number for a player it turned toward a target on the player's own spot. Retail
// places the object with its heading cleared (CPhysicsObj::set_frame 0x514B90).
static void TestPoseThatIsNotFinite()
{
	constexpr size_t OriginX = 16;
	constexpr size_t RotationW = OriginX + 3 * sizeof(float);
	const float Bad[] = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity()};
	for (const float Value : Bad)
	{
		for (size_t Component = 0; Component < 4; ++Component)
		{
			std::vector<uint8_t> Bytes = MakeUpdatePosition(0u);
			SetF32(Bytes, RotationW + Component * sizeof(float), Value);
			FUpdatePosition Message;
			assert(AcCore::DecodeUpdatePosition(Bytes.data(), Bytes.size(), Message));
			const FPositionPack& Pack = Message.Position;
			assert(Pack.Origin.X == 84.5f && Pack.PositionTimestamp == 300);
			assert(Pack.Rotation.W == 1.0f && Pack.Rotation.X == 0.0f && Pack.Rotation.Y == 0.0f &&
				Pack.Rotation.Z == 0.0f);
			assert(Pack.BadRotation && (Component == 0 || Pack.BadRotation->W == 0.5f));
		}
		// There is nowhere to put an object without a place, so the last good position stands.
		std::vector<uint8_t> Bytes = MakeUpdatePosition(0u);
		SetF32(Bytes, OriginX, Value);
		FUpdatePosition Message;
		assert(!AcCore::DecodeUpdatePosition(Bytes.data(), Bytes.size(), Message));
	}
	const std::vector<uint8_t> Good = MakeUpdatePosition(0u);
	FUpdatePosition Message;
	assert(AcCore::DecodeUpdatePosition(Good.data(), Good.size(), Message) && !Message.Position.BadRotation);
}

static void TestMessageType()
{
	const std::vector<uint8_t> Bytes = MakeUpdatePosition(0u);
	uint32_t Type = 0;
	assert(AcCore::ReadMessageType(Bytes.data(), Bytes.size(), Type) && Type == UpdatePositionMessageType);
	assert(!AcCore::ReadMessageType(Bytes.data(), 3, Type) && Type == 0u);
}

template <typename MessageType, typename CompareType>
static void CheckDecoder(const std::vector<uint8_t>& Bytes,
	bool (*Decode)(const uint8_t*, size_t, MessageType&), const MessageType& Expected, CompareType AreEqual)
{
	MessageType Message{};
	assert(Decode(Bytes.data(), Bytes.size(), Message));
	assert(AreEqual(Message, Expected));

	// Retail dispatches some short messages. The core refuses every incomplete prefix and clears
	// all output fields, including any it read successfully before running out of bytes.
	const MessageType Empty{};
	for (size_t Length = 0; Length < Bytes.size(); ++Length)
	{
		Message = Expected;
		assert(!Decode(Bytes.data(), Length, Message));
		assert(AreEqual(Message, Empty));
	}

	std::vector<uint8_t> Extended = Bytes;
	PutU32(Extended, 0xA5B6C7D8u);
	assert(Decode(Extended.data(), Extended.size(), Message));
	assert(AreEqual(Message, Expected));

	Extended[0] ^= 1u;
	assert(!Decode(Extended.data(), Extended.size(), Message));
	assert(AreEqual(Message, Empty));

	Message = Expected;
	assert(!Decode(nullptr, Bytes.size(), Message));
	assert(AreEqual(Message, Empty));
}

static void TestParentEvent()
{
	using AcCore::FParentEvent;
	std::vector<uint8_t> Bytes;
	PutU32(Bytes, 0xF749u);
	PutU32(Bytes, 0x80001234u); // Parent, whose instance timestamp is checked.
	PutU32(Bytes, 0x80005678u); // Child, whose parent-event timestamp and placement are set.
	PutU32(Bytes, 0x00010002u); // Location on the parent.
	PutU32(Bytes, 0x00030004u); // Placement on the child.
	PutU16(Bytes, 0x8123u);
	PutU16(Bytes, 0x4567u);
	CheckDecoder(Bytes, AcCore::DecodeParentEvent,
		FParentEvent{0x80001234u, 0x80005678u, 0x00010002u, 0x00030004u, 0x8123u, 0x4567u},
		[](const FParentEvent& Actual, const FParentEvent& Expected)
		{
			return Actual.ParentId == Expected.ParentId && Actual.ChildId == Expected.ChildId &&
				Actual.ParentLocationId == Expected.ParentLocationId &&
				Actual.ChildPlacementId == Expected.ChildPlacementId &&
				Actual.ParentInstanceTimestamp == Expected.ParentInstanceTimestamp &&
				Actual.ChildParentEventTimestamp == Expected.ChildParentEventTimestamp;
		});
}

static void TestPickupEvent()
{
	using AcCore::FPickupEvent;
	std::vector<uint8_t> Bytes;
	PutU32(Bytes, 0xF74Au);
	PutU32(Bytes, 0x80001234u);
	PutU16(Bytes, 0x8123u);
	PutU16(Bytes, 0x4567u);
	CheckDecoder(Bytes, AcCore::DecodePickupEvent, FPickupEvent{0x80001234u, 0x8123u, 0x4567u},
		[](const FPickupEvent& Actual, const FPickupEvent& Expected)
		{
			return Actual.ObjectId == Expected.ObjectId && Actual.InstanceTimestamp == Expected.InstanceTimestamp &&
				Actual.PickupTimestamp == Expected.PickupTimestamp;
		});
}

static void TestSetState()
{
	using AcCore::FSetState;
	std::vector<uint8_t> Bytes;
	PutU32(Bytes, 0xF74Bu);
	PutU32(Bytes, 0x80001234u);
	PutU32(Bytes, 0x01004000u);
	PutU16(Bytes, 0x8123u);
	PutU16(Bytes, 0x4567u);
	CheckDecoder(Bytes, AcCore::DecodeSetState, FSetState{0x80001234u, 0x01004000u, 0x8123u, 0x4567u},
		[](const FSetState& Actual, const FSetState& Expected)
		{
			return Actual.ObjectId == Expected.ObjectId && Actual.StateFlags == Expected.StateFlags &&
				Actual.InstanceTimestamp == Expected.InstanceTimestamp && Actual.StateTimestamp == Expected.StateTimestamp;
		});
}

static bool AreVectorsEqual(const AcCore::FVector3& Left, const AcCore::FVector3& Right)
{
	return Left.X == Right.X && Left.Y == Right.Y && Left.Z == Right.Z;
}

static void TestVectorUpdate()
{
	using AcCore::FVectorUpdate;
	std::vector<uint8_t> Bytes;
	PutU32(Bytes, 0xF74Eu);
	PutU32(Bytes, 0x80001234u);
	PutF32(Bytes, 1.25f);
	PutF32(Bytes, -2.5f);
	PutF32(Bytes, 3.75f);
	PutF32(Bytes, -0.125f);
	PutF32(Bytes, 0.25f);
	PutF32(Bytes, -0.5f);
	PutU16(Bytes, 0x8123u);
	PutU16(Bytes, 0x4567u);
	CheckDecoder(Bytes, AcCore::DecodeVectorUpdate,
		FVectorUpdate{0x80001234u, {1.25f, -2.5f, 3.75f}, {-0.125f, 0.25f, -0.5f}, 0x8123u, 0x4567u},
		[](const FVectorUpdate& Actual, const FVectorUpdate& Expected)
		{
			return Actual.ObjectId == Expected.ObjectId && AreVectorsEqual(Actual.Velocity, Expected.Velocity) &&
				AreVectorsEqual(Actual.AngularVelocity, Expected.AngularVelocity) &&
				Actual.InstanceTimestamp == Expected.InstanceTimestamp && Actual.VectorTimestamp == Expected.VectorTimestamp;
		});
}

static void TestSoundEvent()
{
	using AcCore::FSoundEvent;
	std::vector<uint8_t> Bytes;
	PutU32(Bytes, 0xF750u);
	PutU32(Bytes, 0x80001234u);
	PutU32(Bytes, 0x2Au);
	PutU32(Bytes, 0x3F400000u); // Wire bits for 0.75f.
	CheckDecoder(Bytes, AcCore::DecodeSoundEvent, FSoundEvent{0x80001234u, 0x2Au, 0.75f},
		[](const FSoundEvent& Actual, const FSoundEvent& Expected)
		{
			return Actual.ObjectId == Expected.ObjectId && Actual.SoundType == Expected.SoundType &&
				Actual.Volume == Expected.Volume;
		});
}

static void TestPlayerTeleport()
{
	using AcCore::FPlayerTeleport;
	std::vector<uint8_t> Bytes;
	PutU32(Bytes, 0xF751u);
	PutU16(Bytes, 0x8123u); // The player is implicit and the message ends here.
	CheckDecoder(Bytes, AcCore::DecodePlayerTeleport, FPlayerTeleport{0x8123u},
		[](const FPlayerTeleport& Actual, const FPlayerTeleport& Expected)
		{
			return Actual.TeleportTimestamp == Expected.TeleportTimestamp;
		});
}

static void TestPlayScriptId()
{
	using AcCore::FPlayScriptId;
	std::vector<uint8_t> Bytes;
	PutU32(Bytes, 0xF754u);
	PutU32(Bytes, 0x80001234u);
	PutU32(Bytes, 0x33001234u);
	CheckDecoder(Bytes, AcCore::DecodePlayScriptId, FPlayScriptId{0x80001234u, 0x33001234u},
		[](const FPlayScriptId& Actual, const FPlayScriptId& Expected)
		{
			return Actual.ObjectId == Expected.ObjectId && Actual.ScriptDataId == Expected.ScriptDataId;
		});
}

static void TestPlayScriptType()
{
	using AcCore::FPlayScriptType;
	std::vector<uint8_t> Bytes;
	PutU32(Bytes, 0xF755u);
	PutU32(Bytes, 0x80001234u);
	PutU32(Bytes, 0x75u);
	PutU32(Bytes, 0x3EC00000u); // Wire bits for 0.375f.
	CheckDecoder(Bytes, AcCore::DecodePlayScriptType, FPlayScriptType{0x80001234u, 0x75u, 0.375f},
		[](const FPlayScriptType& Actual, const FPlayScriptType& Expected)
		{
			return Actual.ObjectId == Expected.ObjectId && Actual.ScriptType == Expected.ScriptType &&
				Actual.Intensity == Expected.Intensity;
		});
}

static void TestGameEventEnvelope()
{
	using AcCore::FGameEventEnvelope;
	std::vector<uint8_t> Bytes;
	PutU32(Bytes, 0xF7B0u);
	PutU32(Bytes, 0x80001234u);
	PutU32(Bytes, 0x00012345u);
	PutU32(Bytes, 0xF1234567u); // The envelope preserves unfamiliar nested types.
	CheckDecoder(Bytes, AcCore::DecodeGameEventEnvelope, FGameEventEnvelope{0x80001234u, 0x00012345u, 0xF1234567u},
		[](const FGameEventEnvelope& Actual, const FGameEventEnvelope& Expected)
		{
			return Actual.ObjectId == Expected.ObjectId && Actual.Sequence == Expected.Sequence &&
				Actual.EventType == Expected.EventType;
		});
}

static void TestGameActionEnvelope()
{
	using AcCore::FGameActionEnvelope;
	std::vector<uint8_t> Bytes;
	PutU32(Bytes, 0xF7B1u);
	PutU32(Bytes, 0x80001234u);
	PutU32(Bytes, 0x0000026Du); // MovePass.
	CheckDecoder(Bytes, AcCore::DecodeGameActionEnvelope, FGameActionEnvelope{0x80001234u, 0x0000026Du},
		[](const FGameActionEnvelope& Actual, const FGameActionEnvelope& Expected)
		{
			return Actual.Sequence == Expected.Sequence && Actual.ActionType == Expected.ActionType;
		});
}

int main()
{
	TestDeleteObject();
	TestPositionWithEveryRotationComponent();
	TestOmittedComponentsAndOptionalParts();
	TestTruncationAndTrailingBytes();
	TestPoseThatIsNotFinite();
	TestMessageType();
	TestParentEvent();
	TestPickupEvent();
	TestSetState();
	TestVectorUpdate();
	TestSoundEvent();
	TestPlayerTeleport();
	TestPlayScriptId();
	TestPlayScriptType();
	TestGameEventEnvelope();
	TestGameActionEnvelope();
	printf("physics_messages_test: OK\n");
	return 0;
}
