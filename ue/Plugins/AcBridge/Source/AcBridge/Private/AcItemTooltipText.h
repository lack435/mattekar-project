#pragma once

#include "Internationalization/Text.h"

struct FAcItemDetailExtras;

/**
 * ADR 0046 P3-14c: the item tooltip's words for an appraisal's numbers, as the retail examine panel
 * writes them (re/offsets/item-examine-panel.md section 2): its thresholds and its adjectives, in
 * sentence case. Pure functions, so every threshold edge is tested (Mattekar.UI.Inventory.ItemTooltipText).
 */
namespace AcItemTooltipText
{
	/**
	 * A protection's word for its modifier (retail DamageResistanceToString): None up to 0.0002 either
	 * way, Poor below 0.4, Below average below 0.8, Average below 1.2, Above average below 1.6, Excellent
	 * below 2.0, else Unparalleled (clamped at 2.0); a negative modifier is Harmful.
	 */
	FText ProtectionWord(float Modifier, bool bRetailExamination = false);
	/**
	 * A protection as the tooltip shows it: the word and the armor it amounts to, armor level x modifier
	 * ("Above average (326)"). Original View uses retail capitalization and its numeric zero row.
	 */
	FText Protection(int32 ArmorLevel, float Modifier, bool bRetailExamination = false);
	/** A weapon's speed word for its time (retail WeaponTimeToString): Very fast to Very slow. */
	FText SpeedWord(int32 WeaponTime, bool bRetailExamination = false);
	/** "Average (40)". */
	FText Speed(int32 WeaponTime, bool bRetailExamination = false);
	/** Workmanship 1..10's adjective (retail InqWorkmanshipAdjective), clamped into that range. */
	FText WorkmanshipWord(int32 Workmanship);
	/**
	 * "Flawless (7)"; a salvage bag's averaged workmanship keeps two places ("Flawless (7.25)"), its
	 * word from the average rounded to the nearest whole (retail's _ftol(w + 0.5), #4641). Empty below 1.
	 */
	FText Workmanship(double Workmanship);
	/**
	 * #4641: a missile weapon's range in yards from its maximum velocity, as retail's examine panel works it out
	 * (ShowWeaponAndArmorData 0x4B1EE3): v^2 / 9.8 m, x 1.094 yd/m, at most 85; under 10 rounded up, else
	 * truncated to a multiple of 5.
	 */
	int32 MissileRangeYards(double MaxVelocity);
	/** A multiplier as a whole percentage bonus (retail ModifierToString): 1.12 -> "+12%". */
	FText Bonus(double Multiplier);
	/** A multiplier as a percentage to a tenth (retail SmallModifierToString): 1.15 -> "+15.0%". */
	FText SmallBonus(double Multiplier);
	/** Whether a multiplier's bonus rounds to nothing at a tenth of a percent (the row is left out). */
	bool IsNoBonus(double Multiplier);
	/** A weapon's damage from least to most, max x (1 - variance) to max: "13.5-27" ("27" with no variance). */
	FText DamageRange(int32 MaxDamage, double Variance, bool bRetailExamination = false);
	/** A material's name as the game writes it (STypeInt 131, ACE MaterialType); empty when unknown. */
	FText MaterialName(int32 MaterialType);
	/** A primary attribute's name (1 Strength .. 6 Self); empty when unknown. */
	FText AttributeName(int32 AttributeId);
	/** A vital's name as a wield requirement names it (1 Health, 3 Stamina, 5 Mana); empty when unknown. */
	FText VitalName(int32 VitalId);
	/** A heritage's name (ACE HeritageGroup 1-13) as a race requirement names it; empty when unknown. */
	FText HeritageName(int32 HeritageGroup);
	/** Time left on an enchantment: "42:10 left" (or "1:02:03 left"). */
	FText TimeLeft(double Seconds);
	/**
	 * #3802: a length of time as retail's examine panel writes one (the formatter at 0x566BB0): whole seconds,
	 * each of months (30 days), days, hours and minutes when it is not zero, then the seconds always ("30s",
	 * "1m 30s", "1h 0s", "2d 3h 0s").
	 */
	FText Duration(double Seconds);
	/**
	 * v107 (#1915): an equipment set's name (STypeInt 265) as ItemExamineUI::ShowSet writes it: retail's
	 * own table of ids 4-130 (re/offsets/item-examine-panel.md section 5); empty for an id it lacks.
	 */
	FText SetName(int32 SetId);
	/**
	 * The ratings line's words in retail's order and labels ("Dam 3, Crit 2, Heal Boost 1"): each
	 * present rating but Vitality (its own line). Empty when there is none.
	 */
	FText Ratings(const FAcItemDetailExtras& Extras);
	/** Retail's "1 point per 12 seconds" (the mana rate's seconds per point). */
	FText ManaCostPerSeconds(int32 Seconds);
	/** The imbue words (STypeInt 179 and 303-306 ORed) in retail's order and words; empty for none. */
	FText ImbueWords(uint32 ImbuedEffects);
	/**
	 * The full-detail Properties words, in retail's order: Unenchantable,
	 * Attuned, Bonded (or Dropped on Death / Destroyed on Death), Retained, Ivoryable, Dyeable, then
	 * "Rare #N". The tooltip can include "Cannot be sold" here; the retail page prints that separately.
	 */
	FText Properties(const FAcItemDetailExtras& Extras, bool bIncludeCannotBeSold = true);
}
