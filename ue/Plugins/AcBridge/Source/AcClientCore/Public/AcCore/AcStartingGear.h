#pragma once

#include "AcCore/AcCoreApi.h"

#include <cstdint>
#include <string>
#include <vector>

namespace AcCore
{
	/** Something a new character has in the pack. */
	struct FStartingItem
	{
		uint32_t WeenieClassId = 0;
		const char* Name = "";
		uint32_t IconId = 0;
		uint32_t Count = 1;
	};

	/** What a character fights with: the weapon in the right hand (a bow: the left) and a shield beside it. */
	struct FStartingArms
	{
		/** 0: empty hands. */
		uint32_t WeaponClassId = 0;
		bool bShield = false;
		/** The combat style retail stands ready in with these in hand (0x8000003C...). */
		uint32_t Style = 0;
		/** What is ready to shoot with a bow, a crossbow or an atlatl; else 0. Without it the server lets nobody stand
		 *  in Style, and in peace it is in the pack. */
		uint32_t AmmunitionClassId = 0;
	};

	inline constexpr uint32_t StartingShieldClassId = 93;

	/**
	 * What ACE gives a new character for its trained skills, as its starter gear list comes: a server can give other things,
	 * and one that is not ACE does. Without what everybody gets (money, bread, a letter) and what a spell uses up. Empty
	 * for the Olthoi, who carry nothing.
	 */
	AC_CORE_API std::vector<FStartingItem> ListStartingGear(uint32_t Heritage, const std::vector<uint32_t>& TrainedSkills);

	/**
	 * The arms of that gear the character would reach for: a specialized skill's before a trained one's. An older weapon
	 * skill has one of ACE's weapons of its kind, whatever its server gives. Empty hands with no skill that gives a weapon,
	 * and with a weapon skill that has none here.
	 */
	AC_CORE_API FStartingArms ChooseStartingArms(uint32_t Heritage, const std::vector<uint32_t>& TrainedSkills,
		const std::vector<uint32_t>& SpecializedSkills);

	/** One of the weapon skills (Bow, Sword) that Heavy, Light, Finesse and Missile Weapons replaced. ACE's starter gear knows
	 *  nothing of them, so a server that offers them gives its own. */
	AC_CORE_API bool IsOlderWeaponSkill(uint32_t Skill);

	/** What that gear holds for one trained skill, to end a sentence with: "a Training Shortbow and 250 Arrows". Empty for
	 *  nothing. */
	AC_CORE_API std::string DescribeSkillGear(uint32_t Heritage, uint32_t Skill);
}
