#include "AcUiWindowManager.h"
#include "Kit/AcUiContextMenu.h"

#include "AcBridgeLog.h"
#include "AcConfirmationFocusScope.h"
#include "AcEscapeDismissable.h"
#include "AcHudPanel.h"
#include "AcUiPanelRegistry.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiWindowFrame.h"
#include "Blueprint/DragDropOperation.h"
#include "Blueprint/WidgetTree.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Slate/UMGDragDropOp.h"

/**
 * ADR 0046 section 7: Escape is derived from what is actually open. The order is pure (below);
 * UMattekarSettingsSubsystem::HandleEscape walks it and asks the window manager to run the
 * window steps.
 */

/** The window's kit text field that holds the keyboard, or null. */
static UAcUiTextField* FindFocusedTextField(const UAcHudPanel& Panel)
{
	UAcUiTextField* Focused = nullptr;
	if (Panel.WidgetTree != nullptr)
	{
		Panel.WidgetTree->ForEachWidget([&Focused](UWidget* Widget)
		{
			UAcUiTextField* Field = Cast<UAcUiTextField>(Widget);
			if (!Focused && Field && Field->HasKeyboardFocus())
			{
				Focused = Field;
			}
		});
	}
	return Focused;
}

void AcUiEscape::BuildWindowEscapeOrder(TConstArrayView<FAcUiEscapeWindow> WindowsBottomFirst,
	TArray<FAcUiEscapeStep>& OutSteps)
{
	for (int32 Index = WindowsBottomFirst.Num() - 1; Index >= 0; --Index)
	{
		const FAcUiEscapeWindow& Window = WindowsBottomFirst[Index];
		if (!Window.bEffectivelyShown)
		{
			continue;
		}
		FAcUiEscapeStep Step;
		Step.Id = Window.Id;
		// A window's own dismissal comes first: it answers a pending prompt no or clears a
		// selection before the window closes. When it declines (nothing of its own to dismiss),
		// the same Escape reaches the window's Close hook.
		if (Window.bDismissable || Window.bHasPendingConfirmation)
		{
			Step.Kind = EAcUiEscapeStepKind::WindowDismiss;
			OutSteps.Add(Step);
		}
		if (Window.bHasCloseHook)
		{
			Step.Kind = EAcUiEscapeStepKind::WindowClose;
			OutSteps.Add(Step);
		}
	}
}

/** The window is in the stack and effectively shown. */
static bool IsEscapeWindowShown(TConstArrayView<FAcUiEscapeWindow> WindowsBottomFirst, FName Id)
{
	return !Id.IsNone() && WindowsBottomFirst.ContainsByPredicate(
		[Id](const FAcUiEscapeWindow& Window) { return Window.Id == Id && Window.bEffectivelyShown; });
}

void AcUiEscape::BuildEscapePlan(const FAcUiEscapeInputs& Inputs, TArray<FAcUiEscapeStep>& OutSteps)
{
	OutSteps.Reset();
	auto AddTerminal = [&OutSteps](EAcUiEscapeStepKind Kind)
	{
		FAcUiEscapeStep Step;
		Step.Kind = Kind;
		OutSteps.Add(Step);
	};
	// 1. The System Menu's own Escape (back one page, or close).
	if (Inputs.bSystemMenuOpen)
	{
		AddTerminal(EAcUiEscapeStepKind::SystemMenu);
		return;
	}
	// 2. A drag-drop in flight is Slate's to cancel; an open menu or popup closes first.
	if (Inputs.bDragDropping)
	{
		AddTerminal(EAcUiEscapeStepKind::PassToDragDrop);
		return;
	}
	if (Inputs.bMenusVisible)
	{
		AddTerminal(EAcUiEscapeStepKind::DismissMenus);
		return;
	}
	// 3. Registered non-window surfaces, newest first (chat entry with focus, pre-world).
	for (int32 Index = 0; Index < Inputs.SurfacesTopFirst.Num(); ++Index)
	{
		FAcUiEscapeStep Step;
		Step.Kind = EAcUiEscapeStepKind::Surface;
		Step.Id = Inputs.SurfacesTopFirst[Index];
		Step.SurfaceIndex = Index;
		OutSteps.Add(Step);
	}
	// 4a. A pending confirmation that holds the keyboard is dismissed first, even when its
	// window is not the top one.
	if (IsEscapeWindowShown(Inputs.WindowsBottomFirst, Inputs.KeyboardClaimOwner))
	{
		FAcUiEscapeStep Step;
		Step.Kind = EAcUiEscapeStepKind::ClaimDismiss;
		Step.Id = Inputs.KeyboardClaimOwner;
		OutSteps.Add(Step);
	}
	// 4b. Typing in a window's field: Escape hands the keyboard back and keeps the text (a search with text is
	// emptied first: RunEscapeWindowStep).
	if (IsEscapeWindowShown(Inputs.WindowsBottomFirst, Inputs.TextEntryWindow))
	{
		FAcUiEscapeStep Step;
		Step.Kind = EAcUiEscapeStepKind::TextEntry;
		Step.Id = Inputs.TextEntryWindow;
		OutSteps.Add(Step);
	}
	// 4c. The windows, top first.
	BuildWindowEscapeOrder(Inputs.WindowsBottomFirst, OutSteps);
	// 5. Nothing took it.
	AddTerminal(EAcUiEscapeStepKind::OpenSystemMenu);
}

FString AcUiEscape::DescribeStep(const FAcUiEscapeStep& Step)
{
	switch (Step.Kind)
	{
	case EAcUiEscapeStepKind::SystemMenu: return TEXT("SystemMenu(handled)");
	case EAcUiEscapeStepKind::PassToDragDrop: return TEXT("DragDrop(passed)");
	case EAcUiEscapeStepKind::DismissMenus: return TEXT("Menus(dismissed)");
	case EAcUiEscapeStepKind::Surface: return Step.Id.ToString();
	case EAcUiEscapeStepKind::ClaimDismiss: return FString::Printf(TEXT("%s (confirmation)"), *Step.Id.ToString());
	case EAcUiEscapeStepKind::TextEntry: return FString::Printf(TEXT("%s text entry"), *Step.Id.ToString());
	case EAcUiEscapeStepKind::WindowDismiss: return FString::Printf(TEXT("%s (dismiss)"), *Step.Id.ToString());
	case EAcUiEscapeStepKind::WindowClose: return FString::Printf(TEXT("%s (close)"), *Step.Id.ToString());
	case EAcUiEscapeStepKind::OpenSystemMenu: return TEXT("SystemMenu(opened)");
	}
	return FString();
}

void UAcUiWindowManager::DescribeEscapeWindows(TArray<FAcUiEscapeWindow>& OutWindowsBottomFirst) const
{
	OutWindowsBottomFirst.Reset();
	TArray<UAcHudPanel*> BottomFirst = GetStack();
	for (const TPair<FName, FAcUiDockRuntime>& Dock : Docks)
	{
		// A host brought over its guests only to be seen: they still close first.
		UAcHudPanel* const Host = IsHostInFront(Dock.Value) ? FindStackedWindow(Dock.Key) : nullptr;
		const int32 Guest = Host ? BottomFirst.IndexOfByPredicate([&Dock](const UAcHudPanel* Each)
		{
			return Dock.Value.Members.Contains(Each->GetHudPanelId());
		}) : INDEX_NONE;
		if (Guest != INDEX_NONE)
		{
			BottomFirst.RemoveSingle(Host);
			BottomFirst.Insert(Host, Guest);
		}
	}
	for (UAcHudPanel* Panel : BottomFirst)
	{
		FAcUiEscapeWindow Window;
		Window.Id = Panel->GetHudPanelId();
		Window.bEffectivelyShown = Panel->IsEffectivelyShown();
		Window.bDismissable = Cast<IAcEscapeDismissable>(Panel) != nullptr;
		Window.bHasPendingConfirmation =
			Panel->WidgetTree != nullptr && UAcUiConfirmation::IsAnyPendingIn(*Panel->WidgetTree);
		const FAcUiWindowHooks* Hooks = FindWindowHooks(Window.Id);
		// A framed mod window has no hooks; CloseWindow collapses it.
		Window.bHasCloseHook = (Hooks != nullptr && static_cast<bool>(Hooks->Close)) ||
			(Panel->GetWindowFrame() != nullptr && AcUiPanels::FindDescriptor(Window.Id) == nullptr);
		OutWindowsBottomFirst.Add(Window);
	}
}

void UAcUiWindowManager::DescribeEscapeFocus(FAcUiEscapeInputs& Inputs) const
{
	const UAcHudPanel* Owner = GetKeyboardClaimOwner();
	Inputs.KeyboardClaimOwner = Owner ? Owner->GetHudPanelId() : NAME_None;
	const UAcHudPanel* Typing = FindTextEntryWindow();
	Inputs.TextEntryWindow = Typing ? Typing->GetHudPanelId() : NAME_None;
	// A window's open kit menu is a menu too: it closes before the window's own steps.
	Inputs.bMenusVisible = Inputs.bMenusVisible || UAcUiContextMenu::GetOpenMenu() != nullptr;
}

bool UAcUiWindowManager::DismissAllMenus()
{
	const bool bKitMenu = UAcUiContextMenu::CloseOpenMenu();
	const bool bSlateMenus = FSlateApplication::IsInitialized() && FSlateApplication::Get().AnyMenusVisible();
	if (bSlateMenus)
	{
		FSlateApplication::Get().DismissAllMenus();
	}
	return bKitMenu || bSlateMenus;
}

bool UAcUiWindowManager::CancelDragInWorld(const UWorld& World)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSharedPtr<FDragDropOperation> Content = Slate.GetDragDroppingContent();
	if (!Content.IsValid() || !Content->IsOfType<FUMGDragDropOp>())
	{
		return false;
	}
	// Every Mattekar drag is a UMG one whose operation is outered to the widget it started from.
	const UDragDropOperation* Operation = StaticCastSharedPtr<FUMGDragDropOp>(Content)->GetOperation();
	if (!Operation || Operation->GetWorld() != &World)
	{
		return false;
	}
	UE_LOG(LogAcUi, Display, TEXT("World %s ends with a drag in flight (%s): cancelled"), *World.GetName(),
		*Operation->GetClass()->GetName());
	Slate.CancelDragDrop();
	return true;
}

bool UAcUiWindowManager::RunEscapeWindowStep(const FAcUiEscapeStep& Step, UObject*& OutConsumer,
	bool* bOutOpenSystemMenu)
{
	OutConsumer = nullptr;
	if (bOutOpenSystemMenu != nullptr)
	{
		*bOutOpenSystemMenu = false;
	}
	if (Step.Kind == EAcUiEscapeStepKind::DismissMenus)
	{
		return DismissAllMenus();
	}
	UAcHudPanel* Panel = FindStackedWindow(Step.Id);
	if (Panel == nullptr || !Panel->IsEffectivelyShown())
	{
		return false;
	}
	bool bConsumed = false;
	if (Step.Kind == EAcUiEscapeStepKind::ClaimDismiss)
	{
		// The scope's cancel action dismisses the prompt, whose owner then releases the claim
		// explicitly (focus returns to the game).
		UAcConfirmationFocusScope* Scope = GetKeyboardClaimOwner() == Panel ? GetKeyboardClaimScope() : nullptr;
		bConsumed = Scope && Scope->Cancel();
	}
	else if (Step.Kind == EAcUiEscapeStepKind::TextEntry)
	{
		bConsumed = FindTextEntryWindow() == Panel && FSlateApplication::IsInitialized();
		// A search with text is emptied first, keeping the keyboard; the next Escape hands it back.
		UAcUiTextField* Field = bConsumed ? FindFocusedTextField(*Panel) : nullptr;
		if (bConsumed && !(Field && Field->ClearSearch()))
		{
			FSlateApplication::Get().SetAllUserFocusToGameViewport(EFocusCause::SetDirectly);
		}
	}
	else if (Step.Kind == EAcUiEscapeStepKind::WindowDismiss)
	{
		// A pending kit confirmation is answered no first (one whose claim ended automatically,
		// or that never claimed, is not reached by 4a), then the window's own sub-states.
		IAcEscapeDismissable* Dismissable = Cast<IAcEscapeDismissable>(Panel);
		bConsumed = (Panel->WidgetTree != nullptr && UAcUiConfirmation::DismissAllIn(*Panel->WidgetTree) > 0) ||
			(Dismissable != nullptr && Dismissable->DismissForEscape());
	}
	else if (Step.Kind == EAcUiEscapeStepKind::WindowClose && RunBlockedCloseStep(*Panel, bOutOpenSystemMenu))
	{
		bConsumed = true;
	}
	else if (Step.Kind == EAcUiEscapeStepKind::WindowClose)
	{
		FAcUiControlOutcome Outcome;
		// The same close as the window frame's close control (CloseWindow). A close that only submits a server request (ExternalContainer) consumes Escape when
		// the request went out, or when an earlier one is still in flight (a second Escape
		// before the server answers stays with the container rather than reaching the window
		// below it); the window then closes on the server's answer.
		bConsumed = CloseWindow(*Panel, Outcome) &&
			(!Outcome.bHasSubmitted || Outcome.bSubmitted || Outcome.bRequestPending);
	}
	if (bConsumed)
	{
		OutConsumer = Panel;
	}
	return bConsumed;
}

bool UAcUiWindowManager::RunBlockedCloseStep(UAcHudPanel& Panel, bool* bOutOpenSystemMenu)
{
	FText Reason;
	const uint64 Operation = Panel.GetCloseBlockingOperation(Reason);
	if (Operation == 0)
	{
		return false;
	}
	if (BlockedCloseWindow.Get() == &Panel && BlockedCloseOperation == Operation)
	{
		// The second Escape on the same operation: the System Menu, so Escape is never dead.
		BlockedCloseWindow.Reset();
		BlockedCloseOperation = 0;
		UE_LOG(LogAcUi, Log, TEXT("Escape: %s still cannot close; opening the System Menu"),
			*Panel.GetHudPanelId().ToString());
		if (bOutOpenSystemMenu != nullptr)
		{
			*bOutOpenSystemMenu = true;
		}
		return true;
	}
	BlockedCloseWindow = &Panel;
	BlockedCloseOperation = Operation;
	Panel.ShowCloseBlocked(Reason);
	return true;
}
