#pragma once

#include "AcBridgeReaderTypes.h"

struct FAcCharacterCatalogEntry;

/**
 * The character creator's skills page (#2155), pure over a skill's catalog definition (ADR 0018) and the
 * presented draft: the score retail's creator shows (CharGenState_GetSkillScore) and the section a skill
 * sits in. A score is a prediction: the client's echo carries none.
 *
 * Skill levels follow the proposal: 0 unavailable, 1 untrained, 2 trained, 3 specialized.
 */
namespace AcPreWorldCreationSkills
{
	/** The skills page's sections, in retail's order; Hidden for a skill the creator does not offer. */
	enum class ESection : uint8
	{
		Specialized,
		Trained,
		UseableUntrained,
		UnuseableUntrained,
		Hidden,
	};

	/** What a skill is for, as the creator over its scene groups them (#9476). */
	enum class EGroup : uint8
	{
		Weapons,
		Defense,
		Magic,
		Crafts,
		Everyday,
		Count,
	};

	/** Everyday for a skill it does not know. */
	EGroup SkillGroup(uint32 SkillId);

	/** What training adds to a skill's score (retail's +5), and specializing (+10). */
	constexpr int32 TrainedBonus = 5;
	constexpr int32 SpecializedBonus = 10;

	/** The bonus a level adds: TrainedBonus trained, SpecializedBonus specialized, else nothing. */
	int32 LevelBonus(uint32 Level);

	/**
	 * A formula's attribute selector (1 Strength, 2 Endurance, 3 Quickness, 4 Coordination, 5 Focus, 6 Self)
	 * as an index into the proposal's attributes (Strength, Endurance, Coordination, Quickness, Focus, Self);
	 * INDEX_NONE for any other selector.
	 */
	int32 AttributeIndex(uint32 Selector);

	/**
	 * The skill's score in Draft: 0 with no definition, a zero divisor, or a level below the skill's
	 * MinimumLevel; else floor((x * A1 + y * A2 + w) / z + 0.5) plus the level's bonus.
	 */
	int32 SkillScore(const FAcCharacterCatalogEntry* Definition, const AcPreWorldCreationProposal& Draft, uint32 SkillId);

	/** The section of a skill at Level whose MinimumLevel is this: 1 is useable untrained below 2. */
	ESection SkillSection(uint32 Level, uint32 MinimumLevel);
}
