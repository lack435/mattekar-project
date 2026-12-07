#pragma once

// Shared Win32 event encoding for hidden-acclient input. ADR 0008 Decal
// forwarding posts these messages directly; ADR 0022 Original View puts the
// identical payloads on the ordered bridge queue for client-thread dispatch.

#include "CoreMinimal.h"
#include "AcInputActionCatalog.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

struct FAcClientKeyMessage
{
	uint32 Message = 0u;
	uint32 VirtualKey = 0u;
	uint32 LParam = 0u;
};

struct FAcClientMouseButton
{
	uint32 Down = 0u;
	uint32 Up = 0u;
	uint32 DoubleClick = 0u;
	uint32 Mask = 0u;
};

// The Windows virtual key for Key, or 0 when the active layout cannot resolve one.
inline uint32 AcResolveKeyboardVirtualKey(const FKey& Key)
{
	if (Key == EKeys::LeftMouseButton) return VK_LBUTTON;
	if (Key == EKeys::RightMouseButton) return VK_RBUTTON;
	if (Key == EKeys::MiddleMouseButton) return VK_MBUTTON;
	if (Key == EKeys::ThumbMouseButton) return VK_XBUTTON1;
	if (Key == EKeys::ThumbMouseButton2) return VK_XBUTTON2;
	if (Key == EKeys::BackSpace) return VK_BACK;
	if (Key == EKeys::Delete) return VK_DELETE;
	if (Key == EKeys::Insert) return VK_INSERT;
	if (Key == EKeys::Home) return VK_HOME;
	if (Key == EKeys::End) return VK_END;
	if (Key == EKeys::PageUp) return VK_PRIOR;
	if (Key == EKeys::PageDown) return VK_NEXT;
	if (Key == EKeys::Left) return VK_LEFT;
	if (Key == EKeys::Right) return VK_RIGHT;
	if (Key == EKeys::Up) return VK_UP;
	if (Key == EKeys::Down) return VK_DOWN;
	if (Key == EKeys::Enter || Key == AcInputKeys::NumPadEnter) return VK_RETURN;
	if (Key == EKeys::Tab) return VK_TAB;
	if (Key == EKeys::Escape) return VK_ESCAPE;
	const uint32* KeyCode = nullptr;
	const uint32* CharCode = nullptr;
	FInputKeyManager::Get().GetCodesFromKey(Key, KeyCode, CharCode);
	if (KeyCode != nullptr && *KeyCode != 0u) return *KeyCode;
	if (CharCode != nullptr && *CharCode != 0u)
	{
		// CharCode is a printable character, not a Windows virtual-key code.
		// In particular, lowercase 'w' is 0x77 (VK_F8), not VK_W. Resolve it
		// through the active layout before constructing a WM_KEYDOWN payload.
		const SHORT Scan = VkKeyScanExW(static_cast<WCHAR>(*CharCode),
			GetKeyboardLayout(0));
		if (Scan != -1) return static_cast<uint32>(LOBYTE(Scan));
	}
	return 0u;
}

// As AcResolveKeyboardVirtualKey, but falls back to the raw character code for a WM_KEYDOWN payload.
inline uint32 AcMapKeyboardVirtualKey(const FKey& Key)
{
	if (const uint32 VirtualKey = AcResolveKeyboardVirtualKey(Key))
	{
		return VirtualKey;
	}
	const uint32* KeyCode = nullptr;
	const uint32* CharCode = nullptr;
	FInputKeyManager::Get().GetCodesFromKey(Key, KeyCode, CharCode);
	return CharCode ? *CharCode : 0u;
}

inline uint32 AcMapKeyboardVirtualKey(const FKeyEvent& Event)
{
	const uint32 EventVirtualKey = Event.GetKeyCode();
	return EventVirtualKey != 0u
		? EventVirtualKey : AcMapKeyboardVirtualKey(Event.GetKey());
}

inline bool AcMapMouseButton(const FKey& Key, FAcClientMouseButton& Out)
{
	if (Key == EKeys::LeftMouseButton)
		Out = {WM_LBUTTONDOWN, WM_LBUTTONUP, WM_LBUTTONDBLCLK, MK_LBUTTON};
	else if (Key == EKeys::RightMouseButton)
		Out = {WM_RBUTTONDOWN, WM_RBUTTONUP, WM_RBUTTONDBLCLK, MK_RBUTTON};
	else if (Key == EKeys::MiddleMouseButton)
		Out = {WM_MBUTTONDOWN, WM_MBUTTONUP, WM_MBUTTONDBLCLK, MK_MBUTTON};
	else
		return false;
	return true;
}

inline bool AcIsAltVirtualKey(uint32 VirtualKey)
{
	return VirtualKey == VK_MENU || VirtualKey == VK_LMENU ||
		VirtualKey == VK_RMENU;
}

/**
 * #3728: whether Key is the extended twin of a key it shares a virtual key with. Num Enter is VK_RETURN, and only the
 * key message's extended bit (lParam bit 24) tells it from the main Enter; the client reads its key as the scan code
 * plus 0x80 for that bit (DIK_NUMPADENTER, 0x9C), so the bit must ride on its press and its release alike.
 */
inline bool AcIsExtendedTwinKey(const FKey& Key)
{
	return Key == AcInputKeys::NumPadEnter;
}

inline FAcClientKeyMessage AcPackVirtualKeyMessage(uint32 SourceVirtualKey,
	bool bDown, bool bRepeat, bool bAltDown, bool bExtendedTwin = false)
{
	FAcClientKeyMessage Out;
	if (SourceVirtualKey == 0u) return Out;
	Out.VirtualKey = SourceVirtualKey;
	if (SourceVirtualKey == VK_LSHIFT || SourceVirtualKey == VK_RSHIFT)
		Out.VirtualKey = VK_SHIFT;
	else if (SourceVirtualKey == VK_LCONTROL || SourceVirtualKey == VK_RCONTROL)
		Out.VirtualKey = VK_CONTROL;
	else if (AcIsAltVirtualKey(SourceVirtualKey))
		Out.VirtualKey = VK_MENU;
	const bool bAlt = bAltDown || AcIsAltVirtualKey(SourceVirtualKey);
	const HKL Layout = GetKeyboardLayout(0);
	const UINT ScanEx = MapVirtualKeyExW(SourceVirtualKey, MAPVK_VK_TO_VSC_EX, Layout);
	const bool bExtended = bExtendedTwin || (ScanEx & 0xFF00u) == 0xE000u ||
		(ScanEx & 0xFF00u) == 0xE100u;
	Out.LParam = 1u | ((ScanEx & 0xFFu) << 16);
	if (bExtended) Out.LParam |= 1u << 24;
	if (bAlt) Out.LParam |= 1u << 29;
	if (bRepeat || !bDown) Out.LParam |= 1u << 30;
	if (!bDown) Out.LParam |= 1u << 31;
	Out.Message = bAlt ? (bDown ? WM_SYSKEYDOWN : WM_SYSKEYUP)
		: (bDown ? WM_KEYDOWN : WM_KEYUP);
	return Out;
}

inline FAcClientKeyMessage AcPackKeyMessage(const FKeyEvent& Event, bool bDown)
{
	const uint32 VirtualKey = AcMapKeyboardVirtualKey(Event);
	return AcPackVirtualKeyMessage(VirtualKey, bDown, Event.IsRepeat(),
		Event.GetModifierKeys().IsAltDown(), AcIsExtendedTwinKey(Event.GetKey()));
}

inline uint32 AcPackClientPoint(int32 X, int32 Y)
{
	auto Clamp16 = [](int32 Value) -> int32
	{
		return FMath::Clamp(Value, -32768, 32767);
	};
	return static_cast<uint32>(MAKELPARAM(Clamp16(X), Clamp16(Y)));
}

/**
 * #6997: Decal hears only the pointer events UE forwards to it, so without a final move it keeps the hover
 * it last saw (a Virindi bar tooltip) after the pointer leaves its pixels. Retail Decal sees every move the
 * game window gets. This tracks whether Decal last had the pointer and says when it is owed one leave move.
 */
class FAcDecalHoverTracker final
{
public:
	/** A pointer event went to Decal. */
	void NoteOnDecal() { bOnDecal = true; }
	/** The pointer is off Decal. True once per leave: Decal is then owed a move to AcDecalHoverLeavePoint. */
	bool TakeLeave()
	{
		const bool bLeave = bOnDecal;
		bOnDecal = false;
		return bLeave;
	}

private:
	bool bOnDecal = false;
};

/** A client point outside every Decal window, so a move there ends any Decal hover. */
inline constexpr int32 AcDecalHoverLeaveCoordinate = -1;
#endif
