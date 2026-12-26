#include "AcBookCodePage.h"

#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"

/** Windows-1252's bytes 0x80-0x9F; the five it leaves undefined map to the same C1 code points, as Windows does. */
static const TCHAR GAcBookCodePageHigh[32] = {
	0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
	0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
	0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
	0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178};

FString AcBookCodePage::Decode(const char* Buffer, int32 Length)
{
	FString Text;
	Text.Reserve(Length);
	for (int32 Index = 0; Index < Length; ++Index)
	{
		const uint8 Byte = static_cast<uint8>(Buffer[Index]);
		Text.AppendChar(Byte >= 0x80u && Byte < 0xA0u ? GAcBookCodePageHigh[Byte - 0x80u] : static_cast<TCHAR>(Byte));
	}
	return Text;
}

FString AcBookCodePage::Decode(std::string_view Text)
{
	return Decode(Text.data(), static_cast<int32>(Text.size()));
}

bool AcBookCodePage::EncodeCharacter(TCHAR Character, uint8& OutByte)
{
	const uint32 Code = static_cast<uint32>(Character);
	if (Code < 0x80u || (Code >= 0xA0u && Code <= 0xFFu))
	{
		OutByte = static_cast<uint8>(Code);
		return true;
	}
	for (int32 Index = 0; Index < 32; ++Index)
	{
		if (static_cast<uint32>(GAcBookCodePageHigh[Index]) == Code)
		{
			OutByte = static_cast<uint8>(0x80 + Index);
			return true;
		}
	}
	return false;
}

bool AcBookCodePage::Encode(const FString& Text, char* OutBuffer, int32 Capacity, int32& OutLength)
{
	OutLength = 0;
	if (Text.Len() >= Capacity)
	{
		return false;
	}
	for (int32 Index = 0; Index < Text.Len(); ++Index)
	{
		uint8 Byte = 0u;
		if (!EncodeCharacter(Text[Index], Byte))
		{
			return false;
		}
	}
	FMemory::Memzero(OutBuffer, Capacity);
	for (int32 Index = 0; Index < Text.Len(); ++Index)
	{
		uint8 Byte = 0u;
		EncodeCharacter(Text[Index], Byte);
		OutBuffer[Index] = static_cast<char>(Byte);
	}
	OutLength = Text.Len();
	return true;
}

FString AcBookCodePage::FilterPageText(const FString& Typed, int32 MaxCharacters)
{
	FString Text;
	Text.Reserve(FMath::Min(Typed.Len(), MaxCharacters));
	for (int32 Index = 0; Index < Typed.Len() && Text.Len() < MaxCharacters; ++Index)
	{
		const TCHAR Character = Typed[Index];
		if (Character == TEXT('\r'))
		{
			// CRLF is one new line; a lone CR is one too.
			if (Index + 1 < Typed.Len() && Typed[Index + 1] == TEXT('\n'))
			{
				continue;
			}
			Text.AppendChar(TEXT('\n'));
			continue;
		}
		const uint32 Code = static_cast<uint32>(Character);
		const bool bControl = Code < 0x20u || (Code >= 0x7Fu && Code < 0xA0u);
		uint8 Byte = 0u;
		if ((Character == TEXT('\n') || !bControl) && EncodeCharacter(Character, Byte))
		{
			Text.AppendChar(Character);
		}
	}
	return Text;
}

bool AcBookCodePage::IsBlank(const FString& Text)
{
	for (const TCHAR Character : Text)
	{
		if (Character != TEXT(' ') && Character != TEXT('\n'))
		{
			return false;
		}
	}
	return true;
}
