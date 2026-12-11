#pragma once

#include "Kit/AcUiRichTooltip.h"
#include "MattekarPlayerSettings.h"

namespace AcTargetHud
{
	enum class EDetailsWait : uint8;
}
class UAcInventoryDomain;
class UAcMagicModel;
class UTexture2D;
struct FAcUiAppraisal;
struct FAcUiInventoryDetail;

/**
 * ADR 0046 P4 (#2211): the target frame's Details lines, everything the glance leaves out (the world
 * tooltip shows the name, kind, health and vitals; the frame its name, accent and health bar). Stateless:
 * the lines follow from an appraisal and, when the client has one, the object's v60 detail record.
 *
 * An item with a detail record (held or on the ground; this appraisal merged into it) shows everything retail's examine panel does, as the Inventory's
 * item tooltip in full detail (AcItemExamineLines): value and make (material, gems, tinkering, set, ratings),
 * then every spell by name and the Enchantments (#7751: a suit's spells at a glance), Weapon, Armor,
 * Requirements, the rarer properties, Inscription and Description, then the spell descriptions. Without a known record, the appraisal's own lines: Basics (value with the
 * Pyreal's icon, burden, workmanship), Weapon, Armor, then Spells and Inscription when the record has them.
 * A creature or character: first the lines retail's examine panel shows under the name (#3804: a creature's
 * type; a character's rank title, heritage, profession, PK status and allegiance), then Creature (available
 * attributes, then health, stamina and mana as current / max: the tooltip shows vitals only on hover), then the
 * panel's misc-info rows in its words (society, allegiance, armor levels, ratings, birth, age, deaths, titles,
 * ...), Spells, Inscription. A failed appraisal reads "Appraisal failed." It never
 * shows a "Name:" line (the frame's title says it) or a raw id or type. Empty for an appraisal with no id
 * (none to show).
 */
namespace AcTargetAppraisalContent
{
	enum class EStyle : uint8
	{
		TargetDetails,
		RetailExamination,
	};

	/**
	 * Inventory (may be null) supplies the item lines' other sources: the player's character (skill names,
	 * requirements met or not), the Inventory's row for the object (whether it is wielded), and spell icons.
	 * RetailExamination uses the floating window's book count paragraph and shows the inscription in its own field.
	 * Descriptions (#7751, Settings' Examine Spell Descriptions) places an item's spell descriptions in TargetDetails:
	 * together after everything else, under each spell's row, or nowhere.
	 */
	FAcUiRichTooltipContent Build(const FAcUiAppraisal& Appraisal, const FAcUiInventoryDetail* Detail,
		const UAcMagicModel* Magic, UTexture2D* PyrealIcon = nullptr, const UAcInventoryDomain* Inventory = nullptr,
		EStyle Style = EStyle::TargetDetails, EAcExamineSpellDescriptions Descriptions = EAcExamineSpellDescriptions::AtEnd);
	/**
	 * #3173: the Details' one line while the player's Examine waits with no appraisal of the selection known:
	 * "Appraising..." until the answer's deadline, then that no answer came. Empty when not waiting.
	 */
	FAcUiRichTooltipContent BuildWait(AcTargetHud::EDetailsWait Wait);
}
