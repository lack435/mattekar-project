#pragma once

#include "AcCore/AcMagicCombatEvents.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace AcCore
{
	inline constexpr uint32_t VitaeSpellId = 666u;

	enum class EEnchantmentQuality : uint32_t
	{
		Attribute = 0x01u,
		Vital = 0x02u,
		Skill = 0x10u,
	};

	struct FActiveEnchantment
	{
		FPlayerDescriptionEnchantment Record;
		double StartTime = 0.0;
		double LastDegradedTime = 0.0;
	};

	// The caller routes events for this object and supplies a shared clock in seconds.
	class FEnchantmentRegistry final
	{
	public:
		void Reset(const FPlayerDescriptionQualities& Qualities, double ReceivedAt);
		AC_CORE_API bool Apply(const FMagicCombatEvent& Event, double ReceivedAt);

		bool IsPresent() const;
		bool IsEnchanted(uint32_t SpellId) const;
		AC_CORE_API std::vector<FActiveEnchantment> GetEffects() const;
		// Copy both modifier lists before category selection.
		AC_CORE_API std::vector<FActiveEnchantment> CopyEffectRecords() const;
		std::optional<double> GetCooldownRemaining(uint32_t SpellId, double Now);
		// The item cooldown enchantments, expired ones included; the caller judges them against its clock.
		AC_CORE_API std::vector<FActiveEnchantment> CopyCooldownRecords() const;
		AC_CORE_API float GetVitaeValue() const;
		AC_CORE_API FEnchantmentRegistry Filter(bool bKeepVitae,
			const std::function<bool(const FPlayerDescriptionEnchantment&)>& Keep) const;
		// Vital callers apply the secondary quality filter before evaluating modifiers.
		float ApplyModifiers(EEnchantmentQuality Quality, uint32_t Key, float Value) const;

	private:
		using FList = std::vector<FActiveEnchantment>;

		bool Update(const FPlayerDescriptionEnchantment& Record, double ReceivedAt);
		bool Remove(uint32_t EnchantmentId);
		bool Purge(bool bBadOnly);
		std::vector<const FActiveEnchantment*> Select(uint32_t Type, uint32_t Key) const;

		FList Multiplicative;
		FList Additive;
		FList Cooldowns;
		std::optional<FActiveEnchantment> Vitae;
		bool bPresent = false;
	};
}
