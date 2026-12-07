// Behavioral cases from re/wire/qualities.md.
#include "AcCore/AcEnchantmentRegistry.h"

#include <cassert>
#include <limits>

using AcCore::EEnchantmentQuality;
using AcCore::EMagicCombatEventType;
using AcCore::FEnchantmentRegistry;
using AcCore::FEnchantmentRemoval;
using AcCore::FMagicCombatEvent;
using AcCore::FPlayerDescriptionEnchantment;
using AcCore::FPlayerDescriptionQualities;

static FPlayerDescriptionEnchantment Spell(uint32_t Id, uint16_t Category, uint32_t Type, float Value,
	double Duration = -1.0)
{
	FPlayerDescriptionEnchantment Record{};
	Record.EnchantmentId = Id;
	Record.SpellCategory = Category;
	Record.StatModifierType = Type;
	Record.StatModifierKey = 1;
	Record.StatModifierValue = Value;
	Record.Duration = Duration;
	return Record;
}

static bool Update(FEnchantmentRegistry& Registry, const FPlayerDescriptionEnchantment& Record, double Now)
{
	return Registry.Apply({EMagicCombatEventType::UpdateEnchantment, {}, Record}, Now);
}

static bool Remove(FEnchantmentRegistry& Registry, uint32_t Id)
{
	return Registry.Apply({EMagicCombatEventType::RemoveEnchantment, {}, FEnchantmentRemoval{Id}}, 0);
}

static void TestSelectionAndArithmetic()
{
	FPlayerDescriptionQualities Snapshot{};
	Snapshot.WireMask = 0x200u;
	Snapshot.Enchantments.Multiplicative = {
		Spell(1, 1, 0x4001u, 2.0f),
		Spell(2, 2, 0x4001u, 3.0f),
	};
	FPlayerDescriptionEnchantment Timed = Spell(3, 1, 0x8001u, 4.0f, 5.0);
	Timed.WireStartTimeOffset = -1.0;
	Timed.WireLastDegradedOffset = -2.0;
	Snapshot.Enchantments.Additive = {Timed};
	FEnchantmentRegistry Registry;
	Registry.Reset(Snapshot, 100.0);
	assert(Registry.IsPresent());
	assert(Registry.GetEffects()[0].Record.EnchantmentId == 1);
	assert(Registry.ApplyModifiers(EEnchantmentQuality::Attribute, 1, 10.0f) == 60.0f);

	// Equal start and power favor the incoming candidate. Its new tail position changes the order.
	assert(Update(Registry, Timed, 101.0));
	assert(Registry.GetEffects()[0].Record.EnchantmentId == 2);
	assert(Registry.GetEffects()[1].Record.EnchantmentId == 3);
	assert(Registry.GetEffects()[1].StartTime == 100.0);
	assert(Registry.GetEffects()[1].LastDegradedTime == 99.0);
	assert(Registry.ApplyModifiers(EEnchantmentQuality::Attribute, 1, 10.0f) == 34.0f);
	assert(Registry.ApplyModifiers(EEnchantmentQuality::Attribute, 2, 10.0f) == 10.0f);

	Timed.PowerLevel = -1;
	assert(Update(Registry, Timed, 1000.0));
	assert(Registry.ApplyModifiers(EEnchantmentQuality::Attribute, 1, 10.0f) == 60.0f);

	const FPlayerDescriptionEnchantment Attack = Spell(4, 3, 0x18010u, 7.0f);
	const FPlayerDescriptionEnchantment Defense = Spell(5, 4, 0x28010u, -3.0f);
	const FPlayerDescriptionEnchantment All = Spell(6, 5, 0xa010u, 2.0f);
	assert(Registry.Apply({EMagicCombatEventType::UpdateMultipleEnchantments, {},
		std::vector<FPlayerDescriptionEnchantment>{Attack, Defense, All}}, 1000.0));
	assert(Registry.ApplyModifiers(EEnchantmentQuality::Skill, 33, 10.0f) == 19.0f);
	assert(Registry.ApplyModifiers(EEnchantmentQuality::Skill, 48, 10.0f) == 9.0f);
	assert(Registry.ApplyModifiers(EEnchantmentQuality::Skill, 35, 10.0f) == 12.0f);
}

static void TestRefreshAndRemoval()
{
	FEnchantmentRegistry Registry;
	assert(!Registry.IsPresent());
	assert(!Update(Registry, Spell(7, 1, 0xc001u, 3.0f), 0.0));
	assert(Registry.IsPresent());
	assert(!Registry.IsEnchanted(7));

	assert(Update(Registry, Spell(0x10007u, 1, 0x8001u, 10.0f), 0.0));
	assert(Update(Registry, Spell(7, 1, 0x8001u, 12.0f, 50.0), 1.0));
	assert(Update(Registry, Spell(0x20007u, 1, 0x8001u, 22.0f, 50.0), 2.0));
	assert(Registry.IsEnchanted(7));
	assert(!Registry.IsEnchanted(0x10007u));
	assert(!Remove(Registry, 7));
	assert(Registry.ApplyModifiers(EEnchantmentQuality::Attribute, 1, 10.0f) == 32.0f);
	assert(Registry.Apply({EMagicCombatEventType::DispelMultipleEnchantments, {},
		std::vector<uint32_t>{0x20007u, 7u}}, 100.0));
	assert(Registry.IsEnchanted(7));
	assert(Registry.ApplyModifiers(EEnchantmentQuality::Attribute, 1, 10.0f) == 20.0f);
	assert(Remove(Registry, 0x10007u));
	assert(!Registry.IsEnchanted(7));
}

static void TestPurgeCooldownAndVitae()
{
	FEnchantmentRegistry Registry;
	assert(Update(Registry, Spell(666, 1, 0x804002u, 0.5f), 0.0));
	assert(Update(Registry, Spell(8, 1, 0x1000000u, 0.0f, 30.0), 10.0));
	assert(Update(Registry, Spell(9, 1, 0x2008002u, 7.0f, 20.0), 10.0));
	assert(Update(Registry, Spell(10, 2, 0x8002u, -2.0f, 20.0), 10.0));
	assert(Update(Registry, Spell(11, 3, 0x8002u, 4.0f), 10.0));
	assert(Registry.GetVitaeValue() == 0.5f);
	assert(Registry.ApplyModifiers(EEnchantmentQuality::Vital, 1, 20.0f) == 19.0f);
	assert(Registry.ApplyModifiers(EEnchantmentQuality::Skill, 1, 20.0f) == 10.0f);
	assert(Registry.ApplyModifiers(EEnchantmentQuality::Attribute, 1, 20.0f) == 20.0f);

	assert(Registry.GetCooldownRemaining(8, 39.5) == 0.5);
	assert(Registry.IsEnchanted(8));
	assert(!Registry.GetCooldownRemaining(8, 40.0));
	assert(!Registry.IsEnchanted(8));
	assert(Update(Registry, Spell(8, 1, 0x1000000u, 0.0f, 30.0), 40.0));
	assert(Registry.IsEnchanted(9)); // Merely passing the end time does not remove a regular buff.
	assert(Registry.Apply({EMagicCombatEventType::PurgeBadEnchantments, {}, {}}, 50.0));
	assert(Registry.IsEnchanted(9) && !Registry.IsEnchanted(10));
	assert(Registry.Apply({EMagicCombatEventType::PurgeEnchantments, {}, {}}, 50.0));
	assert(!Registry.IsEnchanted(9) && Registry.IsEnchanted(11));
	assert(Registry.IsEnchanted(8) && Registry.IsEnchanted(666));
	assert(Remove(Registry, 666));
	assert(!Registry.IsEnchanted(666) && Registry.GetVitaeValue() == 1.0f);

	Registry.Reset({}, 100.0);
	assert(!Registry.IsPresent() && Registry.GetEffects().empty() && !Registry.IsEnchanted(8));
}

static void TestUnorderedStartTime()
{
	FPlayerDescriptionEnchantment Timed = Spell(12, 1, 0x8001u, 4.0f);
	Timed.WireStartTimeOffset = std::numeric_limits<double>::quiet_NaN();
	FEnchantmentRegistry Registry;
	assert(Update(Registry, Spell(13, 1, 0x4001u, 2.0f), 10.0));
	assert(Update(Registry, Timed, 0.0));
	assert(Registry.ApplyModifiers(EEnchantmentQuality::Attribute, 1, 10.0f) == 14.0f);
}

int main()
{
	TestSelectionAndArithmetic();
	TestRefreshAndRemoval();
	TestPurgeCooldownAndVitae();
	TestUnorderedStartTime();
}
