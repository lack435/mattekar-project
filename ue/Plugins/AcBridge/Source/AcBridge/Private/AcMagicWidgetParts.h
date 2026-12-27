#pragma once

#include "AcLayoutProfileStore.h"
#include "AcMagicModel.h"
#include "Kit/AcUiKitTypes.h"

/**
 * The Magic window's shared vocabulary (AcMagicWidget.cpp builds the window, AcMagicWidgetLists.cpp
 * fills it): the words for a school and a level, the list columns, and a time left.
 */
namespace AcMagicWidgetParts
{
	/** The spell list's columns: icon, name (shares the width, ellipsis), school, level. */
	enum ESpellColumn : int32 { SpellIcon = 0, SpellName, SpellSchool, SpellLevel, SpellColumnCount };
	/** The effect list's columns: icon, name (shares the width, ellipsis), time left (right). */
	enum EEffectColumn : int32 { EffectIcon = 0, EffectName, EffectRemaining, EffectColumnCount };

	/** Schools 1..5 (War, Life, Item, Creature, Void) and levels 1..8, as the filters list them. */
	inline constexpr int32 SchoolCount = 5;
	inline constexpr int32 LevelCount = 8;

	/**
	 * #9857: whether Spell passes Filter, decided from its spell-table flags (bHelpful / Bitfield) and target mask
	 * (TargetType), never from its English name. Helpful player-gear enchantments (Impenetrability, banes, weapon
	 * and caster buffs that redirect to worn armor or wielded gear when cast on a player) match both Self and Other.
	 */
	bool MatchesSpellTargetFilter(const FAcMagicSpellValue& Spell, EAcSpellTargetFilter Filter);

	TArray<FAcUiListColumn> SpellColumns();
	TArray<FAcUiListColumn> EffectColumns();
	/** A school's name ("Creature"); an unknown school reads "Other". */
	FText SchoolText(int32 School);
	/** A level as the game writes it, in Roman numerals ("VII"); an unknown level as its number. */
	FText LevelText(int32 Level);
	/** Time left as a clock: 42:07, or 1:23:45 past an hour. */
	FText DurationText(float Seconds);
	/** An effect's kind in the player's words: Beneficial, Harmful, or Neither helpful nor harmful. */
	FText EffectKindText(EAcMagicEffectClassification Classification);
	/**
	 * The line under an effect's name (the Effects detail, a HUD pin's tooltip): its kind, and for a timed
	 * effect its time left ("Beneficial, 12:34 left").
	 */
	FText EffectMetaText(EAcMagicEffectClassification Classification, bool bTimed, float RemainingSeconds);
}
