#pragma once

#include "AcCore/AcCoreApi.h"

// Engine-free. See re/wire/magic-combat-events.md.
#include "AcCore/AcGameEnvelopes.h"
#include "AcCore/AcPlayerDescription.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace AcCore
{
	enum class EMagicCombatEventType : uint32_t
	{
		Invalid = 0,
		PlayerDeath = 0x019E,
		AttackDone = 0x01A7,
		RemoveSpell = 0x01A8,
		VictimNotification = 0x01AC,
		KillerNotification = 0x01AD,
		AttackerNotification = 0x01B1,
		DefenderNotification = 0x01B2,
		EvasionAttackerNotification = 0x01B3,
		EvasionDefenderNotification = 0x01B4,
		CommenceAttack = 0x01B8,
		QueryHealthResponse = 0x01C0,
		UpdateSpell = 0x02C1,
		UpdateEnchantment = 0x02C2,
		RemoveEnchantment = 0x02C3,
		UpdateMultipleEnchantments = 0x02C4,
		RemoveMultipleEnchantments = 0x02C5,
		PurgeEnchantments = 0x02C6,
		DispelEnchantment = 0x02C7,
		DispelMultipleEnchantments = 0x02C8,
		PurgeBadEnchantments = 0x0312,
	};

	struct FSpellbookChange
	{
		uint32_t SpellId = 0;
	};

	struct FEnchantmentRemoval
	{
		uint32_t EnchantmentId = 0;
	};

	struct FCombatHit
	{
		std::string OtherName;
		uint32_t DamageType = 0;
		// Share of the defender's maximum health removed by this hit (retail php; selects the hit verb).
		double DamageFraction = 0.0;
		int32_t DamageAmount = 0;
		std::optional<int32_t> HitPart;
		int32_t WireCritical = 0;
		uint32_t WireAttackConditions = 0;
	};

	struct FAttackDone
	{
		uint32_t WireStatus = 0;
	};

	struct FQueryHealthResponse
	{
		uint32_t TargetId = 0;
		float HealthFraction = 0.0f;
	};

	struct FMagicCombatEvent
	{
		EMagicCombatEventType Type = EMagicCombatEventType::Invalid;
		std::optional<FGameEventEnvelope> Envelope;
		// The string holds the other combatant's name for evasion, or the
		// full wire message for death, victim and killer notifications.
		std::variant<std::monostate, FSpellbookChange, FPlayerDescriptionEnchantment,
			std::vector<FPlayerDescriptionEnchantment>, FEnchantmentRemoval, std::vector<uint32_t>,
			FCombatHit, std::string, FAttackDone, FQueryHealthResponse> Payload;
		// PlayerDeath goes to everyone near, without an envelope: the victim's ID and the killer's follow it.
		std::optional<uint32_t> VictimId;
		std::optional<uint32_t> KillerId;

		bool IsDeathOf(uint32_t PlayerId) const
		{
			const bool bEnvelopeIsPlayer = Envelope && Envelope->ObjectId == PlayerId;
			return (Type == EMagicCombatEventType::PlayerDeath && (VictimId ? *VictimId == PlayerId : bEnvelopeIsPlayer)) ||
				(Type == EMagicCombatEventType::VictimNotification && bEnvelopeIsPlayer);
		}
	};

	enum class EMagicCombatActionType : uint32_t
	{
		Invalid = 0,
		TargetedMeleeAttack = 0x0008,
		TargetedMissileAttack = 0x000A,
		CastUntargetedSpell = 0x0048,
		CastTargetedSpell = 0x004A,
		ChangeCombatMode = 0x0053,
		RemoveSpell = 0x01A8,
		CancelAttack = 0x01B7,
		QueryHealth = 0x01BF,
	};

	struct FTargetedSpell
	{
		uint32_t TargetId = 0;
		uint32_t SpellId = 0;
	};

	struct FTargetedAttack
	{
		uint32_t TargetId = 0;
		uint32_t AttackHeight = 0;
		float Power = 0.0f;
	};

	struct FCombatModeChange
	{
		uint32_t Mode = 0;
	};

	struct FQueryHealth
	{
		uint32_t TargetId = 0;
	};

	struct FMagicCombatAction
	{
		EMagicCombatActionType Type = EMagicCombatActionType::Invalid;
		uint32_t Sequence = 0;
		std::variant<std::monostate, FSpellbookChange, FTargetedSpell, FTargetedAttack,
			FCombatModeChange, FQueryHealth> Payload;
	};

	// Wrong type or truncation clears the result. Both decoders ignore trailing bytes.
	bool DecodeMagicCombatEvent(const uint8_t* Message, size_t Size, FMagicCombatEvent& OutEvent);
	bool DecodeMagicCombatAction(const uint8_t* Message, size_t Size, FMagicCombatAction& OutAction);

	AC_CORE_API std::vector<uint8_t> EncodeCastUntargetedSpell(uint32_t Sequence, uint32_t SpellId);
	AC_CORE_API std::vector<uint8_t> EncodeCastTargetedSpell(uint32_t Sequence, uint32_t TargetId, uint32_t SpellId);
	std::vector<uint8_t> EncodeRemoveSpell(uint32_t Sequence, uint32_t SpellId);
	AC_CORE_API std::vector<uint8_t> EncodeTargetedMeleeAttack(uint32_t Sequence, const FTargetedAttack& Attack);
	AC_CORE_API std::vector<uint8_t> EncodeTargetedMissileAttack(uint32_t Sequence, const FTargetedAttack& Attack);
	AC_CORE_API std::vector<uint8_t> EncodeCancelAttack(uint32_t Sequence);
	AC_CORE_API std::vector<uint8_t> EncodeChangeCombatMode(uint32_t Sequence, uint32_t Mode);
	AC_CORE_API std::vector<uint8_t> EncodeQueryHealth(uint32_t Sequence, uint32_t TargetId);
}
