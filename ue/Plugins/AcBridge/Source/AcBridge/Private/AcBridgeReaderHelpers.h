#pragma once

#include "AcBridgeReaderTypes.h"
#include "CoreMinimal.h"

// Copy a NUL-terminated inline UTF-8 buffer without trusting the producer to
// place a terminator inside the fixed-capacity protocol field.
inline FString AcCopyInlineName(const char* Buffer, int32 Capacity)
{
	int32 Length = 0;
	while (Length < Capacity && Buffer[Length] != 0)
	{
		++Length;
	}
	return FString(FUTF8ToTCHAR(Buffer, Length));
}

// v118: the UTF-8 byte span [ByteOffset, ByteOffset + ByteLength) of an inline buffer as the span the same
// characters have in AcCopyInlineName's FString, in TCHARs. False (both 0) when the span is empty, runs past
// the text, or starts or ends inside a character.
inline bool AcUtf8SpanToTchar(const char* Buffer, int32 Capacity, int32 ByteOffset, int32 ByteLength,
	int32& OutStart, int32& OutLength)
{
	OutStart = 0;
	OutLength = 0;
	int32 Length = 0;
	while (Length < Capacity && Buffer[Length] != 0)
	{
		++Length;
	}
	if (ByteLength <= 0 || ByteOffset < 0 || ByteOffset + ByteLength > Length)
	{
		return false;
	}
	const int32 ByteEnd = ByteOffset + ByteLength;
	const bool bStartsInside = (static_cast<uint8>(Buffer[ByteOffset]) & 0xC0u) == 0x80u;
	const bool bEndsInside = ByteEnd < Length && (static_cast<uint8>(Buffer[ByteEnd]) & 0xC0u) == 0x80u;
	if (bStartsInside || bEndsInside)
	{
		return false;
	}
	OutStart = ByteOffset > 0 ? FUTF8ToTCHAR(Buffer, ByteOffset).Length() : 0;
	OutLength = FUTF8ToTCHAR(Buffer + ByteOffset, ByteLength).Length();
	return OutLength > 0;
}

// v156 (#3804): the entries packed in an appraisal's examine_text (kind, tone, label NUL, value NUL), in order. Stops
// at the first entry that runs past the bytes the producer said it used, so a malformed record yields a prefix.
inline void AcDecodeExamineText(const char* Text, uint32 Bytes, uint32 Count, TArray<FAcUiExamineTextEntry>& Out)
{
	const int32 Used = static_cast<int32>(FMath::Min<uint32>(Bytes, AC_UI_EXAMINE_TEXT_MAX));
	int32 At = 0;
	for (uint32 Index = 0; Index < Count && At + 2 <= Used; ++Index)
	{
		int32 LabelEnd = At + 2;
		while (LabelEnd < Used && Text[LabelEnd] != 0)
		{
			++LabelEnd;
		}
		int32 ValueEnd = LabelEnd + 1;
		while (ValueEnd < Used && Text[ValueEnd] != 0)
		{
			++ValueEnd;
		}
		if (ValueEnd >= Used)
		{
			return;
		}
		FAcUiExamineTextEntry& Entry = Out.AddDefaulted_GetRef();
		Entry.Kind = static_cast<uint8>(Text[At]);
		Entry.Tone = static_cast<uint8>(Text[At + 1]);
		Entry.Label = FString(FUTF8ToTCHAR(Text + At + 2, LabelEnd - At - 2));
		Entry.Value = FString(FUTF8ToTCHAR(Text + LabelEnd + 1, ValueEnd - LabelEnd - 1));
		At = ValueEnd + 1;
	}
}
