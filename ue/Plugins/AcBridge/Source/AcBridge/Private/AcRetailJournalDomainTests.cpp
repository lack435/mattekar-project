#include "AcRetailJournalDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcOriginalViewUiAppearance.h"
#include "AcRetailContracts.h"
#include "AcRetailJournal.h"
#include "AcRetailJournalLayout.h"
#include "AcRetailUiDomain.h"
#include "HAL/FileManager.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Styling/SlateBrush.h"

// #5403: retail's Quest Journal page on Original View's retail UI host (re/wire/ui-journal.md): the Journal tab's
// buttons and boxes, the Page List's sort, search, delete and open, and the file written as the Journal tab shows and
// hides, driven on a recording window with the file in a folder of the test's own; and the page as the player's DATs
// build it.

namespace AcRetailJournalDomainTests
{
	namespace Layout = AcRetailJournalLayout;
	using AcRetailJournal::FPage;

	/** The page as the domain sets it: each element's last text, visibility and state, and the Page List's rows. */
	class FPageWindow final : public IAcOriginalViewRetailWindow
	{
	public:
		void SetMeterValue(uint32 ElementId, float Value) override {}
		void SetText(uint32 ElementId, const FString& Text) override { Texts.Add(ElementId, Text); }
		void SetWrappedText(uint32 ElementId, const FString& Text) override { Texts.Add(ElementId, Text); }
		void SetState(uint32 ElementId, uint32 State) override { States.Add(ElementId, State); }
		void SetVisible(uint32 ElementId, bool bVisible) override { Visible.Add(ElementId, bVisible); }
		void SetLayoutList(uint32 ListElementId, uint32 EntryLayoutId, const TArray<FAcRetailListRow>& InRows,
			int32 Selected) override
		{
			if (ListElementId == Layout::PageList && EntryLayoutId == Layout::PageListLayoutId)
			{
				Rows = InRows;
			}
			else if (ListElementId == Layout::ContractList && EntryLayoutId == Layout::ContractsLayoutId)
			{
				ContractRows = InRows;
			}
		}
		const FSlateBrush& GetBrush() override { return Brush; }

		FString Text(uint32 ElementId) const { return Texts.FindRef(ElementId); }
		/** A row's field text, or empty. */
		FString RowText(int32 Row, uint32 FieldId) const
		{
			return ListText(Rows, Row, FieldId);
		}
		/** A Contracts row's field text, or empty. */
		FString ContractText(int32 Row, uint32 FieldId) const
		{
			return ListText(ContractRows, Row, FieldId);
		}
		static FString ListText(const TArray<FAcRetailListRow>& List, int32 Row, uint32 FieldId)
		{
			if (!List.IsValidIndex(Row))
			{
				return FString();
			}
			const FAcRetailListField* Field = List[Row].Fields.FindByPredicate(
				[FieldId](const FAcRetailListField& Candidate) { return Candidate.ElementId == FieldId; });
			return Field && Field->Text ? *Field->Text : FString();
		}
		/** The rows' page numbers, top to bottom, as one string ("3 1 2"). */
		FString RowNumbers() const
		{
			TArray<FString> Numbers;
			for (int32 Row = 0; Row < Rows.Num(); ++Row)
			{
				Numbers.Add(RowText(Row, Layout::RowNumber));
			}
			return FString::Join(Numbers, TEXT(" "));
		}

		TMap<uint32, FString> Texts;
		TMap<uint32, uint32> States;
		TMap<uint32, bool> Visible;
		TArray<FAcRetailListRow> Rows;
		TArray<FAcRetailListRow> ContractRows;

	private:
		FSlateBrush Brush;
	};

	inline FPage MakePage(const TCHAR* Label, const TCHAR* Title, const TCHAR* Notes = TEXT(""))
	{
		FPage Page;
		Page.Label = Label;
		Page.Title = Title;
		Page.Notes = Notes;
		return Page;
	}

	/** Banderling Haunt (1): progress "%d/20 Banderlings", timed, its start contact; Holtburg Redoubt (2): two contacts. */
	inline TSharedRef<const AcRetailContracts::FContractTable> MakeContractTable()
	{
		TSharedRef<AcRetailContracts::FContractTable> Table = MakeShared<AcRetailContracts::FContractTable>();
		AcCore::FContract& Banderlings = (*Table)[1u];
		Banderlings.ContractId = 1u;
		Banderlings.Name = "Banderling Haunt";
		Banderlings.Description = "Kill banderlings.";
		Banderlings.DescriptionProgress = "%d/20 Banderlings";
		Banderlings.bTimed = true;
		Banderlings.NpcStartName = "Broker";
		Banderlings.NpcStartCell = 0xA9B40019u;
		AcCore::FContract& Redoubt = (*Table)[2u];
		Redoubt.ContractId = 2u;
		Redoubt.Name = "Holtburg Redoubt";
		Redoubt.Description = "The description.";
		Redoubt.NpcStartName = "Worcer";
		Redoubt.NpcEndName = "Captain";
		return Table;
	}

	/** A tracker at Stage, received at the fixture's game time. */
	inline FAcJournalContractState MakeContractTracker(uint32 Id, uint32 Stage)
	{
		FAcJournalContractState Tracker;
		Tracker.ContractId = Id;
		Tracker.Stage = Stage;
		Tracker.TimeOfServerUpdate = 1000.0;
		return Tracker;
	}
}

/** Retail's journal page domain on a recording window, its file in a folder of the test's own, the Journal tab showing. */
struct FAcRetailJournalPageFixture
{
	UAcRetailJournalDomain* Domain = NewObject<UAcRetailJournalDomain>();
	TSharedRef<AcRetailJournalDomainTests::FPageWindow> Window = MakeShared<AcRetailJournalDomainTests::FPageWindow>();
	FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"), TEXT("RetailJournalPage"),
		FGuid::NewGuid().ToString());
	FString Path = FPaths::Combine(Directory, TEXT("Journal-World-+Tester.txt"));

	/**
	 * A login of the character +Tester on World whose file holds Pages (none: no file), the page open on its Journal tab
	 * (bJournalTab), else on the tab a login's first open shows.
	 */
	explicit FAcRetailJournalPageFixture(const TArray<AcRetailJournal::FPage>& Pages, const TCHAR* World = TEXT("World"),
		bool bJournalTab = true)
	{
		if (!Pages.IsEmpty())
		{
			AcRetailJournal::SaveFile(Path, Pages);
		}
		Domain->Window = Window;
		Domain->GameTime = 1000.0;
		Domain->LoadNamedPages(Directory, World, TEXT("+Tester"), 7u);
		Domain->SetOpen(true);
		if (bJournalTab)
		{
			Domain->Tab = UAcRetailJournalDomain::ETab::Journal;
		}
		Domain->AbandonSink = [this](uint32 ContractId)
		{
			Abandoned.Add(ContractId);
			return true;
		};
		Show();
	}

	void SetCaret(int32 Index) { Domain->Caret = Index; }
	int32 GetCaret() const { return Domain->Caret; }
	bool IsPageListTab() const { return Domain->Tab == UAcRetailJournalDomain::ETab::PageList; }
	bool IsContractsTab() const { return Domain->Tab == UAcRetailJournalDomain::ETab::Contracts; }

	/** The player's trackers arrive (a table or an update), Table naming them. */
	void SetContracts(const TSharedRef<const AcRetailContracts::FContractTable>& Table,
		TArray<FAcJournalContractState> Trackers)
	{
		Domain->Contracts->SetTable(Table);
		Domain->Contracts->SetTrackers(MoveTemp(Trackers), *Domain->GameTime);
		Show();
	}

	/** A press on a Contracts row, as the surface reports it. */
	void PressContract(int32 Row)
	{
		Domain->Contracts->Select(Row, *Domain->GameTime);
		Show();
	}

	/** The contract ids Abandon sent, in order. */
	TArray<uint32> Abandoned;

	~FAcRetailJournalPageFixture()
	{
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	}

	/** A frame with the page shown: retail's saves and rebuilds as its tabs show, then its drawing. */
	void Show()
	{
		Domain->ShowOpenTab();
		Domain->Refresh();
	}

	/** The page closes (its close button): it hides, saving. */
	void Close()
	{
		Click(AcRetailJournalLayout::CloseButton);
		Domain->HideTabs();
	}

	void Click(uint32 ElementId)
	{
		Domain->HandleButton(ElementId);
		if (Domain->IsOpen())
		{
			Show();
		}
	}

	/** The player types Text into the box ElementId (as a press there and the keys would). */
	void Type(uint32 ElementId, const FString& Text)
	{
		Domain->EditBox = ElementId;
		Domain->Caret = Domain->GetEditText().Len();
		for (const TCHAR Character : Text)
		{
			Domain->HandleCharacter(Character);
		}
		Domain->EndEdit();
		Show();
	}

	/** A key, then a character, in the box ElementId, where the caret is; FinishEdit ends the edit. */
	void Key(const FKey& Pressed, uint32 ElementId)
	{
		Domain->EditBox = ElementId;
		Domain->HandleEditKey(FKeyEvent(Pressed, FModifierKeysState(), 0, false, 0, 0));
	}
	void Character(TCHAR Typed) { Domain->HandleCharacter(Typed); }
	void FinishEdit()
	{
		Domain->EndEdit();
		Show();
	}

	void PressRow(int32 Row, double Now)
	{
		Domain->PressRow(Row, Now);
		Show();
	}

	/** Draws the page on Real, a window the player's DATs built, as the domain shows it once built. */
	void UseWindow(const TSharedRef<IAcOriginalViewRetailWindow>& Real)
	{
		Domain->Window = Real;
		Domain->ShowPage();
		Domain->Refresh();
	}

	FString Text(uint32 ElementId) const { return Window->Text(ElementId); }

	/** The pages on disk now. */
	TArray<AcRetailJournal::FPage> Saved() const
	{
		TArray<AcRetailJournal::FPage> Pages;
		AcRetailJournal::LoadFile(Path, Pages);
		return Pages;
	}

	const AcRetailJournal::FJournal& Journal() const { return *Domain->Journal; }
	void SetCoordinates(TOptional<FVector2D> Coordinates) { Domain->PlayerCoordinates = Coordinates; }
	void SetGameTime(double Now) { Domain->GameTime = Now; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailJournalNavigationTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Journal.Navigation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailJournalNavigationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcRetailJournalDomainTests;
	TestTrue(TEXT("The Journal window is retail's Quest Journal page on the host"),
		UAcRetailUiDomain::HostsPanel(TEXT("Journal")));

	// No file yet: one blank page, on the Journal tab, the Contracts tab closed.
	{
		FAcRetailJournalPageFixture Fixture({});
		TestEqual(TEXT("A new journal has one page"), Fixture.Journal().GetPages().Num(), 1);
		TestEqual(TEXT("~ 1 ~"), Fixture.Text(Layout::PageNumberLabel), FString(TEXT("~ 1 ~")));
		TestTrue(TEXT("The Journal tab is open, the others closed"),
			Fixture.Window->States.FindRef(Layout::JournalTab) == Layout::TabOpenState &&
			Fixture.Window->States.FindRef(Layout::PageListTab) == Layout::TabClosedState &&
			Fixture.Window->States.FindRef(Layout::ContractsTab) == Layout::TabClosedState);
		TestTrue(TEXT("Showing the Journal tab wrote the file"), Fixture.Saved().Num() == 1);
	}

	// A world or character name that cannot stand in the file's name: nothing is read or written that login.
	{
		FAcRetailJournalPageFixture Unsafe({}, TEXT(".."));
		TestEqual(TEXT("An unsafe name: one blank page"), Unsafe.Journal().GetPages().Num(), 1);
		Unsafe.Type(Layout::TitleBox, TEXT("kept nowhere"));
		Unsafe.Close();
		TestFalse(TEXT("and no file is written"), IFileManager::Get().DirectoryExists(*Unsafe.Directory));
	}

	FAcRetailJournalPageFixture Fixture({MakePage(TEXT("one"), TEXT("First")), MakePage(TEXT("two"), TEXT("Second")),
		MakePage(TEXT("three"), TEXT("Third"))});
	TestEqual(TEXT("Page 1 opens"), Fixture.Text(Layout::TitleBox), FString(TEXT("First")));

	// Typing keeps to the box's limit and stays in the box until a navigation saves it.
	Fixture.Type(Layout::LabelBox, TEXT(" and a label far too long"));
	TestEqual(TEXT("The label stops at 16 characters"), Fixture.Text(Layout::LabelBox), FString(TEXT("one and a label ")));
	TestTrue(TEXT("Typing alone saves nothing"), Fixture.Journal().GetPages()[0].Label.Equals(TEXT("one")));
	Fixture.Click(Layout::NextButton);
	TestEqual(TEXT("Next opens page 2"), Fixture.Text(Layout::PageNumberLabel), FString(TEXT("~ 2 ~")));
	TestEqual(TEXT("its title"), Fixture.Text(Layout::TitleBox), FString(TEXT("Second")));
	TestTrue(TEXT("having saved page 1 first"), Fixture.Journal().GetPages()[0].Label.Equals(TEXT("one and a label ")));
	Fixture.Click(Layout::LastButton);
	Fixture.Click(Layout::NextButton);
	TestEqual(TEXT("Next on the last page stays"), Fixture.Text(Layout::PageNumberLabel), FString(TEXT("~ 3 ~")));
	Fixture.Click(Layout::FirstButton);
	Fixture.Click(Layout::PreviousButton);
	TestEqual(TEXT("Previous on page 1 stays"), Fixture.Text(Layout::PageNumberLabel), FString(TEXT("~ 1 ~")));
	TestEqual(TEXT("with its saved label"), Fixture.Text(Layout::LabelBox), FString(TEXT("one and a label ")));

	// New saves the open page, then appends a blank page and opens it.
	Fixture.Type(Layout::TitleBox, TEXT("!"));
	Fixture.Click(Layout::NewButton);
	TestEqual(TEXT("New opens page 4"), Fixture.Text(Layout::PageNumberLabel), FString(TEXT("~ 4 ~")));
	TestTrue(TEXT("blank"), Fixture.Text(Layout::TitleBox).IsEmpty() && Fixture.Text(Layout::DaysBox) == TEXT("0"));
	TestTrue(TEXT("page 1 saved first"), Fixture.Journal().GetPages()[0].Title.Equals(TEXT("First!")));
	TestEqual(TEXT("Nothing reached the file yet"), Fixture.Saved().Num(), 3);

	// Notes: Enter is a new line there; Backspace takes the character before the caret.
	Fixture.Type(Layout::NotesBox, TEXT("line"));
	Fixture.Key(EKeys::Enter, Layout::NotesBox);
	Fixture.Character(TEXT('x'));
	Fixture.Key(EKeys::BackSpace, Layout::NotesBox);
	Fixture.Character(TEXT('2'));
	Fixture.FinishEdit();
	TestEqual(TEXT("Notes over two lines"), Fixture.Text(Layout::NotesBox), FString(TEXT("line\n2")));
	Fixture.Type(Layout::TitleBox, TEXT("a\nb"));
	TestEqual(TEXT("A single-line box takes no line break"), Fixture.Text(Layout::TitleBox), FString(TEXT("ab")));
	Fixture.Type(Layout::HoursBox, TEXT("x12"));
	TestEqual(TEXT("A timer box takes two digits"), Fixture.Text(Layout::HoursBox), FString(TEXT("01")));

	// Closing hides the page: the open page saved and the file written, notes and all.
	Fixture.Close();
	const TArray<FPage> Saved = Fixture.Saved();
	if (TestEqual(TEXT("Four pages on disk"), Saved.Num(), 4))
	{
		TestTrue(TEXT("the new page's notes"), Saved[3].Notes.Equals(TEXT("line\n2"), ESearchCase::CaseSensitive));
		TestEqual(TEXT("its hours box, 01, read as 1"), Saved[3].Hours, 1);
		TestTrue(TEXT("page 1's label"), Saved[0].Label.Equals(TEXT("one and a label ")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailJournalTimerLocationTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Journal.TimerAndLocation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailJournalTimerLocationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcRetailJournalDomainTests;

	// DeltaTimeToString and GetTimerText.
	TestEqual(TEXT("Seconds always"), AcRetailJournal::FormatDuration(59u), FString(TEXT("59s")));
	TestEqual(TEXT("Zero units left out"), AcRetailJournal::FormatDuration(86400u + 3 * 3600u + 5u), FString(TEXT("1d 3h 5s")));
	TestEqual(TEXT("Months of 30 days"), AcRetailJournal::FormatDuration(31u * 86400u + 60u), FString(TEXT("1mo 1d 1m 0s")));
	TestEqual(TEXT("Not running"), AcRetailJournal::FormatTimer(false, 5000.0, 1000.0), FString(TEXT("None")));
	TestEqual(TEXT("No end"), AcRetailJournal::FormatTimer(true, 0.0, 1000.0), FString(TEXT("None")));
	TestEqual(TEXT("Past the end"), AcRetailJournal::FormatTimer(true, 1000.5, 1000.0), FString(TEXT("Ready")));
	TestEqual(TEXT("Seconds left, truncated"), AcRetailJournal::FormatTimer(true, 1061.9, 1000.0), FString(TEXT("1m 1s")));
	TestEqual(TEXT("A box reads as wcstoul in base 0"), AcRetailJournal::ReadBoxNumber(TEXT("08")), 0);
	TestEqual(TEXT("and 99 as 99"), AcRetailJournal::ReadBoxNumber(TEXT("99")), 99);

	FAcRetailJournalPageFixture Fixture({MakePage(TEXT(""), TEXT("Timed"))});
	TestEqual(TEXT("A stopped timer says Start"), Fixture.Text(Layout::TimerButton), FString(TEXT("Start")));
	TestTrue(TEXT("its boxes show, the countdown hides"), Fixture.Window->Visible.FindRef(Layout::DaysBox) &&
		!Fixture.Window->Visible.FindRef(Layout::TimerText));
	Fixture.Type(Layout::HoursBox, TEXT("1"));
	Fixture.Type(Layout::MinutesBox, TEXT("5"));
	Fixture.Click(Layout::TimerButton);
	TestEqual(TEXT("Start: Reset"), Fixture.Text(Layout::TimerButton), FString(TEXT("Reset")));
	TestTrue(TEXT("the boxes hide, the countdown shows"), !Fixture.Window->Visible.FindRef(Layout::HoursBox) &&
		!Fixture.Window->Visible.FindRef(Layout::HoursLabel) && Fixture.Window->Visible.FindRef(Layout::TimerText));
	TestEqual(TEXT("1h 5m from now"), Fixture.Text(Layout::TimerText), FString(TEXT("1h 5m 0s")));
	Fixture.SetGameTime(1000.0 + 3900.0);
	Fixture.Show();
	TestEqual(TEXT("At the end: Ready"), Fixture.Text(Layout::TimerText), FString(TEXT("Ready")));
	Fixture.Click(Layout::TimerButton);
	TestEqual(TEXT("Reset: Start again"), Fixture.Text(Layout::TimerButton), FString(TEXT("Start")));
	TestEqual(TEXT("the duration's boxes as typed"), Fixture.Text(Layout::MinutesBox), FString(TEXT("05")));
	Fixture.Click(Layout::TimerButton);
	Fixture.Close();
	const TArray<FPage> Saved = Fixture.Saved();
	TestTrue(TEXT("The running timer is saved with its end on the game clock"), Saved.Num() == 1 &&
		Saved[0].bTimerRunning && Saved[0].TimerEnd == 4900.0 + 3600.0 + 300.0 && Saved[0].Hours == 1 &&
		Saved[0].Minutes == 5);

	// Record: the player's coordinates, north-south first; a failed query clears the location to None.
	FAcRetailJournalPageFixture Located({MakePage(TEXT(""), TEXT("Where"))});
	TestEqual(TEXT("No location yet"), Located.Text(Layout::LocationText), FString(TEXT("None")));
	Located.SetCoordinates(FVector2D(45.6, 12.3));
	Located.Click(Layout::RecordButton);
	TestEqual(TEXT("Record"), Located.Text(Layout::LocationText), FString(TEXT("12.3N, 45.6E")));
	Located.SetCoordinates(FVector2D(-33.6, 0.0));
	Located.Click(Layout::RecordButton);
	TestEqual(TEXT("West, and no letter for 0"), Located.Text(Layout::LocationText), FString(TEXT("0.0, 33.6W")));
	Located.SetCoordinates({});
	Located.Click(Layout::RecordButton);
	TestEqual(TEXT("A failed query: None"), Located.Text(Layout::LocationText), FString(TEXT("None")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailJournalPageListTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Journal.PageList",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailJournalPageListTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcRetailJournalDomainTests;
	TArray<FPage> Pages = {MakePage(TEXT("beta"), TEXT("Banana"), TEXT("yellow fruit")),
		MakePage(TEXT("Alpha"), TEXT("cherry")), MakePage(TEXT("gamma"), TEXT("apple"), TEXT("shiny RED"))};
	Pages[1].bTimerRunning = true;
	Pages[1].TimerEnd = 5000.0;
	Pages[2].bTimerRunning = true;
	Pages[2].TimerEnd = 2000.0;
	FAcRetailJournalPageFixture Fixture(Pages);

	// The Page List tab shows: the Journal tab hides (and saves), the rows rebuild in number order.
	Fixture.Type(Layout::TitleBox, TEXT("!"));
	Fixture.Click(Layout::PageListTab);
	TestTrue(TEXT("The Page List tab is open"), Fixture.Window->States.FindRef(Layout::PageListTab) == Layout::TabOpenState &&
		Fixture.Window->Visible.FindRef(Layout::PageListPage) && !Fixture.Window->Visible.FindRef(Layout::JournalPage));
	TestTrue(TEXT("The Journal tab saved as it hid"), Fixture.Saved()[0].Title.Equals(TEXT("Banana!")));
	TestEqual(TEXT("Rows by number"), Fixture.Window->RowNumbers(), FString(TEXT("1 2 3")));
	TestEqual(TEXT("A row's title"), Fixture.Window->RowText(0, Layout::RowTitle), FString(TEXT("Banana!")));
	TestEqual(TEXT("A row's timer"), Fixture.Window->RowText(2, Layout::RowTimer), FString(TEXT("16m 40s")));
	TestEqual(TEXT("A stopped one"), Fixture.Window->RowText(0, Layout::RowTimer), FString(TEXT("None")));

	// Sorting: case-insensitive title and label; timer running first by end, then stopped by number; again reverses.
	Fixture.Click(Layout::TitleSortButton);
	TestEqual(TEXT("By title"), Fixture.Window->RowNumbers(), FString(TEXT("3 1 2")));
	Fixture.Click(Layout::TitleSortButton);
	TestEqual(TEXT("Again: reversed"), Fixture.Window->RowNumbers(), FString(TEXT("2 1 3")));
	Fixture.Click(Layout::LabelSortButton);
	TestEqual(TEXT("By label, ascending again"), Fixture.Window->RowNumbers(), FString(TEXT("2 1 3")));
	Fixture.Click(Layout::TimerSortButton);
	TestEqual(TEXT("By timer"), Fixture.Window->RowNumbers(), FString(TEXT("3 2 1")));
	Fixture.Click(Layout::NumberSortButton);
	TestEqual(TEXT("By number"), Fixture.Window->RowNumbers(), FString(TEXT("1 2 3")));

	// Search filters on the button, not the typing: label, title or notes, any case, untrimmed.
	Fixture.Type(Layout::SearchBox, TEXT("red"));
	TestEqual(TEXT("Typing alone does not filter"), Fixture.Window->RowNumbers(), FString(TEXT("1 2 3")));
	Fixture.Click(Layout::SearchButton);
	TestEqual(TEXT("Search finds the notes' RED"), Fixture.Window->RowNumbers(), FString(TEXT("3")));
	Fixture.Type(Layout::SearchBox, TEXT(" "));
	Fixture.Click(Layout::SearchButton);
	TestEqual(TEXT("Untrimmed: \"red \" finds nothing"), Fixture.Window->RowNumbers(), FString());
	Fixture.Click(Layout::ResetButton);
	TestTrue(TEXT("Reset clears the box and lists every page"),
		Fixture.Text(Layout::SearchBox).IsEmpty() && Fixture.Window->RowNumbers() == TEXT("1 2 3"));

	// A press selects (state 6); a second press within a second opens the page on the Journal tab.
	Fixture.PressRow(1, 10.0);
	TestTrue(TEXT("The row is selected"), Fixture.Window->Rows.IsValidIndex(1) &&
		Fixture.Window->Rows[1].State.Get(0u) == Layout::RowSelectedState);
	Fixture.PressRow(1, 11.5);
	TestTrue(TEXT("A second press after more than a second does not open it"),
		Fixture.Window->States.FindRef(Layout::PageListTab) == Layout::TabOpenState);
	Fixture.PressRow(1, 12.0);
	TestTrue(TEXT("Within a second it opens on the Journal tab"),
		Fixture.Window->States.FindRef(Layout::JournalTab) == Layout::TabOpenState);
	TestEqual(TEXT("on that page"), Fixture.Text(Layout::PageNumberLabel), FString(TEXT("~ 2 ~")));

	// Delete: the selected row's page goes at once; the rest renumber; the Journal goes to page 1.
	Fixture.Click(Layout::PageListTab);
	Fixture.Click(Layout::DeleteButton);
	TestEqual(TEXT("No selection, no delete"), Fixture.Journal().GetPages().Num(), 3);
	Fixture.PressRow(1, 20.0);
	Fixture.Click(Layout::DeleteButton);
	TestEqual(TEXT("Deleted"), Fixture.Journal().GetPages().Num(), 2);
	TestEqual(TEXT("Renumbered"), Fixture.Window->RowNumbers(), FString(TEXT("1 2")));
	TestEqual(TEXT("Page 3 is page 2 now"), Fixture.Window->RowText(1, Layout::RowTitle), FString(TEXT("apple")));
	TestEqual(TEXT("The file waits for the Journal tab"), Fixture.Saved().Num(), 3);
	Fixture.PressRow(0, 30.0);
	Fixture.Click(Layout::DeleteButton);
	Fixture.PressRow(0, 40.0);
	Fixture.Click(Layout::DeleteButton);
	TestEqual(TEXT("The only page is blanked, not removed"), Fixture.Journal().GetPages().Num(), 1);
	TestTrue(TEXT("blank"), Fixture.Window->RowText(0, Layout::RowTitle).IsEmpty() &&
		Fixture.Window->RowText(0, Layout::RowNumber) == TEXT("1"));
	Fixture.Click(Layout::JournalTab);
	TestEqual(TEXT("Showing the Journal tab writes it"), Fixture.Saved().Num(), 1);

	// The Journal window's tabs asked for (0 Contracts, 1 Journal, 2 Page List).
	Fixture.Domain->OpenTab(2);
	Fixture.Show();
	TestTrue(TEXT("Tab 2 opens the Page List"), Fixture.IsPageListTab() &&
		Fixture.Window->States.FindRef(Layout::PageListTab) == Layout::TabOpenState);
	Fixture.Domain->OpenTab(INDEX_NONE);
	Fixture.Show();
	TestTrue(TEXT("No tab asked keeps it"), Fixture.IsPageListTab());
	Fixture.Domain->OpenTab(0);
	Fixture.Show();
	TestTrue(TEXT("Tab 0 opens Contracts"), Fixture.IsContractsTab() &&
		Fixture.Window->States.FindRef(Layout::ContractsTab) == Layout::TabOpenState &&
		Fixture.Window->States.FindRef(Layout::JournalTab) == Layout::TabClosedState &&
		Fixture.Window->Visible.FindRef(Layout::ContractsPage));
	Fixture.Domain->OpenTab(2);
	Fixture.Domain->OpenTab(1);
	Fixture.Show();
	TestTrue(TEXT("Tab 1 is the Journal tab"), !Fixture.IsPageListTab() && !Fixture.IsContractsTab());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailJournalLayoutTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Journal.QuestPage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailJournalLayoutTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcRetailJournalDomainTests;
	const TSharedRef<const IAcOriginalViewUiAppearance> Appearance = IAcOriginalViewUiAppearance::GetRetail();
	if (&Appearance.Get() == &IAcOriginalViewUiAppearance::GetDefault().Get())
	{
		AddWarning(TEXT("No player DATs: the Quest Journal page is not checked"));
		return true;
	}
	const TSharedPtr<IAcOriginalViewRetailWindow> Window =
		Appearance->CreateRetailWindowTab(Layout::LayoutId, Layout::RootKey, {});
	if (!TestTrue(TEXT("The installed Quest Journal page builds"), Window.IsValid()))
	{
		return false;
	}
	// The panels window's page container, the page drawn by the domain over two pages on its Journal tab.
	Window->ResizeRoot(FIntPoint(300, 362));
	const FString Paragraph = TEXT("A note that runs on well past the width of its box, so that one paragraph wraps over "
		"several drawn lines with no line break in it at all.");
	FAcRetailJournalPageFixture Fixture({MakePage(TEXT("one"), TEXT("First"), *Paragraph), MakePage(TEXT("two"), TEXT("Second"))});
	Fixture.UseWindow(Window.ToSharedRef());
	Window->GetBrush();
	TestEqual(TEXT("The page fills the panels window's container"), FVector2D(Window->GetBrush().ImageSize),
		FVector2D(300.0, 362.0));
	FIntRect Rect;
	TestTrue(TEXT("The Contracts tab at the left"), Window->FindElementRect(Layout::ContractsTab, Rect) &&
		Rect == FIntRect(0, 0, 92, 25));
	TestTrue(TEXT("the Journal tab"), Window->FindElementRect(Layout::JournalTab, Rect) && Rect == FIntRect(92, 0, 184, 25));
	TestTrue(TEXT("the Page List tab"), Window->FindElementRect(Layout::PageListTab, Rect) &&
		Rect == FIntRect(184, 0, 276, 25));
	TestTrue(TEXT("and the close button"), Window->FindElementRect(Layout::CloseButton, Rect) &&
		Rect == FIntRect(276, 0, 300, 25));

	// The Journal tab's elements under the tabs, inside the window.
	const FIntRect Page(0, 0, 300, 362);
	const auto Inside = [&Window, &Page, this](uint32 ElementId, const TCHAR* Name)
	{
		FIntRect Box;
		const bool bFound = Window->FindElementRect(ElementId, Box);
		AddInfo(FString::Printf(TEXT("%s: %s"), Name, bFound ? *Box.ToString() : TEXT("not shown")));
		return bFound && Box.Min.X >= Page.Min.X && Box.Min.Y >= 25 && Box.Max.X <= Page.Max.X && Box.Max.Y <= Page.Max.Y;
	};
	TestTrue(TEXT("The label box"), Inside(Layout::LabelBox, TEXT("Label")) &&
		Window->FindElementRect(Layout::LabelBox, Rect) && Rect.Size() == FIntPoint(120, 18));
	TestTrue(TEXT("the title box"), Inside(Layout::TitleBox, TEXT("Title")));
	TestTrue(TEXT("the notes"), Inside(Layout::NotesBox, TEXT("Notes")));
	TestTrue(TEXT("the New button"), Inside(Layout::NewButton, TEXT("New")));
	TestTrue(TEXT("Record"), Inside(Layout::RecordButton, TEXT("Record")));
	TestTrue(TEXT("Start"), Inside(Layout::TimerButton, TEXT("Start")));
	TestTrue(TEXT("First"), Inside(Layout::FirstButton, TEXT("First")));
	TestTrue(TEXT("the page number"), Inside(Layout::PageNumberLabel, TEXT("Page number")));
	TestTrue(TEXT("Last"), Inside(Layout::LastButton, TEXT("Last")));
	TestTrue(TEXT("Next"), Inside(Layout::NextButton, TEXT("Next")));
	TestFalse(TEXT("The Page List's elements are hidden"), Window->FindElementRect(Layout::SearchBox, Rect));
	TestTrue(TEXT("A press in the notes finds a caret"), Window->FindElementRect(Layout::NotesBox, Rect) &&
		Window->FindWrappedTextCaretAt(Layout::NotesBox, Rect.Min + FIntPoint(4, 4)).IsSet());

	// Up and Down in the notes move over the drawn, wrapped lines of the one paragraph.
	Fixture.SetCaret(3);
	Fixture.Key(EKeys::Up, Layout::NotesBox);
	TestEqual(TEXT("Up on the first drawn line stays"), Fixture.GetCaret(), 3);
	Fixture.Key(EKeys::Down, Layout::NotesBox);
	const int32 Below = Fixture.GetCaret();
	AddInfo(FString::Printf(TEXT("Down from 3: %d"), Below));
	TestTrue(TEXT("Down goes to the next drawn line"), Below > 10 && Below < Paragraph.Len());
	Fixture.Key(EKeys::Down, Layout::NotesBox);
	TestTrue(TEXT("and the next"), Fixture.GetCaret() > Below);
	Fixture.Key(EKeys::Up, Layout::NotesBox);
	Fixture.Key(EKeys::Up, Layout::NotesBox);
	TestTrue(TEXT("Up twice comes back near where it started"), FMath::Abs(Fixture.GetCaret() - 3) <= 1);
	Fixture.FinishEdit();

	// Every button takes the pointer's click at its centre as the surface sends it (a press, then the release over it),
	// and the click reaches the domain (the surface's OnButtonClicked).
	const auto ClickCentre = [&Window, &Fixture, this](uint32 ElementId, const TCHAR* Name)
	{
		FIntRect Box;
		if (!Window->FindElementRect(ElementId, Box))
		{
			AddError(FString::Printf(TEXT("%s is not shown"), Name));
			return;
		}
		Window->MovePointer(Box.Min + Box.Size() / 2);
		const uint32 Pressed = Window->PressPointer(1.0);
		const uint32 Clicked = Window->ReleasePointer();
		Window->LeavePointer();
		TestEqual(FString::Printf(TEXT("%s takes the press"), Name), Pressed, ElementId);
		TestEqual(FString::Printf(TEXT("%s clicks"), Name), Clicked, ElementId);
		if (Clicked != 0u)
		{
			Fixture.Click(Clicked);
		}
		Window->GetBrush();
	};
	ClickCentre(Layout::NextButton, TEXT("Next"));
	TestEqual(TEXT("Next went to page 2"), Fixture.Journal().GetCurrentPage(), 2);
	ClickCentre(Layout::PreviousButton, TEXT("Previous"));
	ClickCentre(Layout::LastButton, TEXT("Last"));
	ClickCentre(Layout::FirstButton, TEXT("First"));
	TestEqual(TEXT("Previous, Last and First: page 1"), Fixture.Journal().GetCurrentPage(), 1);
	ClickCentre(Layout::NewButton, TEXT("New"));
	TestEqual(TEXT("New made page 3"), Fixture.Journal().GetCurrentPage(), 3);
	Fixture.SetCoordinates(FVector2D(45.6, 12.3));
	ClickCentre(Layout::RecordButton, TEXT("Record"));
	TestTrue(TEXT("Record set the location"), Fixture.Journal().GetInfo().bLocationSet);
	ClickCentre(Layout::TimerButton, TEXT("Start"));
	TestTrue(TEXT("Start ran the timer"), Fixture.Journal().GetInfo().bTimerRunning);
	ClickCentre(Layout::TimerButton, TEXT("Reset"));
	TestFalse(TEXT("Reset stopped it"), Fixture.Journal().GetInfo().bTimerRunning);

	// The Page List tab: its rows from the row template, and its buttons.
	Fixture.Click(Layout::PageListTab);
	Window->GetBrush();
	TestTrue(TEXT("The search box"), Inside(Layout::SearchBox, TEXT("Search")));
	TestTrue(TEXT("Delete"), Inside(Layout::DeleteButton, TEXT("Delete")));
	TestTrue(TEXT("The title sort button"), Inside(Layout::TitleSortButton, TEXT("Title sort")));
	ClickCentre(Layout::TitleSortButton, TEXT("Title sort"));
	ClickCentre(Layout::TimerSortButton, TEXT("Timer sort"));
	ClickCentre(Layout::LabelSortButton, TEXT("Label sort"));
	ClickCentre(Layout::NumberSortButton, TEXT("# sort"));
	ClickCentre(Layout::SearchButton, TEXT("Search"));
	ClickCentre(Layout::ResetButton, TEXT("Reset"));
	Fixture.PressRow(0, 1.0);
	ClickCentre(Layout::DeleteButton, TEXT("Delete"));
	TestEqual(TEXT("Delete removed a page"), Fixture.Journal().GetPages().Num(), 2);
	FIntRect List;
	if (TestTrue(TEXT("The list"), Window->FindElementRect(Layout::PageList, List)))
	{
		uint32 ListId = 0;
		int32 Index = INDEX_NONE;
		TestTrue(TEXT("The second row under the pointer"),
			Window->FindItemSlotAt(List.Min + FIntPoint(30, 30), ListId, Index) && ListId == Layout::PageList && Index == 1);
	}
	TestFalse(TEXT("The Journal tab's elements are hidden"), Window->FindElementRect(Layout::LabelBox, Rect));

	// The Contracts tab: its rows from the row template, its detail, and its buttons.
	Fixture.SetContracts(MakeContractTable(), {MakeContractTracker(2, 2), MakeContractTracker(1, 11)});
	Fixture.Click(Layout::ContractsTab);
	Window->GetBrush();
	TestTrue(TEXT("The Contracts tab opens"), Fixture.IsContractsTab());
	TestFalse(TEXT("The Page List's elements are hidden"), Window->FindElementRect(Layout::SearchBox, Rect));
	TestTrue(TEXT("The name sort button"), Inside(Layout::ContractNameSortButton, TEXT("Contract sort")) &&
		Window->FindElementRect(Layout::ContractNameSortButton, Rect) && Rect.Size() == FIntPoint(80, 18));
	TestTrue(TEXT("the status sort button"), Inside(Layout::ContractStatusSortButton, TEXT("Status sort")));
	TestTrue(TEXT("the status text"), Inside(Layout::ContractStatusText, TEXT("Status")));
	TestTrue(TEXT("the contact"), Inside(Layout::ContractContactText, TEXT("Contact")));
	TestTrue(TEXT("the contact's location"), Inside(Layout::ContractContactLocationText, TEXT("Contact Location")));
	TestTrue(TEXT("the quest location"), Inside(Layout::ContractQuestLocationText, TEXT("Quest Location")));
	TestTrue(TEXT("the notes"), Inside(Layout::ContractNotes, TEXT("Notes")));
	TestTrue(TEXT("Timed"), Inside(Layout::ContractTimedText, TEXT("Timed")));
	TestTrue(TEXT("Abandon"), Inside(Layout::ContractAbandonButton, TEXT("Abandon")));
	FIntRect ContractList;
	if (TestTrue(TEXT("The contract list"), Window->FindElementRect(Layout::ContractList, ContractList)))
	{
		AddInfo(FString::Printf(TEXT("Contract list: %s"), *ContractList.ToString()));
		uint32 ListId = 0;
		int32 Index = INDEX_NONE;
		TestTrue(TEXT("The second contract under the pointer"), Window->FindItemSlotAt(ContractList.Min +
			FIntPoint(30, 30), ListId, Index) && ListId == Layout::ContractList && Index == 1);
		TestFalse(TEXT("No third row"), Window->FindItemSlotAt(ContractList.Min + FIntPoint(30, 50), ListId, Index) &&
			ListId == Layout::ContractList);
	}
	ClickCentre(Layout::ContractStatusSortButton, TEXT("Status sort"));
	Fixture.PressContract(1);
	ClickCentre(Layout::ContractNameSortButton, TEXT("Contract sort"));
	ClickCentre(Layout::ContractAbandonButton, TEXT("Abandon"));
	TestEqual(TEXT("Abandon sent one request at its click"), Fixture.Abandoned.Num(), 1);
	TestFalse(TEXT("The Journal tab's elements are hidden"), Window->FindElementRect(Layout::LabelBox, Rect));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailJournalContractsTabTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Journal.ContractsTab",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailJournalContractsTabTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcRetailJournalDomainTests;

	// A login's first open lands on Contracts, the layout's initial tab.
	FAcRetailJournalPageFixture Fixture({}, TEXT("World"), false);
	TestTrue(TEXT("The first open shows Contracts"), Fixture.IsContractsTab() &&
		Fixture.Window->States.FindRef(Layout::ContractsTab) == Layout::TabOpenState &&
		Fixture.Window->States.FindRef(Layout::JournalTab) == Layout::TabClosedState &&
		Fixture.Window->Visible.FindRef(Layout::ContractsPage) && !Fixture.Window->Visible.FindRef(Layout::JournalPage));
	TestTrue(TEXT("with no rows"), Fixture.Window->ContractRows.IsEmpty());

	// The rows: name, then status, sorted by name; an id the table lacks shows a placeholder, its status blank.
	Fixture.SetContracts(MakeContractTable(), {MakeContractTracker(2, 2), MakeContractTracker(1, 11),
		MakeContractTracker(77, 1)});
	TestEqual(TEXT("Three rows"), Fixture.Window->ContractRows.Num(), 3);
	TestEqual(TEXT("First by name"), Fixture.Window->ContractText(0, Layout::ContractRowName),
		FString(TEXT("Banderling Haunt")));
	TestEqual(TEXT("its progress"), Fixture.Window->ContractText(0, Layout::ContractRowStatus),
		FString(TEXT("7/20 Banderlings")));
	TestEqual(TEXT("The unknown id"), Fixture.Window->ContractText(1, Layout::ContractRowName),
		FString(TEXT("Contract #77")));
	TestEqual(TEXT("with no status"), Fixture.Window->ContractText(1, Layout::ContractRowStatus), FString());
	TestEqual(TEXT("Then the Redoubt, in progress"), Fixture.Window->ContractText(2, Layout::ContractRowStatus),
		FString(TEXT("In Progress")));
	TestTrue(TEXT("Nothing selected"), !Fixture.Window->ContractRows[2].State.IsSet());

	// A press selects (state 6) and fills the detail.
	Fixture.PressContract(2);
	TestEqual(TEXT("The row is selected"), Fixture.Window->ContractRows[2].State.Get(0u), Layout::RowSelectedState);
	TestEqual(TEXT("Its status"), Fixture.Text(Layout::ContractStatusText), FString(TEXT("In Progress")));
	TestEqual(TEXT("Stage 2: the end contact"), Fixture.Text(Layout::ContractContactText), FString(TEXT("Captain")));
	TestEqual(TEXT("Not timed"), Fixture.Text(Layout::ContractTimedText), FString(TEXT("None")));
	TestEqual(TEXT("The notes"), Fixture.Text(Layout::ContractNotes), FString(TEXT("The description.")));

	// The status header sorts by status; again reverses it; the selection stays at its position.
	Fixture.Click(Layout::ContractStatusSortButton);
	TestEqual(TEXT("By status: the blank status first"), Fixture.Window->ContractText(0, Layout::ContractRowName),
		FString(TEXT("Contract #77")));
	Fixture.Click(Layout::ContractStatusSortButton);
	TestEqual(TEXT("Again: reversed"), Fixture.Window->ContractText(0, Layout::ContractRowName),
		FString(TEXT("Holtburg Redoubt")));
	TestEqual(TEXT("The third row stays selected"), Fixture.Window->ContractRows[2].State.Get(0u),
		Layout::RowSelectedState);
	TestEqual(TEXT("whose unknown contract leaves the old detail"), Fixture.Text(Layout::ContractContactText),
		FString(TEXT("Captain")));

	// Abandon: the selected contract's request goes at its first click, with no question.
	Fixture.PressContract(0);
	Fixture.Click(Layout::ContractAbandonButton);
	TestTrue(TEXT("Abandon sent once, at once"), Fixture.Abandoned.Num() == 1 && Fixture.Abandoned[0] == 2u);
	TestEqual(TEXT("The row stays until the server removes it"), Fixture.Window->ContractRows.Num(), 3);
	// The server's delete: the row goes, and the first position now holds another contract, which it selects.
	Fixture.SetContracts(MakeContractTable(), {MakeContractTracker(1, 11), MakeContractTracker(77, 1)});
	TestEqual(TEXT("The row is gone"), Fixture.Window->ContractRows.Num(), 2);
	TestEqual(TEXT("The first row is selected still"), Fixture.Window->ContractRows[0].State.Get(0u),
		Layout::RowSelectedState);
	TestEqual(TEXT("with the contract there now"), Fixture.Text(Layout::ContractContactText), FString(TEXT("Broker")));
	// Every row gone: nothing is selected, and the detail keeps its text.
	Fixture.SetContracts(MakeContractTable(), {});
	TestEqual(TEXT("The old detail stays"), Fixture.Text(Layout::ContractContactText), FString(TEXT("Broker")));
	Fixture.Click(Layout::ContractAbandonButton);
	TestEqual(TEXT("No selection: no Abandon"), Fixture.Abandoned.Num(), 1);

	// The tabs: a click switches; a later open keeps the last tab; an asked tab still routes.
	Fixture.Click(Layout::JournalTab);
	TestTrue(TEXT("The Journal tab"), !Fixture.IsContractsTab() &&
		Fixture.Window->States.FindRef(Layout::ContractsTab) == Layout::TabClosedState);
	Fixture.Close();
	Fixture.Domain->OpenTab(INDEX_NONE);
	Fixture.Show();
	TestTrue(TEXT("A later open keeps the Journal tab"), !Fixture.IsContractsTab() && !Fixture.IsPageListTab());
	Fixture.Domain->OpenTab(0);
	Fixture.Show();
	TestTrue(TEXT("Tab 0 routes to Contracts"), Fixture.IsContractsTab());
	Fixture.Click(Layout::PageListTab);
	Fixture.Click(Layout::ContractsTab);
	TestTrue(TEXT("The Contracts tab's own button"), Fixture.IsContractsTab() &&
		Fixture.Window->Visible.FindRef(Layout::ContractsPage));
	return true;
}

#endif
