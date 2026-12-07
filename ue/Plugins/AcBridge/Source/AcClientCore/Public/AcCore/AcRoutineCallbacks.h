#pragma once

// Engine-free. Implements re/wire/routine-callbacks.md.
#include "AcCore/AcCoreApi.h"
#include "AcCore/AcCreateObject.h"
#include "AcCore/AcGameEnvelopes.h"
#include "AcCore/AcPackableTable.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace AcCore
{
	constexpr uint32_t AppraisalResponseEventType = 0x00C9u;
	constexpr uint32_t GameEvent01C8Type = 0x01C8u;
	constexpr uint32_t AppraiseDoneEventType = 0x01CBu;
	constexpr uint32_t ReturnPingEventType = 0x01EAu;
	constexpr uint32_t ItemManaResponseEventType = 0x0264u;

	struct FAppraisalArmorProfile
	{
		float Slash = 0.0f;
		float Pierce = 0.0f;
		float Bludgeon = 0.0f;
		float Cold = 0.0f;
		float Fire = 0.0f;
		float Acid = 0.0f;
		float Electric = 0.0f;
		float Nether = 0.0f;
	};

	struct FAppraisalCreatureProfile
	{
		uint32_t WireFlags = 0;
		uint32_t Health = 0;
		uint32_t MaxHealth = 0;
		uint32_t Strength = 0;
		uint32_t Endurance = 0;
		uint32_t Quickness = 0;
		uint32_t Coordination = 0;
		uint32_t Focus = 0;
		uint32_t Self = 0;
		uint32_t Stamina = 0;
		uint32_t Mana = 0;
		uint32_t MaxStamina = 0;
		uint32_t MaxMana = 0;
		uint32_t EnchantmentBits = 0;
	};

	struct FAppraisalWeaponProfile
	{
		uint32_t DamageType = 0;
		int32_t WeaponTime = 0;
		uint32_t Skill = 0;
		int32_t Damage = 0;
		double DamageVariance = 0.0;
		double DamageModifier = 0.0;
		double Length = 0.0;
		double MaxVelocity = 0.0;
		double Offense = 0.0;
		int32_t MaxVelocityEstimated = 0;
	};

	struct FAppraisalHookProfile
	{
		uint32_t Flags = 0;
		uint32_t ValidLocations = 0;
		uint32_t AmmoType = 0;
	};

	struct FAppraisalProfile
	{
		uint32_t WireMask = 0;
		int32_t WireSuccess = 0;
		FPackableTable<int32_t> Integers;
		FPackableTable<int64_t> LongIntegers;
		FPackableTable<int32_t> WireBooleans;
		FPackableTable<double> Floats;
		FPackableTable<FPackedName> Strings;
		FPackableTable<uint32_t> DataIds;
		std::vector<uint32_t> Spells;
		std::optional<FAppraisalArmorProfile> Armor;
		std::optional<FAppraisalCreatureProfile> Creature;
		std::optional<FAppraisalWeaponProfile> Weapon;
		std::optional<FAppraisalHookProfile> Hook;
		uint32_t ArmorEnchantmentBits = 0;
		uint32_t WeaponEnchantmentBits = 0;
		uint32_t ResistanceEnchantmentBits = 0;
		// Head, chest, groin, bicep, wrist, hand, thigh, shin, foot.
		std::array<int32_t, 9> BaseArmor{};
	};

	struct FAppraisalResponse
	{
		std::optional<FGameEventEnvelope> Envelope;
		uint32_t ObjectId = 0;
		FAppraisalProfile Profile;
	};

	struct FItemManaResponse
	{
		std::optional<FGameEventEnvelope> Envelope;
		uint32_t ItemId = 0;
		float ManaFraction = 0.0f;
		int32_t WireSuccess = 0;
	};

	struct FGameEvent01C8
	{
		std::optional<FGameEventEnvelope> Envelope;
		uint32_t WireWord = 0;
	};

	bool DecodeReturnPing(const uint8_t* Message, size_t Size);
	bool DecodeAppraiseDone(const uint8_t* Message, size_t Size);
	AC_CORE_API std::array<uint8_t, 16> EncodeAppraise(uint32_t Sequence, uint32_t ObjectId);
	AC_CORE_API std::array<uint8_t, 16> EncodeQueryItemMana(uint32_t Sequence, uint32_t ObjectId);

	// Wrong types or malformed layouts reset the output. Trailing bytes are ignored.
	bool DecodeGameEvent01C8(const uint8_t* Message, size_t Size, FGameEvent01C8& OutMessage);
	bool DecodeAppraisalResponse(const uint8_t* Message, size_t Size, FAppraisalResponse& OutMessage);
	bool DecodeItemManaResponse(const uint8_t* Message, size_t Size, FItemManaResponse& OutMessage);
}
