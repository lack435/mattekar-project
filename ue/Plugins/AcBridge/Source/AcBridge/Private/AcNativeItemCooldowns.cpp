#include "AcNativeItemCooldowns.h"

#include "AcCore/AcEnchantmentRegistry.h"

// An item's cooldown is the enchantment whose spell id is this base plus the item's cooldown id
// (re/wire/ui-item-cooldowns.md).
static constexpr uint32 CooldownSpellBase = 0x8000u;

FAcItemCooldownsState AcProjectNativeItemCooldowns(
	const AcCore::FEnchantmentRegistry& Registry, uint32 PlayerId, double Now)
{
	FAcItemCooldownsState Out;
	Out.bValid = PlayerId != 0u;
	Out.PlayerIid = PlayerId;
	if (!Out.bValid)
	{
		return Out;
	}
	for (const AcCore::FActiveEnchantment& Active : Registry.CopyCooldownRecords())
	{
		const uint32 SpellId = Active.Record.EnchantmentId & 0xFFFFu;
		const double Duration = Active.Record.Duration;
		const double Remaining = FMath::Min(Active.StartTime + Duration - Now, Duration);
		if (SpellId <= CooldownSpellBase || !FMath::IsFinite(Duration) || Duration <= 0.0 ||
			!FMath::IsFinite(Remaining) || Remaining <= 0.0)
		{
			continue;
		}
		// The stock registry answers with a group's first running record in list order.
		const uint32 CooldownId = SpellId - CooldownSpellBase;
		if (Out.Cooldowns.ContainsByPredicate(
			[CooldownId](const FAcItemCooldownEntry& Existing) { return Existing.CooldownId == CooldownId; }))
		{
			continue;
		}
		FAcItemCooldownEntry& Entry = Out.Cooldowns.AddDefaulted_GetRef();
		Entry.CooldownId = CooldownId;
		Entry.Duration = static_cast<float>(Duration);
		Entry.Remaining = static_cast<float>(Remaining);
	}
	Out.Cooldowns.Sort([](const FAcItemCooldownEntry& A, const FAcItemCooldownEntry& B)
	{
		return A.CooldownId < B.CooldownId;
	});
	return Out;
}
