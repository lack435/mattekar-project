#pragma once

// Engine-free (ADR 0059 section 2). The layout is specified in re/wire/create-object.md.
#include "AcCore/AcCoreApi.h"
#include "AcCore/AcMotionMessages.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace AcCore
{
	constexpr uint32_t CreateObjectMessageType = 0xF745u;
	constexpr uint32_t UpdateObjectMessageType = 0xF7DBu;
	constexpr uint32_t ObjectDescriptionUpdateMessageType = 0xF625u;

	namespace PhysicsDescFlags
	{
		constexpr uint32_t HasSetup = 1u << 0;
		constexpr uint32_t HasMotionTable = 1u << 1;
		constexpr uint32_t HasVelocity = 1u << 2;
		constexpr uint32_t HasAcceleration = 1u << 3;
		constexpr uint32_t HasOmega = 1u << 4;
		constexpr uint32_t HasParent = 1u << 5;
		constexpr uint32_t HasChildren = 1u << 6;
		constexpr uint32_t HasScale = 1u << 7;
		constexpr uint32_t HasFriction = 1u << 8;
		constexpr uint32_t HasElasticity = 1u << 9;
		constexpr uint32_t HasSoundTable = 1u << 11;
		constexpr uint32_t HasPhysicsScriptTable = 1u << 12;
		constexpr uint32_t HasDefaultScript = 1u << 13;
		constexpr uint32_t HasDefaultScriptIntensity = 1u << 14;
		constexpr uint32_t HasPosition = 1u << 15;
		constexpr uint32_t HasMovement = 1u << 16;
		constexpr uint32_t HasAnimationFrame = 1u << 17;
		constexpr uint32_t HasTranslucency = 1u << 18;
	}

	struct FSubpalette
	{
		uint32_t PaletteId = 0;
		uint16_t Offset = 0;
		uint16_t ColorCount = 0;
	};

	struct FTextureMapChange
	{
		uint8_t PartIndex = 0;
		uint32_t OldTextureId = 0;
		uint32_t NewTextureId = 0;
	};

	struct FAnimationPartChange
	{
		uint8_t PartIndex = 0;
		uint32_t PartId = 0;
	};

	struct FObjDesc
	{
		uint32_t PaletteId = 0;
		std::vector<FSubpalette> Subpalettes;
		std::vector<FTextureMapChange> TextureChanges;
		std::vector<FAnimationPartChange> AnimationPartChanges;

		// Complete wire lists before retail's replacement and discard rules.
		std::vector<FSubpalette> WireSubpalettes;
		std::vector<FTextureMapChange> WireTextureChanges;
		std::vector<FAnimationPartChange> WireAnimationPartChanges;
	};

	struct FObjectDescriptionUpdate
	{
		uint32_t ObjectId = 0;
		FObjDesc Appearance;
		uint16_t InstanceTimestamp = 0;
		uint16_t DescriptionTimestamp = 0;
	};

	struct FObjectAttachment
	{
		uint32_t ObjectId = 0;
		uint32_t LocationId = 0;
	};

	struct FPhysicsDesc
	{
		uint32_t Flags = 0;
		uint32_t State = 0;
		std::vector<uint8_t> Movement;
		std::optional<FMovementData> DecodedMovement;
		uint32_t AutonomousMovement = 0;
		uint32_t AnimationFrameId = 0;
		FObjectPosition Position;
		/** What the message carried where Position.Rotation replaces it. */
		std::optional<FQuaternion> BadRotation;
		uint32_t MotionTableId = 0;
		uint32_t SoundTableId = 0;
		uint32_t PhysicsScriptTableId = 0;
		uint32_t SetupId = 0;
		FObjectAttachment Parent;
		std::vector<FObjectAttachment> Children;
		float Scale = 1.0f;
		float Friction = 0.95f;
		float Elasticity = 0.05f;
		float Translucency = 0.0f;
		FVector3 Velocity;
		FVector3 Acceleration;
		FVector3 Omega;
		uint32_t DefaultScript = 0;
		float DefaultScriptIntensity = 0.0f;
		// Position, movement, state, vector, teleport, server-controlled move,
		// force position, object description, instance.
		std::array<uint16_t, 9> Timestamps{};
	};

	struct FPackedName
	{
		std::string Text;
		bool bWireHadTrailingNull = false;
	};

	struct FRestrictionEntry
	{
		uint32_t ObjectId = 0;
		uint32_t Value = 0;
	};

	struct FRestrictionDatabase
	{
		uint32_t WireHeader = 0;
		uint8_t WireBucketSelector = 0;
		uint32_t Bitmask = 0;
		uint32_t MonarchId = 0;
		std::vector<FRestrictionEntry> Entries;
		std::vector<FRestrictionEntry> WireEntries;
	};

	struct FPublicWeenieDesc
	{
		uint32_t WirePrimaryMask = 0;
		FPackedName Name;
		uint32_t WeenieClassId = 0;
		uint32_t IconId = 0;
		uint32_t ItemType = 0;
		uint32_t DescriptionFlags = 0;
		uint32_t WireSecondaryMask = 0;

		FPackedName PluralName;
		int8_t ItemCapacity = 0;
		int8_t ContainerCapacity = 0;
		uint16_t AmmoType = 0;
		uint32_t Value = 0;
		uint32_t Useability = 0;
		float UseRadius = 0.0f;
		uint32_t TargetType = 0;
		uint32_t Effects = 0;
		uint8_t CombatUse = 0;
		uint16_t Structure = 0;
		uint16_t MaxStructure = 0;
		uint16_t StackSize = 0;
		uint16_t MaxStackSize = 0;
		uint32_t ContainerId = 0;
		uint32_t WielderId = 0;
		uint32_t ValidLocations = 0;
		uint32_t Location = 0;
		uint32_t Priority = 0;
		uint8_t RadarBlipColor = 0;
		uint8_t RadarBehavior = 0;
		uint16_t PhysicsScript = 0;
		float Workmanship = 0.0f;
		uint16_t Burden = 0;
		uint16_t SpellId = 0;
		uint32_t HouseOwnerId = 0;
		std::optional<FRestrictionDatabase> Restrictions;
		uint32_t HookItemTypes = 0;
		uint32_t MonarchId = 0;
		uint16_t HookType = 0;
		uint32_t IconOverlayId = 0;
		uint32_t IconUnderlayId = 0;
		uint32_t MaterialType = 0;
		uint32_t CooldownId = 0;
		double CooldownDuration = 0.0;
		uint32_t PetOwnerId = 0;
	};

	struct FCreateObject
	{
		uint32_t ObjectId = 0;
		FObjDesc Appearance;
		FPhysicsDesc Physics;
		FPublicWeenieDesc Weenie;
	};

	/** False with the output reset for the wrong type or malformed layout. Trailing bytes are ignored. */
	AC_CORE_API bool DecodeCreateObject(const uint8_t* Message, size_t Size, FCreateObject& OutMessage);
	AC_CORE_API bool DecodeUpdateObject(const uint8_t* Message, size_t Size, FCreateObject& OutMessage);
	bool DecodeObjectDescriptionUpdate(const uint8_t* Message, size_t Size, FObjectDescriptionUpdate& OutMessage);
}
