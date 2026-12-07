#include "AcBookDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBookCodePage.h"
#include "AcBookWidget.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeReader.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiTextArea.h"
#include "Kit/AcUiWindowFrame.h"

#include "HAL/UnrealMemory.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcBookTestFixture.h"
#include "AcBridgeInputWriterTestAccess.h"
#include "AcBridgeReaderTestAccess.h"

// #3987 (v160): writing in a book, as retail does it: the player's draft goes into retail's page field before a page
// turn or close (retail's own CloseCurPage then saves it), nothing saves on its own, and Next on the last page of a
// book with room adds a page. Driven through the domain and window with no bridge (AcBookTestFixture.h); the writer
// is tested over a block the test owns.

namespace AcBookWritingTests
{
	using namespace AcBookTests;

	/** The player types Text into the page's area (its change event, as Slate raises it). */
	inline void Type(const FBookFixture& Fixture, const TCHAR* Text)
	{
		if (UAcUiTextArea* Editor = Fixture.Window->GetPageEditor())
		{
			Editor->OnTextChanged.Broadcast(FText::FromString(Text));
		}
	}

	inline FString EditorText(const FBookFixture& Fixture)
	{
		const UAcUiTextArea* Editor = Fixture.Window->GetPageEditor();
		return Editor ? Editor->GetText().ToString() : FString();
	}

	/** A book of the player's own pages, with room for Room more. */
	inline void OpenOwnBook(FBookFixture& Fixture, TArray<FAcBookPageState> Pages, int32 CurrentPage, uint32 Room)
	{
		Fixture.Session.MaxPages = static_cast<uint32>(Pages.Num()) + Room;
		Fixture.Session.MaxCharsPerPage = 1000u;
		Fixture.OpenBook(TEXT("Book"), MoveTemp(Pages), CurrentPage);
	}

	inline bool IsSent(const FSentRequest& Request, uint32 Operation, int32 Page, uint32 Generation)
	{
		return Request.Operation == Operation && Request.Page == Page && Request.BridgeEpoch == Epoch &&
			Request.BookGeneration == Generation;
	}
}

// The writer puts the page's text (Windows-1252, the reader's code page inverted) and the request into the block in
// one hold, and refuses text the code page cannot carry or that does not fit, publishing nothing; the reader reads the
// v160 refusals through.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBookWriterSendsTextWithRequestTest,
	"Mattekar.UI.Book.WriterSendsTextWithRequest",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBookWriterSendsTextWithRequestTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AcBridgeShared* Shared = static_cast<AcBridgeShared*>(FMemory::Malloc(sizeof(AcBridgeShared)));
	FMemory::Memzero(Shared, sizeof(AcBridgeShared));
	ON_SCOPE_EXIT { FMemory::Free(Shared); };
	Shared->control.magic = AC_BRIDGE_MAGIC;
	Shared->control.version = AC_BRIDGE_PROTOCOL_VERSION;
	Shared->book.request.schema = AC_BOOK_SCHEMA;
	FAcBridgeInputWriter Writer;
	if (!TestTrue(TEXT("the writer is attached"), FAcBridgeInputWriterTestAccess::Attach(Writer, Shared)))
	{
		FAcBridgeInputWriterTestAccess::Detach(Writer);
		return false;
	}
	ON_SCOPE_EXIT { FAcBridgeInputWriterTestAccess::Detach(Writer); };
	const AcBookRequest& Request = Shared->book.request;
	const AcBookText& Text = Shared->book_text;

	const FString Words = FString(TEXT("\x201C") TEXT("Caf") TEXT("\x00E9") TEXT("\x201D") TEXT(" ") TEXT("\x20AC")
		TEXT("5\nNorth"));
	uint32 Seq = 0u;
	if (!TestTrue(TEXT("a page's text goes"), Writer.SubmitBookPageText(AcBookTests::Epoch, 3u, 1, Words, Seq)))
	{
		return false;
	}
	TestTrue(TEXT("with its request, for that book and page"), Request.operation == AC_BOOK_OP_SET_PAGE_TEXT &&
		Request.page == 1 && Request.bridge_epoch == AcBookTests::Epoch && Request.book_generation == 3u &&
		Request.publish_seq == Seq && Seq != Request.accepted_seq);
	const char Expected[] = {'\x93', 'C', 'a', 'f', '\xE9', '\x94', ' ', '\x80', '5', '\n', 'N', 'o', 'r', 't', 'h'};
	TestEqual(TEXT("its length in bytes"), Text.text_length, static_cast<uint32>(sizeof(Expected)));
	TestTrue(TEXT("as Windows-1252"), FMemory::Memcmp(Text.text, Expected, sizeof(Expected)) == 0 &&
		Text.text[sizeof(Expected)] == '\0');
	TestEqual(TEXT("which the reader's code page reads back"),
		AcBookCodePage::Decode(Text.text, static_cast<int32>(Text.text_length)), Words);
	uint32 Busy = 0u;
	TestFalse(TEXT("nothing more goes before the bridge takes it"),
		Writer.SubmitBookPageText(AcBookTests::Epoch, 3u, 1, TEXT("Again"), Busy));
	TestEqual(TEXT("and the text it carries stays"), Text.text_length, static_cast<uint32>(sizeof(Expected)));

	Shared->book.request.accepted_seq = Request.publish_seq;
	TestTrue(TEXT("a shorter page goes once it has"), Writer.SubmitBookPageText(AcBookTests::Epoch, 3u, 0, TEXT("Hi"),
		Seq) && Text.text_length == 2u && Text.text[0] == 'H' && Text.text[1] == 'i' && Text.text[2] == '\0' &&
		Text.text[sizeof(Expected) - 1] == '\0' && Request.page == 0);
	Shared->book.request.accepted_seq = Request.publish_seq;
	const uint32 Published = Request.publish_seq;
	TestFalse(TEXT("a character the code page cannot carry is refused"),
		Writer.SubmitBookPageText(AcBookTests::Epoch, 3u, 0, FString(TEXT("\x4E2D")), Busy));
	TestFalse(TEXT("so is a page past the buffer"), Writer.SubmitBookPageText(AcBookTests::Epoch, 3u, 0,
		FString::ChrN(static_cast<int32>(AC_BOOK_PAGE_TEXT_MAX), TEXT('a')), Busy));
	TestFalse(TEXT("and a page's text without its text"),
		Writer.SubmitBookRequest(AcBookTests::Epoch, 3u, AC_BOOK_OP_SET_PAGE_TEXT, 0, Busy));
	TestTrue(TEXT("none of them published"), Request.publish_seq == Published && Text.text_length == 2u);
	TestTrue(TEXT("the longest page goes"), Writer.SubmitBookPageText(AcBookTests::Epoch, 3u, 0,
		FString::ChrN(static_cast<int32>(AC_BOOK_PAGE_TEXT_MAX) - 1, TEXT('a')), Seq) &&
		Text.text_length == AC_BOOK_PAGE_TEXT_MAX - 1u);

	// The bridge's answer: a v160 refusal reads through.
	AcBookSession& Book = Shared->book.session;
	Book.schema = AC_BOOK_SCHEMA;
	Book.flags = AC_BOOK_VALID;
	Book.last_request_seq = Seq;
	Book.last_result = AC_BOOK_RESULT_REFUSED;
	Book.last_refusal = AC_BOOK_REFUSAL_BAD_TEXT;
	Book.seq = 2u;
	FAcBridgeReader Reader;
	FAcBridgeReaderTestAccess::Attach(Reader, Shared);
	ON_SCOPE_EXIT { FAcBridgeReaderTestAccess::Detach(Reader); };
	uint32 LastSeq = 0u;
	FAcBookSessionState Read;
	TestTrue(TEXT("the reader reads the refusal"), Reader.ReadBookSession(LastSeq, Read) &&
		Read.LastRequestSeq == Seq && Read.LastResult == AC_BOOK_RESULT_REFUSED &&
		Read.LastRefusal == AC_BOOK_REFUSAL_BAD_TEXT);
	return true;
}

// A page the player may write on shows the text area on the vellum holding its text; a prewritten page, a page whose
// text has not come, one the bridge cut short and one while retail's window waits on the server are read.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBookEditablePageTest,
	"Mattekar.UI.Book.EditablePageShowsEditor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBookEditablePageTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookWritingTests;
	FBookFixture Fixture;
	OpenOwnBook(Fixture, {MakeOwnPage(TEXT("My first words."))}, 0, 1u);
	UAcUiTextArea* Editor = Fixture.Find<UAcUiTextArea>(TEXT("BookPageEditor"));
	if (!TestTrue(TEXT("the page's text area"), Editor && Editor == Fixture.Window->GetPageEditor()))
	{
		return false;
	}
	TestTrue(TEXT("the player's own page shows it"), Fixture.Domain->IsPageEditable() &&
		Fixture.Window->IsEditorShown() && !Fixture.Window->IsStateShown() && !Fixture.Window->IsAuthorShown());
	TestEqual(TEXT("holding the page's text"), EditorText(Fixture), FString(TEXT("My first words.")));
	TestTrue(TEXT("drawn for the vellum"), Editor->GetSurface() == EAcUiSurface::Vellum);
	TestFalse(TEXT("it does not take the keyboard by itself"), Editor->HasKeyboardFocus());
	TestFalse(TEXT("and can be written in"), Editor->GetIsReadOnly());

	Fixture.Session.Pages[0].Text = TEXT("");
	Fixture.Publish();
	TestTrue(TEXT("a blank page of the player's is written on, not called blank"), Fixture.Window->IsEditorShown() &&
		!Fixture.Window->IsStateShown());

	Fixture.OpenBook(TEXT("A Letter"), {MakePage(TEXT("Well met."), TEXT("Aragorn of Thistledown"))});
	TestTrue(TEXT("a prewritten page is read"), !Fixture.Window->IsEditorShown() &&
		Fixture.PageText() == TEXT("Well met.") && Fixture.Window->IsAuthorShown());

	FAcBookPageState Coming = MakeOwnPage(TEXT(""));
	Coming.bTextIncluded = false;
	Fixture.OpenBook(TEXT("Book"), {Coming});
	TestTrue(TEXT("a page whose text has not come is fetched first"), !Fixture.Window->IsEditorShown() &&
		Fixture.State() == TEXT("Fetching this page..."));

	FAcBookPageState Cut = MakeOwnPage(TEXT("A long page"));
	Cut.bTextTruncated = true;
	Fixture.OpenBook(TEXT("Book"), {Cut});
	TestTrue(TEXT("a page the bridge cut short is read, never saved cut"), !Fixture.Window->IsEditorShown() &&
		Fixture.Window->IsTruncatedNoteShown());

	Fixture.OpenBook(TEXT("Book"), {MakeOwnPage(TEXT("Mine."))});
	Fixture.Session.bRequestPending = true;
	Fixture.Publish();
	TestFalse(TEXT("nor while retail's window waits on the server"), Fixture.Window->IsEditorShown());
	return true;
}

// Previous, Next and the close each first put a changed draft into retail's field, then turn or close: in that order,
// for the same book, the turn never folded away. An unchanged page sends no text.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBookDraftSavedBeforeTurnTest,
	"Mattekar.UI.Book.DraftSavedBeforeTurnAndClose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBookDraftSavedBeforeTurnTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookWritingTests;
	FBookFixture Fixture;
	OpenOwnBook(Fixture, {MakeOwnPage(TEXT("First.")), MakeOwnPage(TEXT("Second."))}, 0, 0u);
	const uint32 Generation = Fixture.Session.BookGeneration;

	Type(Fixture, TEXT("First, and more."));
	TestEqual(TEXT("the draft is the player's"), Fixture.Domain->GetDraft(), FString(TEXT("First, and more.")));
	TestTrue(TEXT("typing saves nothing on its own"), Fixture.Sent.IsEmpty());
	Fixture.Click(TEXT("BookNext"));
	Fixture.Click(TEXT("BookNext"));
	if (!TestEqual(TEXT("the draft goes first, alone while the bridge takes it"), Fixture.Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("into page 1's field"), IsSent(Fixture.Sent[0], AC_BOOK_OP_SET_PAGE_TEXT, 0, Generation) &&
		Fixture.Sent[0].Text == TEXT("First, and more."));
	TestTrue(TEXT("the page holds still while it goes"), Fixture.Window->GetPageEditor()->GetIsReadOnly());
	Fixture.Answer();
	TestTrue(TEXT("then the turn, once"), Fixture.Sent.Num() == 2 &&
		IsSent(Fixture.Sent[1], AC_BOOK_OP_SHOW_PAGE, 1, Generation));
	// Retail's turn saved the field into the page.
	Fixture.Session.Pages[0].Text = TEXT("First, and more.");
	Fixture.Answer();
	TestEqual(TEXT("the next page shows its own text"), EditorText(Fixture), FString(TEXT("Second.")));
	TestFalse(TEXT("and can be written in again"), Fixture.Window->GetPageEditor()->GetIsReadOnly());

	Fixture.Click(TEXT("BookPrevious"));
	TestTrue(TEXT("an unchanged page turns with no text"), Fixture.Sent.Num() == 3 &&
		IsSent(Fixture.Sent[2], AC_BOOK_OP_SHOW_PAGE, 0, Generation));
	Fixture.Answer();
	TestEqual(TEXT("the saved page reads back"), EditorText(Fixture), FString(TEXT("First, and more.")));

	// The close: the draft first, then the close (an emptied page of the player's: retail's close deletes it).
	Type(Fixture, TEXT(""));
	if (const UAcUiWindowFrame* Frame = Fixture.Window->GetWindowFrame(); Frame && Frame->GetCloseButton())
	{
		Frame->GetCloseButton()->OnClicked.Broadcast();
	}
	TestFalse(TEXT("the window goes at once"), Fixture.IsShown());
	TestTrue(TEXT("the emptied page's text goes first"), Fixture.Sent.Num() == 4 &&
		IsSent(Fixture.Sent[3], AC_BOOK_OP_SET_PAGE_TEXT, 0, Generation) && Fixture.Sent[3].Text.IsEmpty());
	Fixture.Answer();
	TestTrue(TEXT("then the close, for the same book"), Fixture.Sent.Num() == 5 &&
		IsSent(Fixture.Sent[4], AC_BOOK_OP_CLOSE, 0, Generation));

	// Escape closes the same way; with nothing changed only the close goes.
	Fixture.Answer();
	Fixture.Session.bShown = false;
	Fixture.Publish();
	OpenOwnBook(Fixture, {MakeOwnPage(TEXT("Kept."))}, 0, 0u);
	const int32 Before = Fixture.Sent.Num();
	TestEqual(TEXT("Escape closes it"), Fixture.PressEscape(), FString(TEXT("Book (close)")));
	TestTrue(TEXT("sending only the close"), Fixture.Sent.Num() == Before + 1 &&
		Fixture.LastOperation() == AC_BOOK_OP_CLOSE);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBookCloseDuringTurnTest,
	"Mattekar.UI.Book.CloseDuringTurnUsesStagedDraft",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBookCloseDuringTurnTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookWritingTests;
	FBookFixture Fixture;
	OpenOwnBook(Fixture, {MakeOwnPage(TEXT("First.")), MakeOwnPage(TEXT("Second."))}, 0, 0u);
	Type(Fixture, TEXT("First, and more."));
	if (!TestTrue(TEXT("the turn sends the draft first"), Fixture.Domain->ShowNextPage() &&
		Fixture.LastOperation() == AC_BOOK_OP_SET_PAGE_TEXT))
	{
		return false;
	}
	Fixture.Answer();
	if (!TestTrue(TEXT("the turn is in flight while the published text is still old"),
		Fixture.LastOperation() == AC_BOOK_OP_SHOW_PAGE && Fixture.Session.Pages[0].Text == TEXT("First.")))
	{
		return false;
	}
	TestTrue(TEXT("close while the turn is in flight"), Fixture.Domain->Close());
	Fixture.Answer();
	TestTrue(TEXT("the turn is followed directly by close"), Fixture.Sent.Num() == 3 &&
		Fixture.LastOperation() == AC_BOOK_OP_CLOSE);
	TestFalse(TEXT("the Book stays hidden"), Fixture.IsShown());
	return true;
}

// A save the client refused drops the turn or close behind it, keeps the player's draft and says so in the footer;
// a refused close's save brings the window back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBookRefusedSaveTest,
	"Mattekar.UI.Book.RefusedSaveKeepsDraft",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBookRefusedSaveTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookWritingTests;
	FBookFixture Fixture;
	OpenOwnBook(Fixture, {MakeOwnPage(TEXT("First.")), MakeOwnPage(TEXT("Second."))}, 0, 0u);
	Type(Fixture, TEXT("Changed."));
	Fixture.Click(TEXT("BookNext"));
	Fixture.Answer(AC_BOOK_RESULT_REFUSED, AC_BOOK_REFUSAL_NOT_EDITABLE);
	Fixture.Tick();
	TestTrue(TEXT("the turn never goes"), Fixture.Sent.Num() == 1 &&
		Fixture.Sent[0].Operation == AC_BOOK_OP_SET_PAGE_TEXT);
	TestEqual(TEXT("the footer says so"), Fixture.Footer(), FString(TEXT("Your page couldn't be saved. Try again.")));
	TestTrue(TEXT("the page and the draft stay"), Fixture.Session.CurrentPage == 0 &&
		Fixture.Domain->GetDraft() == TEXT("Changed.") && EditorText(Fixture) == TEXT("Changed.") &&
		!Fixture.Window->GetPageEditor()->GetIsReadOnly());

	Fixture.Click(TEXT("BookNext"));
	TestTrue(TEXT("trying again sends the draft again"), Fixture.Sent.Num() == 2 &&
		Fixture.Sent[1].Operation == AC_BOOK_OP_SET_PAGE_TEXT && Fixture.Sent[1].Text == TEXT("Changed."));
	TestTrue(TEXT("and the line has been read"), Fixture.Footer() != TEXT("Your page couldn't be saved. Try again."));
	Fixture.Answer(AC_BOOK_RESULT_REFUSED, AC_BOOK_REFUSAL_PENDING);
	Fixture.Tick();
	TestTrue(TEXT("refused again, nothing behind it"), Fixture.Sent.Num() == 2);

	TestTrue(TEXT("the close hook closes it"), Fixture.Domain->Close());
	TestFalse(TEXT("the window goes at once"), Fixture.IsShown());
	Fixture.Answer(AC_BOOK_RESULT_REFUSED, AC_BOOK_REFUSAL_NOT_SHOWN);
	Fixture.Tick();
	TestTrue(TEXT("a refused save keeps the book open: no close goes"), Fixture.Sent.Num() == 3 &&
		Fixture.LastOperation() == AC_BOOK_OP_SET_PAGE_TEXT);
	TestTrue(TEXT("the window comes back to say so, with the draft"), Fixture.IsShown() &&
		Fixture.Footer() == TEXT("Your page couldn't be saved. Try again.") && EditorText(Fixture) == TEXT("Changed."));
	return true;
}

// On the last page of a book with room (or a book with none), Next reads Add page and turns past the last page; retail
// refuses after the player's own blank last page, so it is off there; a full book keeps its end.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBookAddPageTest,
	"Mattekar.UI.Book.AddPage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBookAddPageTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookWritingTests;
	FBookFixture Fixture;
	UAcUiButton* Next = Fixture.Window->GetNextButton();
	const auto Reads = [Next](const TCHAR* Label, bool bEnabled, const TCHAR* Tooltip)
	{
		return Next->GetLabel().ToString() == Label && Next->GetIsEnabled() == bEnabled &&
			Next->GetTooltipText().ToString() == Tooltip;
	};

	Fixture.Session.MaxPages = 10u;
	Fixture.OpenBook(TEXT("Blank Book"), {}, -1);
	TestTrue(TEXT("a blank book with room adds a page"), Reads(TEXT("Add page"), true, TEXT("Add a page to this book.")));
	Fixture.Click(TEXT("BookNext"));
	TestTrue(TEXT("its first"), Fixture.Sent.Num() == 1 && Fixture.Sent[0].Operation == AC_BOOK_OP_SHOW_PAGE &&
		Fixture.Sent[0].Page == 0);
	Fixture.Answer();

	OpenOwnBook(Fixture, {MakeOwnPage(TEXT("First.")), MakeOwnPage(TEXT("Second."))}, 0, 1u);
	TestTrue(TEXT("before the last page Next turns"), Reads(TEXT("Next"), true, TEXT("Turn to the next page.")));
	Fixture.Click(TEXT("BookNext"));
	Fixture.Answer();
	TestTrue(TEXT("on the last page of a book with room it adds one"),
		Reads(TEXT("Add page"), true, TEXT("Add a page to this book.")));
	Type(Fixture, TEXT("Second, and more."));
	Fixture.Click(TEXT("BookNext"));
	const uint32 Generation = Fixture.Session.BookGeneration;
	TestTrue(TEXT("the draft goes first"), Fixture.Sent.Num() == 3 &&
		IsSent(Fixture.Sent[2], AC_BOOK_OP_SET_PAGE_TEXT, 1, Generation));
	Fixture.Answer();
	TestTrue(TEXT("then the turn past the last page"), Fixture.Sent.Num() == 4 &&
		IsSent(Fixture.Sent[3], AC_BOOK_OP_SHOW_PAGE, 2, Generation));
	// Retail saved the page and asks the server for one; the server's answer appends the player's own empty page.
	Fixture.Session.Pages[1].Text = TEXT("Second, and more.");
	Fixture.Session.bRequestPending = true;
	Fixture.Answer();
	TestTrue(TEXT("waiting on the server, nothing to turn to"), Reads(TEXT("Next"), false, TEXT("This is the last page.")));
	Fixture.Session.bRequestPending = false;
	Fixture.Session.Pages.Add(MakeOwnPage(TEXT("")));
	Fixture.Session.SourcePageCount = 3u;
	Fixture.Publish();
	TestTrue(TEXT("the added page is the player's to write on"), Fixture.Window->IsEditorShown() &&
		EditorText(Fixture).IsEmpty() && Fixture.Footer() == TEXT("Page 3 of 3"));
	TestTrue(TEXT("a full book keeps its end"), Reads(TEXT("Next"), false, TEXT("This is the last page.")));

	OpenOwnBook(Fixture, {MakeOwnPage(TEXT("First.")), MakeOwnPage(TEXT(" \n "))}, 1, 3u);
	TestTrue(TEXT("retail adds no page after the player's own blank one"),
		Reads(TEXT("Add page"), false, TEXT("Write on this page first.")));
	const int32 Before = Fixture.Sent.Num();
	TestFalse(TEXT("nothing to ask"), Fixture.Domain->AddPage());
	Type(Fixture, TEXT("Words."));
	TestTrue(TEXT("words on it allow one"), Reads(TEXT("Add page"), true, TEXT("Add a page to this book.")));
	Type(Fixture, TEXT("  "));
	TestTrue(TEXT("and clearing it again does not"), Reads(TEXT("Add page"), false, TEXT("Write on this page first.")) &&
		Fixture.Sent.Num() == Before);

	Fixture.Session.MaxPages = 5u;
	Fixture.OpenBook(TEXT("A Letter"), {MakePage(TEXT("Well met.")), MakePage(TEXT(""))}, 1);
	TestTrue(TEXT("after a blank page that is not the player's, it adds one"),
		Reads(TEXT("Add page"), true, TEXT("Add a page to this book.")));
	return true;
}

// The page keeps what Windows-1252 can carry, one new line for CRLF, no control characters, and no more than its
// book's limit (1,000 when it gives none, never past the protocol's buffer, never less than the page holds).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBookEditorFiltersInputTest,
	"Mattekar.UI.Book.EditorFiltersInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBookEditorFiltersInputTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookWritingTests;
	FBookFixture Fixture;
	OpenOwnBook(Fixture, {MakeOwnPage(TEXT(""))}, 0, 0u);
	Type(Fixture, *(FString(TEXT("One\r\nTwo\rThree\tfour")) + TEXT("\x0001") + TEXT(" \x20AC") + TEXT("5 ") +
		TEXT("\x4E2D") + TEXT("\xD83D\xDE00") + TEXT("caf\x00E9")));
	const FString Kept = FString(TEXT("One\nTwo\nThreefour \x20AC")) + TEXT("5 caf\x00E9");
	TestEqual(TEXT("the draft keeps what a page can hold"), Fixture.Domain->GetDraft(), Kept);
	TestEqual(TEXT("and the area shows it"), EditorText(Fixture), Kept);

	Fixture.Session.MaxCharsPerPage = 10u;
	Fixture.Publish();
	TestEqual(TEXT("the book's limit"), Fixture.Domain->GetPageCharacterLimit(), 10);
	Type(Fixture, TEXT("abcdefghijklmno"));
	TestEqual(TEXT("typing stops at it"), EditorText(Fixture), FString(TEXT("abcdefghij")));
	Fixture.Session.MaxCharsPerPage = 0u;
	Fixture.Publish();
	TestEqual(TEXT("1,000 when the book gives none"), Fixture.Domain->GetPageCharacterLimit(), 1000);
	Fixture.Session.MaxCharsPerPage = 5000u;
	Fixture.Publish();
	TestEqual(TEXT("never past the protocol's buffer"), Fixture.Domain->GetPageCharacterLimit(),
		static_cast<int32>(AC_BOOK_PAGE_TEXT_MAX) - 1);

	OpenOwnBook(Fixture, {MakeOwnPage(TEXT("Twelve chars"))}, 0, 0u);
	Fixture.Session.MaxCharsPerPage = 10u;
	Fixture.Publish();
	TestEqual(TEXT("a page longer than its book's limit keeps its words"), Fixture.Domain->GetPageCharacterLimit(), 12);
	Type(Fixture, TEXT("Twelve chars!"));
	TestEqual(TEXT("but grows no longer"), EditorText(Fixture), FString(TEXT("Twelve chars")));
	return true;
}

// Another book or page starts from its own text; the player's draft survives a publish that leaves the page as it was
// (a save the client took changes nothing until retail saves on the turn), and a page whose text comes fills an
// untouched draft.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBookDraftResetsTest,
	"Mattekar.UI.Book.DraftResetsOnNewBook",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBookDraftResetsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcBookWritingTests;
	FBookFixture Fixture;
	OpenOwnBook(Fixture, {MakeOwnPage(TEXT("Mine.")), MakeOwnPage(TEXT("Also mine."))}, 0, 0u);
	Type(Fixture, TEXT("Mine, changed."));
	Fixture.Publish();
	TestEqual(TEXT("an unchanged publish keeps the draft"), EditorText(Fixture), FString(TEXT("Mine, changed.")));
	Fixture.Click(TEXT("BookNext"));
	Fixture.Answer();
	TestEqual(TEXT("so does the save's answer, the page still as it was"), Fixture.Domain->GetDraft(),
		FString(TEXT("Mine, changed.")));
	Fixture.Session.Pages[0].Text = TEXT("Mine, changed.");
	Fixture.Answer();
	TestEqual(TEXT("the turned-to page starts from its own text"), EditorText(Fixture), FString(TEXT("Also mine.")));

	Type(Fixture, TEXT("Never sent."));
	Fixture.OpenBook(TEXT("Book"), {MakeOwnPage(TEXT("Mine, changed.")), MakeOwnPage(TEXT("Also mine."))}, 1);
	TestEqual(TEXT("the book opened again starts from its own text"), EditorText(Fixture), FString(TEXT("Also mine.")));

	FAcBookPageState Coming = MakeOwnPage(TEXT(""));
	Coming.bTextIncluded = false;
	Fixture.OpenBook(TEXT("Book"), {Coming});
	Fixture.Session.Pages[0] = MakeOwnPage(TEXT("Arrived."));
	Fixture.Publish();
	TestEqual(TEXT("a page whose text came shows it"), EditorText(Fixture), FString(TEXT("Arrived.")));

	Fixture.Domain->OnBridgeLost();
	TestTrue(TEXT("the bridge going drops the draft"), Fixture.Domain->GetDraft().IsEmpty());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
