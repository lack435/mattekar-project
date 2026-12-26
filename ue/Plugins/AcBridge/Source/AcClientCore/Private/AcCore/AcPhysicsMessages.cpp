// Engine-free (ADR 0059 section 2). Implements re/wire/physics-messages.md.
#include "AcCore/AcPhysicsMessages.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcGameEnvelopes.h"

#include <cmath>
#include <cstring>
#include <utility>

namespace AcCore
{
	static void ReadOptionalComponent(FByteReader& Reader, uint32_t Flags, uint32_t OmittedBit, float& OutValue)
	{
		if ((Flags & OmittedBit) != 0u)
		{
			OutValue = 0.0f;
			return;
		}
		Reader.ReadF32(OutValue);
	}

	std::optional<FQuaternion> TakeBadRotation(FQuaternion& Rotation)
	{
		if (std::isfinite(Rotation.W) && std::isfinite(Rotation.X) && std::isfinite(Rotation.Y) &&
			std::isfinite(Rotation.Z))
		{
			return std::nullopt;
		}
		return std::exchange(Rotation, FQuaternion{1.0f});
	}

	bool IsFinitePlace(const FVector3& Origin)
	{
		return std::isfinite(Origin.X) && std::isfinite(Origin.Y) && std::isfinite(Origin.Z);
	}

	bool ReadMessageType(const uint8_t* Message, size_t Size, uint32_t& OutType)
	{
		FByteReader Reader(Message, Size);
		return Reader.ReadU32(OutType);
	}

	bool ReadPositionPack(FByteReader& Reader, FPositionPack& OutPack)
	{
		OutPack = FPositionPack{};
		Reader.ReadU32(OutPack.Flags);
		Reader.ReadU32(OutPack.CellId);
		Reader.ReadF32(OutPack.Origin.X);
		Reader.ReadF32(OutPack.Origin.Y);
		Reader.ReadF32(OutPack.Origin.Z);
		const uint32_t Flags = OutPack.Flags;
		ReadOptionalComponent(Reader, Flags, PositionPackFlags::NoRotationW, OutPack.Rotation.W);
		ReadOptionalComponent(Reader, Flags, PositionPackFlags::NoRotationX, OutPack.Rotation.X);
		ReadOptionalComponent(Reader, Flags, PositionPackFlags::NoRotationY, OutPack.Rotation.Y);
		ReadOptionalComponent(Reader, Flags, PositionPackFlags::NoRotationZ, OutPack.Rotation.Z);
		if ((Flags & PositionPackFlags::HasVelocity) != 0u)
		{
			OutPack.bHasWireVelocity = true;
			Reader.ReadF32(OutPack.WireVelocity.X);
			Reader.ReadF32(OutPack.WireVelocity.Y);
			Reader.ReadF32(OutPack.WireVelocity.Z);
		}
		if ((Flags & PositionPackFlags::HasPlacement) != 0u)
		{
			Reader.ReadU32(OutPack.PlacementId);
		}
		OutPack.bHasContact = (Flags & PositionPackFlags::HasContact) != 0u;
		Reader.ReadU16(OutPack.InstanceTimestamp);
		Reader.ReadU16(OutPack.PositionTimestamp);
		Reader.ReadU16(OutPack.TeleportTimestamp);
		Reader.ReadU16(OutPack.ForcePositionTimestamp);
		if (Reader.HasFailed() || !IsFinitePlace(OutPack.Origin))
		{
			OutPack = FPositionPack{};
			return false;
		}
		OutPack.BadRotation = TakeBadRotation(OutPack.Rotation);
		return true;
	}

	bool DecodeDeleteObject(const uint8_t* Message, size_t Size, FDeleteObject& OutMessage)
	{
		OutMessage = FDeleteObject{};
		FByteReader Reader(Message, Size);
		uint32_t Type = 0;
		if (!Reader.ReadU32(Type) || Type != DeleteObjectMessageType)
		{
			return false;
		}
		Reader.ReadU32(OutMessage.ObjectId);
		Reader.ReadU16(OutMessage.InstanceSequence);
		if (Reader.HasFailed())
		{
			OutMessage = FDeleteObject{};
			return false;
		}
		return true;
	}

	bool DecodeUpdatePosition(const uint8_t* Message, size_t Size, FUpdatePosition& OutMessage)
	{
		OutMessage = FUpdatePosition{};
		FByteReader Reader(Message, Size);
		uint32_t Type = 0;
		if (!Reader.ReadU32(Type) || Type != UpdatePositionMessageType)
		{
			return false;
		}
		Reader.ReadU32(OutMessage.ObjectId);
		if (!ReadPositionPack(Reader, OutMessage.Position) || Reader.HasFailed())
		{
			OutMessage = FUpdatePosition{};
			return false;
		}
		return true;
	}

	static bool ReadExpectedType(FByteReader& Reader, uint32_t ExpectedType)
	{
		uint32_t Type = 0;
		return Reader.ReadU32(Type) && Type == ExpectedType;
	}

	// See re/wire/first-light-messages.md.
	bool DecodeCreatePlayer(const uint8_t* Message, size_t Size, FCreatePlayer& OutMessage)
	{
		OutMessage = {};
		FByteReader Reader(Message, Size);
		return ReadExpectedType(Reader, CreatePlayerMessageType) && Reader.ReadU32(OutMessage.PlayerId);
	}

	static bool ReadVector(FByteReader& Reader, FVector3& OutVector)
	{
		return Reader.ReadF32(OutVector.X) && Reader.ReadF32(OutVector.Y) && Reader.ReadF32(OutVector.Z);
	}

	bool DecodeParentEvent(const uint8_t* Message, size_t Size, FParentEvent& OutMessage)
	{
		FByteReader Reader(Message, Size);
		if (!ReadExpectedType(Reader, ParentEventMessageType) ||
			!Reader.ReadU32(OutMessage.ParentId) ||
			!Reader.ReadU32(OutMessage.ChildId) ||
			!Reader.ReadU32(OutMessage.ParentLocationId) ||
			!Reader.ReadU32(OutMessage.ChildPlacementId) ||
			!Reader.ReadU16(OutMessage.ParentInstanceTimestamp) ||
			!Reader.ReadU16(OutMessage.ChildParentEventTimestamp))
		{
			OutMessage = FParentEvent{};
			return false;
		}
		return true;
	}

	bool DecodePickupEvent(const uint8_t* Message, size_t Size, FPickupEvent& OutMessage)
	{
		FByteReader Reader(Message, Size);
		if (!ReadExpectedType(Reader, PickupEventMessageType) ||
			!Reader.ReadU32(OutMessage.ObjectId) ||
			!Reader.ReadU16(OutMessage.InstanceTimestamp) ||
			!Reader.ReadU16(OutMessage.PickupTimestamp))
		{
			OutMessage = FPickupEvent{};
			return false;
		}
		return true;
	}

	bool DecodeSetState(const uint8_t* Message, size_t Size, FSetState& OutMessage)
	{
		FByteReader Reader(Message, Size);
		OutMessage.ChangedFlags = 0;
		if (!ReadExpectedType(Reader, SetStateMessageType) ||
			!Reader.ReadU32(OutMessage.ObjectId) ||
			!Reader.ReadU32(OutMessage.StateFlags) ||
			!Reader.ReadU16(OutMessage.InstanceTimestamp) ||
			!Reader.ReadU16(OutMessage.StateTimestamp))
		{
			OutMessage = FSetState{};
			return false;
		}
		return true;
	}

	bool DecodeVectorUpdate(const uint8_t* Message, size_t Size, FVectorUpdate& OutMessage)
	{
		FByteReader Reader(Message, Size);
		if (!ReadExpectedType(Reader, VectorUpdateMessageType) ||
			!Reader.ReadU32(OutMessage.ObjectId) ||
			!ReadVector(Reader, OutMessage.Velocity) ||
			!ReadVector(Reader, OutMessage.AngularVelocity) ||
			!Reader.ReadU16(OutMessage.InstanceTimestamp) ||
			!Reader.ReadU16(OutMessage.VectorTimestamp))
		{
			OutMessage = FVectorUpdate{};
			return false;
		}
		return true;
	}

	bool DecodeSoundEvent(const uint8_t* Message, size_t Size, FSoundEvent& OutMessage)
	{
		FByteReader Reader(Message, Size);
		if (!ReadExpectedType(Reader, SoundEventMessageType) ||
			!Reader.ReadU32(OutMessage.ObjectId) ||
			!Reader.ReadU32(OutMessage.SoundType) ||
			!Reader.ReadF32(OutMessage.Volume))
		{
			OutMessage = FSoundEvent{};
			return false;
		}
		return true;
	}

	bool DecodePlayerTeleport(const uint8_t* Message, size_t Size, FPlayerTeleport& OutMessage)
	{
		FByteReader Reader(Message, Size);
		if (!ReadExpectedType(Reader, PlayerTeleportMessageType) ||
			!Reader.ReadU16(OutMessage.TeleportTimestamp))
		{
			OutMessage = FPlayerTeleport{};
			return false;
		}
		return true;
	}

	std::vector<uint8_t> EncodeTravelRecall(uint32_t Sequence, ETravelRecall Destination)
	{
		const uint32_t Words[] = {GameActionMessageType, Sequence, static_cast<uint32_t>(Destination)};
		std::vector<uint8_t> Message(sizeof(Words));
		std::memcpy(Message.data(), Words, sizeof(Words));
		return Message;
	}

	bool DecodePlayScriptId(const uint8_t* Message, size_t Size, FPlayScriptId& OutMessage)
	{
		FByteReader Reader(Message, Size);
		if (!ReadExpectedType(Reader, PlayScriptIdMessageType) ||
			!Reader.ReadU32(OutMessage.ObjectId) ||
			!Reader.ReadU32(OutMessage.ScriptDataId))
		{
			OutMessage = FPlayScriptId{};
			return false;
		}
		return true;
	}

	bool DecodePlayScriptType(const uint8_t* Message, size_t Size, FPlayScriptType& OutMessage)
	{
		FByteReader Reader(Message, Size);
		if (!ReadExpectedType(Reader, PlayScriptTypeMessageType) ||
			!Reader.ReadU32(OutMessage.ObjectId) ||
			!Reader.ReadU32(OutMessage.ScriptType) ||
			!Reader.ReadF32(OutMessage.Intensity))
		{
			OutMessage = FPlayScriptType{};
			return false;
		}
		return true;
	}
}
