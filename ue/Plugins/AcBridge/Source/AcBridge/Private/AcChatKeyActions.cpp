#include "AcChatDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcChat.h"
#include "Components/EditableTextBox.h"
#include "Engine/Console.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Input/Events.h"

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
	if (Input->MatchesCommittedAction(TEXT("ui.chat_entry_toggle"), Event))
	{
		if (MainChatWidget->ToggleEntryForKey())
		{
			ClaimedChatActionKeys.Add(Key);
			return true;
		}
		return false;
	}
	if (MainChatWidget->IsRetailWindowHosted())
	{
		for (int32 Index = 0; Index < 4; ++Index)
		{
			const FName Action(*FString::Printf(TEXT("ui.floating_chat.%d"), Index + 1));
			if (Input->MatchesCommittedAction(Action, Event))
			{
				MainChatWidget->ToggleRetailFloatingWindow(Index);
				ClaimedChatActionKeys.Add(Key);
				return true;
			}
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
	if (IsRetailWindowHosted())
	{
		for (int32 Index = 0; Index < 4; ++Index)
		{
			const FName Action(*FString::Printf(TEXT("ui.floating_chat.%d"), Index + 1));
			if (OwnerDomain->ConsumeInputAction(Action))
			{
				ToggleRetailFloatingWindow(Index);
			}
		}
	}
}
