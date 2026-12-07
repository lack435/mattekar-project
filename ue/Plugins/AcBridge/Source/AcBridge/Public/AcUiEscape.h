#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"

/**
 * ADR 0046 section 7: Escape is derived from what is actually open. These are the pure
 * inputs and steps; UMattekarSettingsSubsystem::HandleEscape walks the plan, and
 * UAcUiWindowManager describes and runs the window steps.
 */

/** One window as Escape sees it (AcUiEscape::BuildWindowEscapeOrder). */
struct FAcUiEscapeWindow
{
	FName Id = NAME_None;
	/** Open, on the viewport, and not hidden by ShowHUD. */
	bool bEffectivelyShown = false;
	/** Implements IAcEscapeDismissable (dismisses its own sub-states; it may also close itself). */
	bool bDismissable = false;
	/** A kit confirmation in it is asking (UAcUiConfirmation): Escape dismisses it first. */
	bool bHasPendingConfirmation = false;
	/** Its domain registered a Close hook (or it is a framed mod window, which Escape collapses). */
	bool bHasCloseHook = false;
};

/** What one step of the Escape order does. */
enum class EAcUiEscapeStepKind : uint8
{
	/** The open System Menu takes Escape (HandleShellEscape). Ends the walk. */
	SystemMenu,
	/** A Slate drag-drop is in progress: Escape is not consumed, so the engine cancels it. */
	PassToDragDrop,
	/** A menu or popup is open: dismiss them all. Ends the walk. */
	DismissMenus,
	/** A registered non-window surface (chat entry, pre-world); it may decline. */
	Surface,
	/**
	 * 4a: the window holding a Confirmation keyboard claim dismisses its pending prompt
	 * (UAcConfirmationFocusScope::Cancel).
	 */
	ClaimDismiss,
	/**
	 * 4b: keyboard focus is in editable text inside this window: focus returns to the game
	 * and the text is kept.
	 */
	TextEntry,
	/**
	 * A window's own dismissal: a pending kit confirmation first, else its
	 * IAcEscapeDismissable::DismissForEscape. It may decline (nothing of its own to dismiss).
	 */
	WindowDismiss,
	/**
	 * A window's Close hook, after its own dismissal declined. While an operation blocks the close
	 * (UAcHudPanel::GetCloseBlockingOperation), the first Escape is consumed and the window says
	 * why, and a second on the same operation opens the System Menu.
	 */
	WindowClose,
	/** Nothing consumed Escape: open the System Menu. Ends the walk. */
	OpenSystemMenu,
};

struct FAcUiEscapeStep
{
	EAcUiEscapeStepKind Kind = EAcUiEscapeStepKind::OpenSystemMenu;
	/** The window id, or the surface's name. */
	FName Id = NAME_None;
	/** Surface: its index in FAcUiEscapeInputs::SurfacesTopFirst. */
	int32 SurfaceIndex = INDEX_NONE;
};

/** The state Escape is decided from (UMattekarSettingsSubsystem::HandleEscape). */
struct FAcUiEscapeInputs
{
	bool bSystemMenuOpen = false;
	bool bDragDropping = false;
	/** A Slate menu or a window's kit menu (UAcUiContextMenu) is open. */
	bool bMenusVisible = false;
	/** Registered non-window surfaces, newest first. */
	TArray<FName> SurfacesTopFirst;
	/** The window stack, bottom first (the top window is last). */
	TArray<FAcUiEscapeWindow> WindowsBottomFirst;
	/** The window holding a Confirmation keyboard claim, or none (UAcUiWindowManager). */
	FName KeyboardClaimOwner = NAME_None;
	/** The window whose editable text holds keyboard focus, or none. */
	FName TextEntryWindow = NAME_None;
};

/** ADR 0046 section 7: the Escape order, derived from what is actually open. Pure. */
namespace AcUiEscape
{
	/**
	 * The windows Escape tries, top first: only effectively shown ones, each by its own
	 * dismissal (a pending kit confirmation, or its DismissForEscape) and then by its Close hook,
	 * so a window with nothing of its own to dismiss closes on the same Escape. A window with
	 * neither is skipped.
	 */
	ACBRIDGE_API void BuildWindowEscapeOrder(TConstArrayView<FAcUiEscapeWindow> WindowsBottomFirst,
		TArray<FAcUiEscapeStep>& OutSteps);
	/**
	 * Every step in order: the System Menu while open; a drag-drop passes through and open
	 * menus are dismissed; the registered surfaces newest first; the window holding the
	 * keyboard claim (its prompt) and then text entry inside a window, each only while that
	 * window is effectively shown; the windows top first; and last, opening the System Menu.
	 * The walk stops at the first step that consumes Escape.
	 */
	ACBRIDGE_API void BuildEscapePlan(const FAcUiEscapeInputs& Inputs, TArray<FAcUiEscapeStep>& OutSteps);
	/** The label the consumer is logged and reported by: a panel id, or what took the key. */
	ACBRIDGE_API FString DescribeStep(const FAcUiEscapeStep& Step);
}
