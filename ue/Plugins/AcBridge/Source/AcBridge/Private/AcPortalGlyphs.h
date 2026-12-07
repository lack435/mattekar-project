#pragma once

#include "Kit/AcUiRichTooltip.h"

/**
 * The world tooltip's portal restriction badges (#4642 follow-up): a hand holding a portal (no summon) and an arrow
 * sweeping back into one (no recall), the portal in portal violet under a red strike, the hand or arrow in the text
 * colour (ue/SourceArt/Mattekar/UI/PortalGlyphs). The textures load once and are kept for the session.
 */
namespace AcPortalGlyphs
{
	/** The no-summon badge; false (OutBadge untouched) when its textures did not load. */
	bool NoSummon(FAcUiRichTooltipBadge& OutBadge);
	/** The no-recall badge; false (OutBadge untouched) when its textures did not load. */
	bool NoRecall(FAcUiRichTooltipBadge& OutBadge);
}
