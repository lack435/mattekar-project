#include "AcSettingsSearch.h"

#include "Misc/Char.h"

/** A word this short only finds the start of a word in an option's name, other words or keys: every description has it. */
static constexpr int32 DescriptionWordLength = 2;
/** From this length a word also matches inside a name's word ("plates" in Nameplates). */
static constexpr int32 InsideWordLength = 3;

/** Words a question has around what it is about. */
static bool IsFillerWord(const FString& Word)
{
	static const TSet<FString> Fillers = {TEXT("a"), TEXT("an"), TEXT("and"), TEXT("are"), TEXT("at"), TEXT("be"),
		TEXT("can"), TEXT("cant"), TEXT("could"), TEXT("did"), TEXT("do"), TEXT("does"), TEXT("dont"), TEXT("for"),
		TEXT("how"), TEXT("i"), TEXT("if"), TEXT("im"), TEXT("in"), TEXT("is"), TEXT("it"), TEXT("its"), TEXT("me"),
		TEXT("my"), TEXT("of"), TEXT("off"), TEXT("on"), TEXT("option"), TEXT("options"), TEXT("or"), TEXT("please"),
		TEXT("setting"), TEXT("settings"), TEXT("so"), TEXT("that"), TEXT("the"), TEXT("there"), TEXT("this"), TEXT("to"),
		TEXT("want"), TEXT("what"), TEXT("when"), TEXT("where"), TEXT("which"), TEXT("while"), TEXT("why"), TEXT("with"),
		TEXT("you"), TEXT("your")};
	return Fillers.Contains(Word);
}

/** British spellings of words the options use, which are written in American ones. */
static FString ToAmerican(const FString& Word)
{
	static const TPair<const TCHAR*, const TCHAR*> Spellings[] = {{TEXT("colour"), TEXT("color")},
		{TEXT("grey"), TEXT("gray")}, {TEXT("centre"), TEXT("center")}, {TEXT("armour"), TEXT("armor")},
		{TEXT("behaviour"), TEXT("behavior")}, {TEXT("customise"), TEXT("customize")}};
	for (const TPair<const TCHAR*, const TCHAR*>& Spelling : Spellings)
	{
		if (Word.StartsWith(Spelling.Key))
		{
			return Spelling.Value + Word.Mid(FCString::Strlen(Spelling.Key));
		}
	}
	return Word;
}

FString FAcSettingsSearchText::Normalize(const FString& Text)
{
	FString Result;
	Result.Reserve(Text.Len() + 1);
	FString Word;
	const auto EndWord = [&Result, &Word]()
	{
		if (!Word.IsEmpty())
		{
			Result += TEXT(' ');
			Result += ToAmerican(Word);
			Word.Reset();
		}
	};
	for (const TCHAR Character : Text)
	{
		if (FChar::IsAlnum(Character))
		{
			Word += FChar::ToLower(Character);
		}
		else if (Character != TEXT('\'') && Character != TCHAR(0x2019))
		{
			EndWord();
		}
	}
	EndWord();
	return Result;
}

FAcSettingsSearchQuery::FAcSettingsSearchQuery(const FString& Typed)
	: Phrase(Typed.TrimStartAndEnd())
{
	FAcSettingsSearchText::Normalize(Phrase).ParseIntoArray(Words, TEXT(" "));
	if (Words.IsEmpty())
	{
		Sign = Phrase;
	}
	if (Words.ContainsByPredicate([](const FString& Word) { return !IsFillerWord(Word); }))
	{
		Words.RemoveAll(&IsFillerWord);
	}
}

static bool HasWordStart(const FString& Text, const FString& Word)
{
	return Text.Contains(TEXT(" ") + Word, ESearchCase::CaseSensitive);
}

/** Word starts a word of Text, lies inside one, or runs over a gap in it ("antialiasing" in Anti-Aliasing). */
static bool HasLoosely(const FString& Text, const FString& Word)
{
	return HasWordStart(Text, Word) || (Word.Len() >= InsideWordLength && (Text.Contains(Word, ESearchCase::CaseSensitive) ||
		Text.Replace(TEXT(" "), TEXT("")).Contains(Word, ESearchCase::CaseSensitive)));
}

EAcSettingsSearchRank FAcSettingsSearchQuery::MatchWord(const FString& Word, const FAcSettingsSearchText& Option)
{
	if (HasLoosely(Option.Name, Word))
	{
		return EAcSettingsSearchRank::Name;
	}
	if (HasLoosely(Option.Words, Word))
	{
		return EAcSettingsSearchRank::Words;
	}
	if (Word.Len() < DescriptionWordLength)
	{
		return EAcSettingsSearchRank::None;
	}
	return HasWordStart(Option.Place, Word) ? EAcSettingsSearchRank::Place
		: HasWordStart(Option.Description, Word) ? EAcSettingsSearchRank::Description : EAcSettingsSearchRank::None;
}

/** "shadows" also finds shadow. */
static bool HasPluralEnd(const FString& Word)
{
	return Word.Len() > 3 && Word.EndsWith(TEXT("s")) && !Word.EndsWith(TEXT("ss"));
}

EAcSettingsSearchRank FAcSettingsSearchQuery::Match(const FAcSettingsSearchText& Option) const
{
	EAcSettingsSearchRank Rank = EAcSettingsSearchRank::None;
	return !IsEmpty() && CountMatches(Option, Rank) == GetWordCount() ? Rank : EAcSettingsSearchRank::None;
}

int32 FAcSettingsSearchQuery::CountMatches(const FAcSettingsSearchText& Option, EAcSettingsSearchRank& OutRank) const
{
	OutRank = EAcSettingsSearchRank::None;
	if (!Sign.IsEmpty())
	{
		const bool bMatches = Option.Keys.Contains(Sign);
		OutRank = bMatches ? EAcSettingsSearchRank::Words : EAcSettingsSearchRank::None;
		return bMatches ? 1 : 0;
	}
	int32 Count = 0;
	for (const FString& Word : Words)
	{
		EAcSettingsSearchRank Rank = MatchWord(Word, Option);
		if (HasPluralEnd(Word))
		{
			Rank = FMath::Min(Rank, MatchWord(Word.LeftChop(1), Option));
		}
		if (Rank != EAcSettingsSearchRank::None)
		{
			OutRank = Count == 0 ? Rank : FMath::Max(OutRank, Rank);
			++Count;
		}
	}
	if (Count > 0 && Option.Name == TEXT(" ") + FString::Join(Words, TEXT(" ")))
	{
		OutRank = EAcSettingsSearchRank::WholeName;
	}
	return Count;
}

TArray<FTextRange> FAcSettingsSearchQuery::FindMarks(const FString& Shown) const
{
	const FString Lower = Shown.ToLower();
	TArray<FTextRange> Marks;
	const auto MarkAll = [&Lower, &Marks](const FString& Part, bool bOnlyWordStarts)
	{
		const int32 Before = Marks.Num();
		// FString::Find takes a start past the end back to the last character, so the end is checked here.
		for (int32 From = 0; From + Part.Len() <= Lower.Len();)
		{
			const int32 At = Lower.Find(Part, ESearchCase::CaseSensitive, ESearchDir::FromStart, From);
			if (At == INDEX_NONE)
			{
				break;
			}
			From = At + Part.Len();
			if (!bOnlyWordStarts || At == 0 || !FChar::IsAlnum(Lower[At - 1]))
			{
				Marks.Emplace(At, At + Part.Len());
			}
		}
		return Marks.Num() > Before;
	};
	if (Words.Num() > 1 || !Sign.IsEmpty())
	{
		MarkAll(Phrase.ToLower(), false);
	}
	for (const FString& Word : Words)
	{
		const bool bOnlyWordStarts = Word.Len() < InsideWordLength;
		if (!MarkAll(Word, bOnlyWordStarts) && HasPluralEnd(Word))
		{
			MarkAll(Word.LeftChop(1), bOnlyWordStarts);
		}
	}
	Marks.Sort([](const FTextRange& A, const FTextRange& B) { return A.BeginIndex < B.BeginIndex; });
	TArray<FTextRange> Joined;
	for (const FTextRange& Mark : Marks)
	{
		// Words side by side are one mark, as they are when typed in that order.
		if (!Joined.IsEmpty() && (Mark.BeginIndex <= Joined.Last().EndIndex ||
			Lower.Mid(Joined.Last().EndIndex, Mark.BeginIndex - Joined.Last().EndIndex).TrimStart().IsEmpty()))
		{
			Joined.Last().EndIndex = FMath::Max(Joined.Last().EndIndex, Mark.EndIndex);
		}
		else
		{
			Joined.Add(Mark);
		}
	}
	return Joined;
}

FAcSettingsFound FindSettings(const FAcSettingsSearchQuery& Query, const TArray<FAcSettingsSearchPage>& Pages)
{
	struct FRanked
	{
		EAcSettingsSearchRank Rank = EAcSettingsSearchRank::None;
		int32 Index = 0;

		bool operator<(const FRanked& Other) const
		{
			return Rank != Other.Rank ? Rank < Other.Rank : Index < Other.Index;
		}
	};
	// Without an option that has every word, those with the most.
	int32 Needed = 0;
	for (const FAcSettingsSearchPage& Page : Pages)
	{
		for (const FAcSettingsSearchOption& Option : Page.Options)
		{
			EAcSettingsSearchRank Rank = EAcSettingsSearchRank::None;
			Needed = FMath::Max(Needed, Query.CountMatches(Option.Text, Rank));
		}
	}
	FAcSettingsFound Result;
	if (Needed == 0)
	{
		return Result;
	}
	Result.bClosest = Needed < Query.GetWordCount();
	TArray<FRanked> PageOrder;
	TArray<FAcSettingsFoundPage> Unordered;
	for (int32 PageIndex = 0; PageIndex < Pages.Num(); ++PageIndex)
	{
		const FAcSettingsSearchPage& Page = Pages[PageIndex];
		// A key for a thing comes after an option about it ("corpse"): the action names have most of the game's words.
		EAcSettingsSearchRank PageRank = EAcSettingsSearchRank::None;
		TArray<TArray<FRanked>> BySection;
		BySection.SetNum(Page.Sections.Num());
		for (int32 OptionIndex = 0; OptionIndex < Page.Options.Num(); ++OptionIndex)
		{
			const FAcSettingsSearchOption& Option = Page.Options[OptionIndex];
			EAcSettingsSearchRank Rank = EAcSettingsSearchRank::None;
			if (Query.CountMatches(Option.Text, Rank) == Needed)
			{
				BySection[Option.Section].Add({Rank, OptionIndex});
				PageRank = FMath::Min(PageRank, Option.bBinding && Rank != EAcSettingsSearchRank::WholeName
					? FMath::Max(Rank, EAcSettingsSearchRank::Words) : Rank);
			}
		}
		TArray<FRanked> SectionOrder;
		for (int32 SectionIndex = 0; SectionIndex < BySection.Num(); ++SectionIndex)
		{
			if (!BySection[SectionIndex].IsEmpty())
			{
				BySection[SectionIndex].Sort();
				SectionOrder.Add({BySection[SectionIndex][0].Rank, SectionIndex});
			}
		}
		if (SectionOrder.IsEmpty())
		{
			continue;
		}
		SectionOrder.Sort();
		PageOrder.Add({PageRank, Unordered.Num()});
		FAcSettingsFoundPage& Found = Unordered.AddDefaulted_GetRef();
		Found.Page = PageIndex;
		for (const FRanked& Section : SectionOrder)
		{
			FAcSettingsFoundSection& FoundSection = Found.Sections.AddDefaulted_GetRef();
			FoundSection.Section = Section.Index;
			for (const FRanked& Option : BySection[Section.Index])
			{
				FoundSection.Options.Add(Option.Index);
			}
		}
	}
	PageOrder.Sort();
	for (const FRanked& Page : PageOrder)
	{
		Result.Pages.Add(MoveTemp(Unordered[Page.Index]));
	}
	return Result;
}
