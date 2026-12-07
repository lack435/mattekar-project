#pragma once

#include "Containers/ArrayView.h"
#include "Internationalization/Text.h"
#include "Kit/AcUiRichTooltip.h"

/** #2624: what the character's level progress can say. */
enum class EAcExperienceState : uint8
{
	/** The level's place in the level table is not known (no table, or a level outside it). */
	Unknown,
	/** Part of the way through a level that has a next one. */
	Progress,
	/** The table's last level: nothing follows it. */
	HighestLevel,
};

/**
 * #2624: where the character stands in its level, from its level, total XP and the client's level table
 * (the DAT's XpTable, CharacterLevelXPList: the total XP each level begins at, exported by datpipe into
 * character_definitions_v1.json's level_thresholds). Shared by the HUD's experience bar and the Character
 * sheet's level meter, so the two always agree.
 */
struct FAcExperienceProgress
{
	EAcExperienceState State = EAcExperienceState::Unknown;
	int32 Level = 0;
	int64 TotalXp = 0;
	int64 AvailableXp = 0;
	/** Progress: the XP earned since this level began (0 to RequiredThisLevel). */
	int64 EarnedThisLevel = 0;
	/** Progress: the XP between this level's start and the next's. */
	int64 RequiredThisLevel = 0;
	/** Progress: the XP still needed for the next level. */
	int64 Remaining = 0;
	/** The share filled: EarnedThisLevel of RequiredThisLevel (0 to 1); 1 at the highest level; 0 unknown. */
	double Fraction = 0.0;
};

namespace AcExperienceProgress
{
	/** Pure: Level's progress at TotalXp against Thresholds (each level's starting total, by level). */
	FAcExperienceProgress Compute(int32 Level, int64 TotalXp, int64 AvailableXp, TConstArrayView<int64> Thresholds);

	/**
	 * Fraction as a percentage with one decimal, rounded toward zero ("61.7%"), so a level never reads
	 * "100.0%" before it is reached.
	 */
	FText FormatPercent(double Fraction);

	/**
	 * The experience bar's tooltip, in the Character sheet's words: "Level N", then "Earned this level"
	 * ("X of Y (Z%)") and "XP to level N+1" (or the highest level, or that the next isn't known), then
	 * "Total XP" and "Unassigned XP", every number exact with grouped digits.
	 */
	FAcUiRichTooltipContent BuildTooltip(const FAcExperienceProgress& Progress);
}
