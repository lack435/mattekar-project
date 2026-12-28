#pragma once

#include "Kit/AcUiRichTooltip.h"

class UWidget;
class UWidgetTree;

/**
 * The portal glyphs: the world tooltip's restriction badges (#4642 follow-up): a hand holding a portal (no summon) and an arrow
 * sweeping back into one (no recall), the portal in portal violet under a red strike, the hand or arrow in the text
 * colour (ue/SourceArt/Mattekar/UI/PortalGlyphs). The textures load once and are kept for the session.
 */
namespace AcPortalGlyphs
{
	/** The no-summon badge; false (OutBadge untouched) when its textures did not load. */
	bool NoSummon(FAcUiRichTooltipBadge& OutBadge);
	/** The no-recall badge; false (OutBadge untouched) when its textures did not load. */
	bool NoRecall(FAcUiRichTooltipBadge& OutBadge);
	/**
	 * #10120: an icon button's glyph for recalling, Side units square: the no-recall badge's arrow and portal, whole and in
	 * the badge's own colours.
	 */
	UWidget* MakeRecall(UWidgetTree& Tree, FName Name, float Side);
}
