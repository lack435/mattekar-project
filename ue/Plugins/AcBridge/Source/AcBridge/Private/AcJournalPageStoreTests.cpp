#include "AcJournalPageStore.h"

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcJournalPageStoreTest,
	"Mattekar.Journal.PageStore",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcJournalPageStoreTest::RunTest(const FString&)
{
	const uint32 PlayerIid = 0x50000016u;
	const FString Directory = FPaths::Combine(
		FPaths::ProjectSavedDir(), TEXT("JournalTests"));
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString Path = FPaths::Combine(Directory, TEXT("roundtrip.json"));
	IFileManager::Get().Delete(*Path, false, true, true);

	FAcJournalPageValue Page;
	Page.Label = TEXT("test label");
	Page.Title = TEXT("test title");
	Page.Notes = TEXT("test notes\nsecond line");
	Page.bTimerRunning = true;
	Page.TimerEndUtc = 200;
	Page.Days = 7;
	Page.bLocationSet = true;
	Page.EastWest = 33.6;
	Page.NorthSouth = 42.2;
	TArray<FAcJournalPageValue> Pages{Page};
	FString Error;
	TestTrue(TEXT("valid page saves"),
		FAcJournalPageStore::SaveDocument(Path, PlayerIid, Pages, Error));
	TArray<FAcJournalPageValue> Loaded;
	TestTrue(TEXT("saved page loads"),
		FAcJournalPageStore::LoadDocument(Path, PlayerIid, Loaded, Error));
	TestEqual(TEXT("one page"), Loaded.Num(), 1);
	if (Loaded.Num() == 1)
	{
		TestEqual(TEXT("title round trips"), Loaded[0].Title, Page.Title);
		TestEqual(TEXT("notes round trip"), Loaded[0].Notes, Page.Notes);
		TestEqual(TEXT("timer remaining"),
			FAcJournalPageStore::RemainingTimerSeconds(Loaded[0], 100), int64(100));
		TestTrue(TEXT("search title"),
			FAcJournalPageStore::MatchesSearch(Loaded[0], TEXT("TITLE")));
		TestTrue(TEXT("search notes"),
			FAcJournalPageStore::MatchesSearch(Loaded[0], TEXT("second")));
		TestFalse(TEXT("search miss"),
			FAcJournalPageStore::MatchesSearch(Loaded[0], TEXT("Buckminster")));
	}
	Pages[0].PageNumber = 2;
	TestFalse(TEXT("non-contiguous page rejects"),
		FAcJournalPageStore::ValidatePages(Pages, Error));
	Pages[0].PageNumber = 1;
	Pages[0].EastWest = 102.1;
	TestFalse(TEXT("location outside content extent rejects"),
		FAcJournalPageStore::ValidatePages(Pages, Error));
	Pages[0].EastWest = Page.EastWest;
	TestEqual(TEXT("ASCII truncates to byte bound"),
		FAcJournalPageStore::TruncateUtf8(TEXT("abcd"), 3), TEXT("abc"));
	const FString Multibyte = FString::Chr(0x00e9) + TEXT("x");
	TestEqual(TEXT("UTF-8 truncation keeps a complete code point"),
		FAcJournalPageStore::TruncateUtf8(Multibyte, 2), FString::Chr(0x00e9));
	TestEqual(TEXT("single-line fields normalize pasted line breaks"),
		FAcJournalPageStore::SanitizeSingleLine(TEXT("one\r\ntwo"), 32),
		TEXT("one two"));
	FAcJournalPageValue Second = Page;
	Second.PageNumber = 2;
	Pages.Add(Second);
	TestTrue(TEXT("page delete succeeds"),
		FAcJournalPageStore::DeletePage(Pages, 1));
	TestEqual(TEXT("remaining page renumbers"), Pages[0].PageNumber, 1);
	TestTrue(TEXT("last-page delete clears instead of removing"),
		FAcJournalPageStore::DeletePage(Pages, 1));
	TestEqual(TEXT("blank page remains"), Pages.Num(), 1);
	TestTrue(TEXT("blank title"), Pages[0].Title.IsEmpty());
	IFileManager::Get().Delete(*Path, false, true, true);
	return true;
}

#endif
