#pragma once

#include "CoreMinimal.h"

#include "Types/SlateEnums.h"

class FAcUiFocusGuard;
class FSlateApplication;
class SWidget;
class UAcHudPanel;
class UMattekarSettingsSubsystem;
struct FAcUiFocusReport;
struct FKeyEvent;

/**
 * ADR 0046 input focus policy. In-world, gameplay owns the keyboard: a HUD control that
 * took keyboard focus from a mouse click must not swallow the next key (Space re-pressing
 * an attack-height button instead of jumping, Enter re-pressing it instead of opening
 * chat), and Tab never moves UI focus inside the game -- it is reserved for gameplay
 * (tab-targeting), and Space is never Accept, so it cannot press a focused button. Text
 * entry and a window's Confirmation keyboard claim (UAcUiWindowManager::ClaimKeyboard) keep
 * their focus; the System Menu, Settings, and the pre-world screens own the keyboard outright.
 */
namespace AcUiFocusPolicy
{
	/** Where keyboard focus is, as the policy sees it. */
	struct FFocusState
	{
		bool bInWorld = false;
		/** The System Menu or Settings is open and owns the keyboard. */
		bool bShellOpen = false;
		/** Focus is the game viewport itself or a widget inside its layers. */
		bool bInGameViewport = false;
		/** Focus is the game viewport itself, so keys already reach gameplay. */
		bool bOnViewport = false;
		/** Nothing holds keyboard focus (a widget cleared it), so keys reach nobody. */
		bool bNoFocus = false;
		/**
		 * The focus change that left nothing focused cleared a widget inside the game
		 * viewport. Only focus lost from the game is returned to it; focus cleared from
		 * editor chrome around a PIE session (which can share the game's window) stays put.
		 */
		bool bFocusClearedInGame = false;
		/** Focus is a Slate text editor (chat entry, a search box, a name field). */
		bool bTextEntry = false;
		/**
		 * Focus is inside the scope of the window keyboard claim, or inside a registered raw
		 * keyboard owner (creature review), so it keeps the keyboard.
		 */
		bool bPanelKeepsKeyboard = false;
	};

	/** True when a key press must first return focus to the game viewport. */
	bool ShouldReturnFocusToGame(const FFocusState& State);

	/** False when Tab would otherwise move UI focus inside the game viewport. */
	bool AllowsTabNavigation(const FFocusState& State);

	/**
	 * The navigation action a key maps to, given the engine config's own answer: Space is
	 * never Accept while focus is in-world inside the game viewport (so it jumps rather than
	 * pressing a focused button or confirming a prompt); everything else is the engine's.
	 */
	EUINavigationAction ResolveNavigationAction(const FFocusState& State, const FKeyEvent& Event,
		EUINavigationAction EngineAction);

	/** Slate's editable text widgets (chat entry, search boxes, name fields). */
	bool IsTextEntryWidget(const SWidget& Widget);

	/** The nearest UAcHudPanel that contains Widget, or null. */
	UAcHudPanel* FindOwningHudPanel(TSharedPtr<SWidget> Widget);

	/** Widget is inside the System Menu / Settings shell (a UAcSettingsWidget). */
	bool IsInsideShellWidget(TSharedPtr<SWidget> Widget);
	bool IsInsideBindingCapture(TSharedPtr<SWidget> Widget);
	/** Keyboard focus is in Owner's game viewport or nowhere, never in an editor window beside it. */
	bool IsFocusInGameOrNowhere(const UMattekarSettingsSubsystem& Owner);

	/** Whether it is inside Owner's own game viewport: of several games in one editor, at most one. */
	bool IsFocusInGame(const UMattekarSettingsSubsystem& Owner);

	/**
	 * ADR 0046 P1 tooling: where keyboard focus sits for one game instance (its viewport,
	 * a panel, a text field, a shell surface, or outside the game) and whether gameplay
	 * input is currently dropped, so an agent can tell why a key did not arrive. Read-only.
	 */
	FAcUiFocusReport DescribeKeyboardFocus(const UMattekarSettingsSubsystem& Owner);

	/**
	 * A raw Slate surface that is not a UAcHudPanel (the creature review tool) owns the
	 * keyboard while registered: focus inside it is never returned to gameplay.
	 */
	void RegisterKeyboardOwner(const TSharedRef<SWidget>& Surface);
	void UnregisterKeyboardOwner(const TSharedRef<SWidget>& Surface);
	/** Focus is on or inside a registered keyboard owner's surface. */
	bool IsInsideKeyboardOwner(FSlateApplication& Slate, const SWidget& Focused);

	/**
	 * Install the key preprocessor and navigation config for one settings subsystem.
	 * Releasing the returned guard uninstalls both and restores the navigation config
	 * that was active before.
	 */
	TSharedPtr<FAcUiFocusGuard> Install(UMattekarSettingsSubsystem& Owner);
}
