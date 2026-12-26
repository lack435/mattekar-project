#pragma once

#include "Containers/StringView.h"
#include "Containers/UnrealString.h"

#include <string>
#include <string_view>

THIRD_PARTY_INCLUDES_START
#include "combat_text_wire.h"
THIRD_PARTY_INCLUDES_END

// The game's narrow strings are Windows-1252, one byte a character: retail types and shows accented letters as such.
FString AcDecodeNativeWireText(std::string_view Text);

// The same text as UTF-8 into a fixed text field of a UI struct: zero-terminated, never cut inside a character.
template <SIZE_T Capacity>
void AcCopyNativeWireText(std::string_view Text, char (&Out)[Capacity])
{
	AcCombatTextWire::CopyCp1252ToUtf8(Text.data(), static_cast<uint32>(Text.size()), Out, static_cast<uint32>(Capacity));
}

// Text as Windows-1252 bytes; a character the code page cannot carry becomes '?', so no other bytes reach the server.
std::string AcEncodeNativeWireText(FStringView Text);

// True when every character of a typed line is printable and the wire can carry it.
bool AcIsNativeTypedText(FStringView Text);
