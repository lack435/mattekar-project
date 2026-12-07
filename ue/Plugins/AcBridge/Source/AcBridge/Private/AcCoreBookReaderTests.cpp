#if WITH_DEV_AUTOMATION_TESTS

#include "AcBookSessionState.h"
#include "AcBridgeReaderTestAccess.h"
#include "AcCore/AcShadowState.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CString.h"
#include "Misc/ScopeExit.h"
#include "Templates/UniquePtr.h"

#include <initializer_list>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCoreBookSourceReplayTest,
	"Mattekar.NativeCore.Gameplay.Books.SourceReplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCoreBookSourceReplayTest::RunTest(const FString&)
{
	IConsoleVariable* Source = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.DomainSource.Books"));
	if (!TestNotNull(TEXT("Books source console variable"), Source))
	{
		return false;
	}
	if ((Source->GetFlags() & ECVF_SetByMask) == ECVF_SetByConstructor)
	{
		TestEqual(TEXT("Retail Books defaults to core"), Source->GetString(), FString(TEXT("core")));
	}
	const FString Previous = Source->GetString();
	const bool bWasConsoleOverride = (Source->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
	ON_SCOPE_EXIT
	{
		if (bWasConsoleOverride)
		{
			Source->Set(*Previous, ECVF_SetByConsole);
		}
		else
		{
			Source->Unset(ECVF_SetByConsole);
		}
	};
	Source->Set(TEXT("core"), ECVF_SetByConsole);

	constexpr uint32 Player = 0x50000003u;
	constexpr uint32 Book = 0x80000014u;
	constexpr uint32 Epoch = 5u;
	const TUniquePtr<AcBridgeShared> Shared = MakeUnique<AcBridgeShared>();
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;
	AcBookSession& Retail = Shared->book.session;
	Retail.seq = 2u;
	Retail.schema = AC_BOOK_SCHEMA;
	Retail.flags = AC_BOOK_VALID | AC_BOOK_OPEN | AC_BOOK_SHOWN;
	Retail.bridge_epoch = Epoch;
	Retail.book_iid = Book;
	Retail.book_generation = 7u;
	Retail.max_pages = 3u;
	Retail.max_chars_per_page = 200u;
	Retail.source_page_count = 1u;
	Retail.page_count = 1u;
	Retail.current_page = 0;
	Retail.scribe_id = Player;
	FCStringAnsi::Strncpy(Retail.title, "OK", AC_BOOK_TITLE_MAX);
	FCStringAnsi::Strncpy(Retail.scribe_name, "RS", AC_BOOK_AUTHOR_MAX);
	AcBookPage& Page = Retail.pages[0];
	Page.author_id = Player;
	Page.flags = AC_BOOK_PAGE_EDITABLE | AC_BOOK_PAGE_TEXT_INCLUDED;
	FCStringAnsi::Strncpy(Page.author, "R\xE9", AC_BOOK_AUTHOR_MAX);

	AcCore::FShadowState Shadow;
	const auto Inbound = [&Shadow](std::initializer_list<uint32> Words)
	{
		AcCore::FInboundMessage Message;
		Shadow.Consume(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), Message);
	};
	Inbound({0xF746u, Player});
	Inbound({0xF7B0u, Player, 1u, 0x13u, 0u, 1u, 0u, Player, 0u, 0u, 0u, 0u, 0u});
	// Player string quality 1 is the local author name, "Re" in CP1252.
	Inbound({0x02D6u, (Player << 8u) | 1u, (Player >> 24u) | (1u << 8u), 0u, 0xE9520002u});
	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared.Get());
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	const auto Publish = [&]()
	{
		FAcBridgeReaderTestAccess::ProjectBook(Reader, Epoch, Shadow);
	};

	Publish();
	uint32 Cursor = 0;
	FAcBookSessionState View;
	TestTrue(TEXT("A book with no wire contents still reads through the bridge"),
		Reader.ReadBookSession(Cursor, View) && (Cursor & 1u) == 0u && View.bOpen);

	// The matching blank retail page may be visible before the shadow drains the add response.
	Inbound({0xF7B0u, Player, 2u, 0xB4u, Book, 3u, 3u, 200u, 0u, 0x4B4F0002u, Player, 0x53520002u});
	Inbound({0xF7B0u, Player, 3u, 0xB6u, Book, 0u, 0u});
	Inbound({0xF7B0u, Player, 4u, 0xB6u, Book + 1u, 0u, 1u});
	Inbound({0xF7B0u, Player, 5u, 0xB6u, Book, 1u, 1u});
	Publish();
	TestFalse(TEXT("The first page needs a matching successful page-zero add"), Reader.HasCoreBook());
	TestFalse(TEXT("Fallback keeps the existing publication"), Reader.ReadBookSession(Cursor, View));
	TestTrue(TEXT("The local first page remains editable"), View.Pages.IsValidIndex(0) && View.Pages[0].bEditable);

	Inbound({0xF7B0u, Player, 6u, 0xB6u, Book, 0u, 1u});
	Inbound({0xF7B0u, Player, 7u, 0xB6u, Book, 0u, 1u});
	Publish();
	TestFalse(TEXT("Pairing the confirmed page preserves the original publication count"),
		Reader.ReadBookSession(Cursor, View));
	TestTrue(TEXT("The acknowledgement pairs the local page while the wire count remains zero"),
		Reader.HasCoreBook() && (Cursor & 1u) != 0u && Shadow.GetBook() &&
		Shadow.GetBook()->Contents.WirePageCount == 0);
	Cursor = 0;
	TestTrue(TEXT("Core preserves the blank page, author, editability and action envelope"),
		Reader.ReadBookSession(Cursor, View) && View.Pages.Num() == 1 &&
		View.Pages[0].AuthorId == Player && View.Pages[0].Author == TEXT("R\u00e9") &&
		View.Pages[0].bTextIncluded && View.Pages[0].bEditable && View.Pages[0].Text.IsEmpty() &&
		!View.bRequestPending && View.CurrentPage == 0 && View.BookGeneration == 7u);

	// BookContents with one withheld page, a CP1252 author and an inscription.
	Retail.seq = 4u;
	Retail.flags |= AC_BOOK_REQUEST_PENDING;
	Page.flags &= ~AC_BOOK_PAGE_TEXT_INCLUDED;
	Inbound({0xF7B0u, Player, 8u, 0xB4u, Book, 3u, 3u, 200u, 1u, Player,
		0xE9520002u, 0u, 0u, 0x4B4F0002u, Player, 0x53520002u});
	Publish();
	TestTrue(TEXT("Core preserves the unloaded page and retail request metadata"),
		Reader.ReadBookSession(Cursor, View) && View.Pages.IsValidIndex(0) &&
		View.Pages[0].Author == TEXT("R\u00e9") && View.Pages[0].bEditable &&
		!View.Pages[0].bTextIncluded && View.bRequestPending && View.BookGeneration == 7u &&
		Reader.HasCoreBook() && (Cursor & 1u) != 0u);

	Inbound({0xF7B0u, Player, 9u, 0xB8u, Book + 1u, 0u, Player, 0xE9520002u, 0u, 1u,
		0x61430004u, 0x0000E966u});
	Publish();
	TestFalse(TEXT("A page response for another book cannot advance the view"), Reader.ReadBookSession(Cursor, View));

	Inbound({0xF7B0u, Player, 10u, 0xB8u, Book, 0u, Player, 0xE9520002u, 0u, 1u,
		0x61430004u, 0x0000E966u});
	Publish();
	TestFalse(TEXT("A wire page waits for retail"), Reader.ReadBookSession(Cursor, View));
	Retail.seq = 5u;
	Publish();
	TestFalse(TEXT("A torn publication preserves the page"), Reader.ReadBookSession(Cursor, View));
	Retail.seq = 6u;
	Retail.flags &= ~AC_BOOK_REQUEST_PENDING;
	Page.flags |= AC_BOOK_PAGE_TEXT_INCLUDED;
	Page.text_length = 4u;
	FCStringAnsi::Strncpy(Page.text, "Caf\xE9", AC_BOOK_PAGE_TEXT_MAX);
	Publish();
	TestTrue(TEXT("The matching page response publishes its CP1252 text"),
		Reader.ReadBookSession(Cursor, View) && (Cursor & 1u) != 0u && View.Pages.IsValidIndex(0) &&
		View.Pages[0].Text == TEXT("Caf\u00e9") && !View.bRequestPending);

	Retail.seq = 8u;
	FCStringAnsi::Strncpy(Page.text, "Edit", AC_BOOK_PAGE_TEXT_MAX);
	Publish();
	TestTrue(TEXT("A local saved page appears immediately through bridge fallback"),
		Reader.ReadBookSession(Cursor, View) && (Cursor & 1u) == 0u && View.Pages.IsValidIndex(0) &&
		View.Pages[0].Text == TEXT("Edit"));

	Inbound({0xF7B0u, Player, 11u, 0xB8u, Book, 0u, Player, 0xE9520002u, 0u, 1u,
		0x64450004u, 0x00007469u});
	Publish();
	TestFalse(TEXT("Wire catching up to the local page preserves the publication count"),
		Reader.ReadBookSession(Cursor, View));
	TestTrue(TEXT("The refreshed wire revision can pair with the sampled retail sequence"),
		Reader.HasCoreBook() && (Cursor & 1u) != 0u);

	Retail.seq = 10u;
	Retail.flags = AC_BOOK_VALID;
	Publish();
	TestTrue(TEXT("Retail closes the window even while core retains the last book"),
		Reader.ReadBookSession(Cursor, View) && !View.bOpen && !Reader.HasCoreBook() && (Cursor & 1u) == 0u);
	return true;
}

#endif
