#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Framework/Text/TextRange.h"
#include "Internationalization/Text.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UWidget;

// Settings' search (#9542): what the typed words match (FAcSettingsSearchQuery) and what the built pages offer to be
// found (FAcSettingsSearchIndex). The widget's part is AcSettingsWidgetSearch.cpp.

/** How well an option matches, best first: its worst word decides. */
enum class EAcSettingsSearchRank : uint8
{
	/** The option's whole name, in its order. */
	WholeName,
	/** In the option's name. */
	Name,
	/** One of the other words players use for it, or the key it is bound to. */
	Words,
	/** Its section or category. */
	Place,
	/** Its description, tooltip or choices. */
	Description,
	None,
};

/** An option's text in the form the query compares: lower case, letters and digits, a space before every word. */
struct FAcSettingsSearchText
{
	FString Name;
	FString Words;
	FString Place;
	FString Description;
	/** The keys bound to it as they show, for a query of a sign alone ("["). */
	FString Keys;

	static FString Normalize(const FString& Text);
};

class FAcSettingsSearchQuery
{
public:
	explicit FAcSettingsSearchQuery(const FString& Typed);

	bool IsEmpty() const { return Words.IsEmpty() && Sign.IsEmpty(); }
	/** The rank of the worst word, each matching anywhere in any order; None when one does not. */
	EAcSettingsSearchRank Match(const FAcSettingsSearchText& Option) const;
	/** How many words match, and OutRank their worst. */
	int32 CountMatches(const FAcSettingsSearchText& Option, EAcSettingsSearchRank& OutRank) const;
	int32 GetWordCount() const { return Sign.IsEmpty() ? Words.Num() : 1; }
	/** The parts of a shown text to mark, in order: every typed word there, and what was typed where it stands in one piece. */
	TArray<FTextRange> FindMarks(const FString& Shown) const;

private:
	static EAcSettingsSearchRank MatchWord(const FString& Word, const FAcSettingsSearchText& Option);

	/** The words that say something: a question's "how do I" goes, unless there is nothing else. */
	TArray<FString> Words;
	/** The query as typed, trimmed. */
	FString Phrase;
	/** The query when it has no letter or digit. */
	FString Sign;
};

/** An option as one or more neighbouring rows of its page. */
struct FAcSettingsSearchOption
{
	int32 FirstRow = 0;
	int32 RowCount = 1;
	/** Index into its page's sections. */
	int32 Section = 0;
	bool bBinding = false;
	FText Name;
	FAcSettingsSearchText Text;
};

struct FAcSettingsSearchSection
{
	/** The heading's row, or INDEX_NONE for the rows before a page's first heading. */
	int32 HeadingRow = INDEX_NONE;
	FText Title;
	/** Lines that say why its options are off: they show with them. */
	TArray<int32> NoteRows;
};

struct FAcSettingsSearchPage
{
	FName Category;
	TArray<FAcSettingsSearchSection> Sections;
	TArray<FAcSettingsSearchOption> Options;
	/** The binding rows' column names, or INDEX_NONE. */
	int32 ColumnsRow = INDEX_NONE;
	/** Rows with a control and no option that names them: a mistake a test looks for. */
	TArray<FString> UnnamedRows;
};

/** What a query found: pages, their sections and their options, best first. */
struct FAcSettingsFoundSection
{
	/** Index into the page's sections. */
	int32 Section = 0;
	/** Indices into the page's options. */
	TArray<int32> Options;
};

struct FAcSettingsFoundPage
{
	/** Index into the pages searched. */
	int32 Page = 0;
	TArray<FAcSettingsFoundSection> Sections;
};

struct FAcSettingsFound
{
	TArray<FAcSettingsFoundPage> Pages;
	/** No option has every word: these have the most of them. */
	bool bClosest = false;
};

/**
 * The options Query matches, grouped as their pages group them: a page and a section go by their best option's rank,
 * then in their own order, as do the options in a section; for its page's place a key binding counts as no more than
 * one of the other words, unless its whole name was typed.
 */
FAcSettingsFound FindSettings(const FAcSettingsSearchQuery& Query, const TArray<FAcSettingsSearchPage>& Pages);

class FAcSettingsSearchIndex
{
public:
	/** What a page's builder says of a row beyond what the row shows. */
	struct FRowNote
	{
		/** Rows from this one on that are one option (0: the row's own rules). */
		int32 RowCount = 0;
		FText Name;
		FText Words;
		FText Tooltip;
		/** Shown with its section's options, never an option itself. */
		bool bSectionNote = false;
		bool bColumns = false;
		/** Only a search shows it: an option that can't be changed now, with why. */
		bool bStandIn = false;
		/** The row a stand-in is there for, while that is not offered; none: always. */
		TWeakObjectPtr<const UWidget> StandsFor;
	};

	TMap<TWeakObjectPtr<const UWidget>, FRowNote> Notes;
	/** Each choice setting's spoken description, which lists its choices. */
	TMap<FName, FText> Choices;
	TArray<FAcSettingsSearchPage> Pages;
	/** The rows or what they say changed since Pages was read. */
	bool bStale = true;
	bool bActive = false;
	/** What the query found in Pages, whether or not it is offered now (a row another option hides). */
	FAcSettingsFound Found;
	/** The query searched for, as typed. */
	FString Typed;
};
