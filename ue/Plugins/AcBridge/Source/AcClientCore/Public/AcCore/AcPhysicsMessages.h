#pragma once

#include "AcCore/AcCoreApi.h"

// Engine-free (ADR 0059 section 2). The layouts are specified in re/wire/physics-messages.md, from
// the retail client's own unpack routines; read that note before changing a decoder.
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace AcCore
{
	class FByteReader;

	constexpr uint32_t CreatePlayerMessageType = 0xF746u;
	constexpr uint32_t DeleteObjectMessageType = 0xF747u;
	constexpr uint32_t UpdatePositionMessageType = 0xF748u;
	constexpr uint32_t ParentEventMessageType = 0xF749u;
	constexpr uint32_t PickupEventMessageType = 0xF74Au;
	constexpr uint32_t SetStateMessageType = 0xF74Bu;
	constexpr uint32_t VectorUpdateMessageType = 0xF74Eu;
	constexpr uint32_t SoundEventMessageType = 0xF750u;
	constexpr uint32_t PlayerTeleportMessageType = 0xF751u;
	constexpr uint32_t PlayScriptIdMessageType = 0xF754u;
	constexpr uint32_t PlayScriptTypeMessageType = 0xF755u;

	namespace PhysicsStateFlags
	{
		constexpr uint32_t Hidden = 0x00004000u;
	}

	enum class ETravelRecall : uint32_t
	{
		Lifestone = 0x0063u,
		Marketplace = 0x028Du
	};

	/** PositionPack flag bits (PositionPack::UnPack). */
	namespace PositionPackFlags
	{
		constexpr uint32_t HasVelocity = 0x01u;
		constexpr uint32_t HasPlacement = 0x02u;
		constexpr uint32_t HasContact = 0x04u;
		constexpr uint32_t NoRotationW = 0x08u;
		constexpr uint32_t NoRotationX = 0x10u;
		constexpr uint32_t NoRotationY = 0x20u;
		constexpr uint32_t NoRotationZ = 0x40u;
	}

	struct FVector3
	{
		float X = 0.0f;
		float Y = 0.0f;
		float Z = 0.0f;
	};

	struct FQuaternion
	{
		float W = 0.0f;
		float X = 0.0f;
		float Y = 0.0f;
		float Z = 0.0f;
	};

	/**
	 * Replaces a rotation that is not finite with the identity, and returns what the message carried. ACE can send
	 * one: it turns a player toward a target at the player's own spot. Retail clears such a heading and still places
	 * the object; see re/wire/physics-messages.md.
	 */
	std::optional<FQuaternion> TakeBadRotation(FQuaternion& Rotation);

	bool IsFinitePlace(const FVector3& Origin);

	/** A decoded PositionPack. A rotation component the flags omit is 0, as retail's UnPack sets it. */
	struct FPositionPack
	{
		uint32_t Flags = 0;
		uint32_t CellId = 0;
		FVector3 Origin;
		FQuaternion Rotation;
		/** What the message carried where Rotation replaces it. */
		std::optional<FQuaternion> BadRotation;
		/**
		 * The 12 velocity bytes the message carries with PositionPackFlags::HasVelocity. Retail does
		 * not read them (its UnPack overwrites them and steps past; re/wire/physics-messages.md), so
		 * this is the wire value, not retail's velocity.
		 */
		bool bHasWireVelocity = false;
		FVector3 WireVelocity;
		uint32_t PlacementId = 0;
		bool bHasContact = false;
		uint16_t InstanceTimestamp = 0;
		uint16_t PositionTimestamp = 0;
		uint16_t TeleportTimestamp = 0;
		uint16_t ForcePositionTimestamp = 0;
	};

	struct FCreatePlayer
	{
		uint32_t PlayerId = 0;
	};

	struct FDeleteObject
	{
		uint32_t ObjectId = 0;
		uint16_t InstanceSequence = 0;
	};

	struct FUpdatePosition
	{
		uint32_t ObjectId = 0;
		FPositionPack Position;
	};

	struct FParentEvent
	{
		uint32_t ParentId = 0;
		uint32_t ChildId = 0;
		uint32_t ParentLocationId = 0;
		uint32_t ChildPlacementId = 0;
		uint16_t ParentInstanceTimestamp = 0;
		uint16_t ChildParentEventTimestamp = 0;
	};

	struct FPickupEvent
	{
		uint32_t ObjectId = 0;
		uint16_t InstanceTimestamp = 0;
		uint16_t PickupTimestamp = 0;
	};

	struct FSetState
	{
		uint32_t ObjectId = 0;
		uint32_t StateFlags = 0;
		uint16_t InstanceTimestamp = 0;
		uint16_t StateTimestamp = 0;
		// Populated by the shadow reducer for accepted changes. Not present on the wire.
		uint32_t ChangedFlags = 0;
	};

	struct FVectorUpdate
	{
		uint32_t ObjectId = 0;
		FVector3 Velocity{};
		FVector3 AngularVelocity{};
		uint16_t InstanceTimestamp = 0;
		uint16_t VectorTimestamp = 0;
	};

	struct FSoundEvent
	{
		uint32_t ObjectId = 0;
		uint32_t SoundType = 0;
		float Volume = 0.0f;
	};

	struct FPlayerTeleport
	{
		uint16_t TeleportTimestamp = 0;
	};

	struct FPlayScriptId
	{
		uint32_t ObjectId = 0;
		uint32_t ScriptDataId = 0;
	};

	struct FPlayScriptType
	{
		uint32_t ObjectId = 0;
		uint32_t ScriptType = 0;
		float Intensity = 0.0f;
	};

	/** The message's type, its first u32. False for a message shorter than 4 bytes. */
	AC_CORE_API bool ReadMessageType(const uint8_t* Message, size_t Size, uint32_t& OutType);

	/** Read one PositionPack at the reader's position. False when it is truncated or its origin is not finite. */
	bool ReadPositionPack(FByteReader& Reader, FPositionPack& OutPack);

	/**
	 * Decode a whole message of that type. False, with the output reset, for another type or a
	 * truncated message; bytes after the layout are ignored, as retail ignores them.
	 */
	bool DecodeCreatePlayer(const uint8_t* Message, size_t Size, FCreatePlayer& OutMessage);
	bool DecodeDeleteObject(const uint8_t* Message, size_t Size, FDeleteObject& OutMessage);
	bool DecodeUpdatePosition(const uint8_t* Message, size_t Size, FUpdatePosition& OutMessage);
	bool DecodeParentEvent(const uint8_t* Message, size_t Size, FParentEvent& OutMessage);
	bool DecodePickupEvent(const uint8_t* Message, size_t Size, FPickupEvent& OutMessage);
	AC_CORE_API bool DecodeSetState(const uint8_t* Message, size_t Size, FSetState& OutMessage);
	bool DecodeVectorUpdate(const uint8_t* Message, size_t Size, FVectorUpdate& OutMessage);
	bool DecodeSoundEvent(const uint8_t* Message, size_t Size, FSoundEvent& OutMessage);
	bool DecodePlayerTeleport(const uint8_t* Message, size_t Size, FPlayerTeleport& OutMessage);
	AC_CORE_API std::vector<uint8_t> EncodeTravelRecall(uint32_t Sequence, ETravelRecall Destination);
	AC_CORE_API bool DecodePlayScriptId(const uint8_t* Message, size_t Size, FPlayScriptId& OutMessage);
	AC_CORE_API bool DecodePlayScriptType(const uint8_t* Message, size_t Size, FPlayScriptType& OutMessage);
}
