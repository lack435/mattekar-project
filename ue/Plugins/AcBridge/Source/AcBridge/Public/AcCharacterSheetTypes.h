#pragma once

#include "CoreMinimal.h"
#include "AcCharacterSheetTypes.generated.h"

/**
 * The character pages. Summary is retail's Character Information page (Original View draws it); the native sheet
 * has no Summary tab, as retail's Attributes page carries its header, so it shows Summary as Attributes.
 */
UENUM(BlueprintType)
enum class EAcCharacterSheetTab : uint8
{
	Summary = 0,
	Attributes = 1,
	Skills = 2,
	Augmentations = 3,
	Titles = 4,
	Property = 5,
};

UENUM()
enum class EAcCharacterSheetRowKind : uint8
{
	None = 0,
	Primary = 1,
	Vital = 2,
	Skill = 3,
	Augmentation = 4,
	Title = 8,
};

/** What the Character sheet's header says about the character (UAcCharacterDomain::GetSheetIdentity). */
struct FAcCharacterSheetIdentity
{
	/** The character's name; empty while the world has not named it. */
	FString Name;
	/** Its gender and heritage, then its title, as retail's header ("Male Undead Adventurer"); empty while unknown. */
	FText Description;
	/** "Non-Player Killer", "Player Killer" or "Player Killer Lite"; empty while unknown. */
	FText PlayerKillerStatus;
};
