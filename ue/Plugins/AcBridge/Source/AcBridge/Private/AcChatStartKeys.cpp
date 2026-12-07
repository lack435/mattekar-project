#include "AcChatStartKeys.h"

#include "AcBridgeLog.h"
#include "AcChatDomain.h"
#include "HAL/IConsoleManager.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

AcChatStartKeys::FScan AcChatStartKeys::DecodeScan(int16 Result)
{
	FScan Scan;
	const uint16 Bits = static_cast<uint16>(Result);
	const uint32 ShiftState = (Bits >> 8) & 0xFFu;
	if (Result == -1 || (ShiftState & ~0x07u) != 0u)
	{
		return Scan;
	}
	Scan.VirtualKey = Bits & 0xFFu;
	Scan.bShift = (ShiftState & 0x01u) != 0u;
	Scan.bControl = (ShiftState & 0x02u) != 0u;
	Scan.bAlt = (ShiftState & 0x04u) != 0u;
	return Scan;
}

bool AcChatStartKeys::Matches(const FScan& Scan, uint32 KeyCode, const FModifierKeysState& Modifiers)
{
	return Scan.IsValid() && KeyCode == Scan.VirtualKey && Modifiers.IsShiftDown() == Scan.bShift &&
		Modifiers.IsControlDown() == Scan.bControl && Modifiers.IsAltDown() == Scan.bAlt && !Modifiers.IsCommandDown();
}

TCHAR AcChatStartKeys::FindTypedCharacter(const FKeyEvent& Event)
{
#if PLATFORM_WINDOWS
	// The layout of the thread that reads the keyboard (the game thread pumps the messages).
	const HKL Layout = ::GetKeyboardLayout(0);
	for (const TCHAR Character : Characters)
	{
		if (Matches(DecodeScan(static_cast<int16>(::VkKeyScanExW(Character, Layout))), Event.GetKeyCode(),
			Event.GetModifierKeys()))
		{
			return Character;
		}
	}
#else
	(void)Event;
#endif
	return 0;
}

#if PLATFORM_WINDOWS && !UE_BUILD_SHIPPING
/**
 * Live check (review C9-3; tooling cannot send the OS's own key codes): the key that types the
 * character on this keyboard layout, as Slate receives it from the OS: its key-down (key code and
 * modifiers), its character, its key-up.
 */
static FAutoConsoleCommand GAcChatPressStartKeyCommand(
	TEXT("ac.Chat.PressStartKey"),
	TEXT("Press the key that types the given character (/ or @) on this keyboard layout: key down, character, key up."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		if (Args.IsEmpty() || Args[0].IsEmpty() || !FSlateApplication::IsInitialized())
		{
			return;
		}
		const TCHAR Character = Args[0][0];
		const AcChatStartKeys::FScan Scan =
			AcChatStartKeys::DecodeScan(static_cast<int16>(::VkKeyScanExW(Character, ::GetKeyboardLayout(0))));
		// As FWindowsApplication reports a WM_KEYDOWN: the key code and the key's unshifted character.
		const uint32 KeyCharacter = Scan.IsValid() ? ::MapVirtualKeyW(Scan.VirtualKey, MAPVK_VK_TO_CHAR) : 0u;
		const FKey Key = Scan.IsValid() ? FInputKeyManager::Get().GetKeyFromCodes(Scan.VirtualKey, KeyCharacter) : EKeys::Invalid;
		if (!Key.IsValid())
		{
			UE_LOG(LogAcUi, Warning, TEXT("ac.Chat.PressStartKey: this layout types no key for '%c'"), Character);
			return;
		}
		const FModifierKeysState Modifiers(Scan.bShift, false, Scan.bControl, false, Scan.bAlt, false, false, false, false);
		FSlateApplication& Slate = FSlateApplication::Get();
		const bool bClaimed = Slate.ProcessKeyDownEvent(FKeyEvent(Key, Modifiers, 0, false, KeyCharacter, Scan.VirtualKey));
		Slate.ProcessKeyCharEvent(FCharacterEvent(Character, Modifiers, 0, false));
		Slate.ProcessKeyUpEvent(FKeyEvent(Key, Modifiers, 0, false, KeyCharacter, Scan.VirtualKey));
		UE_LOG(LogAcUi, Display, TEXT("ac.Chat.PressStartKey '%c': key %s, shift %d ctrl %d alt %d, key down handled %d"),
			Character, *Key.ToString(), Scan.bShift ? 1 : 0, Scan.bControl ? 1 : 0, Scan.bAlt ? 1 : 0,
			bClaimed ? 1 : 0);
	}));
#endif

namespace
{
/** Every key-down that reaches it (the other preprocessors had theirs): Ctrl+C on a log selection, and a start key, go to the chat domain. */
class FAcChatStartKeyWatcher final : public IInputProcessor
{
public:
	explicit FAcChatStartKeyWatcher(UAcChatDomain& InDomain)
		: Domain(&InDomain)
	{
	}

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override
	{
		(void)DeltaTime;
		(void)SlateApp;
		(void)Cursor;
	}

	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
	{
		(void)SlateApp;
		// Claimed, the key-down reaches nothing else (no action_bar.2 for Shift+2); its character, sent
		// after it, reaches the entry that now has the keyboard.
		UAcChatDomain* Chat = Domain.Get();
		return Chat != nullptr && (Chat->HandleCopyKeyDown(InKeyEvent) ||
			Chat->HandleChatActionKeyDown(InKeyEvent) || Chat->HandleStartKeyDown(InKeyEvent));
	}

	bool HandleMouseButtonDownEvent(FSlateApplication&, const FPointerEvent& InMouseEvent) override
	{
		if (UAcChatDomain* Chat = Domain.Get())
		{
			Chat->DismissRetailTalkFocusOutside(InMouseEvent.GetScreenSpacePosition());
		}
		return false;
	}

	bool HandleKeyUpEvent(FSlateApplication&, const FKeyEvent& Event) override
	{
		if (UAcChatDomain* Chat = Domain.Get())
		{
			Chat->HandleChatActionKeyUp(Event);
		}
		return false;
	}

	virtual const TCHAR* GetDebugName() const override { return TEXT("AcChatStartKeyWatcher"); }

private:
	TWeakObjectPtr<UAcChatDomain> Domain;
};
}

TSharedRef<IInputProcessor> AcChatStartKeys::MakeWatcher(UAcChatDomain& Domain)
{
	return MakeShared<FAcChatStartKeyWatcher>(Domain);
}
