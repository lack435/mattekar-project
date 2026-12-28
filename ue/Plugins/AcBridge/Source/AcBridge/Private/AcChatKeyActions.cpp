#include "AcChatDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcChat.h"
#include "AcEditHudDomain.h"
#include "AcLayoutProfileStore.h"
#include "AcUiWindowManager.h"
#include "Components/EditableTextBox.h"
#include "Engine/Console.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Input/Events.h"

#define LOCTEXT_NAMESPACE "MattekarChat"

/** #8565: shows or hides the Chat window as Edit HUD's "Show on the HUD" does. Unbound by default. */
static const FName GAcChatWindowToggleAction(TEXT("ui.chat_window_toggle"));
/** #8565: how long a reveal waits for the entry to take the keyboard before it gives up and hides again. */
static constexpr double GAcComposeRevealGraceSeconds = 0.5;

/** `ui.floating_chat.1`-`.4`, from 0: Original View's floating chat windows, and Remastered's numbered ones (#10035). */
static FName AcFloatingChatAction(int32 Index)
{
	return FName(*FString::Printf(TEXT("ui.floating_chat.%d"), Index + 1));
}

bool UAcChatDomain::ToggleChatWindowShown()
{
	UAcUiWindowManager* WindowManager = GetWindowManager();
	if (!MainChatWidget || !WindowManager || UAcEditHudDomain::IsEditingIn(GetWidgetWorld()) ||
		!MainChatWidget->CanHideElement())
	{
		// Edit HUD holds its own change to Chat until Done; outside a HUD element (the retail-hosted window) nothing hides.
		return false;
	}
	const FName Id(AcLayoutProfileFormat::ChatPanelKey);
	const bool bShow = MainChatWidget->IsElementHidden();
	FAcLayoutProfileStore& Store = WindowManager->GetLayoutProfiles();
	if (!Store.SetPanelVisible(Id, bShow, FPlatformTime::Seconds()))
	{
		return false;
	}
	MainChatWidget->ApplyElementLook(Store.Find(Id));
	return true;
}

bool UAcChatDomain::ToggleNumberedWindow(int32 Number)
{
	UAcUiWindowManager* WindowManager = GetWindowManager();
	if (Number < 1 || Number > AcLayoutProfileFormat::MaxFloatingChatWindows || !MainChatWidget || !WindowManager ||
		MainChatWidget->IsRetailWindowHosted() || UAcEditHudDomain::IsEditingIn(GetWidgetWorld()))
	{
		return false;
	}
	const FAcLayoutChatTab* Tab = FindNumberedTab(Number);
	if (!Tab)
	{
		if (const FText Refusal = WhyCannotAddTab(); !Refusal.IsEmpty())
		{
			PostTabNotice(FText::Format(LOCTEXT("NoRoomForWindow", "{0} Remove a tab to make chat window {1}."), Refusal,
				Number).ToString(), FString());
			return true;
		}
		return !AddWindow(Number).IsEmpty();
	}
	const FString Id = Tab->Id;
	FAcLayoutProfileStore& Store = WindowManager->GetLayoutProfiles();
	const auto Show = [this, &Store](const FString& WindowKey, bool bShow)
	{
		const FName PanelId = TabPanelId(WindowKey);
		UAcChatWidget* Window = FindWindow(WindowKey);
		if (!Window || !Window->CanHideElement() || !Store.SetPanelVisible(PanelId, bShow, FPlatformTime::Seconds()))
		{
			return false;
		}
		Window->ApplyElementLook(Store.Find(PanelId));
		return true;
	};
	if (!IsTabDetached(Id))
	{
		// Returned to the Chat window since: its key makes it a window again, shown.
		if (const FText Refusal = WhyCannotDetachTab(Id); !Refusal.IsEmpty())
		{
			PostTabNotice(Refusal.ToString(), FString());
			return true;
		}
		if (!DetachTab(Id, nullptr))
		{
			return false;
		}
		Show(Id, true);
		return true;
	}
	const FString WindowKey = GetTabWindow(Id);
	const UAcChatWidget* Window = FindWindow(WindowKey);
	if (!Window)
	{
		return false;
	}
	const bool bShow = Window->IsElementHidden();
	if (!Show(WindowKey, bShow))
	{
		return false;
	}
	if (bShow)
	{
		SelectTab(Id);
	}
	return true;
}

void UAcChatWidget::RevealForCompose()
{
	if (Role != EAcChatWindowRole::Primary || !IsElementHidden())
	{
		return;
	}
	ComposeRevealSeconds = FPlatformTime::Seconds();
	bComposeRevealHeldKeyboard = false;
	SetElementRevealed(true);
}

void UAcChatWidget::NoteComposeFocus()
{
	// The entry took the keyboard: from now on, its losing it ends the reveal, even before the next tick.
	if (IsElementRevealed() && ChatEntry && ChatEntry->HasKeyboardFocus())
	{
		bComposeRevealHeldKeyboard = true;
	}
}

void UAcChatWidget::TickComposeReveal()
{
	if (!IsElementRevealed())
	{
		return;
	}
	if (!IsElementHidden())
	{
		// Shown again (Edit HUD, Reset, the toggle key): nothing to put back.
		SetElementRevealed(false);
		return;
	}
	if (ChatEntry && ChatEntry->HasKeyboardFocus())
	{
		bComposeRevealHeldKeyboard = true;
		return;
	}
	// Sent, Escaped or clicked away: hidden again. A reveal whose entry never took the keyboard gives up after a moment.
	if (bComposeRevealHeldKeyboard || FPlatformTime::Seconds() - ComposeRevealSeconds > GAcComposeRevealGraceSeconds)
	{
		bComposeRevealHeldKeyboard = false;
		SetElementRevealed(false);
	}
}

bool UAcChatWidget::ToggleEntryForKey()
{
	if (Role != EAcChatWindowRole::Primary || !ChatEntry || !ChatEntry->IsVisible() ||
		!(IsEffectivelyShown() || IsRetailWindowHosted()))
	{
		return false;
	}
	if (ChatEntry->HasKeyboardFocus())
	{
		return DismissForEscape();
	}
	if (IsOtherTextEntryFocused())
	{
		return false;
	}
	FocusEntryUnchecked();
	return true;
}

/** The key puts a character in a text field: Tab, Enter and the function keys do not, nor does Ctrl or Alt alone with one. */
static bool TypesCharacter(const FKeyEvent& Event)
{
	return Event.GetCharacter() >= TEXT(' ') && Event.IsControlDown() == Event.IsAltDown();
}

bool UAcChatDomain::HandleChatActionKeyDown(const FKeyEvent& Event)
{
	const FName Key = Event.GetKey().GetFName();
	if (Event.IsRepeat())
	{
		return ClaimedChatActionKeys.Contains(Key);
	}
	ClaimedChatActionKeys.Remove(Key);
	const UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	const UWorld* World = GetWidgetWorld();
	const UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (!MainChatWidget || !Input || Input->IsKeyboardOwnedElsewhere() || !Viewport ||
		(Viewport->ViewportConsole && Viewport->ViewportConsole->ConsoleActive()))
	{
		return false;
	}
	// What the player types in a field stays the field's, chat's own included. Original View keeps retail's handling.
	const bool bTyping = !MainChatWidget->IsRetailWindowHosted() && MainChatWidget->IsOtherTextEntryFocused();
	if (Input->MatchesCommittedAction(GAcChatWindowToggleAction, Event))
	{
		if (bTyping || !ToggleChatWindowShown())
		{
			return false;
		}
		ClaimedChatActionKeys.Add(Key);
		return true;
	}
	if (Input->MatchesCommittedAction(TEXT("ui.chat_entry_toggle"), Event))
	{
		// Tab, its key in Classic, types nothing, and leaves chat's entry as it entered it.
		if ((bTyping && TypesCharacter(Event)) || !MainChatWidget->ToggleEntryForKey())
		{
			return false;
		}
		ClaimedChatActionKeys.Add(Key);
		return true;
	}
	for (int32 Index = 0; Index < AcLayoutProfileFormat::MaxFloatingChatWindows; ++Index)
	{
		if (Input->MatchesCommittedAction(AcFloatingChatAction(Index), Event))
		{
			if (bTyping || !MainChatWidget->ToggleFloatingWindow(Index))
			{
				return false;
			}
			ClaimedChatActionKeys.Add(Key);
			return true;
		}
	}
	return false;
}

void UAcChatDomain::HandleChatActionKeyUp(const FKeyEvent& Event)
{
	ClaimedChatActionKeys.Remove(Event.GetKey().GetFName());
}

void UAcChatWidget::TickChatKeyActions()
{
	if (Role != EAcChatWindowRole::Primary || !OwnerDomain)
	{
		return;
	}
	// Controller and gamepad submissions use the same press buffer as the other UI actions.
	// A key handled by the Slate preprocessor never reaches that buffer.
	if (OwnerDomain->ConsumeInputAction(TEXT("ui.chat_entry_toggle")))
	{
		ToggleEntryForKey();
	}
	if (OwnerDomain->ConsumeInputAction(GAcChatWindowToggleAction))
	{
		OwnerDomain->ToggleChatWindowShown();
	}
	for (int32 Index = 0; Index < AcLayoutProfileFormat::MaxFloatingChatWindows; ++Index)
	{
		if (OwnerDomain->ConsumeInputAction(AcFloatingChatAction(Index)))
		{
			ToggleFloatingWindow(Index);
		}
	}
}

bool UAcChatWidget::ToggleFloatingWindow(int32 Index)
{
	if (IsRetailWindowHosted())
	{
		ToggleRetailFloatingWindow(Index);
		return true;
	}
	return OwnerDomain && OwnerDomain->ToggleNumberedWindow(Index + 1);
}

#undef LOCTEXT_NAMESPACE
