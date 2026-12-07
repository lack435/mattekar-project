#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"

struct FAcMagicSpellValue;

/**
 * The order the Spellbook lists the learned spells in: by spell line, each line's spells by level, so the levels a line
 * renames (Icy Torment is Frost Bolt VII, Incantation of Frost Bolt its VIII) sit with the rest of it rather than
 * wherever their names fall. Stateless: the Magic model arranges each snapshot's spells once.
 *
 * A line is the spells that share a category, an icon and the self and fellowship flags (Strength Self and Strength
 * Other share a category, the fellowship wards a ward's icon) and, where a spell's name says its line, that line: a
 * spell whose name says none joins the line its group's names say most often.
 */
namespace AcMagicSpellOrder
{
	/**
	 * The line a spell's own name says: "Frost Bolt" for "Frost Bolt VI" and "Incantation of Frost Bolt", "Strength
	 * Other" for "Strength Other Incantation". Empty when the name says none (Icy Torment).
	 */
	FString LineNameFromSpellName(const FString& SpellName);

	/**
	 * Set each learned spell's LineName (empty where no name in its line says one) and list the learned spells'
	 * indices in book order: lines by name (a line no name names by its lowest spell's), then each line's spells by
	 * level, power and name. Unlearned spells get no LineName and are not listed.
	 */
	void Arrange(TArray<FAcMagicSpellValue>& Spells, TArray<int32>& OutBookOrder);
}
