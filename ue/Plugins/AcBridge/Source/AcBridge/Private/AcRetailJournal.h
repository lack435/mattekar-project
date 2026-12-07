#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

/**
 * Retail's Quest Journal pages (gmJournalUI and gmPageListUI; re/wire/ui-journal.md): the per-character file's reader and
 * writer, the pages with the open page's working copy and boxes, and the rules both tabs apply to them. Engine-free but
 * for the containers; Original View's retail journal (UAcRetailJournalDomain) drives it.
 */
namespace AcRetailJournal
{
	/** One page (PageInfo). EastWest is the file's LOCX, NorthSouth its LOCY; TimerEnd is on the game's synced clock. */
	struct FPage
	{
		FString Label;
		FString Title;
		FString Notes;
		int32 PageNumber = 1;
		bool bTimerRunning = false;
		double TimerEnd = 0.0;
		int32 Days = 0;
		int32 Hours = 0;
		int32 Minutes = 0;
		bool bLocationSet = false;
		double EastWest = 0.0;
		double NorthSouth = 0.0;
	};

	/** The edit boxes' character limits (their layout's max_chars). */
	inline constexpr int32 LabelLimit = 16;
	inline constexpr int32 TitleLimit = 32;
	inline constexpr int32 NotesLimit = 2048;
	inline constexpr int32 TimerBoxLimit = 2;
	inline constexpr int32 SearchLimit = 32;

	/** The Journal tab's edit boxes. */
	enum class EBox : uint8
	{
		Label,
		Title,
		Notes,
		Days,
		Hours,
		Minutes,
	};
	inline constexpr int32 BoxCount = 6;

	/** The Page List's sort columns. */
	enum class ESort : uint8
	{
		Number,
		Title,
		Label,
		Timer,
	};

	enum class ELoadResult : uint8
	{
		Loaded,
		/** No file: a journal not yet written. */
		Missing,
		/** The file's first tag is not <NEWP>: retail's "Problem loading journal" case, with no pages. */
		NoNewPage,
		Unreadable,
	};

	/**
	 * The file's path, <Directory>/Journal-<World>-<Character>.txt; false (no path) when either name could leave the
	 * file's name: empty, a path separator, "..", a drive colon, a character Windows forbids in a file name, or a control
	 * character.
	 */
	bool MakeFilePath(const FString& Directory, const FString& World, const FString& Character, FString& OutPath);
	/** The system's ANSI code page (CP_ACP), the one the client's narrow strings use. */
	inline constexpr uint32 AnsiCodePage = 0u;
	/**
	 * The client's narrow strings in code page CodePage (the system's ANSI one by default): widened, and narrowed with "?"
	 * for a character it cannot hold, as the client's to_wpstring and to_spstring do.
	 */
	FString DecodeNarrow(TConstArrayView<uint8> Bytes, uint32 CodePage = AnsiCodePage);
	void AppendNarrow(const FString& Text, TArray<uint8>& OutBytes, uint32 CodePage = AnsiCodePage);
	/** LoadPages over the file's bytes: false (with the pages read, none) when the first tag is not <NEWP>. */
	bool ParsePages(TConstArrayView<uint8> Bytes, TArray<FPage>& OutPages);
	/** SavePages: each page's twelve lines and a blank line, CR LF, the notes' newlines as tabs. */
	TArray<uint8> WritePages(TConstArrayView<FPage> Pages);
	ELoadResult LoadFile(const FString& Path, TArray<FPage>& OutPages);
	/** Writes the file through a temporary and a rename; false when it could not be written. */
	bool SaveFile(const FString& Path, TConstArrayView<FPage> Pages);

	/** A timer box's number as SaveThisPage reads it: wcstoul in base 0 (a leading 0 is octal, "0x" hex), no clamp. */
	int32 ReadBoxNumber(const FString& Text);
	/** ClientUISystem::DeltaTimeToString: "[Nmo ][Nd ][Nh ][Nm ]Ns", zero units left out but the seconds. */
	FString FormatDuration(uint32 Seconds);
	/** GetTimerText: "None" when not running (or no end), "Ready" at or past the end, else the time left. */
	FString FormatTimer(bool bRunning, double TimerEnd, double Now);
	/** UpdateLocation: "None" when not set, else the map's coordinates line, north-south first. */
	FString FormatLocation(const FPage& Page);
	/** The page number label, "~ %d ~". */
	FString FormatPageNumber(int32 PageNumber);
	/** The Search rule: an empty text passes; else the lower-cased text in the label, the title or the notes. */
	bool MatchesSearch(const FPage& Page, const FString& Text);
	/**
	 * The Page List's rows: the pages passing Filter (every page for an empty one) sorted by Sort, Reverse flipping the
	 * comparison; each row is a page's number.
	 */
	TArray<int32> ListPages(TConstArrayView<FPage> Pages, const FString& Filter, ESort Sort, bool bReverse);

	/**
	 * gmJournalUI's pages: the vector both tabs share, the open page's working copy and number, and the text in its edit
	 * boxes, which only SaveThisPage copies into the page.
	 */
	class FJournal final
	{
	public:
		/** The pages a login loaded (renumbered in order); with none, one blank page. Then page 1. */
		void Reset(TArray<FPage> InPages);
		const TArray<FPage>& GetPages() const { return Pages; }
		/** The working copy of the open page, as the Journal tab shows it. */
		const FPage& GetInfo() const { return Info; }
		int32 GetCurrentPage() const { return CurrentPage; }
		const FString& GetBox(EBox Box) const { return Boxes[static_cast<int32>(Box)]; }
		void SetBox(EBox Box, const FString& Text) { Boxes[static_cast<int32>(Box)] = Text; }

		/** SaveThisPage: the boxes into the working copy, and it into its page. */
		void SaveThisPage();
		/** GotoPage: the page into the working copy and every box. No save. */
		void GotoPage(int32 PageNumber);
		/** The buttons, each saving the open page first. */
		void Previous();
		void Next();
		void First();
		void Last();
		/** A blank page numbered count + 1, then that page. */
		void New();
		/**
		 * Start (stopped): the boxes read, the end at Now plus the duration, running. Reset (running): stopped, no end.
		 * The working copy alone changes, as retail's does; the next save keeps it.
		 */
		void ToggleTimer(double Now);
		/** ResetLocation: the coordinates when the query succeeded (bKnown), else cleared ("None"). */
		void RecordLocation(bool bKnown, double EastWest, double NorthSouth);
		/** DeletePage: the only page is blanked; else the page goes, the rest renumber, and page 1 opens. */
		void DeletePage(int32 PageNumber);

	private:
		void ClearCurrentPage();

		TArray<FPage> Pages;
		FPage Info;
		int32 CurrentPage = 1;
		FString Boxes[BoxCount];
	};
}
