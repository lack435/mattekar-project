#include "AcGamepadTypingDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcChat.h"
#include "AcChatDomain.h"
#include "AcFrameContext.h"
#include "AcGamepad.h"
#include "AcShellGamepad.h"
#include "AcUiFocusPolicy.h"
#include "AcUiWindowManager.h"
#include "Kit/AcOnScreenKeyboard.h"

#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SViewport.h"

void UAcGamepadTypingDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Chat = Owner.GetDomain<UAcChatDomain>();
}

void UAcGamepadTypingDomain::Deinitialize()
{
	Close();
	Chat = nullptr;
	Subsystem = nullptr;
}

void UAcGamepadTypingDomain::OnBridgeLost()
{
	Close();
}

void UAcGamepadTypingDomain::TickDomain(const FAcFrameContextV2& Ctx, float)
{
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (!Input || !Viewport || !AcGamepad::IsEnabled() || !Ctx.bInWorld || !FSlateApplication::IsInitialized())
	{
		Close();
		return;
	}
	const bool bClicked = Input->GetGamepadCursor().TakeClick();
	const TSharedPtr<SWidget> Field = FindField(*Input, *Viewport);
	const bool bNewField = Field != LastField.Pin();
	LastField = Field;
	if (AcOnScreenKeyboard::IsOpen())
	{
		return;
	}
	if (bTyping)
	{
		// Done or closed with B: the field no longer needs the keyboard. A key typed or the mouse leaves it there.
		bTyping = false;
		if (Field && Field == TypedField.Pin())
		{
			if (UAcChatWidget* ChatWindow = Chat ? Chat->FindFocusedEntryWindow() : nullptr)
			{
				ChatWindow->DropUntouchedTell();
			}
			ReturnFocus(Field.ToSharedRef());
			LastField.Reset();
		}
		return;
	}
	if (!Field)
	{
		return;
	}
	UAcChatWidget* ChatWindow = Chat ? Chat->FindFocusedEntryWindow() : nullptr;
	// A prompt that takes the keyboard by itself waits for the player to choose its field.
	if ((ChatWindow && bNewField) || (bClicked &&
		Field->GetTickSpaceGeometry().IsUnderLocation(Input->GetGamepadCursor().GetPosition())))
	{
		Open(Field.ToSharedRef(), *Viewport, ChatWindow);
	}
}

TSharedPtr<SWidget> UAcGamepadTypingDomain::FindField(const UAcBridgeInput& Input, UGameViewportClient& Viewport) const
{
	if (Input.GetLastInputDevice() != EAcInputDevice::Gamepad || !Input.CanUseGamepadCursor())
	{
		return nullptr;
	}
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
	const TSharedPtr<SViewport> Screen = Viewport.GetGameViewportWidget();
	return Focused && Screen && AcUiFocusPolicy::IsTextEntryWidget(*Focused) && AcShellGamepad::IsUnder(Focused, *Screen)
		? Focused : nullptr;
}

void UAcGamepadTypingDomain::Open(const TSharedRef<SWidget>& Field, UGameViewportClient& Viewport, UAcChatWidget* ChatWindow)
{
	AcOnScreenKeyboard::FOptions Options;
	Options.OnDone = [WeakField = TWeakPtr<SWidget>(Field)]()
	{
		if (const TSharedPtr<SWidget> Typed = WeakField.Pin())
		{
			AcOnScreenKeyboard::PressEnter(*Typed);
		}
	};
	if (ChatWindow)
	{
		Options.DoneLabel = NSLOCTEXT("MattekarGamepadTyping", "Send", "Send");
		FVector2D Origin{FVector2D::ZeroVector};
		FVector2D Size{FVector2D::ZeroVector};
		if (ChatWindow->GetFrameScreenRect(Origin, Size))
		{
			Options.KeepInSight = FSlateRect::FromPointAndExtent(Origin, Size);
		}
		Options.OnPastTop = [WeakWindow = TWeakObjectPtr<UAcChatWidget>(ChatWindow)]()
		{
			return WeakWindow.IsValid() && WeakWindow->RecallLine(true);
		};
		Options.OptionLabel = NSLOCTEXT("MattekarGamepadTyping", "Channel", "Channel");
		Options.OnOption = [WeakWindow = TWeakObjectPtr<UAcChatWidget>(ChatWindow)]()
		{
			if (WeakWindow.IsValid())
			{
				WeakWindow->StepTalkFocus();
			}
		};
		Options.ScrollLabel = NSLOCTEXT("MattekarGamepadTyping", "ReadBack", "Read Back");
		Options.OnScroll = [WeakWindow = TWeakObjectPtr<UAcChatWidget>(ChatWindow)](float Pages)
		{
			if (WeakWindow.IsValid())
			{
				WeakWindow->ScrollLog(Pages);
			}
		};
	}
	TypedField = Field;
	bTyping = true;
	AcOnScreenKeyboard::Open(Field, &Viewport, MoveTemp(Options));
}

void UAcGamepadTypingDomain::ReturnFocus(const TSharedRef<SWidget>& Field) const
{
	const UAcUiWindowManager* Windows = UAcUiWindowManager::Get(Subsystem->GetWorld());
	if (Windows && Windows->IsInsideKeyboardClaimScope(Field))
	{
		return;
	}
	UAcChatWidget* ChatWindow = Chat ? Chat->FindFocusedEntryWindow() : nullptr;
	if (!ChatWindow || !ChatWindow->DismissForEscape())
	{
		FSlateApplication::Get().SetAllUserFocusToGameViewport();
	}
}

void UAcGamepadTypingDomain::Close()
{
	if (bTyping)
	{
		AcOnScreenKeyboard::Close();
	}
	bTyping = false;
	LastField.Reset();
	TypedField.Reset();
}
