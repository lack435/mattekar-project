#pragma once

#include "Layout/Visibility.h"

class UWorld;
enum class EAcLegacyViewMode : uint8;

namespace AcHudVisibility
{
	/** Keep panels drawn but noninteractive during retail-frame entry; collapse at the cut or when ShowHUD is off. */
	EVisibility FromPresentation(bool bHasHud, bool bShowHud, EAcLegacyViewMode Mode);

	/** Read ShowHUD, the view's native presentation mode and, for a panel that comes in with the world, GetShare. */
	EVisibility ForWorld(UWorld* World, bool bComesInWithWorld = true);

	/** How much of the HUD shows, 0 to 1: it comes in with the world a character enters (UAcTeleportGate::GetHudShare). */
	float GetShare(const UWorld* World);
	/** The same for the plugins' drawing (UAcTeleportGate::GetPluginShare). */
	float GetPluginShare(const UWorld* World);
	/** #10104: the cinematic clean feed is on, so nothing a plugin draws shows, in either view. */
	bool IsCleanFeedActive(const UWorld* World);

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
