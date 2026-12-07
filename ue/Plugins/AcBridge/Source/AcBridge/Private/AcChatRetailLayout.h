#pragma once

#include "HAL/Platform.h"
#include "Math/IntRect.h"
#include "Misc/Optional.h"

struct FAcRetailWindowLimits;
struct FAcChatLogLine;
class FAcBridgeReader;
class IAcOriginalViewRetailWindow;

/** Element ids of retail's main chat window (layout 0x2100006F; re/wire/ui-chat.md) that Mattekar drives. */
namespace AcChatRetail
{
	inline constexpr TCHAR FontFacePreference[] = TEXT("UI.ChatFontFace");
	inline constexpr uint32 LayoutId = 0x2100006Fu;
	inline constexpr uint32 RootKey = 0x10000600u;
	/** The chat log, a text element, and the indicator in its corner that shows new text below the view. */
	inline constexpr uint32 Log = 0x10000011u;
	inline constexpr uint32 NewTextIndicator = 0x1000048Cu;
	/** The indicator's states: new text arrived while scrolled up, and none. */
	inline constexpr uint32 NewTextShown = 1u;
	inline constexpr uint32 NewTextHidden = 0x0Du;
	/** The input line's editable text and its Send button. */
	inline constexpr uint32 Entry = 0x10000016u;
	/** The entry's states: active (its framed look, while it has the keyboard) and at rest (its default). */
	inline constexpr uint32 EntryActive = 4u;
	inline constexpr uint32 EntryRest = 0u;
	inline constexpr uint32 SendButton = 0x10000019u;
	inline constexpr uint32 TalkFocusMenu = 0x10000014u;
	inline constexpr uint32 MaximizeButton = 0x1000046Fu;
	inline constexpr uint32 Maximized = 0x10000047u;
	inline constexpr uint32 Restored = 0x10000048u;
	inline constexpr uint32 FloatingLayoutId = 0x2100005Bu;
	inline constexpr uint32 FloatingRootKey = 0x100004F7u;
	inline constexpr uint32 FirstFloatingButton = 0x10000522u;
	inline constexpr int32 FloatingCount = 4;
	inline constexpr uint32 FloatingClose = 0x1000052Au;
	inline constexpr uint32 FloatingTitleDrag = 0x10000529u;
	inline constexpr uint32 FloatingTitle = 0x100004D9u;
	inline constexpr uint32 FloatingButtonShown = 6u;
	inline constexpr uint32 FloatingButtonHidden = 1u;
	FIntRect ToggleMaximizeBox(const FIntRect& Box, int32 ScreenHeight, const FAcRetailWindowLimits& Limits,
		TOptional<FIntRect>& RestoreBox);
	bool IsTimestampEnabled(const FAcBridgeReader& Reader, int64 PlayerIid);
	void AppendLine(IAcOriginalViewRetailWindow& Window, const FAcChatLogLine& Line);
	bool SelectsFloatingText(int32 Index, int32 TextType);
	bool SelectsFilteredText(int32 FloatingIndex, int32 TextType, TOptional<uint64> Mask);
	bool SelectsWindowText(int32 FloatingIndex, const FAcChatLogLine& Line);
	/** Retail's line type for a Mattekar line it never prints, and for its centre-screen lines (not in this window). */
	inline constexpr int32 NoTextType = -1;
	inline constexpr int32 ScreenTextType = 0x1A;
}
