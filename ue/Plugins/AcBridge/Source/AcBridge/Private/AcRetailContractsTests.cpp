#include "AcRetailContracts.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcRetailJournalLayout.h"
#include "Misc/AutomationTest.h"

// #5403: retail's Contracts tab rules (re/wire/ui-journal.md, "The Contracts tab") on a contract table of the test's own:
// each stage's status against the game clock, the repeat timer running and run out with and without the repeat flag,
// the progress formats, the detail and its stale text, the two sorts with their ties, and the selection by position.

namespace AcRetailContractsTests
{
	namespace Layout = AcRetailJournalLayout;
	using AcRetailContracts::FRow;

	inline AcCore::FContract MakeContract(uint32 Id, const char* Name)
	{
		AcCore::FContract Contract;
		Contract.ContractId = Id;
		Contract.Name = Name;
		Contract.Description = "The description.";
		return Contract;
	}

	/** Banderlings (1): a progress format, timed, start contact only; Redoubt (2): two contacts; Fury (3): repeats. */
	inline TSharedRef<AcRetailContracts::FContractTable> MakeTable()
	{
		TSharedRef<AcRetailContracts::FContractTable> Table = MakeShared<AcRetailContracts::FContractTable>();
		AcCore::FContract Banderlings = MakeContract(1, "Banderling Haunt");
		Banderlings.DescriptionProgress = "%d/20 Banderlings";
		Banderlings.bTimed = true;
		Banderlings.NpcStartName = "Broker";
		Banderlings.NpcStartCell = 0xA9B40019u;
		Banderlings.QuestAreaCell = 0x01250109u;
		AcCore::FContract Redoubt = MakeContract(2, "Holtburg Redoubt");
		Redoubt.NpcStartName = "Worcer";
		Redoubt.NpcEndName = "Captain";
		Redoubt.NpcStartCell = 0xA9B40019u;
		AcCore::FContract Fury = MakeContract(3, "Frozen Fury");
		Fury.bRepeatable = true;
		Table->emplace(1u, MoveTemp(Banderlings));
		Table->emplace(2u, MoveTemp(Redoubt));
		Table->emplace(3u, MoveTemp(Fury));
		return Table;
	}

	inline FRow MakeRow(const AcRetailContracts::FContractTable& Table, uint32 Id, uint32 Stage, double Done = 0.0,
		double Repeat = 0.0, double Receipt = 900.0)
	{
		FRow Row;
		Row.ContractId = Id;
		Row.Stage = Stage;
		Row.TimeWhenDone = Done;
		Row.TimeWhenRepeats = Repeat;
		Row.TimeOfServerUpdate = Receipt;
		const AcRetailContracts::FContractTable::const_iterator Found = Table.find(Id);
		Row.Contract = Found != Table.end() ? &Found->second : nullptr;
		return Row;
	}

	inline FAcJournalContractState MakeTracker(uint32 Id, uint32 Stage, double Repeat = 0.0)
	{
		FAcJournalContractState Tracker;
		Tracker.ContractId = Id;
		Tracker.Stage = Stage;
		Tracker.TimeWhenRepeats = Repeat;
		Tracker.TimeOfServerUpdate = 900.0;
		return Tracker;
	}

	/** The rows' names, top to bottom, as one string. */
	inline FString Names(const TArray<FRow>& Rows)
	{
		TArray<FString> Out;
		for (const FRow& Row : Rows)
		{
			Out.Add(Row.Name);
		}
		return FString::Join(Out, TEXT(", "));
	}

	/** A row named Name at Stage, its time left to repeat Left at 1000, with its status at 1000 (for the sorts). */
	inline FRow SortRow(const TCHAR* Name, uint32 Stage, double Left = 0.0)
	{
		FRow Row;
		Row.Name = Name;
		Row.Stage = Stage;
		Row.TimeWhenRepeats = Left;
		Row.TimeOfServerUpdate = 1000.0;
		Row.Status = Stage == 1u ? TEXT("Available") : Stage == 2u ? TEXT("In Progress")
			: FString::Printf(TEXT("Done (%ds to Repeat)"), static_cast<int32>(Left));
		return Row;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailContractRulesTest,
	"Mattekar.UI.OriginalView.RetailUiHost.Journal.ContractRules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailContractRulesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcRetailContractsTests;
	using AcRetailContracts::FormatStatus;
	const TSharedRef<AcRetailContracts::FContractTable> Table = MakeTable();
	constexpr double Now = 1000.0;

	// GetStatusText, stage by stage.
	TestEqual(TEXT("Stage 0: nothing"), FormatStatus(MakeRow(*Table, 2, 0), Now), FString());
	TestEqual(TEXT("Stage 1"), FormatStatus(MakeRow(*Table, 2, 1), Now), FString(TEXT("Available")));
	TestEqual(TEXT("Stage 2"), FormatStatus(MakeRow(*Table, 2, 2), Now), FString(TEXT("In Progress")));
	TestEqual(TEXT("Stage 3, the repeat timer running (100 s since it arrived)"),
		FormatStatus(MakeRow(*Table, 2, 3, 0.0, 72000.0), Now), FString(TEXT("Done (19h 58m 20s to Repeat)")));
	TestEqual(TEXT("its seconds truncated"), FormatStatus(MakeRow(*Table, 2, 3, 0.0, 100.9), Now),
		FString(TEXT("Done (0s to Repeat)")));
	TestEqual(TEXT("Stage 3, the repeat timer run out"), FormatStatus(MakeRow(*Table, 2, 3, 0.0, 50.0), Now),
		FString(TEXT("Available")));
	TestEqual(TEXT("Stage 3, no repeat time, no repeat flag"), FormatStatus(MakeRow(*Table, 2, 3), Now),
		FString(TEXT("Done")));
	TestEqual(TEXT("Stage 3, no repeat time, the repeat flag"), FormatStatus(MakeRow(*Table, 3, 3), Now),
		FString(TEXT("Available")));
	TestEqual(TEXT("Stage 11: the progress format with 7"), FormatStatus(MakeRow(*Table, 1, 11), Now),
		FString(TEXT("7/20 Banderlings")));
	TestEqual(TEXT("Stage 4: with 0"), FormatStatus(MakeRow(*Table, 1, 4), Now), FString(TEXT("0/20 Banderlings")));
	TestEqual(TEXT("Stage 5, no format"), FormatStatus(MakeRow(*Table, 2, 5), Now), FString(TEXT("In Progress")));
	TestEqual(TEXT("A contract not in the table: no status"), FormatStatus(MakeRow(*Table, 77, 1), Now), FString());
	TestEqual(TEXT("and a placeholder name"), AcRetailContracts::FormatName(MakeRow(*Table, 77, 1)),
		FString(TEXT("Contract #77")));

	// UpdateButtons' detail.
	AcRetailContracts::FDetail Detail;
	if (TestTrue(TEXT("A timed contract's detail"), AcRetailContracts::BuildDetail(MakeRow(*Table, 1, 11, 3600.0), Now,
		Detail)))
	{
		TestEqual(TEXT("Timed: the time left"), Detail.Timed, FString(TEXT("58m 20s")));
		TestEqual(TEXT("Notes: the description, not the progress"), Detail.Notes, FString(TEXT("The description.")));
		TestEqual(TEXT("Status"), Detail.Status, FString(TEXT("7/20 Banderlings")));
		TestEqual(TEXT("No end contact: the start's"), Detail.Contact, FString(TEXT("Broker")));
		TestEqual(TEXT("its location, north-south first"), Detail.ContactLocation.Get(FString()),
			FString(TEXT("42.1N, 33.6E")));
		TestEqual(TEXT("A dungeon's quest location"), Detail.QuestLocation.Get(FString()), FString(TEXT("Indoors")));
	}
	AcRetailContracts::BuildDetail(MakeRow(*Table, 1, 11, 50.0), Now, Detail);
	TestEqual(TEXT("Timed: past the end"), Detail.Timed, FString(TEXT("Finished")));
	AcRetailContracts::BuildDetail(MakeRow(*Table, 2, 1), Now, Detail);
	TestEqual(TEXT("Not timed"), Detail.Timed, FString(TEXT("None")));
	TestEqual(TEXT("Stage 1: the start contact"), Detail.Contact, FString(TEXT("Worcer")));
	TestFalse(TEXT("A zero quest cell sets nothing"), Detail.QuestLocation.IsSet());
	AcRetailContracts::BuildDetail(MakeRow(*Table, 2, 2), Now, Detail);
	TestEqual(TEXT("Stage 2: the end contact"), Detail.Contact, FString(TEXT("Captain")));
	TestFalse(TEXT("whose zero cell sets nothing"), Detail.ContactLocation.IsSet());
	TestFalse(TEXT("A contract not in the table has no detail"),
		AcRetailContracts::BuildDetail(MakeRow(*Table, 77, 2), Now, Detail));

	// The sorts.
	TArray<FRow> Rows = {SortRow(TEXT("beta"), 1), SortRow(TEXT("Alpha"), 2), SortRow(TEXT("gamma"), 3, 100.0),
		SortRow(TEXT("delta"), 3, 50.0)};
	AcRetailContracts::Sort(Rows, AcRetailContracts::ESort::Name, false, Now);
	TestEqual(TEXT("By name, any case"), Names(Rows), FString(TEXT("Alpha, beta, delta, gamma")));
	AcRetailContracts::Sort(Rows, AcRetailContracts::ESort::Name, true, Now);
	TestEqual(TEXT("Reversed"), Names(Rows), FString(TEXT("gamma, delta, beta, Alpha")));
	AcRetailContracts::Sort(Rows, AcRetailContracts::ESort::Status, false, Now);
	TestEqual(TEXT("By status: two waiting rows by the time left"), Names(Rows),
		FString(TEXT("beta, delta, gamma, Alpha")));
	AcRetailContracts::Sort(Rows, AcRetailContracts::ESort::Status, true, Now);
	TestEqual(TEXT("Reversed"), Names(Rows), FString(TEXT("Alpha, gamma, delta, beta")));
	TArray<FRow> Ties = {SortRow(TEXT("zeta"), 1), SortRow(TEXT("Eta"), 1), SortRow(TEXT("Mu"), 2)};
	AcRetailContracts::Sort(Ties, AcRetailContracts::ESort::Status, false, Now);
	TestEqual(TEXT("A tie on status goes by name"), Names(Ties), FString(TEXT("Eta, zeta, Mu")));
	AcRetailContracts::Sort(Ties, AcRetailContracts::ESort::Status, true, Now);
	TestEqual(TEXT("both reversed"), Names(Ties), FString(TEXT("Mu, zeta, Eta")));
	// Two waiting rows with the same time left go by name too, whatever their order before.
	TArray<FRow> Waiting = {SortRow(TEXT("zeta"), 3, 60.0), SortRow(TEXT("Eta"), 3, 60.0), SortRow(TEXT("Mu"), 3, 30.0)};
	AcRetailContracts::Sort(Waiting, AcRetailContracts::ESort::Status, false, Now);
	TestEqual(TEXT("The same time left: by name"), Names(Waiting), FString(TEXT("Mu, Eta, zeta")));
	AcRetailContracts::Sort(Waiting, AcRetailContracts::ESort::Status, true, Now);
	TestEqual(TEXT("both reversed"), Names(Waiting), FString(TEXT("zeta, Eta, Mu")));

	// The page: rows in id order, named and sorted; a press fills the detail; the selection stays at its position.
	AcRetailContracts::FPage Page;
	Page.SetTable(Table);
	Page.SetTrackers({MakeTracker(3, 3), MakeTracker(2, 2), MakeTracker(77, 1), MakeTracker(1, 4)}, Now);
	TestEqual(TEXT("Rows by name"), Names(Page.GetRows()),
		FString(TEXT("Banderling Haunt, Contract #77, Frozen Fury, Holtburg Redoubt")));
	TestEqual(TEXT("an unknown contract's status is blank"), Page.GetShownStatus(1), FString());
	TestTrue(TEXT("Nothing selected, no detail yet"), Page.GetSelected() == INDEX_NONE && Page.GetDetail().IsEmpty());
	Page.Select(3, Now);
	TestEqual(TEXT("A press fills the detail"), Page.GetDetail().FindRef(Layout::ContractContactText),
		FString(TEXT("Captain")));
	TestEqual(TEXT("Abandon's contract"), Page.GetSelectedContractId(), 2u);
	Page.ClickSort(AcRetailContracts::ESort::Name, Now);
	TestEqual(TEXT("Name again: reversed"), Names(Page.GetRows()),
		FString(TEXT("Holtburg Redoubt, Frozen Fury, Contract #77, Banderling Haunt")));
	TestTrue(TEXT("The fourth row stays selected, another contract now"), Page.GetSelected() == 3 &&
		Page.GetSelectedContractId() == 1u);
	TestEqual(TEXT("and its detail"), Page.GetDetail().FindRef(Layout::ContractContactText), FString(TEXT("Broker")));
	Page.Select(2, Now);
	TestEqual(TEXT("An unknown contract leaves the old detail"), Page.GetDetail().FindRef(Layout::ContractContactText),
		FString(TEXT("Broker")));
	Page.SetTrackers({MakeTracker(2, 1)}, Now);
	TestTrue(TEXT("A row gone from under the selection: none"), Page.GetSelected() == INDEX_NONE &&
		Page.GetSelectedContractId() == 0u);
	TestEqual(TEXT("and the old detail stays"), Page.GetDetail().FindRef(Layout::ContractContactText),
		FString(TEXT("Broker")));

	// The half-second refresh: a repeat countdown ticks while shown.
	Page.SetTrackers({MakeTracker(2, 3, 200.0)}, Now);
	TestEqual(TEXT("Rebuilt at 1000"), Page.GetShownStatus(0), FString(TEXT("Done (1m 40s to Repeat)")));
	Page.Tick(Now + 10.0);
	TestEqual(TEXT("Ticked at 1010"), Page.GetShownStatus(0), FString(TEXT("Done (1m 30s to Repeat)")));
	Page.Tick(Now + 10.2);
	TestEqual(TEXT("Not again within half a second"), Page.GetShownStatus(0), FString(TEXT("Done (1m 30s to Repeat)")));
	Page.Tick(Now + 200.0);
	TestEqual(TEXT("Run out: available again"), Page.GetShownStatus(0), FString(TEXT("Available")));

	// A sort rebuilds the rows first, so it compares each status as it is now, not as the last rebuild left it.
	Page.SetTrackers({MakeTracker(1, 3, 200.0), MakeTracker(2, 1)}, Now);
	Page.ClickSort(AcRetailContracts::ESort::Status, Now + 300.0);
	TestEqual(TEXT("A run-out repeat sorts as available, by name"), Names(Page.GetRows()),
		FString(TEXT("Banderling Haunt, Holtburg Redoubt")));
	return true;
}

#endif
