#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

#include <string_view>

/**
 * #3987: a book's words as the client holds them. The client's text is single-byte Windows-1252 (ACE writes every
 * string in code page 1252, as the bridge's chat ring decodes it, bridge/src/combat_text_wire.h): the reader decodes a
 * page with it, and the writer encodes the player's page with its inverse.
 */
namespace AcBookCodePage
{
	/**
	 * Length bytes of Buffer as text. Bytes 0x80-0x9F go through the code page's table, its five undefined bytes to the
	 * same C1 code points, as Windows does; every other byte is its own code point.
	 */
	FString Decode(const char* Buffer, int32 Length);

	/** All of Text, as above. */
	FString Decode(std::string_view Text);

	/** Character as its Windows-1252 byte; false for a character the code page cannot carry. */
	bool EncodeCharacter(TCHAR Character, uint8& OutByte);

	/**
	 * Text as Windows-1252 bytes into OutBuffer (Capacity bytes), the rest zeroed; OutLength is the bytes written.
	 * False, writing nothing, when a character cannot be carried or the text does not fit below Capacity.
	 */
	bool Encode(const FString& Text, char* OutBuffer, int32 Capacity, int32& OutLength);

	/**
	 * What the player typed, as a page can hold it: CRLF (or a lone CR) is a new line, other control characters and
	 * characters Windows-1252 cannot carry are dropped, and the text stops at MaxCharacters (one byte each).
	 */
	FString FilterPageText(const FString& Typed, int32 MaxCharacters);

	/** Retail's blank page (gmBookUI::PageTextBlank): nothing but spaces and new lines. */
	bool IsBlank(const FString& Text);
}
