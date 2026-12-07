#include "AcBookDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBookWidget.h"
#include "AcBridgeReader.h"
#include "AcBridgeReaderTestAccess.h"
#include "AcNotificationsDomain.h"
#include "AcUiEscape.h"
#include "AcUiKitConformance.h"
#include "AcUiPanelRegistry.h"
#include "AcUiTextCheck.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTextArea.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcBookTestFixture.h"
#include "AcHudLayoutTestViewport.h"

// #3987: the Book window, driven through its domain with no bridge (AcBookTestFixture.h). The reader is tested over a
// block the test owns, as the bridge would publish into it.

// The reader copies a whole book out and decodes its words as the server sent them (Windows-1252); an unchanged seq
// reads nothing, and an odd one (a publish under way) waits.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBookReaderRoundTripTest,
	"Mattekar.UI.Book.ReaderRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBookReaderRoundTripTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookTests;
	AcBridgeShared* Shared = static_cast<AcBridgeShared*>(FMemory::Malloc(sizeof(AcBridgeShared)));
	FMemory::Memzero(Shared, sizeof(AcBridgeShared));
	ON_SCOPE_EXIT { FMemory::Free(Shared); };
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;
	AcBookSession& Book = Shared->book.session;
	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared);
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	uint32 LastSeq = 0u;
	FAcBookSessionState Read;

	TestFalse(TEXT("nothing published reads nothing"), Reader.ReadBookSession(LastSeq, Read));
	PublishBook(Book, 2u, 2u);
	// The second page has not come: no text, flagged; the first is cut short and its title has 1252's curly quotes.
	Book.pages[1].flags = AC_BOOK_PAGE_NONE;
	Book.pages[1].text[0] = '\0';
	Book.pages[1].text_length = 0u;
	Book.pages[0].flags |= AC_BOOK_PAGE_TEXT_TRUNCATED | AC_BOOK_PAGE_EDITABLE;
	Book.current_page = 1;
	Book.flags |= AC_BOOK_REQUEST_PENDING;
	const char Title[] = {'\x93', 'C', 'a', 'f', '\xE9', '\x94', '\0'};
	FMemory::Memcpy(Book.title, Title, sizeof(Title));
	if (!TestTrue(TEXT("a whole book reads"), Reader.ReadBookSession(LastSeq, Read)))
	{
		return false;
	}
	TestTrue(TEXT("valid, open and shown, waiting on the server"), Read.bValid && Read.bOpen && Read.bShown &&
		Read.bRequestPending && !Read.bTruncated);
	TestTrue(TEXT("the book's identity"), Read.BridgeEpoch == Epoch && Read.BookIid == BookIid &&
		Read.BookGeneration == 3u && Read.CurrentPage == 1 && Read.MaxPages == 10u && Read.LastRequestSeq == 12u &&
		Read.LastResult == AC_BOOK_RESULT_DONE);
	TestEqual(TEXT("the title decodes as Windows-1252"), Read.Title,
		FString(TEXT("\x201C") TEXT("Caf") TEXT("\x00E9") TEXT("\x201D")));
	if (TestEqual(TEXT("both pages"), Read.Pages.Num(), 2))
	{
		TestEqual(TEXT("the first page's text"), Read.Pages[0].Text, FString(TEXT("Dear friend,\nThe road is long.")));
		TestEqual(TEXT("its author"), Read.Pages[0].Author, FString(TEXT("Aragorn of Thistledown")));
		TestTrue(TEXT("its flags"), Read.Pages[0].bTextIncluded && Read.Pages[0].bEditable &&
			Read.Pages[0].bTextTruncated && Read.Pages[0].AuthorId == 0x50000001u);
		TestTrue(TEXT("the second page's text has not come"), !Read.Pages[1].bTextIncluded && Read.Pages[1].Text.IsEmpty());
	}
	TestFalse(TEXT("the same seq reads nothing"), Reader.ReadBookSession(LastSeq, Read));
	Book.seq = 3u;
	TestFalse(TEXT("a publish under way waits"), Reader.ReadBookSession(LastSeq, Read));
	return true;
}

// A malformed publish is consumed and reads as no window (never a stale book, never a read past a buffer).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBookReaderFailsClosedTest,
	"Mattekar.UI.Book.ReaderFailsClosed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBookReaderFailsClosedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookTests;
	AcBridgeShared* Shared = static_cast<AcBridgeShared*>(FMemory::Malloc(sizeof(AcBridgeShared)));
	FMemory::Memzero(Shared, sizeof(AcBridgeShared));
	ON_SCOPE_EXIT { FMemory::Free(Shared); };
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;
	AcBookSession& Book = Shared->book.session;
	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared);
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	uint32 LastSeq = 0u;
	uint32 Seq = 2u;

	const auto ReadsClosed = [&](const TCHAR* What, TFunctionRef<void(AcBookSession&)> Break)
	{
		PublishBook(Book, Seq, 2u);
		Break(Book);
		Book.seq = Seq;
		Seq += 2u;
		FAcBookSessionState Read;
		Read.bValid = true;
		Read.Pages.AddDefaulted();
		TestTrue(FString::Printf(TEXT("%s: consumed, as no window"), What), Reader.ReadBookSession(LastSeq, Read) &&
			!Read.bValid && !Read.bShown && Read.Pages.IsEmpty());
	};
	ReadsClosed(TEXT("another schema"), [](AcBookSession& Session) { Session.schema = AC_BOOK_SCHEMA + 1u; });
	ReadsClosed(TEXT("not valid"), [](AcBookSession& Session) { Session.flags &= ~static_cast<uint32>(AC_BOOK_VALID); });
	ReadsClosed(TEXT("an unknown flag"), [](AcBookSession& Session) { Session.flags |= 1u << 20; });
	ReadsClosed(TEXT("more pages than the protocol holds"), [](AcBookSession& Session)
	{
		Session.page_count = AC_BOOK_MAX_PAGES + 1u;
	});
	ReadsClosed(TEXT("a page past its buffer"), [](AcBookSession& Session)
	{
		Session.pages[1].text_length = AC_BOOK_PAGE_TEXT_MAX;
	});
	ReadsClosed(TEXT("a length without its NUL"), [](AcBookSession& Session) { Session.pages[0].text_length = 3u; });
	ReadsClosed(TEXT("an author with no NUL"), [](AcBookSession& Session)
	{
		FMemory::Memset(Session.pages[1].author, 'a', AC_BOOK_AUTHOR_MAX);
	});
	ReadsClosed(TEXT("a title with no NUL"), [](AcBookSession& Session)
	{
		FMemory::Memset(Session.title, 'a', AC_BOOK_TITLE_MAX);
	});
	ReadsClosed(TEXT("an unknown page flag"), [](AcBookSession& Session) { Session.pages[0].flags |= 1u << 9; });
	ReadsClosed(TEXT("a page before none"), [](AcBookSession& Session) { Session.current_page = -2; });

	// And a whole publish after them reads again.
	PublishBook(Book, Seq, 1u);
	FAcBookSessionState Read;
	TestTrue(TEXT("a whole book after them reads"), Reader.ReadBookSession(LastSeq, Read) && Read.bValid &&
		Read.Pages.Num() == 1);
	return true;
}

// The window follows retail's: shown while retail's window is shown with a book open, in world, centred, titled with
// the book's title (never an id); gone when it hides or the bridge goes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBookShowsWithRetailWindowTest,
	"Mattekar.UI.Book.ShowsWhileRetailWindowShown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBookShowsWithRetailWindowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookTests;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Book"));
	TestTrue(TEXT("a registered window, centred, closed by its close alone, its words the server's"), Descriptor &&
		Descriptor->Tier == EAcUiTier::Window && Descriptor->DefaultZone == EAcUiZone::ViewportCentre &&
		Descriptor->Control == EAcUiPanelControl::CloseOnly && Descriptor->ToggleAction.IsNone() &&
		Descriptor->bServerAuthoredText && Descriptor->DockHost.IsNone());
	TestEqual(TEXT("named for the player"), AcUiPanels::GetDisplayName(TEXT("Book")).ToString(), FString(TEXT("Book")));

	FBookFixture Fixture;
	TestFalse(TEXT("no session, no window"), Fixture.IsShown());
	Fixture.Publish();
	TestFalse(TEXT("no book open, no window"), Fixture.IsShown());
	Fixture.OpenNumberedBook(3);
	TestTrue(TEXT("a book open and retail's window shown shows it"), Fixture.IsShown());
	TestEqual(TEXT("titled with the book's title"), Fixture.Title(), FString(TEXT("A Traveler's Notes")));
	TestEqual(TEXT("its first page"), Fixture.PageText(), FString(TEXT("The words on page 1.")));
	TestEqual(TEXT("where the reader is"), Fixture.Footer(), FString(TEXT("Page 1 of 3")));
	Fixture.Publish(false);
	TestFalse(TEXT("out of world it goes"), Fixture.IsShown());
	Fixture.Publish();
	TestTrue(TEXT("and comes back in world"), Fixture.IsShown());
	Fixture.Session.bShown = false;
	Fixture.Publish();
	TestFalse(TEXT("retail's window hiding hides it"), Fixture.IsShown());
	Fixture.Session.bShown = true;
	Fixture.Session.bOpen = false;
	Fixture.Publish();
	TestFalse(TEXT("an empty window shows nothing"), Fixture.IsShown());
	Fixture.Session.bOpen = true;
	Fixture.Session.bValid = false;
	Fixture.Publish();
	TestFalse(TEXT("an unread window shows nothing"), Fixture.IsShown());
	Fixture.Session.bValid = true;
	Fixture.Session.Title.Reset();
	Fixture.Publish();
	TestEqual(TEXT("a book with no title is a Book"), Fixture.Title(), FString(TEXT("Book")));
	Fixture.Domain->OnBridgeLost();
	TestFalse(TEXT("the bridge going hides it"), Fixture.IsShown());
	return true;
}

// Another book (or the same one opened again) replaces the one shown, from its first page, and nothing asked of the
// last book goes to it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBookNewBookReplacesTest,
	"Mattekar.UI.Book.NewBookReplaces",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBookNewBookReplacesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookTests;
	FBookFixture Fixture;
	Fixture.OpenNumberedBook(5);
	Fixture.Session.CurrentPage = 3;
	Fixture.Publish();
	TestEqual(TEXT("the fourth page"), Fixture.PageText(), FString(TEXT("The words on page 4.")));
	Fixture.bBridgeFree = false;
	Fixture.Click(TEXT("BookNext"));
	TestTrue(TEXT("a page turn waits for the bridge"), Fixture.Sent.IsEmpty());

	Fixture.OpenBook(TEXT("A Note"), {MakePage(TEXT("Meet me at the gate."), TEXT("Lenna"))});
	Fixture.bBridgeFree = true;
	Fixture.Tick();
	TestTrue(TEXT("the new book shows"), Fixture.IsShown() && Fixture.Title() == TEXT("A Note") &&
		Fixture.PageText() == TEXT("Meet me at the gate."));
	TestEqual(TEXT("from its first page"), Fixture.Footer(), FString(TEXT("Page 1 of 1")));
	TestTrue(TEXT("the last book's page turn never goes"), Fixture.Sent.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeBookLifecycleTest,
	"Mattekar.UI.Book.NativeLifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeBookLifecycleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookTests;
	FBookFixture Fixture;
	Fixture.Session.bNative = true;
	Fixture.Session.MaxPages = 5;
	Fixture.OpenNumberedBook(2);
	TestTrue(TEXT("native publication opens the viewer"), Fixture.IsShown());
	TestTrue(TEXT("the next page is requested"), Fixture.Domain->ShowNextPage());
	TestEqual(TEXT("the current page stays until the session responds"), Fixture.Domain->GetCurrentPage(), 0);
	Fixture.Answer();
	TestEqual(TEXT("the second page is displayed"), Fixture.PageText(), FString(TEXT("The words on page 2.")));
	TestTrue(TEXT("the writable book offers an add operation"), Fixture.Domain->IsAddPageOffered());
	Fixture.Session.Pages[1].Text = TEXT("Refreshed second page.");
	Fixture.Publish();
	TestEqual(TEXT("the updated second page stays selected"), Fixture.PageText(), FString(TEXT("Refreshed second page.")));
	TestTrue(TEXT("close reaches the session"), Fixture.Domain->Close());
	Fixture.Session.bOpen = Fixture.Session.bShown = false;
	Fixture.Answer();
	TestFalse(TEXT("the session confirmed close"), Fixture.IsShown());
	Fixture.OpenBook(TEXT("A Traveler's Notes"), {MakeOwnPage(TEXT("Delete me.")), MakeOwnPage(TEXT("Keep me."))});
	TestTrue(TEXT("using the same book again opens it"), Fixture.IsShown());
	TestEqual(TEXT("the new opening starts on the first page"), Fixture.Domain->GetCurrentPage(), 0);
	Fixture.Domain->SetDraft(TEXT(""));
	if (TestTrue(TEXT("leaving the blank page requests a turn"), Fixture.Domain->ShowNextPage()))
	{
		Fixture.Session.LastRequestSeq = Fixture.Sent.Last().Seq;
		Fixture.Session.LastResult = AC_BOOK_RESULT_DONE;
		Fixture.Session.Pages.RemoveAt(0);
		Fixture.Session.SourcePageCount = 1;
		Fixture.Publish();
		TestEqual(TEXT("the surviving page takes its own draft at the same index"), Fixture.Domain->GetDraft(),
			FString(TEXT("Keep me.")));
	}
	Fixture.Domain->OnBridgeLost();
	TestFalse(TEXT("the session ending clears the viewer"), Fixture.IsShown());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeBookRangeCloseDraftTest,
	"Mattekar.UI.Book.NativeRangeCloseDraft",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeBookRangeCloseDraftTest::RunTest(const FString&)
{
	using namespace AcBookTests;
	FBookFixture Fixture;
	Fixture.Session.bNative = true;
	Fixture.OpenBook(TEXT("A Traveler's Notes"), {MakeOwnPage(TEXT("Last saved text."))});
	const FString Draft(TEXT("New unsaved text."));
	Fixture.Domain->SetDraft(Draft);
	Fixture.Session.bCloseForRange = true;
	Fixture.Session.bRequestPending = true;
	Fixture.Publish();
	TestTrue(TEXT("a range close waits when the draft cannot be saved yet"), Fixture.IsShown() && Fixture.Sent.IsEmpty());

	Fixture.Session.bRequestPending = false;
	Fixture.Publish();
	if (!TestEqual(TEXT("range exit queues one close"), Fixture.Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("the ordinary close carries the current draft for this opening"),
		Fixture.Sent[0].Operation == AC_BOOK_OP_CLOSE && Fixture.Sent[0].Text == Draft &&
		Fixture.Sent[0].BookGeneration == Fixture.Session.BookGeneration);
	Fixture.Tick();
	TestEqual(TEXT("the viewer waits for the session without queuing again"), Fixture.Sent.Num(), 1);
	Fixture.Session.bCloseForRange = false;
	Fixture.Answer(AC_BOOK_RESULT_REFUSED, AC_BOOK_REFUSAL_UNAVAILABLE);
	TestTrue(TEXT("a refusal shows the book again with the draft"), Fixture.IsShown() && Fixture.Domain->GetDraft() == Draft);
	return true;
}

// Page turns go through the client: Next and Previous ask for the page beside the one retail's window shows, once
// each, and the window turns when the client has. Both are off at the ends, saying why.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBookPageTurnsTest,
	"Mattekar.UI.Book.PageTurnsThroughTheClient",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBookPageTurnsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookTests;
	FBookFixture Fixture;
	Fixture.OpenNumberedBook(3);
	UAcUiButton* Previous = Fixture.Window->GetPreviousButton();
	UAcUiButton* Next = Fixture.Window->GetNextButton();
	if (!TestTrue(TEXT("the footer's buttons"), Previous && Next &&
		Fixture.Find<UAcUiButton>(TEXT("BookPrevious")) == Previous && Fixture.Find<UAcUiButton>(TEXT("BookNext")) == Next))
	{
		return false;
	}
	TestFalse(TEXT("on the first page Previous is off"), Previous->GetIsEnabled());
	TestEqual(TEXT("saying why"), Previous->GetTooltipText().ToString(), FString(TEXT("This is the first page.")));
	TestTrue(TEXT("Next is on"), Next->GetIsEnabled());
	TestFalse(TEXT("nothing before the first page to ask for"), Fixture.Domain->ShowPreviousPage());

	Fixture.Click(TEXT("BookNext"));
	TestTrue(TEXT("Next asks for page 2 of this book"), Fixture.Sent.Num() == 1 &&
		Fixture.Sent[0].Operation == AC_BOOK_OP_SHOW_PAGE && Fixture.Sent[0].Page == 1 &&
		Fixture.Sent[0].BridgeEpoch == Epoch && Fixture.Sent[0].BookGeneration == Fixture.Session.BookGeneration);
	TestEqual(TEXT("the window waits for the client"), Fixture.PageText(), FString(TEXT("The words on page 1.")));
	Fixture.Click(TEXT("BookNext"));
	TestEqual(TEXT("the same page is never asked for twice"), Fixture.Sent.Num(), 1);
	Fixture.Answer();
	TestEqual(TEXT("the client turned: so does the window"), Fixture.PageText(), FString(TEXT("The words on page 2.")));
	TestEqual(TEXT("and its page line"), Fixture.Footer(), FString(TEXT("Page 2 of 3")));
	TestTrue(TEXT("both ways open in the middle"), Previous->GetIsEnabled() && Next->GetIsEnabled());

	Fixture.Click(TEXT("BookNext"));
	Fixture.Answer();
	TestEqual(TEXT("the last page"), Fixture.Footer(), FString(TEXT("Page 3 of 3")));
	TestFalse(TEXT("on the last page Next is off"), Next->GetIsEnabled());
	TestEqual(TEXT("saying why"), Next->GetTooltipText().ToString(), FString(TEXT("This is the last page.")));
	TestFalse(TEXT("nothing past the last page to ask for"), Fixture.Domain->ShowNextPage());
	Fixture.Click(TEXT("BookPrevious"));
	TestTrue(TEXT("Previous asks for the page before"), Fixture.Sent.Num() == 3 &&
		Fixture.Sent.Last().Operation == AC_BOOK_OP_SHOW_PAGE && Fixture.Sent.Last().Page == 1);

	// A refused turn says so in the footer; the page stays.
	Fixture.Answer(AC_BOOK_RESULT_REFUSED, AC_BOOK_REFUSAL_NO_PAGE);
	TestEqual(TEXT("a refused turn says so"), Fixture.Footer(), FString(TEXT("The page didn't turn. Try again.")));
	TestEqual(TEXT("and the page stays"), Fixture.PageText(), FString(TEXT("The words on page 3.")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBookPageMenuTest,
	"Mattekar.UI.Book.PageMenuUsesBookActions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBookPageMenuTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookTests;
	FBookFixture Fixture;
	Fixture.Session.MaxPages = 5;
	Fixture.OpenBook(TEXT("Book"), {MakeOwnPage(TEXT("First page.")), MakeOwnPage(TEXT(""))});
	TestEqual(TEXT("the menu includes unallocated slots"), Fixture.Domain->GetMenuPageCount(), 5);
	TestFalse(TEXT("the menu cannot skip the first unallocated page"), Fixture.Domain->SelectPage(3));
	TestTrue(TEXT("rejecting a skip sends no request"), Fixture.Sent.IsEmpty());
	if (!TestTrue(TEXT("the menu can select an existing page"), Fixture.Domain->SelectPage(1)) ||
		!TestTrue(TEXT("the client is asked for that page"), !Fixture.Sent.IsEmpty() && Fixture.Sent.Last().Page == 1))
	{
		return false;
	}
	Fixture.Answer();
	TestFalse(TEXT("a blank owned last page prevents another add"), Fixture.Domain->SelectPage(2));
	Fixture.Domain->SetDraft(TEXT("Second page."));
	TestTrue(TEXT("writing the last page allows an add"), Fixture.Domain->SelectPage(2));
	TestEqual(TEXT("the existing save goes first"), Fixture.LastOperation(), uint32{AC_BOOK_OP_SET_PAGE_TEXT});
	Fixture.Answer();
	TestTrue(TEXT("then the client receives the first unallocated index"),
		Fixture.LastOperation() == AC_BOOK_OP_SHOW_PAGE && Fixture.Sent.Last().Page == 2);
	return true;
}

// Retail's window ignores a page turn while it waits on the server for a page's text: the turn waits until it has.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBookTurnWaitsForServerTest,
	"Mattekar.UI.Book.TurnWaitsWhileFetching",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBookTurnWaitsForServerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookTests;
	FBookFixture Fixture;
	Fixture.Session.bRequestPending = true;
	Fixture.OpenBook(TEXT("A Journal"), {MakePage(TEXT(""), TEXT(""), false), MakePage(TEXT("Second.")),
		MakePage(TEXT("Third."))});
	TestEqual(TEXT("a page whose text has not come"), Fixture.State(), FString(TEXT("Fetching this page...")));
	Fixture.Click(TEXT("BookNext"));
	TestTrue(TEXT("a turn waits while retail's window waits on the server"), Fixture.Sent.IsEmpty());
	Fixture.Session.bRequestPending = false;
	Fixture.Session.Pages[0] = MakePage(TEXT("First."));
	Fixture.Publish();
	TestEqual(TEXT("the text came"), Fixture.PageText(), FString(TEXT("First.")));
	TestTrue(TEXT("and the turn goes"), Fixture.Sent.Num() == 1 && Fixture.Sent[0].Page == 1);
	return true;
}

// The close (the frame's, Escape, ac_ui) hides the window at once and sends CLOSE (retail's window hides, which closes
// the book). If retail's window is still shown after the wait, the window comes back to say so.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBookCloseTest,
	"Mattekar.UI.Book.CloseSendsClose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBookCloseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookTests;
	FBookFixture Fixture;
	FAcUiControlOutcome Outcome;
	TestFalse(TEXT("with no window the close hook declines"), Fixture.WindowManager->RunWindowHook(
		TEXT("Book"), EAcUiControlDecision::CallClose, INDEX_NONE, Outcome));
	const auto RetailCloses = [&Fixture]()
	{
		Fixture.Answer();
		Fixture.Session.bShown = false;
		Fixture.Session.bOpen = false;
		Fixture.Session.Pages.Reset();
		Fixture.Session.CurrentPage = -1;
		Fixture.Publish();
	};

	Fixture.OpenNumberedBook(2);
	if (const UAcUiWindowFrame* Frame = Fixture.Window->GetWindowFrame(); Frame && Frame->GetCloseButton())
	{
		Frame->GetCloseButton()->OnClicked.Broadcast();
	}
	TestTrue(TEXT("the frame's close sends CLOSE for this book"), Fixture.LastOperation() == AC_BOOK_OP_CLOSE &&
		Fixture.Sent.Last().BookGeneration == Fixture.Session.BookGeneration);
	TestFalse(TEXT("and hides the window at once"), Fixture.IsShown());
	RetailCloses();
	TestFalse(TEXT("retail's window hid"), Fixture.IsShown());
	Fixture.OpenNumberedBook(2);
	TestTrue(TEXT("using the book again shows it"), Fixture.IsShown());

	TestEqual(TEXT("Escape closes it"), Fixture.PressEscape(), FString(TEXT("Book (close)")));
	TestTrue(TEXT("the same way"), !Fixture.IsShown() && Fixture.LastOperation() == AC_BOOK_OP_CLOSE);
	RetailCloses();
	Fixture.OpenNumberedBook(2);

	TestTrue(TEXT("the window hook (ac_ui) closes it"), Fixture.WindowManager->RunWindowHook(TEXT("Book"),
		EAcUiControlDecision::CallClose, INDEX_NONE, Outcome));
	TestEqual(TEXT("through the domain"), Outcome.Via, FString(TEXT("UAcBookDomain::Close")));
	TestFalse(TEXT("hidden"), Fixture.IsShown());

	// Retail's window never hides: the window comes back to say so.
	Fixture.Answer();
	Fixture.Tick(6.0f);
	TestTrue(TEXT("a close retail never carries out brings it back"), Fixture.IsShown());
	TestEqual(TEXT("saying so"), Fixture.Footer(), FString(TEXT("The book didn't close. Try again.")));
	return true;
}

// The page's states: a book with no pages, a page whose text has not come, a blank page; the author signs a page
// with words on it, and a page the bridge cut short says so.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBookPageStatesTest,
	"Mattekar.UI.Book.PageStates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBookPageStatesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookTests;
	FBookFixture Fixture;
	Fixture.OpenBook(TEXT("An Empty Book"), {}, -1);
	TestTrue(TEXT("a book with no pages shows"), Fixture.IsShown());
	TestEqual(TEXT("as blank"), Fixture.State(), FString(TEXT("This book is blank.")));
	TestTrue(TEXT("with no page line"), Fixture.Footer().IsEmpty());
	TestTrue(TEXT("and no way to turn"), !Fixture.Window->GetPreviousButton()->GetIsEnabled() &&
		!Fixture.Window->GetNextButton()->GetIsEnabled());

	Fixture.OpenBook(TEXT("A Letter"), {MakePage(TEXT(""), TEXT("Aragorn of Thistledown"), false)});
	TestEqual(TEXT("a page whose text has not come"), Fixture.State(), FString(TEXT("Fetching this page...")));
	TestFalse(TEXT("is not signed yet"), Fixture.Window->IsAuthorShown());
	Fixture.Session.Pages[0] = MakePage(TEXT("Well met."), TEXT("Aragorn of Thistledown"));
	Fixture.Publish();
	TestTrue(TEXT("the text came"), !Fixture.Window->IsStateShown() && Fixture.PageText() == TEXT("Well met."));
	TestTrue(TEXT("signed by its author, by name alone (retail's page list)"), Fixture.Window->IsAuthorShown() &&
		Fixture.Window->GetAuthorText().ToString() == TEXT("Aragorn of Thistledown"));
	TestFalse(TEXT("not cut short"), Fixture.Window->IsTruncatedNoteShown());
	Fixture.Session.Pages[0].bTextTruncated = true;
	Fixture.Publish();
	TestTrue(TEXT("a page cut short says so"), Fixture.Window->IsTruncatedNoteShown());

	Fixture.OpenBook(TEXT("A Notebook"), {MakePage(TEXT("  \n "))});
	TestEqual(TEXT("a page with no words is blank"), Fixture.State(), FString(TEXT("This page is blank.")));
	TestFalse(TEXT("with no author, no signature"), Fixture.Window->IsAuthorShown());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConformanceBookTest,
	"Mattekar.UI.Kit.Conformance.Book",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConformanceBookTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookTests;
	FBookFixture Fixture;
	TSet<FString> Walked;
	const auto Report = [this, &Fixture, &Walked](const FString& When)
	{
		TArray<AcUiKitConformance::FFinding> Findings;
		AcUiKitConformance::Check(*Fixture.Window, Findings);
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			AddError(FString::Printf(TEXT("%s: Book %s: %s"), *When, *Finding.Widget, *Finding.Rule.ToString()));
		}
		TestEqual(FString::Printf(TEXT("%s: the Book window has no conformance finding"), *When), Findings.Num(), 0);
		AcUiKitChrome::ForEachNamedWidgetAndKitControl(*Fixture.Window->WidgetTree,
			[&Walked](UWidget&, const FString& Name) { Walked.Add(Name); });
	};
	Fixture.OpenNumberedBook(3);
	Report(TEXT("a page"));
	Fixture.OpenBook(TEXT("An Empty Book"), {}, -1);
	Report(TEXT("a blank book"));
	// v160: a page of the player's own, written on, the last of a book with room (Next reads Add page).
	Fixture.Session.MaxPages = 10u;
	Fixture.OpenBook(TEXT("Book"), {MakeOwnPage(TEXT("Mine.")), MakeOwnPage(TEXT("Also mine."))}, 1);
	Report(TEXT("a page of the player's"));
	for (const TCHAR* Expected : {TEXT("BookPrevious"), TEXT("BookNext"), TEXT("WindowClose"), TEXT("BookPageEditor")})
	{
		TestTrue(FString::Printf(TEXT("the conformance walk reaches %s"), Expected), Walked.Contains(Expected));
	}
	return true;
}

// The window's own words read clean on a page, its states and its footer: no developer text, ids, jargon or shouted
// capitals.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBookTextCheckCleanTest,
	"Mattekar.UI.Book.TextCheckClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBookTextCheckCleanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the rendered text checks are skipped"));
		return true;
	}
	FBookFixture Fixture;
	const auto Check = [this, &Fixture](const TCHAR* When)
	{
		Fixture.Paint();
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Fixture.Window->GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
		}
		for (const FAcUiTextRun& Run : Runs)
		{
			for (const FAcUiTextFinding& Finding : Run.Findings)
			{
				AddError(FString::Printf(TEXT("%s: '%s' is flagged %s ('%s')"), When, *Run.Text,
					*Finding.Rule.ToString(), *Finding.Match));
			}
		}
		TestTrue(FString::Printf(TEXT("%s: the check read the window (%d runs)"), When, Runs.Num()), Runs.Num() >= 3);
	};
	TArray<FAcBookPageState> Pages;
	Pages.Add(MakePage(TEXT("Dear friend, the road north is long, but the inn at the crossing keeps a fire."),
		TEXT("Aragorn of Thistledown")));
	Pages.Add(MakePage(TEXT(""), TEXT(""), false));
	Pages[0].bTextTruncated = true;
	Fixture.OpenBook(TEXT("A Letter"), MoveTemp(Pages));
	Check(TEXT("a signed page cut short"));
	Fixture.Click(TEXT("BookNext"));
	Fixture.Answer();
	Check(TEXT("a page on its way"));
	Fixture.Click(TEXT("BookPrevious"));
	Fixture.Answer(AC_BOOK_RESULT_REFUSED, AC_BOOK_REFUSAL_NO_PAGE);
	Check(TEXT("a refused turn"));
	Fixture.OpenBook(TEXT("An Empty Book"), {}, -1);
	Check(TEXT("a blank book"));
	// v160: the player's own page in its text area; Add page, then off after their blank page; a refused save.
	Fixture.Session.MaxPages = 10u;
	Fixture.OpenBook(TEXT("Book"), {MakeOwnPage(TEXT("The inn at the crossing keeps a fire."))});
	Check(TEXT("a page of the player's"));
	Fixture.OpenBook(TEXT("Book"), {MakeOwnPage(TEXT(""))});
	Check(TEXT("the player's blank last page"));
	if (UAcUiTextArea* Editor = Fixture.Window->GetPageEditor())
	{
		Editor->OnTextChanged.Broadcast(FText::FromString(TEXT("A few words.")));
	}
	Fixture.Click(TEXT("BookNext"));
	Fixture.Answer(AC_BOOK_RESULT_REFUSED, AC_BOOK_REFUSAL_NOT_EDITABLE);
	Check(TEXT("a refused save"));
	return true;
}

// The window opens at its registry size and its grip stops at the registry minimum.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBookResizableAtRegistryMinimumTest,
	"Mattekar.UI.Book.ResizableAtRegistryMinimum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBookResizableAtRegistryMinimumTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookTests;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Book"));
	if (!TestNotNull(TEXT("the Book window has a registry row"), Descriptor))
	{
		return false;
	}
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted resize checks are skipped"));
		return true;
	}
	FBookFixture Fixture;
	Fixture.OpenNumberedBook(2);
	Fixture.Paint();
	FAcHudPanelResizeFacts Facts;
	TSharedPtr<SWidget> Target;
	if (!TestTrue(TEXT("its frame shows a grip"), Fixture.Window->FindLayoutResizePoint(Facts, Target)))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("a resize stops at the registry minimum (%s)"), *Facts.MinimumSize.ToString()),
		Facts.MinimumSize.Equals(Descriptor->MinSize, 0.5));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
