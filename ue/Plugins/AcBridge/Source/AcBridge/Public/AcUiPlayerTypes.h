#pragma once

#include "Containers/UnrealString.h"
#include "UObject/ObjectMacros.h"
#include "AcUiPlayerTypes.generated.h"

/**
 * What UAcUiPlayer hands to mods. These are published (docs/ui-mods.md): fields are only ever added, and a mod must
 * not have to know the internal models they are filled from.
 */

/** One enchantment on the player. A spell can be on the player more than once (in layers); each layer is an entry. */
USTRUCT(BlueprintType)
struct FAcUiEffect
{
	GENERATED_BODY()

	/** This enchantment's own id, unique among the player's effects: spell and layer. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int64 EffectId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int64 SpellId = 0;
	/** Who or what put it there: a caster, or the item that sustains it. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int64 SourceIid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") FString Name;
	/** Effects of one category do not add up: the one with the highest Power is in force. 0 when unknown. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int64 Category = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int32 Power = 0;
	/** Neither is set when the client does not know which it is. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") bool bHelpful = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") bool bHarmful = false;
	/** It runs out by itself; the two times below are only set for such an effect. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") bool bTimed = false;
	/** It lasts as long as SourceIid sustains it (a worn item's spell). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") bool bSustained = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") float DurationSeconds = 0.0f;
	/** Time left when GetActiveEffects was called; never below 0. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") float RemainingSeconds = 0.0f;
};

USTRUCT(BlueprintType)
struct FAcUiSpell
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int64 SpellId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") FString Description;
	/** The player has learned it. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") bool bKnown = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") bool bHelpful = false;
	/** It is always cast on the caster, whatever is selected. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") bool bSelfTargeted = false;
	/** The spell's level, 1 to 8 (I to VIII); 0 when unknown. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int32 Level = 0;
	/** 1 War, 2 Life, 3 Item, 4 Creature, 5 Void; 0 when unknown. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int32 School = 0;
	/** The same as an effect's: every level of a spell line shares it. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int64 Category = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int32 Power = 0;
	/** Before the caster's mana conversion. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int32 BaseMana = 0;
	/** How long its enchantment lasts; 0 for a spell that leaves none. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") float DurationSeconds = 0.0f;
	/** The game's item type mask of what it can be cast on (0x10 a creature); 0 when it needs no target. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int64 TargetType = 0;
};

/** An attribute, or a vital's maximum. */
USTRUCT(BlueprintType)
struct FAcUiStat
{
	GENERATED_BODY()

	/**
	 * An attribute: 1 Strength, 2 Endurance, 3 Quickness, 4 Coordination, 5 Focus, 6 Self. A vital: 1 Health,
	 * 3 Stamina, 5 Mana.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int32 Id = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int32 BaseValue = 0;
	/** With the player's enchantments and vitae. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int32 EffectiveValue = 0;
};

UENUM(BlueprintType)
enum class EAcUiSkillTraining : uint8
{
	/** Untrained, and it cannot be used until it is trained. */
	Unusable,
	Untrained,
	Trained,
	Specialized
};

USTRUCT(BlueprintType)
struct FAcUiSkill
{
	GENERATED_BODY()

	/** The game's skill id (31 Creature Enchantment, 32 Item Enchantment, 33 Life Magic, 34 War Magic). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int32 Id = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") FString Name;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int32 BaseValue = 0;
	/** With the player's enchantments and vitae. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int32 EffectiveValue = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") EAcUiSkillTraining Training = EAcUiSkillTraining::Unusable;
};

/** An item the player owns, in a pack or worn. */
USTRUCT(BlueprintType)
struct FAcUiItem
{
	GENERATED_BODY()

	/** This item's id, for the actions. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int64 Iid = 0;
	/** The kind of item: the same for every item of that kind on one server. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int64 Wcid = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") FString Name;
	/** The game's item type mask: 0x1 melee weapon, 0x100 missile weapon, 0x8000 caster (wand, staff, orb). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int64 ItemType = 0;
	/** The pack that holds it, or the player for one in the main pack or worn. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int64 ContainerIid = 0;
	/** It is a pack itself. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") bool bContainer = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") bool bEquipped = false;
	/** The game's equip location masks: where it is worn now (0 for nowhere), and where it can be. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int64 EquippedLocation = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int64 EquipLocations = 0;
	/** 1 for an item that does not stack. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int32 StackSize = 1;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int32 MaxStackSize = 1;
	/** Uses left (a kit's, a key's); MaxUses 0 for an item that has none. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int32 Uses = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int32 MaxUses = 0;
};

UENUM(BlueprintType)
enum class EAcUiCombatMode : uint8
{
	Unknown,
	Peace,
	Melee,
	Missile,
	Magic
};

/** What the player is doing, for a mod that acts for them. */
USTRUCT(BlueprintType)
struct FAcUiPlayerActivity
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") EAcUiCombatMode CombatMode = EAcUiCombatMode::Unknown;
	/** The mode a change is on its way to; Unknown when none is. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") EAcUiCombatMode RequestedCombatMode = EAcUiCombatMode::Unknown;
	/** The client can tell casts: when false, bCasting stays false and OnCastEnded never comes. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") bool bCastingKnown = false;
	/** A cast was asked for and has not ended. Another one now may be refused as too busy. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") bool bCasting = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int64 CastingSpellId = 0;
	/** An item is being equipped, moved or used: the item actions are refused until it is done. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") bool bItemActionPending = false;
};

UENUM(BlueprintType)
enum class EAcUiCastOutcome : uint8
{
	/** The server never said. */
	Unknown,
	Succeeded,
	Fizzled,
	/** Not cast: no mana or components, no valid target, too busy, the wrong combat mode, broken off. */
	Refused
};

USTRUCT(BlueprintType)
struct FAcUiCastResult
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") int64 SpellId = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") EAcUiCastOutcome Outcome = EAcUiCastOutcome::Unknown;
	/** Why it was refused, in words for the player; may be empty. Display only: the words may change. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|UI|Player") FString Message;
};
