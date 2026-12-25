// Behavioral cases from re/wire/qualities.md.
#include "AcCore/AcDerivedQualities.h"

#include <cassert>
#include <limits>

using AcCore::FDerivedQualities;
using AcCore::FEnchantmentRegistry;
using AcCore::FPlayerDescriptionEnchantment;
using AcCore::FPlayerDescriptionQualities;
using AcCore::FQualityTables;

static FPlayerDescriptionEnchantment Modifier(uint16_t Category, uint32_t Type, uint32_t Key, float Value)
{
	FPlayerDescriptionEnchantment Result{};
	Result.EnchantmentId = Category;
	Result.SpellCategory = Category;
	Result.StatModifierType = Type;
	Result.StatModifierKey = Key;
	Result.StatModifierValue = Value;
	return Result;
}

static void TestDerivedValues()
{
	FPlayerDescriptionQualities Player{};
	Player.WireMask = 0x201;
	Player.Attributes.WireMask = 0x43;
	Player.Attributes.Attributes[0] = {10, 40, 0};
	Player.Attributes.Attributes[1] = {1, 30, 0};
	Player.Attributes.Vitals[0] = {{3, 2, 0}, 44};
	Player.Skills.Entries[44] = {99, 1, 2, 20, 3, 0, 0.0};
	Player.Properties.Integers.Entries = {{300, 1}, {326, 1}, {365, 4}, {379, -2}, {390, 2}};
	Player.Enchantments.Additive = {
		Modifier(1, 0x8001, 1, 20.0f),
		Modifier(2, 0x8001, 2, 6.0f),
		Modifier(3, 0x8002, 1, 2.0f),
		Modifier(4, 0x8002, 2, -50.0f),
		Modifier(5, 0x8010, 44, 4.0f),
	};
	Player.Enchantments.Vitae = Modifier(666, (1u << 23) | 0x4002u, 0, 0.5f);
	FEnchantmentRegistry Registry;
	Registry.Reset(Player, 0.0);
	FQualityTables Tables{};
	Tables.VitalFormulas = {{{0, 1, 0, 2, 2, 0}, {0, 1, 0, 1, 2, 0}, {0, 1, 0, 1, 6, 0}}};
	Tables.Skills[44] = {2, {0, 1, 1, 2, 1, 2}};
	Tables.Skills[49] = {2, {0, 1, 1, 2, 1, 2}};
	Tables.TrainedExperience = {0, 10, 20, 50};
	const FDerivedQualities Qualities(Player, Registry, Tables);

	assert(Qualities.GetAttribute(1, true) == 50u);
	assert(Qualities.GetAttribute(1) == 70u);
	assert(!Qualities.GetAttribute(7) && !Qualities.GetAttribute(3));
	assert(Qualities.GetVital(1, true) == 23u);
	assert(Qualities.GetVital(1) == 15u);
	assert(Qualities.GetVital(2) == 15u); // The server's 44 stops at the maximum.
	Player.Attributes.Vitals[0].CurrentValue = 12;
	assert(Qualities.GetVital(2) == 12u);
	Player.Attributes.Vitals[0].CurrentValue = 0xFFFFFFFFu;
	assert(Qualities.GetVital(2) == 0u);
	assert(Qualities.GetVital(3) == 19u);
	assert(!Qualities.GetVital(4) && !Qualities.GetVital(5));
	assert(Qualities.GetSkill(44, true) == 62u);
	assert(Qualities.GetSkill(44) == 47u);
	assert(Qualities.GetSkill(49, true) == 14u);
	assert(!Qualities.GetSkill(45));
	// InqSkillLevel (#5697): the trained start (3) and the ranks 20 experience buys (2), no attribute part or bonus.
	assert(Qualities.GetSkillLevel(44) == 5u);
	assert(Qualities.GetSkillLevel(49) == 0u);
}

static void TestRoundingAndTrainingBoundaries()
{
	FPlayerDescriptionQualities Player{};
	Player.WireMask = 0x201;
	Player.Attributes.WireMask = 0x43;
	Player.Attributes.Attributes[0].InitialLevel = 9;
	Player.Attributes.Attributes[1].InitialLevel = 10;
	Player.Attributes.Vitals[0].Attribute.InitialLevel = 5;
	Player.Enchantments.Additive = {
		Modifier(1, 0xa001, 0, -99.0f),
		Modifier(2, 0xa002, 0, -99.0f),
	};
	Player.Enchantments.Vitae = Modifier(666, (1u << 23) | 0x4002u, 0, 0.5f);
	FEnchantmentRegistry Registry;
	Registry.Reset(Player, 0.0);
	FQualityTables Tables{};
	Tables.VitalFormulas[0].Divisor = 1;
	Tables.Skills[1] = {1, {1, 0, 0, 1, 0, 0}};
	Tables.Skills[2] = {1, {0, 0, 0, 0, 0, 0}};
	Tables.Skills[3] = {1, {1, 0, 0, 1, 0, 0}};
	Tables.Skills[4] = {2, {9, 0, 0, 1, 0, 0}};
	Tables.Skills[5] = {1, {1, 0, 0, 1, 0, 0}};
	Tables.SpecializedExperience = {0, 10, 20, 50};
	Player.Skills.Entries[3] = {0, 0, 3, std::numeric_limits<uint32_t>::max() - 2u, 7, 0, 0.0};
	Player.Skills.Entries[4] = {88, 1, 7, 20, 2, 0, 0.0};
	Player.Skills.Entries[5] = {0, 0, 3, 6, 4, 0, 0.0};
	Player.Properties.Integers.Entries[344] = 2;
	const FDerivedQualities Qualities(Player, Registry, Tables);

	assert(Qualities.GetAttribute(1) == 1u);
	assert(Qualities.GetAttribute(2) == 10u);
	assert(Qualities.GetVital(1) == 5u);
	assert(Qualities.GetSkill(1) == 0u); // Exactly 0.5 takes the skill clamp.
	assert(!Qualities.GetSkill(2));
	assert(Qualities.GetSkill(3, true) == 4u);
	assert(Qualities.GetSkill(3) == 6u);
	assert(Qualities.GetSkill(4, true) == 2u);
	assert(Qualities.GetSkill(5, true) == 2u);
}

static void TestBurden()
{
	FPlayerDescriptionQualities Player{};
	FEnchantmentRegistry Registry;
	const FQualityTables Tables{};
	const FDerivedQualities Qualities(Player, Registry, Tables);
	assert(Qualities.GetBurden().Capacity == 1500);

	Player.WireMask = 0x201;
	Player.Attributes.WireMask = 1;
	Player.Attributes.Attributes[0].InitialLevel = 40;
	Player.Enchantments.Additive = {Modifier(1, 0x8001, 1, 10.0f)};
	Registry.Reset(Player, 0.0);
	Player.Properties.Integers.Entries = {{5, 22500}, {230, 9}};
	assert(Qualities.GetBurden().Weight == 22500);
	assert(Qualities.GetBurden().Capacity == 15000);
	assert(Qualities.GetBurden().Load == 1.5f);
	assert(Qualities.GetBurden().MovementMultiplier == 0.5f);
	assert(Qualities.GetBurden().bCanJump);
	Player.Properties.Integers.Entries[5] = 30000;
	assert(Qualities.GetBurden().Load == 2.0f);
	assert(Qualities.GetBurden().MovementMultiplier == 0.0f);
	assert(!Qualities.GetBurden().bCanJump);
	Player.Properties.Integers.Entries[5] = -1;
	Player.Properties.Integers.Entries[230] = -1;
	assert(Qualities.GetBurden().Capacity == 7500);
	assert(Qualities.GetBurden().Load == 0.0f);
	Registry.Reset({}, 0.0);
	Player.Attributes.Attributes[0].InitialLevel = 0;
	assert(Qualities.GetBurden().Capacity == 0);
	assert(Qualities.GetBurden().Load == 3.0f);
}

int main()
{
	TestDerivedValues();
	TestRoundingAndTrainingBoundaries();
	TestBurden();
}
