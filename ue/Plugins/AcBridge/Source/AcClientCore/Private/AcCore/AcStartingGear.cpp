#include "AcCore/AcStartingGear.h"

#include <algorithm>
#include <iterator>

namespace AcCore
{
	namespace
	{
		struct FArm
		{
			FStartingItem Item;
			uint32_t Style;
		};
	}

	constexpr uint32_t HandCombat = 0x8000003C;
	constexpr uint32_t SwordCombat = 0x8000003E;
	constexpr uint32_t SwordShieldCombat = 0x80000040;
	constexpr uint32_t TwoHandedCombat = 0x80000044;
	constexpr uint32_t MagicStyle = 0x80000049;
	constexpr uint32_t BowNoAmmo = 0x800000E8;
	constexpr uint32_t CrossbowNoAmmo = 0x800000E9;
	constexpr uint32_t AtlatlCombat = 0x8000013B;

	// The weapon skills before the 2012 ones, which servers with older or their own rules still have.
	constexpr uint32_t Axe = 1;
	constexpr uint32_t Bow = 2;
	constexpr uint32_t CrossbowSkill = 3;
	constexpr uint32_t DaggerSkill = 4;
	constexpr uint32_t MaceSkill = 5;
	constexpr uint32_t Sling = 8;
	constexpr uint32_t SpearSkill = 9;
	constexpr uint32_t StaffSkill = 10;
	constexpr uint32_t Sword = 11;
	constexpr uint32_t ThrownWeapons = 12;
	constexpr uint32_t UnarmedCombat = 13;

	constexpr uint32_t Healing = 21;
	constexpr uint32_t Lockpick = 23;
	constexpr uint32_t CreatureEnchantment = 31;
	constexpr uint32_t ItemEnchantment = 32;
	constexpr uint32_t LifeMagic = 33;
	constexpr uint32_t WarMagic = 34;
	constexpr uint32_t Fletching = 37;
	constexpr uint32_t Alchemy = 38;
	constexpr uint32_t Cooking = 39;
	constexpr uint32_t TwoHanded = 41;
	constexpr uint32_t VoidMagic = 43;
	constexpr uint32_t HeavyWeapons = 44;
	constexpr uint32_t LightWeapons = 45;
	constexpr uint32_t FinesseWeapons = 46;
	constexpr uint32_t MissileWeapons = 47;
	constexpr uint32_t Shield = 48;
	constexpr uint32_t Summoning = 54;

	/** Aluvian to Undead (heritages 1 to 11); the Olthoi after them have hands for none of this. */
	constexpr uint32_t ArmedHeritages = 11;

	static const FArm Dirk{{12739, "Training Dirk", 0x060015D4}, SwordCombat};
	static const FArm Stick{{12743, "Training Stick", 0x060060EA}, SwordCombat};
	static const FArm Cestus{{12742, "Training Cestus", 0x06001A49}, HandCombat};
	static const FArm Ken{{12747, "Training Ken", 0x06001660}, SwordCombat};
	static const FArm Mace{{12744, "Training Mace", 0x06001624}, SwordCombat};
	static const FArm Trident{{12745, "Training Trident", 0x06001D46}, SwordCombat};
	static const FArm BattleAxe{{12740, "Training Battle Axe", 0x06001642}, SwordCombat};
	static const FArm Dagger{{45538, "Training Dagger", 0x060015D4}, SwordCombat};
	static const FArm Staff{{45550, "Training Staff", 0x060016B1}, SwordCombat};
	static const FArm Knuckles{{45558, "Training Knuckles", 0x06005CB2}, HandCombat};
	static const FArm BroadSword{{45554, "Training Broad Sword", 0x06001660}, SwordCombat};
	static const FArm Club{{45542, "Training Club", 0x060015B7}, SwordCombat};
	static const FArm Spear{{45546, "Training Spear", 0x0600164D}, SwordCombat};
	static const FArm HandAxe{{45534, "Training Hand Axe", 0x06001B11}, SwordCombat};
	static const FArm Knife{{45537, "Training Knife", 0x0600161A}, SwordCombat};
	static const FArm Bastone{{45549, "Training Bastone", 0x06005CA8}, SwordCombat};
	static const FArm Handwraps{{45557, "Training Handwraps", 0x06007154}, HandCombat};
	static const FArm ShortSword{{45553, "Training Short Sword", 0x06001674}, SwordCombat};
	static const FArm Dabus{{45541, "Training Dabus", 0x060015CA}, SwordCombat};
	static const FArm Budiaq{{45545, "Training Budiaq", 0x06001656}, SwordCombat};
	static const FArm Tungi{{45533, "Training Tungi", 0x06001688}, SwordCombat};
	static const FArm Shortbow{{12741, "Training Shortbow", 0x06001599}, BowNoAmmo};
	static const FArm Atlatl{{12746, "Training Atlatl", 0x06002374}, AtlatlCombat};
	static const FArm Crossbow{{12749, "Light Training Crossbow", 0x060015AD}, CrossbowNoAmmo};
	static const FArm Spadone{{41512, "Training Spadone", 0x06006B80}, TwoHandedCombat};
	static const FArm Wand{{12748, "Training Wand", 0x06002A3C}, MagicStyle};

	/** By heritage: Aluvian, Gharu'ndim, Sho, Viamontian, Umbraen, Gear Knight, Tumerok, Lugian, Empyrean, Penumbraen, Undead. */
	static const FArm* const Heavy[ArmedHeritages] = {
		&Dirk, &Stick, &Cestus, &Ken, &Cestus, &Mace, &Trident, &BattleAxe, &Ken, &Cestus, &BattleAxe};
	static const FArm* const Light[ArmedHeritages] = {
		&Dagger, &Staff, &Knuckles, &BroadSword, &Knuckles, &Club, &Spear, &HandAxe, &BroadSword, &Knuckles, &HandAxe};
	static const FArm* const Finesse[ArmedHeritages] = {
		&Knife, &Bastone, &Handwraps, &ShortSword, &Handwraps, &Dabus, &Budiaq, &Tungi, &ShortSword, &Handwraps, &Tungi};
	static const FArm* const Missile[ArmedHeritages] = {
		&Shortbow, &Atlatl, &Shortbow, &Crossbow, &Crossbow, &Crossbow, &Atlatl, &Atlatl, &Shortbow, &Crossbow, &Atlatl};

	/** The skills that give something to fight with, the one to reach for first at the front. */
	constexpr uint32_t WeaponSkills[] = {MissileWeapons, TwoHanded, HeavyWeapons, FinesseWeapons, LightWeapons};
	constexpr uint32_t OlderWeaponSkills[] = {Bow, CrossbowSkill, ThrownWeapons, Sword, Axe, MaceSkill, SpearSkill, StaffSkill,
		DaggerSkill, UnarmedCombat};
	constexpr uint32_t MagicSkills[] = {WarMagic, VoidMagic, LifeMagic, CreatureEnchantment, ItemEnchantment};

	static bool HasSkill(const std::vector<uint32_t>& Skills, uint32_t Skill)
	{
		return std::find(Skills.begin(), Skills.end(), Skill) != Skills.end();
	}

	static const FArm* FindArm(uint32_t Heritage, uint32_t Skill)
	{
		if (Heritage < 1 || Heritage > ArmedHeritages)
		{
			return nullptr;
		}
		switch (Skill)
		{
		case MissileWeapons: return Missile[Heritage - 1];
		case TwoHanded: return &Spadone;
		case HeavyWeapons: return Heavy[Heritage - 1];
		case FinesseWeapons: return Finesse[Heritage - 1];
		case LightWeapons: return Light[Heritage - 1];
		// What a server gives for these is its own, but it is a weapon of the kind.
		case Bow: return &Shortbow;
		case CrossbowSkill: return &Crossbow;
		case ThrownWeapons: return &Atlatl;
		case Sword: return &ShortSword;
		case Axe: return &HandAxe;
		case MaceSkill: return &Mace;
		case SpearSkill: return &Spear;
		case StaffSkill: return &Staff;
		case DaggerSkill: return &Dagger;
		case UnarmedCombat: return &Cestus;
		case WarMagic:
		case VoidMagic:
		case LifeMagic:
		case CreatureEnchantment:
		case ItemEnchantment: return &Wand;
		default: return nullptr;
		}
	}

	static void AddOther(uint32_t Skill, const FArm* Arm, std::vector<FStartingItem>& Out)
	{
		switch (Skill)
		{
		case MissileWeapons:
			Out.push_back(Arm == &Shortbow ? FStartingItem{31717, "Arrows", 0x060010E6, 250}
				: Arm == &Atlatl ? FStartingItem{31715, "Atlatl Darts", 0x06002375, 250}
				: FStartingItem{31716, "Quarrels", 0x060010C0, 250});
			break;
		case Shield: Out.push_back({StartingShieldClassId, "Round Shield", 0x060013FF}); break;
		case CreatureEnchantment: Out.push_back({15268, "Foci of Enchantment", 0x0600207C}); break;
		case ItemEnchantment: Out.push_back({15269, "Foci of Artifice", 0x06001F97}); break;
		case LifeMagic: Out.push_back({15270, "Foci of Verdancy", 0x060020C3}); break;
		case WarMagic: Out.push_back({15271, "Foci of Strife", 0x06001F64}); break;
		case VoidMagic: Out.push_back({43173, "Foci of Shadow", 0x06001F64}); break;
		case Summoning: Out.push_back({48886, "Mud Golem Essence", 0x0600741F}); break;
		case Healing: Out.push_back({628, "Handy Healing Kit", 0x060032EF}); break;
		case Lockpick: Out.push_back({511, "Crude Lockpick", 0x06001D67}); break;
		case Fletching: Out.push_back({4585, "Fletching Supplies", 0x06001A3F}); break;
		case Alchemy: Out.push_back({4751, "Mortar and Pestle", 0x06001AA4}); break;
		case Cooking: Out.push_back({4761, "Cooking Supplies", 0x06001A07}); break;
		default: break;
		}
	}

	std::vector<FStartingItem> ListStartingGear(uint32_t Heritage, const std::vector<uint32_t>& TrainedSkills)
	{
		std::vector<FStartingItem> Gear;
		if (Heritage < 1 || Heritage > ArmedHeritages)
		{
			return Gear;
		}
		// The arms first, each with its ammunition; a wand comes once, however many schools it is for.
		for (const uint32_t Skill : WeaponSkills)
		{
			if (const FArm* Arm = HasSkill(TrainedSkills, Skill) ? FindArm(Heritage, Skill) : nullptr)
			{
				Gear.push_back(Arm->Item);
				if (Skill == MissileWeapons)
				{
					AddOther(Skill, Arm, Gear);
				}
			}
		}
		if (std::any_of(std::begin(MagicSkills), std::end(MagicSkills),
			[&TrainedSkills](uint32_t Skill) { return HasSkill(TrainedSkills, Skill); }))
		{
			Gear.push_back(Wand.Item);
		}
		for (const uint32_t Skill : {Shield, WarMagic, VoidMagic, LifeMagic, CreatureEnchantment, ItemEnchantment, Summoning,
			Healing, Lockpick, Fletching, Alchemy, Cooking})
		{
			if (HasSkill(TrainedSkills, Skill))
			{
				AddOther(Skill, nullptr, Gear);
			}
		}
		return Gear;
	}

	std::string DescribeSkillGear(uint32_t Heritage, uint32_t Skill)
	{
		std::string Words;
		for (const FStartingItem& Item : ListStartingGear(Heritage, {Skill}))
		{
			std::string Name(Item.Name);
			// Foci and supplies are several things already.
			const bool bSeveral = Name.rfind("Foci", 0) == 0 || Name.back() == 's';
			if (Item.Count > 1)
			{
				Name = std::to_string(Item.Count) + " " + Name;
			}
			else if (!bSeveral)
			{
				Name = (std::string("AEIOU").find(Name[0]) == std::string::npos ? "a " : "an ") + Name;
			}
			Words += Words.empty() ? Name : " and " + Name;
		}
		return Words;
	}

	bool IsOlderWeaponSkill(uint32_t Skill)
	{
		return Skill == Sling || std::find(std::begin(OlderWeaponSkills), std::end(OlderWeaponSkills), Skill) !=
			std::end(OlderWeaponSkills);
	}

	/** The arm of the first of Candidates that Skills has. */
	template <size_t Count>
	static const FArm* FindFirstArm(uint32_t Heritage, const std::vector<uint32_t>& Skills, const uint32_t (&Candidates)[Count])
	{
		for (const uint32_t Skill : Candidates)
		{
			if (const FArm* Arm = HasSkill(Skills, Skill) ? FindArm(Heritage, Skill) : nullptr)
			{
				return Arm;
			}
		}
		return nullptr;
	}

	FStartingArms ChooseStartingArms(uint32_t Heritage, const std::vector<uint32_t>& TrainedSkills,
		const std::vector<uint32_t>& SpecializedSkills)
	{
		FStartingArms Arms;
		const bool bShield = HasSkill(TrainedSkills, Shield) || HasSkill(SpecializedSkills, Shield);
		for (const std::vector<uint32_t>* Skills : {&SpecializedSkills, &TrainedSkills})
		{
			const FArm* Arm = FindFirstArm(Heritage, *Skills, WeaponSkills);
			Arm = Arm ? Arm : FindFirstArm(Heritage, *Skills, OlderWeaponSkills);
			// The one weapon skill there is no weapon here for: rather nothing in hand than the wrong thing.
			if (!Arm && HasSkill(*Skills, Sling))
			{
				return Arms;
			}
			Arm = Arm ? Arm : FindFirstArm(Heritage, *Skills, MagicSkills);
			if (Arm)
			{
				Arms.WeaponClassId = Arm->Item.WeenieClassId;
				// The other hand is free beside a one-handed weapon alone.
				Arms.bShield = bShield && Arm->Style == SwordCombat;
				Arms.Style = Arms.bShield ? SwordShieldCombat : Arm->Style;
				return Arms;
			}
		}
		return Arms;
	}
}
