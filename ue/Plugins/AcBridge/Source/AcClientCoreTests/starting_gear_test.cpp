#include "AcCore/AcStartingGear.h"

#include <algorithm>
#include <cassert>

using AcCore::ChooseStartingArms;
using AcCore::DescribeSkillGear;
using AcCore::FStartingArms;
using AcCore::FStartingItem;
using AcCore::IsOlderWeaponSkill;
using AcCore::ListStartingGear;

static bool Holds(const std::vector<FStartingItem>& Gear, uint32_t WeenieClassId)
{
	return std::count_if(Gear.begin(), Gear.end(),
		[WeenieClassId](const FStartingItem& Item) { return Item.WeenieClassId == WeenieClassId; }) == 1;
}

int main()
{
	constexpr uint32_t Aluvian = 1;
	constexpr uint32_t Gharundim = 2;
	constexpr uint32_t Olthoi = 12;

	// The Bow Hunter, as one made on an ACE server had it: shield and magic trained, missile and finesse specialized.
	const std::vector<uint32_t> HunterTrained{32, 48};
	const std::vector<uint32_t> HunterSpecialized{47, 46, 14, 6};
	std::vector<uint32_t> Hunter = HunterTrained;
	Hunter.insert(Hunter.end(), HunterSpecialized.begin(), HunterSpecialized.end());
	const std::vector<FStartingItem> Gear = ListStartingGear(Aluvian, Hunter);
	assert(Gear.size() == 6 && Holds(Gear, 12741) && Holds(Gear, 31717) && Holds(Gear, 45537) && Holds(Gear, 93) &&
		Holds(Gear, 12748) && Holds(Gear, 15269));
	assert(Gear[0].WeenieClassId == 12741 && Gear[1].Count == 250);
	FStartingArms Arms = ChooseStartingArms(Aluvian, HunterTrained, HunterSpecialized);
	assert(Arms.WeaponClassId == 12741 && !Arms.bShield && Arms.Style == 0x8000003F && Arms.AmmunitionClassId == 31717);

	// Another people's weapon for the same skills.
	assert(Holds(ListStartingGear(Gharundim, Hunter), 12746));
	assert(ChooseStartingArms(Gharundim, HunterTrained, HunterSpecialized).WeaponClassId == 12746);

	// A specialized skill comes before a trained one, and a shield goes with a one-handed weapon.
	Arms = ChooseStartingArms(Aluvian, {47, 21}, {44, 48, 6});
	assert(Arms.WeaponClassId == 12739 && Arms.bShield && Arms.Style == 0x80000040);
	Arms = ChooseStartingArms(Aluvian, {48}, {41});
	assert(Arms.WeaponClassId == 41512 && !Arms.bShield);

	// One wand for all the schools, a focus for each.
	const std::vector<FStartingItem> Mage = ListStartingGear(Aluvian, {33, 34});
	assert(Mage.size() == 3 && Holds(Mage, 12748) && Holds(Mage, 15270) && Holds(Mage, 15271));

	// The older weapon skills, as Dark Destiny's Bow Hunter trains them: the bow comes before Item Enchantment's wand.
	Arms = ChooseStartingArms(Aluvian, {14, 2, 32, 6}, {});
	assert(Arms.WeaponClassId == 12741 && !Arms.bShield && Arms.Style == 0x8000003F && Arms.AmmunitionClassId == 31717);
	// Each has a weapon of its kind, the same for every people: axe, bow, crossbow, dagger, mace, spear, staff, sword, atlatl,
	// cestus.
	const uint32_t Older[][3] = {{1, 45534, 0x8000003E}, {2, 12741, 0x8000003F}, {3, 12749, 0x80000041}, {4, 45538, 0x8000003E},
		{5, 12744, 0x8000003E}, {9, 45546, 0x8000003E}, {10, 45550, 0x8000003E}, {11, 45553, 0x8000003E},
		{12, 12746, 0x8000013B}, {13, 12742, 0x8000003C}};
	for (const uint32_t (&Skill)[3] : Older)
	{
		for (const uint32_t Heritage : {Aluvian, Gharundim})
		{
			Arms = ChooseStartingArms(Heritage, {34, Skill[0]}, {});
			assert(IsOlderWeaponSkill(Skill[0]) && Arms.WeaponClassId == Skill[1] && Arms.Style == Skill[2]);
			const uint32_t Ammunition = Skill[1] == 12741 ? 31717 : Skill[1] == 12749 ? 31716 : Skill[1] == 12746 ? 31715 : 0;
			assert(Arms.AmmunitionClassId == Ammunition);
		}
		// ACE's list knows nothing of them.
		assert(ListStartingGear(Aluvian, {Skill[0]}).empty());
	}
	// A specialized school still comes before a trained weapon, and the shield goes with a one-handed one.
	assert(ChooseStartingArms(Aluvian, {2}, {34}).WeaponClassId == 12748);
	Arms = ChooseStartingArms(Aluvian, {48}, {11});
	assert(Arms.WeaponClassId == 45553 && Arms.bShield && Arms.Style == 0x80000040);
	// A weapon skill without a weapon here leaves the hands empty and the figure relaxed rather than holding a lesser skill's.
	for (const std::vector<uint32_t>& Other : {std::vector<uint32_t>{}, {32}, {34, 48}, {2}})
	{
		Arms = ChooseStartingArms(Aluvian, Other, {8});
		assert(Arms.WeaponClassId == 0 && !Arms.bShield && Arms.Style == 0);
	}
	Arms = ChooseStartingArms(Aluvian, {8, 34}, {6});
	assert(Arms.WeaponClassId == 0 && Arms.Style == 0);
	// Below a specialized skill that has one, or beside a weapon that has one, it changes nothing.
	assert(ChooseStartingArms(Aluvian, {8}, {34}).WeaponClassId == 12748);
	assert(ChooseStartingArms(Aluvian, {8, 2}, {}).WeaponClassId == 12741);
	assert(IsOlderWeaponSkill(8) && !IsOlderWeaponSkill(6) && !IsOlderWeaponSkill(7) && !IsOlderWeaponSkill(47));

	// One skill's gear, as the end of a sentence.
	assert(DescribeSkillGear(Aluvian, 47) == "a Training Shortbow and 250 Arrows");
	assert(DescribeSkillGear(Aluvian, 34) == "a Training Wand and Foci of Strife");
	assert(DescribeSkillGear(Aluvian, 37) == "Fletching Supplies" && DescribeSkillGear(Aluvian, 6).empty());

	// Nothing chosen, and a people that carries nothing.
	assert(ListStartingGear(Aluvian, {}).empty() && ChooseStartingArms(Aluvian, {6}, {}).WeaponClassId == 0);
	assert(ListStartingGear(Olthoi, Hunter).empty() && ChooseStartingArms(Olthoi, HunterTrained, {}).WeaponClassId == 0);
	return 0;
}
