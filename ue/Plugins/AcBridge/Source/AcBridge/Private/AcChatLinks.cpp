#include "AcChatLinks.h"

#include "Misc/CString.h"

static constexpr TCHAR GAcChatLinkOpen[] = TEXT("<Tell:IIDString:");
static constexpr TCHAR GAcChatLinkClose[] = TEXT("<\\Tell>");
static constexpr TCHAR GAcChatLinkEscapedClose[] = TEXT("<\\\\Tell>");
static constexpr int32 GAcChatLinkOpenLength = UE_ARRAY_COUNT(GAcChatLinkOpen) - 1;

struct FAcChatLinkSpan
{
	uint32 Id = 0;
	int32 PayloadStart = 0;
	int32 HeaderEnd = 0;
	int32 LabelEnd = 0;
	int32 Next = 0;
};

// The tag's id: a uint32 in decimal, or in hex after 0x (retail writes 0x%08X; plugins write either).
static bool ParseLinkId(const FString& Token, uint32& OutId)
{
	const bool bHex = Token.StartsWith(TEXT("0x"), ESearchCase::IgnoreCase);
	const FString Digits = bHex ? Token.Mid(2) : Token;
	if (Digits.IsEmpty() || Digits.Len() > (bHex ? 8 : 10))
	{
		return false;
	}
	uint64 Value = 0;
	for (const TCHAR Character : Digits)
	{
		const int32 Digit = FChar::IsDigit(Character) ? Character - TEXT('0')
			: bHex && FChar::IsHexDigit(Character) ? FChar::ToUpper(Character) - TEXT('A') + 10 : -1;
		if (Digit < 0)
		{
			return false;
		}
		Value = Value * (bHex ? 16u : 10u) + static_cast<uint64>(Digit);
	}
	if (Value > MAX_uint32)
	{
		return false;
	}
	OutId = static_cast<uint32>(Value);
	return true;
}

static int32 FindLinkClose(const FString& Raw, int32 SearchStart, int32& OutNext)
{
	const int32 OrdinaryClose = Raw.Find(GAcChatLinkClose, ESearchCase::CaseSensitive, ESearchDir::FromStart, SearchStart);
	const int32 EscapedClose = Raw.Find(GAcChatLinkEscapedClose, ESearchCase::CaseSensitive, ESearchDir::FromStart, SearchStart);
	// Some Decal plugins double the close tag's backslash. Use the first terminator.
	const bool bEscapedCloseFirst = EscapedClose != INDEX_NONE && (OrdinaryClose == INDEX_NONE || EscapedClose < OrdinaryClose);
	const int32 Close = bEscapedCloseFirst ? EscapedClose : OrdinaryClose;
	OutNext = Close == INDEX_NONE ? INDEX_NONE : Close +
		(bEscapedCloseFirst ? UE_ARRAY_COUNT(GAcChatLinkEscapedClose) : UE_ARRAY_COUNT(GAcChatLinkClose)) - 1;
	return Close;
}

static bool TryParsePlainLink(const FString& Raw, int32 IdStart, FAcChatLinkSpan& Out)
{
	const int32 HeaderEnd = Raw.Find(TEXT(">"), ESearchCase::CaseSensitive, ESearchDir::FromStart, IdStart);
	const int32 Colon = Raw.Find(TEXT(":"), ESearchCase::CaseSensitive, ESearchDir::FromStart, IdStart);
	uint32 Id = 0;
	if (Colon == INDEX_NONE || Colon + 1 >= HeaderEnd || !ParseLinkId(Raw.Mid(IdStart, Colon - IdStart), Id))
	{
		return false;
	}
	int32 Next = INDEX_NONE;
	const int32 LabelEnd = FindLinkClose(Raw, HeaderEnd + 1, Next);
	const int32 Nested = Raw.Find(TEXT("<Tell:"), ESearchCase::CaseSensitive, ESearchDir::FromStart, HeaderEnd + 1);
	// A tag inside the label makes the outer link malformed.
	if (LabelEnd <= HeaderEnd + 1 || (Nested != INDEX_NONE && Nested <= LabelEnd))
	{
		return false;
	}
	Out = {Id, Colon + 1, HeaderEnd, LabelEnd, Next};
	return true;
}

static bool TryParseRepeatedLink(const FString& Raw, int32 IdStart, FAcChatLinkSpan& Out)
{
	const int32 Colon = Raw.Find(TEXT(":"), ESearchCase::CaseSensitive, ESearchDir::FromStart, IdStart);
	const int32 InnerStart = Colon + 1;
	uint32 OuterId = 0;
	if (Colon == INDEX_NONE ||
		!Raw.Mid(InnerStart, GAcChatLinkOpenLength).Equals(GAcChatLinkOpen, ESearchCase::CaseSensitive) ||
		!ParseLinkId(Raw.Mid(IdStart, Colon - IdStart), OuterId))
	{
		return false;
	}
	FAcChatLinkSpan Inner;
	if (!TryParsePlainLink(Raw, InnerStart + GAcChatLinkOpenLength, Inner) || Inner.Id != OuterId ||
		!Raw.IsValidIndex(Inner.Next) || Raw[Inner.Next] != TEXT('>'))
	{
		return false;
	}
	// The same complete inner link appears in both fields of the outer loot-coordinate link.
	const int32 InnerLength = Inner.Next - InnerStart;
	const int32 LabelStart = Inner.Next + 1;
	const int32 ExpectedClose = LabelStart + InnerLength;
	int32 Next = INDEX_NONE;
	if (ExpectedClose >= Raw.Len() ||
		!Raw.Mid(LabelStart, InnerLength).Equals(Raw.Mid(InnerStart, InnerLength), ESearchCase::CaseSensitive) ||
		FindLinkClose(Raw, ExpectedClose, Next) != ExpectedClose)
	{
		return false;
	}
	Out = Inner;
	Out.Next = Next;
	return true;
}

bool AcChatLinks::Parse(const FString& Raw, FString& OutShown, TArray<FAcChatLink>& OutLinks)
{
	OutShown.Reset();
	OutLinks.Reset();
	int32 Cursor = 0;
	while (Cursor < Raw.Len())
	{
		const int32 Open = Raw.Find(GAcChatLinkOpen, ESearchCase::CaseSensitive, ESearchDir::FromStart, Cursor);
		if (Open == INDEX_NONE)
		{
			break;
		}
		const int32 IdStart = Open + GAcChatLinkOpenLength;
		FAcChatLinkSpan Span;
		if (!TryParseRepeatedLink(Raw, IdStart, Span) && !TryParsePlainLink(Raw, IdStart, Span))
		{
			// Not a link: shown as written, up to the next possible tag.
			OutShown += Raw.Mid(Cursor, IdStart - Cursor);
			Cursor = IdStart;
			continue;
		}
		OutShown += Raw.Mid(Cursor, Open - Cursor);
		FAcChatLink& Link = OutLinks.AddDefaulted_GetRef();
		Link.Id = Span.Id;
		Link.Text = Raw.Mid(Span.PayloadStart, Span.HeaderEnd - Span.PayloadStart);
		Link.Start = OutShown.Len();
		const FString Label = Raw.Mid(Span.HeaderEnd + 1, Span.LabelEnd - Span.HeaderEnd - 1);
		Link.Length = Label.Len();
		OutShown += Label;
		Cursor = Span.Next;
	}
	if (OutLinks.IsEmpty())
	{
		OutShown.Reset();
		return false;
	}
	OutShown += Raw.Mid(Cursor);
	return true;
}
