#pragma once

#include "InputCoreTypes.h"
#include "Internationalization/Text.h"

class UGameViewportClient;
struct FAcInputBindingSet;
struct FKeyEvent;

/**
 * The controls picture (#9506): a pad with every button named by what it does now, the player's own changes included.
 * Opened from the System Menu, Settings > Gamepad, and by itself the first time a pad is used in the world
 * (UAcGamepadControlsDomain). It only shows: the pad layer (FAcShellGamepad) gives it every press while it is open, and
 * any press closes it.
 */
namespace AcGamepadControls
{
	/** What Button does with Live (the default buttons laid): the actions' names, some shorter than Settings', empty for none. */
	FText Describe(const FAcInputBindingSet& Live, const FKey& Button);

	/** bOverMenu: opened from a menu, whose keys it holds back; otherwise the game under it goes on. */
	void Open(UGameViewportClient* Viewport, const FAcInputBindingSet& PlayerBindings, bool bOverMenu);
	void Close();
	bool IsOpen();
	bool IsOverMenu();
	/** A key or mouse button while it is open: whether the press ends here. The player saw it: IsSeen. */
	bool HandlePress(const FKey& Key, bool bRepeat);
	/** The player has closed it themself since the game started. */
	bool IsSeen();
	/** The game in Viewport ends: its picture goes, and the next one in this process (the editor's) has seen none. */
	void EndSession(const UGameViewportClient* Viewport);
}
