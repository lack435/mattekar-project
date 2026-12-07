#pragma once

#include "GenericPlatform/GenericApplication.h"
#include "HAL/Platform.h"
#include "Templates/SharedPointer.h"

class IInputProcessor;
class UAcChatDomain;
struct FKeyEvent;

/**
 * Review C9-3: "/" and "@" pressed over the world open the chat entry and type themselves there. They
 * are fixed characters, not bindable actions: the key that types one is read from the player's own
 * keyboard layout (Shift+2 types "@" on a US layout, AltGr+Q on a German one), and a key the player
 * bound exactly to an action stays that action's.
 */
namespace AcChatStartKeys
{
	/** The characters that open the entry. */
	inline constexpr TCHAR Characters[] = {TEXT('/'), TEXT('@')};

	/** How a keyboard layout types a character: its virtual key and the modifiers held for it. */
	struct FScan
	{
		uint32 VirtualKey = 0u;
		bool bShift = false;
		bool bControl = false;
		bool bAlt = false;

		bool IsValid() const { return VirtualKey != 0u; }
	};

	/**
	 * Decode a VkKeyScanEx result: the low byte is the virtual key, the high byte the shift state (1
	 * Shift, 2 Ctrl, 4 Alt; AltGr is Ctrl+Alt). -1, or a shift state with any other bit, is no key.
	 */
	FScan DecodeScan(int16 Result);
	/** A key-down of KeyCode (its virtual key) with Modifiers types Scan's character: the same key, exactly its modifiers. */
	bool Matches(const FScan& Scan, uint32 KeyCode, const FModifierKeysState& Modifiers);
	/** The start character Event types on the current keyboard layout, or 0 (none, or not Windows). */
	TCHAR FindTypedCharacter(const FKeyEvent& Event);
	/** The input preprocessor that hands a start key's down to Domain (HandleStartKeyDown), last in line. */
	TSharedRef<IInputProcessor> MakeWatcher(UAcChatDomain& Domain);
}
