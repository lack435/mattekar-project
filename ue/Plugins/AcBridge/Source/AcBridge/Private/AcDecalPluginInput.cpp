#include "AcDecalPluginInput.h"

#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "Layout/Geometry.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#if PLATFORM_WINDOWS
static FKey PointerButton(uint32 Message)
{
	if (Message >= WM_LBUTTONDOWN && Message <= WM_LBUTTONDBLCLK)
	{
		return EKeys::LeftMouseButton;
	}
	if (Message >= WM_RBUTTONDOWN && Message <= WM_RBUTTONDBLCLK)
	{
		return EKeys::RightMouseButton;
	}
	return Message >= WM_MBUTTONDOWN && Message <= WM_MBUTTONDBLCLK ? EKeys::MiddleMouseButton : EKeys::Invalid;
}

static FModifierKeysState PluginModifiers(const FAcPluginInputState& State)
{
	return FModifierKeysState(State.bShiftDown, false, State.bControlDown, false, State.bAltDown, false, false, false,
		false);
}

static FPointerEvent PluginPointerEvent(const FAcPluginInputState& State, const FKey& Button,
	const FModifierKeysState& Modifiers)
{
	return FPointerEvent(FSlateApplicationBase::CursorUserIndex, FSlateApplicationBase::CursorPointerIndex,
		State.LastPointer, State.LastPointer, State.SlateButtons, Button, 0.0f, Modifiers);
}

static FKeyEvent PluginKeyEvent(uint32 VirtualKey, TCHAR Character, const FAcPluginInputState& State, bool bRepeat)
{
	return FKeyEvent(FInputKeyManager::Get().GetKeyFromCodes(VirtualKey, Character), PluginModifiers(State),
		FSlateApplicationBase::CursorUserIndex, bRepeat, Character, VirtualKey);
}
#endif

void AcReplayPluginPointer(FSlateApplication& SlateApp, const FGeometry& OverlayGeometry, uint32 Message, uint32 WParam,
	uint32 LParam, FAcPluginInputState& State)
{
#if PLATFORM_WINDOWS
	const FVector2D Pixel(static_cast<int16>(LParam & 0xFFFFu) + 0.5, static_cast<int16>(LParam >> 16) + 0.5);
	State.LastPointer = OverlayGeometry.LocalToAbsolute(Pixel);
	// Slate's buttons are the ones this replay pressed: a plugin may post a press without its own MK_ bit.
	const FKey Button = PointerButton(Message);
	const bool bPress = Message == WM_LBUTTONDOWN || Message == WM_RBUTTONDOWN || Message == WM_MBUTTONDOWN ||
		Message == WM_LBUTTONDBLCLK || Message == WM_RBUTTONDBLCLK || Message == WM_MBUTTONDBLCLK;
	const bool bRelease = Message == WM_LBUTTONUP || Message == WM_RBUTTONUP || Message == WM_MBUTTONUP;
	if (bRelease && !State.SlateButtons.Contains(Button))
	{
		return; // Its press never reached Slate (a reset let it go already).
	}
	if (bPress)
	{
		State.SlateButtons.Add(Button);
	}
	else if (bRelease)
	{
		State.SlateButtons.Remove(Button);
	}
	const FModifierKeysState Modifiers((WParam & MK_SHIFT) != 0, false, (WParam & MK_CONTROL) != 0, false, false, false,
		false, false, false);
	const FPointerEvent Event = PluginPointerEvent(State, Button, Modifiers);
	switch (Message)
	{
	case WM_MOUSEMOVE:
		SlateApp.ProcessMouseMoveEvent(Event);
		break;
	case WM_LBUTTONDOWN:
	case WM_RBUTTONDOWN:
	case WM_MBUTTONDOWN:
		SlateApp.ProcessMouseButtonDownEvent(nullptr, Event);
		break;
	case WM_LBUTTONUP:
	case WM_RBUTTONUP:
	case WM_MBUTTONUP:
		SlateApp.ProcessMouseButtonUpEvent(Event);
		break;
	case WM_LBUTTONDBLCLK:
	case WM_RBUTTONDBLCLK:
	case WM_MBUTTONDBLCLK:
		SlateApp.ProcessMouseButtonDoubleClickEvent(nullptr, Event);
		break;
	default:
		break;
	}
#else
	(void)SlateApp;
	(void)OverlayGeometry;
	(void)Message;
	(void)WParam;
	(void)LParam;
	(void)State;
#endif
}

TCHAR AcPluginKeyCharacter(uint32 VirtualKey, uint32 LParam, const FAcPluginInputState& State, bool bCapsLock)
{
#if PLATFORM_WINDOWS
	// Without touching the thread's dead-key state (flag bit 2).
	BYTE Keys[256]{};
	Keys[VK_SHIFT] = State.bShiftDown ? 0x80 : 0;
	Keys[VK_CONTROL] = State.bControlDown ? 0x80 : 0;
	Keys[VK_MENU] = State.bAltDown ? 0x80 : 0;
	Keys[VK_CAPITAL] = bCapsLock ? 1 : 0;
	WCHAR Typed[4]{};
	const int32 Count = ToUnicode(VirtualKey, (LParam >> 16) & 0xFFu, Keys, Typed, UE_ARRAY_COUNT(Typed), 1u << 2);
	return Count == 1 ? static_cast<TCHAR>(Typed[0]) : 0;
#else
	(void)VirtualKey;
	(void)LParam;
	(void)State;
	(void)bCapsLock;
	return 0;
#endif
}

bool AcReplayPluginKey(FSlateApplication& SlateApp, uint32 Message, uint32 VirtualKey, uint32 LParam,
	FAcPluginInputState& State, bool bTyping)
{
#if PLATFORM_WINDOWS
	const bool bDown = Message == WM_KEYDOWN || Message == WM_SYSKEYDOWN;
	const bool bUp = Message == WM_KEYUP || Message == WM_SYSKEYUP;
	if ((!bDown && !bUp) || VirtualKey == 0 || VirtualKey >= 256)
	{
		return false;
	}
	switch (VirtualKey)
	{
	case VK_SHIFT:
	case VK_LSHIFT:
	case VK_RSHIFT:
		State.bShiftDown = bDown;
		return false;
	case VK_CONTROL:
	case VK_LCONTROL:
	case VK_RCONTROL:
		State.bControlDown = bDown;
		return false;
	case VK_MENU:
	case VK_LMENU:
	case VK_RMENU:
		State.bAltDown = bDown;
		return false;
	default:
		break;
	}
	if (bUp)
	{
		// The release of a press Slate took goes to Slate wherever focus went since, and to the bindings as well.
		if (State.SlateKeys.Remove(VirtualKey) > 0)
		{
			SlateApp.ProcessKeyUpEvent(PluginKeyEvent(VirtualKey, 0, State, false));
		}
		return false;
	}
	if (!bTyping)
	{
		return false;
	}
	const TCHAR Character = AcPluginKeyCharacter(VirtualKey, LParam, State, (GetKeyState(VK_CAPITAL) & 1) != 0);
	const bool bRepeat = (LParam & (1u << 30)) != 0u;
	State.SlateKeys.Add(VirtualKey);
	SlateApp.ProcessKeyDownEvent(PluginKeyEvent(VirtualKey, Character, State, bRepeat));
	if (Character >= TEXT(' ') && !State.bControlDown && !State.bAltDown)
	{
		SlateApp.ProcessKeyCharEvent(FCharacterEvent(Character, PluginModifiers(State),
			FSlateApplicationBase::CursorUserIndex, bRepeat));
	}
	return true;
#else
	(void)SlateApp;
	(void)Message;
	(void)VirtualKey;
	(void)LParam;
	(void)State;
	(void)bTyping;
	return false;
#endif
}

void AcReleasePluginInput(FSlateApplication& SlateApp, FAcPluginInputState& State)
{
#if PLATFORM_WINDOWS
	State.bShiftDown = false;
	State.bControlDown = false;
	State.bAltDown = false;
	const TSet<uint32> Keys = MoveTemp(State.SlateKeys);
	State.SlateKeys.Reset();
	for (const uint32 VirtualKey : Keys)
	{
		SlateApp.ProcessKeyUpEvent(PluginKeyEvent(VirtualKey, 0, State, false));
	}
	const TSet<FKey> Buttons = State.SlateButtons;
	for (const FKey& Button : Buttons)
	{
		State.SlateButtons.Remove(Button);
		SlateApp.ProcessMouseButtonUpEvent(PluginPointerEvent(State, Button, PluginModifiers(State)));
	}
#else
	(void)SlateApp;
	State = FAcPluginInputState();
#endif
}
