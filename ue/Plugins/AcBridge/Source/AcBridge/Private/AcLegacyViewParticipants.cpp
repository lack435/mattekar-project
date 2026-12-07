#include "AcLegacyViewParticipants.h"

#include "AcLegacyViewDomain.h"

#include "AcAppFocus.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include <imm.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

void FAcLegacyViewInputPreprocessor::Tick(const float, FSlateApplication&,
	TSharedRef<ICursor>)
{
	if (UAcLegacyViewDomain* Domain = Owner.Get())
	{
		Domain->HandleFocusState(AcAppFocus::HasInputFocus());
	}
}

bool FAcLegacyViewInputPreprocessor::HandleKeyDownEvent(FSlateApplication&,
	const FKeyEvent& Event)
{
	if (UAcLegacyViewDomain* Domain = Owner.Get())
	{
		const FModifierKeysState& Mods = Event.GetModifierKeys();
		if ((Event.GetKey() == EKeys::Escape || Event.GetKey() == EKeys::Tilde) &&
			Mods.IsShiftDown() && !Mods.IsControlDown() && !Mods.IsAltDown() &&
			!Mods.IsCommandDown())
		{
			ShellChordKeys.Add(Event.GetKey());
			return false;
		}
		return Domain->HandleClientKey(Event, true);
	}
	return true;
}

bool FAcLegacyViewInputPreprocessor::HandleKeyUpEvent(FSlateApplication&,
	const FKeyEvent& Event)
{
	if (ShellChordKeys.Remove(Event.GetKey()) > 0) return false;
	if (UAcLegacyViewDomain* Domain = Owner.Get())
	{
		return Domain->HandleClientKey(Event, false);
	}
	return true;
}

bool FAcLegacyViewInputPreprocessor::HandleMouseButtonDownEvent(FSlateApplication&,
	const FPointerEvent& Event)
{
	if (UAcLegacyViewDomain* Domain = Owner.Get())
	{
		return Domain->HandleClientMouseButton(Event, true, false);
	}
	return true;
}

bool FAcLegacyViewInputPreprocessor::HandleMouseButtonUpEvent(FSlateApplication&,
	const FPointerEvent& Event)
{
	if (UAcLegacyViewDomain* Domain = Owner.Get())
	{
		return Domain->HandleClientMouseButton(Event, false, false);
	}
	return true;
}

bool FAcLegacyViewInputPreprocessor::HandleMouseButtonDoubleClickEvent(FSlateApplication&,
	const FPointerEvent& Event)
{
	if (UAcLegacyViewDomain* Domain = Owner.Get())
	{
		return Domain->HandleClientMouseButton(Event, true, true);
	}
	return true;
}

bool FAcLegacyViewInputPreprocessor::HandleMouseMoveEvent(FSlateApplication&,
	const FPointerEvent& Event)
{
	if (UAcLegacyViewDomain* Domain = Owner.Get())
		return Domain->HandleClientMouseMove(Event);
	return true;
}

bool FAcLegacyViewInputPreprocessor::HandleMouseWheelOrGestureEvent(FSlateApplication&,
	const FPointerEvent& Event, const FPointerEvent*)
{
	if (UAcLegacyViewDomain* Domain = Owner.Get())
		return Domain->HandleClientMouseWheel(Event);
	return true;
}

const TCHAR* FAcLegacyViewInputPreprocessor::GetDebugName() const
{
	return TEXT("FAcLegacyViewInputPreprocessor");
}

#if PLATFORM_WINDOWS
bool FAcLegacyViewWindowsMessageHandler::ProcessMessage(HWND WindowHandle,
	uint32 Message, WPARAM WParam, LPARAM LParam, int32&)
{
	if (Message == WM_CHAR || Message == WM_IME_CHAR ||
		Message == WM_IME_STARTCOMPOSITION ||
		Message == WM_IME_COMPOSITION ||
		Message == WM_IME_ENDCOMPOSITION)
	{
		if (UAcLegacyViewDomain* Domain = Owner.Get())
		{
			Domain->HandleNativeTextMessage(WindowHandle, Message,
				static_cast<uint64>(WParam), static_cast<int64>(LParam));
		}
	}
	// Observe and mirror only. Known text/IME messages are handled by the
	// platform application before external-handler return values are consulted.
	return false;
}
#endif
