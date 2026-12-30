#include "AcNativeWireText.h"

#include "combat_text_wire.h"
#include "Misc/Optional.h"

/** Character's Windows-1252 byte; unset for one the code page cannot carry. */
static TOptional<uint8> FindWireByte(TCHAR Character)
{
	const uint32 Code = static_cast<uint32>(Character);
	if (Code < 0x80u || (Code >= 0xA0u && Code <= 0xFFu))
	{
		return static_cast<uint8>(Code);
	}
	for (uint32 Byte = 0x80u; Byte < 0xA0u; ++Byte)
	{
		if (AcCombatTextWire::Cp1252CodePoint(static_cast<uint8>(Byte)) == Code)
		{
			return static_cast<uint8>(Byte);
		}
	}
	return {};
}

FString AcDecodeNativeWireText(std::string_view Text)
{
	FString Result;
	Result.Reserve(static_cast<int32>(Text.size()));
	for (const char Byte : Text)
	{
		Result.AppendChar(static_cast<TCHAR>(AcCombatTextWire::Cp1252CodePoint(static_cast<uint8>(Byte))));
	}
	return Result;
}

std::string AcEncodeNativeWireText(FStringView Text)
{
	std::string Result;
	Result.reserve(static_cast<size_t>(Text.Len()));
	for (const TCHAR Character : Text)
	{
		Result.push_back(static_cast<char>(FindWireByte(Character).Get(static_cast<uint8>('?'))));
	}
	return Result;
}

bool AcIsNativeTypedText(FStringView Text)
{
	for (const TCHAR Character : Text)
	{
		const uint32 Code = static_cast<uint32>(Character);
		if (Code < 0x20u || (Code >= 0x7Fu && Code < 0xA0u) || !FindWireByte(Character))
		{
			return false;
		}
	}
	return true;
}
