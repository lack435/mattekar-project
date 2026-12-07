#include "AcRetailJournal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

// #5403: retail's journal file (re/wire/ui-journal.md, "The file") as Original View reads and writes it. The fixtures are
// made up here from the format; the files themselves live in a folder of the test's own.

namespace AcRetailJournalFileTests
{
	inline TArray<uint8> Bytes(const char* Text)
	{
		TArray<uint8> Out;
		while (*Text)
		{
			Out.Add(static_cast<uint8>(*Text++));
		}
		return Out;
	}

	/** One blank page, as a new journal holds it. */
	inline const char* BlankJournal()
	{
		return "<NEWP>\r\n<LABE> \r\n<TITL> \r\n<NOTE> \r\n<DAYS> 0\r\n<HOUR> 0\r\n<MINU> 0\r\n<LOC?> FALSE\r\n"
			"<LOCX> 0.000000\r\n<LOCY> 0.000000\r\n<TIM?> FALSE\r\n<TIME> 0.000000\r\n\r\n";
	}

	/**
	 * Two made-up pages: a running timer, a recorded location and notes over two lines. ASCII, so the bytes are the same
	 * in every ANSI code page.
	 */
	inline const char* TwoPageJournal()
	{
		return "<NEWP>\r\n<LABE> Shreth hunt\r\n<TITL> Mosswart Maker\r\n<NOTE> Kill ten mosswarts\tTurn in at the tavern\r\n"
			"<DAYS> 3\r\n<HOUR> 12\r\n<MINU> 5\r\n<LOC?> TRUE\r\n<LOCX> -12.300000\r\n<LOCY> 41.900000\r\n"
			"<TIM?> TRUE\r\n<TIME> 123456789.250000\r\n\r\n"
			"<NEWP>\r\n<LABE> Cafe\r\n<TITL> Coins for the shop\r\n<NOTE> \r\n<DAYS> 0\r\n<HOUR> 0\r\n<MINU> 0\r\n"
			"<LOC?> FALSE\r\n<LOCX> 0.000000\r\n<LOCY> 0.000000\r\n<TIM?> FALSE\r\n<TIME> 0.000000\r\n\r\n";
	}

	/** Windows-1252, the ANSI code page of a Western system, for the conversion checks. */
	constexpr uint32 Western = 1252u;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailJournalFileRoundTripTest,
	"Mattekar.Journal.RetailFile.RoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailJournalFileRoundTripTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcRetailJournalFileTests;
	using AcRetailJournal::FPage;

	// What retail wrote comes back byte for byte once read and written again.
	for (const char* Text : {BlankJournal(), TwoPageJournal()})
	{
		const TArray<uint8> In = Bytes(Text);
		TArray<FPage> Pages;
		TestTrue(TEXT("The file reads"), AcRetailJournal::ParsePages(In, Pages));
		TestTrue(TEXT("and writes back the same bytes"), AcRetailJournal::WritePages(Pages) == In);
	}

	TArray<FPage> Pages;
	AcRetailJournal::ParsePages(Bytes(TwoPageJournal()), Pages);
	if (!TestEqual(TEXT("Two pages"), Pages.Num(), 2))
	{
		return false;
	}
	const FPage& First = Pages[0];
	TestTrue(TEXT("The label and title"), First.Label.Equals(TEXT("Shreth hunt"), ESearchCase::CaseSensitive) &&
		First.Title.Equals(TEXT("Mosswart Maker"), ESearchCase::CaseSensitive));
	TestTrue(TEXT("The notes' tab reads as a line break"),
		First.Notes.Equals(TEXT("Kill ten mosswarts\nTurn in at the tavern"), ESearchCase::CaseSensitive));
	TestTrue(TEXT("The timer's duration, end and running flag"), First.Days == 3 && First.Hours == 12 &&
		First.Minutes == 5 && First.bTimerRunning && First.TimerEnd == 123456789.25);
	TestTrue(TEXT("LOCX is east-west, LOCY north-south"),
		First.bLocationSet && First.EastWest == -12.3 && First.NorthSouth == 41.9);
	TestEqual(TEXT("Pages number by their order"), Pages[1].PageNumber, 2);

	// Writing: a line break in the notes is a tab in the file.
	FPage Page;
	Page.Notes = TEXT("one\ntwo");
	const TArray<FPage> One{Page};
	const FString Text = AcRetailJournal::DecodeNarrow(AcRetailJournal::WritePages(One));
	TestTrue(TEXT("Notes keep to one line"), Text.Contains(TEXT("<NOTE> one\ttwo\r\n"), ESearchCase::CaseSensitive));

	// The narrow strings are the ANSI code page's (Windows-1252 on a Western system): widened and narrowed by it, and a
	// character it cannot hold written as "?".
	const TArray<uint8> Narrow = Bytes("Caf\xE9 \x80");
	const FString Wide = AcRetailJournal::DecodeNarrow(Narrow, Western);
	TestTrue(TEXT("Windows-1252 widens"),
		Wide.Equals(FString(TEXT("Caf")) + TCHAR(0x00E9) + TEXT(" ") + TCHAR(0x20AC), ESearchCase::CaseSensitive));
	TArray<uint8> Narrowed;
	AcRetailJournal::AppendNarrow(Wide, Narrowed, Western);
	TestTrue(TEXT("and narrows back"), Narrowed == Narrow);
	TArray<uint8> Unwritable;
	AcRetailJournal::AppendNarrow(FString(TEXT("a")) + TCHAR(0x4E00), Unwritable, Western);
	TestTrue(TEXT("A character the code page has not is a question mark"), Unwritable == Bytes("a?"));
	TArray<uint8> System;
	AcRetailJournal::AppendNarrow(TEXT("+Name"), System);
	TestTrue(TEXT("The system's own code page round-trips ASCII"), System == Bytes("+Name") &&
		AcRetailJournal::DecodeNarrow(System).Equals(TEXT("+Name"), ESearchCase::CaseSensitive));

	// Through the disk: a temporary file and a rename, then read back.
	const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"), TEXT("RetailJournal"),
		FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};
	FString Path;
	TestTrue(TEXT("A path for the world and character"),
		AcRetailJournal::MakeFilePath(Directory, TEXT("ACEmulator"), TEXT("+Tester"), Path));
	TestTrue(TEXT("The file name is retail's"), Path.EndsWith(TEXT("/Journal-ACEmulator-+Tester.txt")));
	TArray<FPage> Missing;
	TestTrue(TEXT("No file yet"), AcRetailJournal::LoadFile(Path, Missing) == AcRetailJournal::ELoadResult::Missing);
	TestTrue(TEXT("It saves"), AcRetailJournal::SaveFile(Path, Pages));
	TArray<uint8> OnDisk;
	FFileHelper::LoadFileToArray(OnDisk, *Path);
	TestTrue(TEXT("as retail would write it"), OnDisk == Bytes(TwoPageJournal()));
	TestFalse(TEXT("with no temporary left"), IFileManager::Get().FileExists(*(Path + TEXT(".tmp"))));
	TArray<FPage> Loaded;
	TestTrue(TEXT("and loads"), AcRetailJournal::LoadFile(Path, Loaded) == AcRetailJournal::ELoadResult::Loaded &&
		Loaded.Num() == 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailJournalFileLoadingTest,
	"Mattekar.Journal.RetailFile.Loading",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailJournalFileLoadingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcRetailJournalFileTests;
	using AcRetailJournal::FPage;
	TArray<FPage> Pages;

	// A file that does not start a page is retail's "Problem loading journal": nothing loads.
	TestFalse(TEXT("No <NEWP> first"), AcRetailJournal::ParsePages(Bytes("<LABE> stray\r\n<NEWP>\r\n"), Pages));
	TestTrue(TEXT("and no pages"), Pages.IsEmpty());
	TestTrue(TEXT("An empty file is no problem, and no pages"), AcRetailJournal::ParsePages({}, Pages) && Pages.IsEmpty());

	// <PNUM> is read and dropped (pages number by order); blank lines, unknown tags and LF-only lines are fine; a
	// number that does not parse keeps the field; only TRUE is true.
	const bool bRead = AcRetailJournal::ParsePages(Bytes("\r\n<NEWP>\n<PNUM> 9\n<LABE> kept\n<WHAT> ever\n<DAYS> x\n"
		"<HOUR> 4\n<LOC?> true\n<TIM?> TRUE\n<TIME> 50.5\n<NEWP>\n<PNUM> 1\n<TITL>   spaced  \n"), Pages);
	if (!TestTrue(TEXT("It reads"), bRead) || !TestEqual(TEXT("Two pages"), Pages.Num(), 2))
	{
		return false;
	}
	TestTrue(TEXT("<PNUM> is dropped"), Pages[0].PageNumber == 1 && Pages[1].PageNumber == 2);
	TestTrue(TEXT("The label"), Pages[0].Label.Equals(TEXT("kept"), ESearchCase::CaseSensitive));
	TestTrue(TEXT("A bad number keeps its field"), Pages[0].Days == 0 && Pages[0].Hours == 4);
	TestFalse(TEXT("Only TRUE is true"), Pages[0].bLocationSet);
	TestTrue(TEXT("The timer"), Pages[0].bTimerRunning && Pages[0].TimerEnd == 50.5);
	TestTrue(TEXT("Text after the tag's space is kept untrimmed"),
		Pages[1].Title.Equals(TEXT("  spaced  "), ESearchCase::CaseSensitive));

	// The journal's own rules over the pages it loads.
	AcRetailJournal::FJournal Journal;
	Journal.Reset({});
	TestTrue(TEXT("No pages: one blank page, page 1"), Journal.GetPages().Num() == 1 && Journal.GetCurrentPage() == 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailJournalFilePathTest,
	"Mattekar.Journal.RetailFile.SafePath",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailJournalFilePathTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Names only build a path, nothing is read or written.
	const FString Directory = TEXT("C:/Journals/Asheron's Call");
	FString Path;
	TestTrue(TEXT("A world and an admin's name"),
		AcRetailJournal::MakeFilePath(Directory, TEXT("ACEmulator"), TEXT("+Futigofe"), Path) &&
		Path == TEXT("C:/Journals/Asheron's Call/Journal-ACEmulator-+Futigofe.txt"));
	TestTrue(TEXT("Spaces and apostrophes stay"),
		AcRetailJournal::MakeFilePath(Directory, TEXT("Leafcull"), TEXT("Sir O'Neil"), Path));
	for (const TCHAR* Unsafe : {TEXT(""), TEXT(".."), TEXT("a/b"), TEXT("a\\b"), TEXT("C:"), TEXT("x?y"), TEXT("a*"),
		TEXT("<a>"), TEXT("a|b"), TEXT("a\"b"), TEXT("tab\there"), TEXT("..\\..\\Windows"), TEXT("a..b")})
	{
		TestFalse(FString::Printf(TEXT("World '%s' is refused"), Unsafe),
			AcRetailJournal::MakeFilePath(Directory, Unsafe, TEXT("+Tester"), Path));
		TestFalse(FString::Printf(TEXT("Character '%s' is refused"), Unsafe),
			AcRetailJournal::MakeFilePath(Directory, TEXT("ACEmulator"), Unsafe, Path));
		TestTrue(TEXT("with no path"), Path.IsEmpty());
	}
	TestFalse(TEXT("No folder, no path"), AcRetailJournal::MakeFilePath(FString(), TEXT("ACEmulator"), TEXT("+Tester"), Path));
	return true;
}

#endif
