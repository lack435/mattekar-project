#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Misc/Parse.h"

/** The value parsers the spell effect tables share (FAcSpellProjectileTable, FAcSpellAuraTable). */
namespace AcSpellTableParsing
{
	/** A 0x-prefixed id of one to eight hex digits. */
	inline bool ReadHex(const FString& Text, uint32& OutId)
	{
		if (!Text.StartsWith(TEXT("0x"), ESearchCase::IgnoreCase) || Text.Len() < 3 || Text.Len() > 10)
		{
			return false;
		}
		for (int32 Index = 2; Index < Text.Len(); ++Index)
		{
			if (!FChar::IsHexDigit(Text[Index]))
			{
				return false;
			}
		}
		OutId = static_cast<uint32>(FParse::HexNumber(*Text.Mid(2)));
		return true;
	}

	/** Lower-case letters and digits, starting with a letter: what the survey's --row and a tool argument carry. */
	inline bool IsLookName(const FString& Name)
	{
		if (Name.IsEmpty() || !FChar::IsLower(Name[0]))
		{
			return false;
		}
		for (const TCHAR Character : Name)
		{
			if (!FChar::IsLower(Character) && !FChar::IsDigit(Character))
			{
				return false;
			}
		}
		return true;
	}

	/** "#RRGGBB" (sRGB) as a linear colour, alpha 1. */
	inline bool ReadTint(const FString& Text, FLinearColor& OutTint)
	{
		if (Text.Len() != 7 || Text[0] != TEXT('#'))
		{
			return false;
		}
		for (int32 Index = 1; Index < Text.Len(); ++Index)
		{
			if (!FChar::IsHexDigit(Text[Index]))
			{
				return false;
			}
		}
		OutTint = FLinearColor(FColor::FromHex(Text));
		return true;
	}
}
