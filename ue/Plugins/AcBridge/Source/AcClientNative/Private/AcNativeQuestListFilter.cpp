#include "AcNativeQuestListFilter.h"

#include "Math/UnrealMathUtility.h"
#include "Misc/Char.h"

bool FAcNativeQuestListFilter::IsRequest(const FString& Line)
{
	const FString Trimmed = Line.TrimStartAndEnd();
	if (Trimmed.IsEmpty() || (Trimmed[0] != TEXT('/') && Trimmed[0] != TEXT('@')))
	{
		return false;
	}
	FString Word = Trimmed.RightChop(1);
	int32 Space = INDEX_NONE;
	if (Word.FindChar(TEXT(' '), Space))
	{
		Word.LeftInline(Space);
	}
	return Word.Equals(TEXT("myquests"), ESearchCase::IgnoreCase);
}

// "<quest> - <count> solves (<time>)", then the quest's text, which may hold anything, line breaks included.
static bool IsQuestLine(const FString& Text)
{
	static const FString Solves = TEXT(" solves (");
	const int32 SolvesAt = Text.Find(Solves, ESearchCase::CaseSensitive);
	if (SolvesAt == INDEX_NONE)
	{
		return false;
	}
	int32 Count = SolvesAt;
	while (Count > 0 && FChar::IsDigit(Text[Count - 1]))
	{
		--Count;
	}
	if (Count == SolvesAt || Count < 4 || Text.Mid(Count - 3, 3) != TEXT(" - "))
	{
		return false;
	}
	for (int32 Index = 0; Index < Count - 3; ++Index)
	{
		// A quest's key is one word; a sentence that only reads like a quest line is not one.
		if (FChar::IsWhitespace(Text[Index]))
		{
			return false;
		}
	}
	int32 Index = SolvesAt + Solves.Len();
	if (Index < Text.Len() && Text[Index] == TEXT('-'))
	{
		++Index;
	}
	const int32 Digits = Index;
	while (Index < Text.Len() && FChar::IsDigit(Text[Index]))
	{
		++Index;
	}
	return Index > Digits && Index < Text.Len() && Text[Index] == TEXT(')');
}

bool FAcNativeQuestListFilter::IsReply(const FAcNativeGameplayText& Text)
{
	if (!Text.bServerText)
	{
		return false;
	}
	const FString Line = Text.Text.TrimStartAndEnd();
	return Line == TEXT("Quest list is empty.")
		|| Line == TEXT("The command \"myquests\" is not currently enabled on this server.")
		|| Line.StartsWith(TEXT("[MyQuests] This command may only be run once every"), ESearchCase::CaseSensitive)
		|| IsQuestLine(Line);
}

void FAcNativeQuestListFilter::EndQuietReply(double Now)
{
	if (LastLineTime != Never && Now > LastLineTime + QuietSeconds)
	{
		LastLineTime = Never;
		Held.Reset();
	}
}

void FAcNativeQuestListFilter::NotePluginRequest(double Now)
{
	EndQuietReply(Now);
	PluginRequestTime = Now;
}

TArray<FAcNativeGameplayText> FAcNativeQuestListFilter::NotePlayerRequest(double Now)
{
	EndQuietReply(Now);
	PlayerRequestTime = Now;
	LastLineTime = Never;
	TArray<FAcNativeGameplayText> Lines = MoveTemp(Held);
	Held.Reset();
	return Lines;
}

bool FAcNativeQuestListFilter::TakesReply(double Now)
{
	EndQuietReply(Now);
	if (Now < PlayerRequestTime + PlayerSeconds || (LastLineTime == Never && Now > PluginRequestTime + ReplySeconds))
	{
		return false;
	}
	LastLineTime = Now;
	return true;
}

bool FAcNativeQuestListFilter::Hold(const FAcNativeGameplayText& Text, double Now)
{
	if (Now < PlayerRequestTime + PlayerSeconds)
	{
		return false;
	}
	// A line that waited for the Decal plugins' answer is still part of the reply it arrived in.
	LastLineTime = FMath::Max(LastLineTime, Now);
	if (Held.Num() < MaxHeld)
	{
		Held.Add(Text);
	}
	return true;
}
