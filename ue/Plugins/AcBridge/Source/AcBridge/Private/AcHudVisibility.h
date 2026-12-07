#pragma once

#include "Layout/Visibility.h"

class UWorld;
enum class EAcLegacyViewMode : uint8;

namespace AcHudVisibility
{
	/** Keep panels drawn but noninteractive during retail-frame entry; collapse at the cut or when ShowHUD is off. */
	EVisibility FromPresentation(bool bHasHud, bool bShowHud, EAcLegacyViewMode Mode);

	/** Read ShowHUD and the view's native presentation mode. */
	EVisibility ForWorld(UWorld* World);

	/** Combine a widget's own visibility with presentation for input and layout decisions. */
	bool IsEffectivelyVisible(bool bWidgetVisible, bool bHasHud, bool bShowHud,
		EAcLegacyViewMode Mode);

	/** World-aware form used by live HUD widgets and registered pointer blockers. */
	bool IsEffectivelyVisibleForWorld(bool bWidgetVisible, UWorld* World);

	/**
	 * #6481: Original View is presented, so Mattekar's HUD is not. Its conveniences that open a window for the player
	 * (docking's Inventory beside a contextual window, a trade's or a question's Inventory) stand down there: the
	 * player's own window state stands, as in retail.
	 */
	bool IsOriginalViewPresented(const UWorld* World);
}
