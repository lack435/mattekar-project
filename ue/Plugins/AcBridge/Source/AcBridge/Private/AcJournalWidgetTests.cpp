#include "AcJournalWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcJournalDomain.h"
#include "AcJournalModel.h"
#include "AcRetailContracts.h"
#include "AcUiEscape.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiPage.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextArea.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiWindowFrame.h"
#include "AcUiTextCheck.h"

#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"
#include "AcUiSettleTestHelpers.h"
#include "AcJournalWidgetParts.h"
#include "ac_bridge_protocol.h"

// ADR 0046 P3 Journal on the kit (P3-06 to P3-08): the frame and its tabs, the contract and page rows,
// Abandon and Delete asking first through the kit confirmation, the page editor's kit fields and
// timer steppers, the page search's no-match state, the vellum contract sheet and page with their
// empty and read-only states, and the page store's player text. The Journal is presented on a game
// viewport overlay the test owns (FHudLayoutTestViewport) and shows a model populated through the
// test access, as a bridge snapshot and the page store would; clicks broadcast the controls' own
// OnClicked, and Escape runs the window manager's steps as UMattekarSettingsSubsystem::HandleEscape does.

namespace AcJournalWidgetTests
{
	struct FOpenJournal
	{
		UAcUiWindowManager* WindowManager = nullptr;
		UAcJournalDomain* Domain = nullptr;
		UAcJournalWidget* Journal = nullptr;
		int32 Closes = 0;
	};

	/** Journal, presented and open on its domain's model, closing through a Close hook as the domain's does. */
	bool OpenJournal(FAutomationTestBase& Test, FHudLayoutTestViewport& Viewport, FOpenJournal& Out)
	{
		Out.WindowManager = NewObject<UAcUiWindowManager>();
		Out.Domain = FAcUiModelTestAccess::MakeJournalDomain();
		Out.Journal = CreateWidget<UAcJournalWidget>(Viewport.World, UAcJournalWidget::StaticClass());
		if (!Test.TestNotNull(TEXT("the journal is created"), Out.Journal))
		{
			return false;
		}
		UAcJournalWidget* Journal = Out.Journal;
		int32* Closes = &Out.Closes;
		FAcUiWindowHooks Hooks;
		Hooks.Close = [Journal, Closes](FAcUiControlOutcome& Outcome)
		{
			++*Closes;
			Journal->SetJournalOpen(false);
			Outcome.Via = TEXT("test");
			return true;
		};
		Out.WindowManager->RegisterWindowHooks(TEXT("Journal"), MoveTemp(Hooks));
		Out.WindowManager->Present(Journal);
		Journal->SetJournalDomain(Out.Domain);
		Journal->SetJournalOpen(true);
		return true;
	}

	TArray<FAcContractValue> Contracts()
	{
		TArray<FAcContractValue> Values;
		for (int32 Index = 0; Index < 2; ++Index)
		{
			FAcContractValue& Contract = Values.AddDefaulted_GetRef();
			Contract.ContractId = 101 + Index;
			Contract.Name = FString::Printf(TEXT("Test contract %d"), Index);
			Contract.Status = TEXT("In progress");
			Contract.Stage = EAcContractStage::InProgress;
		}
		return Values;
	}

	template <typename T>
	T* Find(const UAcJournalWidget& Journal, const TCHAR* Name)
	{
		return Cast<T>(Journal.WidgetTree->FindWidget(FName(Name)));
	}

	/** One Escape through the window steps: the label of the step that consumed it. */
	FString PressEscape(UAcUiWindowManager& WindowManager)
	{
		FAcUiEscapeInputs Inputs;
		WindowManager.DescribeEscapeWindows(Inputs.WindowsBottomFirst);
		WindowManager.DescribeEscapeFocus(Inputs);
		TArray<FAcUiEscapeStep> Steps;
		AcUiEscape::BuildEscapePlan(Inputs, Steps);
		for (const FAcUiEscapeStep& Step : Steps)
		{
			UObject* Consumer = nullptr;
			if (Step.Kind == EAcUiEscapeStepKind::OpenSystemMenu || WindowManager.RunEscapeWindowStep(Step, Consumer))
			{
				return AcUiEscape::DescribeStep(Step);
			}
		}
		return FString();
	}
}

// The Journal adopts the kit's window frame: its title, three tabs and status line, sized by the
// registry and resizable down to its minimum.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcJournalWidgetFrameTest,
	"Mattekar.UI.Journal.FramedAndResizable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcJournalWidgetFrameTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcJournalWidgetTests;
	FHudLayoutTestViewport Viewport;
	FOpenJournal Open;
	if (!OpenJournal(*this, Viewport, Open))
	{
		return false;
	}
	ON_SCOPE_EXIT { Open.Journal->RemoveFromParent(); };
	UAcUiWindowFrame* Frame = Open.Journal->GetWindowFrame();
	if (!TestTrue(TEXT("the journal adopted its window frame"), Frame != nullptr &&
		Frame->GetName() == TEXT("JournalWindowFrame")))
	{
		return false;
	}
	TestEqual(TEXT("titled Journal"), Frame->GetTitle().ToString(), FString(TEXT("Journal")));
	TestEqual(TEXT("with three tabs"), Frame->GetTabStrip()->GetTabCount(), 3);
	TestTrue(TEXT("movable with the HUD locked, and resizable"), Open.Journal->GetHudPanelDiagnostics().bAlwaysMovable &&
		Open.Journal->GetHudPanelDiagnostics().bResizable);
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Journal"));
	TestTrue(TEXT("the registry gives it a size and a minimum"), Descriptor != nullptr &&
		Descriptor->DefaultSize.X > 0.0 && Descriptor->MinSize.X > 0.0);

	FAcUiModelTestAccess::SetJournalContracts(*Open.Domain->GetModel(), Contracts());
	TestEqual(TEXT("the status line counts the contracts"), Frame->GetStatus().ToString(), FString(TEXT("2 contracts")));
	UAcUiListRow* Row = Find<UAcUiListRow>(*Open.Journal, TEXT("JournalContractRow1"));
	TestTrue(TEXT("each contract is a pooled row"), Row != nullptr && Row->IsVisible() && Row->GetPayload().Id == 102);
	FAcUiModelTestAccess::SetJournalContracts(*Open.Domain->GetModel(), TArray<FAcContractValue>());
	UAcUiStateBlock* State = Find<UAcUiStateBlock>(*Open.Journal, TEXT("JournalContractState"));
	TestTrue(TEXT("no contracts: a state block stands in for the list"), State != nullptr && State->IsVisible() &&
		State->GetKind() == EAcUiStateKind::Empty && Row != nullptr && !Row->IsVisible());
	UAcUiPage* Sheet = Find<UAcUiPage>(*Open.Journal, TEXT("JournalContractSheet"));
	TestTrue(TEXT("and there is no contract sheet to select one on"), Sheet != nullptr && !Sheet->IsVisible());
	if (State != nullptr)
	{
		FAcUiModelTestAccess::SetJournalUnavailable(*Open.Domain->GetModel(), TEXT("Contracts are unavailable."));
		TestTrue(TEXT("unavailable: the block says so once"), State->GetKind() == EAcUiStateKind::Unavailable &&
			State->GetDetail().IsEmpty());
		const FString Unreadable = TEXT("Your contracts couldn't be read. They return when the game sends them again.");
		FAcUiModelTestAccess::SetJournalUnavailable(*Open.Domain->GetModel(), Unreadable);
		TestEqual(TEXT("with the game's reason when it adds one"), State->GetDetail().ToString(), Unreadable);
	}
	return true;
}

// A tab switch the Journal refuses (the page's edits could not be saved) leaves the strip on the tab
// that is still shown; one it allows moves both.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcJournalWidgetTabRefusalTest,
	"Mattekar.UI.Journal.TabRefusalKeepsStrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcJournalWidgetTabRefusalTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcJournalWidgetTests;
	FHudLayoutTestViewport Viewport;
	FOpenJournal Open;
	if (!OpenJournal(*this, Viewport, Open))
	{
		return false;
	}
	ON_SCOPE_EXIT { Open.Journal->RemoveFromParent(); };
	UAcUiTabStrip* Strip = Open.Journal->GetWindowFrame()->GetTabStrip();
	// The model says the page is writable, but the domain has no page to save it to (no page store
	// in a test): leaving the Journal tab cannot save its edits.
	FAcUiModelTestAccess::SetJournalPages(*Open.Domain->GetModel(), {FAcJournalPageValue()}, 1, true);
	Strip->SelectTab(1);
	if (!TestEqual(TEXT("the Journal tab shows"), Open.Journal->GetActiveTab(), 1))
	{
		return false;
	}
	Strip->SelectTab(0);
	TestEqual(TEXT("leaving it is refused"), Open.Journal->GetActiveTab(), 1);
	TestEqual(TEXT("and the strip stays on it"), Strip->GetSelectedIndex(), 1);

	// Read-only pages have nothing to save: the switch goes through.
	FAcUiModelTestAccess::SetJournalPages(*Open.Domain->GetModel(), {FAcJournalPageValue()}, 1, false);
	Strip->SelectTab(2);
	TestTrue(TEXT("an allowed switch moves the page and the strip"), Open.Journal->GetActiveTab() == 2 &&
		Strip->GetSelectedIndex() == 2);
	return true;
}

// Abandon asks first. Escape answers the question no and keeps the Journal open; the next Escape
// closes it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcJournalWidgetAbandonTest,
	"Mattekar.UI.Journal.AbandonPromptEscapeFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcJournalWidgetAbandonTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcJournalWidgetTests;
	FHudLayoutTestViewport Viewport;
	FOpenJournal Open;
	if (!OpenJournal(*this, Viewport, Open))
	{
		return false;
	}
	ON_SCOPE_EXIT { Open.Journal->RemoveFromParent(); };
	FAcUiModelTestAccess::SetJournalContracts(*Open.Domain->GetModel(), Contracts());
	UAcUiListRow* Row = Find<UAcUiListRow>(*Open.Journal, TEXT("JournalContractRow0"));
	UAcUiButton* Abandon = Find<UAcUiButton>(*Open.Journal, TEXT("JournalAbandon"));
	UAcUiConfirmation* Prompt = Find<UAcUiConfirmation>(*Open.Journal, TEXT("JournalAbandonPrompt"));
	if (!TestTrue(TEXT("the row, Abandon and its question are built"), Row && Abandon && Prompt))
	{
		return false;
	}
	TestFalse(TEXT("with nothing selected Abandon is off"), Abandon->GetIsEnabled());
	Row->OnClicked.Broadcast();
	TestTrue(TEXT("a click selects the contract"), Row->IsSelected());
	TestTrue(TEXT("and turns Abandon on"), Abandon->GetIsEnabled());
	Abandon->OnClicked.Broadcast();
	TestTrue(TEXT("Abandon asks first"), Prompt->IsPending() &&
		Prompt->GetQuestion().ToString().Contains(TEXT("Test contract 0")) && Prompt->GetPayload().Id == 101);
	TestTrue(TEXT("tooling reaches its answer"), AcUiKitChrome::Resolve(*Open.Journal->WidgetTree,
		Open.Journal->GetWindowFrame(), TEXT("JournalAbandonPrompt/Confirm")) == Prompt->GetConfirmButton());

	TestEqual(TEXT("the first Escape answers the question"), PressEscape(*Open.WindowManager),
		FString(TEXT("Journal (dismiss)")));
	TestTrue(TEXT("no, and the Journal stays open"), !Prompt->IsPending() && Open.Journal->IsJournalOpen() &&
		Open.Closes == 0);
	TestTrue(TEXT("nothing was abandoned"), Open.Domain->GetModel()->GetContractOperationStatus() ==
		EAcContractOperationStatus::Idle);
	TestEqual(TEXT("the next Escape closes it"), PressEscape(*Open.WindowManager), FString(TEXT("Journal (close)")));
	TestTrue(TEXT("through its Close hook"), Open.Closes == 1 && !Open.Journal->IsJournalOpen());

	// A question left asking when another contract is chosen is dismissed.
	Open.Journal->SetJournalOpen(true);
	Row->OnClicked.Broadcast();
	Abandon->OnClicked.Broadcast();
	Open.Journal->ActivateContract(102);
	TestFalse(TEXT("choosing another contract dismisses the question"), Prompt->IsPending());
	return true;
}

// Delete asks first for a page with writing on it; Keep and a new search answer it no.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcJournalWidgetDeleteTest,
	"Mattekar.UI.Journal.DeletePagePrompt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcJournalWidgetDeleteTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcJournalWidgetTests;
	FHudLayoutTestViewport Viewport;
	FOpenJournal Open;
	if (!OpenJournal(*this, Viewport, Open))
	{
		return false;
	}
	ON_SCOPE_EXIT { Open.Journal->RemoveFromParent(); };
	FAcJournalPageValue Written;
	Written.PageNumber = 1;
	Written.Title = TEXT("Drudge hideout");
	FAcJournalPageValue Blank;
	Blank.PageNumber = 2;
	FAcUiModelTestAccess::SetJournalPages(*Open.Domain->GetModel(), {Written, Blank}, 1, true);
	Open.Journal->SetActiveTabForVerification(2);
	UAcUiButton* Delete = Find<UAcUiButton>(*Open.Journal, TEXT("JournalDeletePage"));
	UAcUiConfirmation* Prompt = Find<UAcUiConfirmation>(*Open.Journal, TEXT("JournalDeletePrompt"));
	UAcUiListRow* First = Find<UAcUiListRow>(*Open.Journal, TEXT("JournalPageRow0"));
	if (!TestTrue(TEXT("Delete, its question and the rows are built"), Delete && Prompt && First))
	{
		return false;
	}
	TestTrue(TEXT("the current page's row is selected"), First->IsSelected() && First->GetPayload().Id == 1);
	TestTrue(TEXT("Delete is on for a writable, shown page"), Delete->GetIsEnabled());
	Delete->OnClicked.Broadcast();
	TestTrue(TEXT("a page with writing on it asks first"), Prompt->IsPending() && Prompt->GetPayload().Id == 1 &&
		Prompt->GetQuestion().ToString().Contains(TEXT("page 1")));
	Prompt->GetCancelButton()->OnClicked.Broadcast();
	TestFalse(TEXT("Keep answers it no"), Prompt->IsPending());

	Delete->OnClicked.Broadcast();
	UAcUiTextField* Search = Find<UAcUiTextField>(*Open.Journal, TEXT("JournalSearch"));
	if (TestNotNull(TEXT("the search is built"), Search))
	{
		Search->SetText(FText::FromString(TEXT("drudge")));
		Search->OnTextChanged.Broadcast(Search->GetText());
		TestFalse(TEXT("a new search dismisses the question"), Prompt->IsPending());
		Search->SetText(FText::GetEmpty());
		Search->OnTextChanged.Broadcast(Search->GetText());
	}

	Delete->OnClicked.Broadcast();
	Open.Journal->SetActiveTabForVerification(0);
	TestFalse(TEXT("leaving the tab dismisses the question"), Prompt->IsPending());

	// A blank page has nothing to lose: no question.
	FAcUiModelTestAccess::SetJournalPages(*Open.Domain->GetModel(), {Written, Blank}, 2, true);
	Open.Journal->SetActiveTabForVerification(2);
	Delete->OnClicked.Broadcast();
	TestFalse(TEXT("a blank page is not asked about"), Prompt->IsPending());
	return true;
}

// The timer's steppers show the page's length and save it with the page's other edits, when the
// player leaves the Journal tab: a step or a typed value alone saves nothing, and a typed value is
// saved clamped. Read-only pages turn the steppers off; a running timer hides them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcJournalWidgetTimerCommitTest,
	"Mattekar.UI.Journal.TimerCommit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcJournalWidgetTimerCommitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcJournalWidgetTests;
	FHudLayoutTestViewport Viewport;
	FOpenJournal Open;
	if (!OpenJournal(*this, Viewport, Open))
	{
		return false;
	}
	const FString Scratch = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("JournalTimerCommit"));
	ON_SCOPE_EXIT
	{
		Open.Journal->RemoveFromParent();
		IFileManager::Get().DeleteDirectory(*Scratch, false, true);
	};
	FAcJournalPageValue Page;
	Page.PageNumber = 1;
	Page.Title = TEXT("Drudge hideout");
	Page.Days = 1;
	Page.Hours = 2;
	Page.Minutes = 3;
	FAcUiModelTestAccess::SetJournalWritablePages(*Open.Domain, FPaths::Combine(Scratch, TEXT("50000001.json")),
		0x50000001u, {Page});
	Open.Journal->SetActiveTabForVerification(1);
	UAcUiStepper* Days = Find<UAcUiStepper>(*Open.Journal, TEXT("JournalTimerDays"));
	UAcUiStepper* Hours = Find<UAcUiStepper>(*Open.Journal, TEXT("JournalTimerHours"));
	UAcUiStepper* Minutes = Find<UAcUiStepper>(*Open.Journal, TEXT("JournalTimerMinutes"));
	if (!TestTrue(TEXT("the three timer steppers are built"), Days && Hours && Minutes))
	{
		return false;
	}
	TestTrue(TEXT("they show the page's length"), Days->GetValue() == 1 && Hours->GetValue() == 2 &&
		Minutes->GetValue() == 3);
	TestTrue(TEXT("in the page store's ranges"), Days->GetMaximum() == 3650 && Hours->GetMaximum() == 23 &&
		Minutes->GetMaximum() == 59);
	UAcUiButton* MoreDays = Cast<UAcUiButton>(AcUiKitChrome::Resolve(*Open.Journal->WidgetTree,
		Open.Journal->GetWindowFrame(), TEXT("JournalTimerDays/Increase")));
	if (!TestNotNull(TEXT("tooling reaches JournalTimerDays/Increase"), MoreDays))
	{
		return false;
	}
	MoreDays->OnClicked.Broadcast();
	Minutes->Step(-1);
	Hours->GetField()->SetText(FText::FromString(TEXT("99")));
	const FAcJournalPageValue Before = Open.Domain->GetModel()->GetPageValues()[0];
	TestTrue(TEXT("a step or a typed value alone saves nothing"), Before.Days == 1 && Before.Hours == 2 &&
		Before.Minutes == 3);

	Open.Journal->GetWindowFrame()->GetTabStrip()->SelectTab(2);
	TestEqual(TEXT("leaving the Journal tab goes through"), Open.Journal->GetActiveTab(), 2);
	const FAcJournalPageValue After = Open.Domain->GetModel()->GetPageValues()[0];
	TestEqual(TEXT("the stepped days are saved"), After.Days, 2);
	TestEqual(TEXT("the typed hours are saved clamped"), After.Hours, 23);
	TestEqual(TEXT("the stepped minutes are saved"), After.Minutes, 2);
	TestEqual(TEXT("with the page's other edits"), After.Title, FString(TEXT("Drudge hideout")));

	// Read-only pages: the length cannot be changed.
	FAcUiModelTestAccess::SetJournalPages(*Open.Domain->GetModel(), {After}, 1, false);
	Open.Journal->SetActiveTabForVerification(1);
	TestTrue(TEXT("read-only pages turn the steppers off"), !Days->GetIsEnabled() && !Hours->GetIsEnabled() &&
		!Minutes->GetIsEnabled());
	// A running timer shows its time left and Reset instead of the length.
	FAcJournalPageValue Running = After;
	Running.bTimerRunning = true;
	Running.TimerEndUtc = 1;
	FAcUiModelTestAccess::SetJournalPages(*Open.Domain->GetModel(), {Running}, 1, false);
	UWidget* Fields = Open.Journal->WidgetTree->FindWidget(TEXT("JournalTimerFields"));
	UAcUiButton* Timer = Find<UAcUiButton>(*Open.Journal, TEXT("JournalTimer"));
	TestTrue(TEXT("a running timer hides its length"), Fields != nullptr && !Fields->IsVisible());
	TestTrue(TEXT("and offers Reset"), Timer != nullptr && Timer->GetLabel().ToString() == TEXT("Reset"));
	return true;
}

// #2384: the bridge republishes the journal only on a change, its timers taken at the snapshot's ClientTime
// (the client clock). A reader that starts later (a PIE restart) ages them by the frame's clock: a contract
// observed 60 s before the read shows its time left less 60 s, not the full time again. With no clock, or a
// frame that lags the publish, the timer counts from the read as before; a read with no clock is aged once
// by the first frame that brings one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcJournalLateReaderAgesContractTimerTest,
	"Mattekar.UI.Journal.LateReaderAgesContractTimer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcJournalLateReaderAgesContractTimerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcJournalWidgetTests;
	using AcJournalWidgetParts::DurationText;
	FHudLayoutTestViewport Viewport;
	FOpenJournal Open;
	if (!OpenJournal(*this, Viewport, Open))
	{
		return false;
	}
	ON_SCOPE_EXIT { Open.Journal->RemoveFromParent(); };
	constexpr double SnapshotClock = 305000000.0;
	constexpr double TimeLeft = 3600.0;
	FAcJournalSnapshotState Snapshot;
	Snapshot.bValid = true;
	Snapshot.bComplete = true;
	Snapshot.PlayerIid = 0x50000001u;
	Snapshot.Generation = 1;
	Snapshot.ClientTime = SnapshotClock;
	FAcJournalContractState& Source = Snapshot.Contracts.AddDefaulted_GetRef();
	Source.ContractId = 101;
	Source.Stage = 2;
	Source.Flags = AC_JOURNAL_CONTRACT_METADATA_VALID | AC_JOURNAL_CONTRACT_TIMER_DEFINED;
	Source.Name = TEXT("Timed contract");
	Source.TimeOfServerUpdate = SnapshotClock;
	Source.TimeWhenDone = TimeLeft;
	UAcJournalModel* Model = Open.Domain->GetModel();
	UTextBlock* Timer = Find<UTextBlock>(*Open.Journal, TEXT("JournalContractTimer"));
	if (!TestNotNull(TEXT("the contract sheet has a timer line"), Timer))
	{
		return false;
	}
	const auto Elapsed = [Model]() { return FPlatformTime::Seconds() - Model->GetObservedSeconds(); };
	// The timer as of now, shown within a second of the check (the line ticks once a second).
	const auto ShowsAbout = [&](const TCHAR* What, double Expected)
	{
		Open.Journal->ActivateContract(101);
		const FString Shown = Timer->GetText().ToString();
		TestTrue(FString::Printf(TEXT("%s ('%s')"), What, *Shown),
			Shown == DurationText(Expected).ToString() || Shown == DurationText(Expected - 1.0).ToString());
	};

	// The reader starts 60 s after the client took the timers.
	FAcUiModelTestAccess::ApplyJournalSnapshot(*Open.Domain, Snapshot, TOptional<double>(SnapshotClock + 60.0));
	TestTrue(TEXT("the timers are 60 s old, not new"), Elapsed() >= 59.99 && Elapsed() < 62.0);
	ShowsAbout(TEXT("the timer shows its time left less the 60 s"), TimeLeft - 60.0);
	TestNotEqual(TEXT("not the full time left"), Timer->GetText().ToString(), DurationText(TimeLeft).ToString());

	// A frame older than the publish (its clock behind ClientTime) ages nothing.
	Snapshot.Generation = 2;
	FAcUiModelTestAccess::ApplyJournalSnapshot(*Open.Domain, Snapshot, TOptional<double>(SnapshotClock - 0.5));
	TestTrue(TEXT("a lagging frame ages nothing"), Elapsed() < 2.0);
	ShowsAbout(TEXT("and the timer shows the full time left"), TimeLeft);
	// No clock: count from the read, as before.
	Snapshot.Generation = 3;
	FAcUiModelTestAccess::ApplyJournalSnapshot(*Open.Domain, Snapshot);
	TestTrue(TEXT("without the frame's clock the timer counts from the read"), Elapsed() < 2.0);
	ShowsAbout(TEXT("and shows the full time left"), TimeLeft);
	// A page change does not restart the countdown: only a contracts snapshot moves its basis.
	FAcUiModelTestAccess::ApplyJournalSnapshot(*Open.Domain, Snapshot, TOptional<double>(SnapshotClock + 60.0));
	const double Basis = Model->GetObservedSeconds();
	FAcUiModelTestAccess::SetJournalPages(*Model, TArray<FAcJournalPageValue>(), 1, false, FString());
	TestEqual(TEXT("a page change keeps the timers' basis"), Model->GetObservedSeconds(), Basis);
	ShowsAbout(TEXT("and the timer still shows the 60 s gone"), TimeLeft - 60.0);

	// Read with no clock, then a later frame brings one (the snapshot unchanged): aged once, by that frame.
	Snapshot.Generation = 4;
	FAcUiModelTestAccess::ApplyJournalSnapshot(*Open.Domain, Snapshot);
	TestTrue(TEXT("a clockless read counts from the read"), Elapsed() < 2.0);
	FAcUiModelTestAccess::AgeJournalContracts(*Open.Domain, SnapshotClock + 60.0);
	TestTrue(TEXT("the first frame with a clock ages it"), Elapsed() >= 59.99 && Elapsed() < 62.0);
	ShowsAbout(TEXT("and the timer shows the 60 s gone"), TimeLeft - 60.0);
	FAcUiModelTestAccess::AgeJournalContracts(*Open.Domain, SnapshotClock + 600.0);
	TestTrue(TEXT("only once: later frames leave it to count down"), Elapsed() < 62.0);
	// Contracts gone unavailable before a clock came: nothing to age.
	Snapshot.Generation = 5;
	FAcUiModelTestAccess::ApplyJournalSnapshot(*Open.Domain, Snapshot);
	FAcUiModelTestAccess::SetJournalUnavailable(*Model, TEXT("Contracts are unavailable."));
	const double UnavailableBasis = Model->GetObservedSeconds();
	FAcUiModelTestAccess::AgeJournalContracts(*Open.Domain, SnapshotClock + 60.0);
	TestEqual(TEXT("unavailable contracts are not aged"), Model->GetObservedSeconds(), UnavailableBasis);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcJournalRepeatCountdownTest,
	"Mattekar.UI.Journal.RepeatCountdown",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcJournalRepeatCountdownTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcJournalWidgetTests;
	FHudLayoutTestViewport Viewport;
	FOpenJournal Open;
	if (!OpenJournal(*this, Viewport, Open))
	{
		return false;
	}
	ON_SCOPE_EXIT { Open.Journal->RemoveFromParent(); };
	FAcJournalSnapshotState Snapshot;
	Snapshot.bValid = true;
	Snapshot.bComplete = true;
	Snapshot.PlayerIid = 0x50000001u;
	Snapshot.Generation = 1;
	Snapshot.ClientTime = 1000.0;
	FAcJournalContractState& Source = Snapshot.Contracts.AddDefaulted_GetRef();
	Source.ContractId = 197;
	Source.Stage = 3;
	Source.Flags = AC_JOURNAL_CONTRACT_METADATA_VALID | AC_JOURNAL_CONTRACT_REPEATABLE;
	Source.Name = TEXT("Sea Temple Catacombs");
	Source.TimeOfServerUpdate = 990.0;
	Source.TimeWhenRepeats = 120.5;
	FAcUiModelTestAccess::ApplyJournalSnapshot(*Open.Domain, Snapshot, TOptional<double>(1020.0));
	UAcJournalModel* Model = Open.Domain->GetModel();
	AcCore::FContract Catalog;
	Catalog.bRepeatable = true;
	AcRetailContracts::FRow Original;
	Original.Contract = &Catalog;
	Original.Stage = 3;
	Original.TimeWhenRepeats = Source.TimeWhenRepeats;
	Original.TimeOfServerUpdate = Source.TimeOfServerUpdate;
	const FString Expected = AcRetailContracts::FormatStatus(Original, 1020.0);
	const FString NextSecond = AcRetailContracts::FormatStatus(Original, 1021.0);
	const auto ShowsRepeat = [&](const TCHAR* What, const FString& Actual)
	{
		// The live monotonic clock can cross a whole second while the controls are being built.
		TestTrue(What, Actual == Expected || Actual == NextSecond);
	};
	ShowsRepeat(TEXT("The model shares Original View's aged repeat status"), Model->GetContracts()[0].Status);
	UAcUiListRow* Row = Find<UAcUiListRow>(*Open.Journal, TEXT("JournalContractRow0"));
	UTextBlock* Status = Find<UTextBlock>(*Open.Journal, TEXT("JournalContractStatus"));
	UTextBlock* Timer = Find<UTextBlock>(*Open.Journal, TEXT("JournalContractTimer"));
	if (!TestTrue(TEXT("The rendered row, status and timer exist"), Row && Status && Timer))
	{
		return false;
	}
	ShowsRepeat(TEXT("The unselected list shows the repeat countdown"), Row->GetCellText(1).ToString());
	Open.Journal->ActivateContract(197);
	ShowsRepeat(TEXT("The detail agrees with the list"), Status->GetText().ToString());
	TestEqual(TEXT("A repeat cooldown is not an active quest timer"), Timer->GetText().ToString(), FString(TEXT("None")));

	// A clockless initial read still ages once when the frame clock arrives, without another snapshot.
	Snapshot.Generation = 2;
	FAcUiModelTestAccess::ApplyJournalSnapshot(*Open.Domain, Snapshot);
	TestTrue(TEXT("A clockless read still displays its repeat status"), Model->GetContracts()[0].Status.Contains(TEXT("to Repeat")));
	FAcUiModelTestAccess::AgeJournalContracts(*Open.Domain, 1200.0);
	TestEqual(TEXT("The late clock expires the repeat cooldown"), Model->GetContracts()[0].Status, FString(TEXT("Available")));
	Open.Journal->NativeTick(FGeometry(), 0.016f);
	TestEqual(TEXT("A normal widget tick refreshes the list without a server update"), Row->GetCellText(1).ToString(), FString(TEXT("Available")));
	TestEqual(TEXT("The selected detail refreshes too"), Status->GetText().ToString(), FString(TEXT("Available")));

	Source.TimeWhenRepeats = 0.0;
	FAcUiModelTestAccess::ApplyJournalSnapshot(*Open.Domain, Snapshot);
	TestEqual(TEXT("A repeatable contract without a cooldown is available"), Model->GetContracts()[0].Status, FString(TEXT("Available")));
	Source.Flags = AC_JOURNAL_CONTRACT_METADATA_VALID;
	FAcUiModelTestAccess::ApplyJournalSnapshot(*Open.Domain, Snapshot);
	TestEqual(TEXT("A non-repeatable completed contract stays done"), Model->GetContracts()[0].Status, FString(TEXT("Done")));
	Source.Stage = 2;
	Source.Flags |= AC_JOURNAL_CONTRACT_TIMER_DEFINED;
	Source.TimeWhenDone = 50.0;
	Source.TimeWhenRepeats = 120.5;
	FAcUiModelTestAccess::ApplyJournalSnapshot(*Open.Domain, Snapshot);
	TestTrue(TEXT("The independent active quest timer stays defined"), Model->GetContractValues()[0].bTimed);
	TestEqual(TEXT("Its duration still uses TimeWhenDone"), Model->GetContractValues()[0].TimerRemainingSeconds, 40.0);
	TestEqual(TEXT("An active quest does not show a repeat status"), Model->GetContracts()[0].Status, FString(TEXT("In progress")));
	return true;
}

// A page search that matches no page shows a state block in the list's place, with an action that
// clears the search; clearing it brings the rows back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcJournalWidgetSearchNoMatchTest,
	"Mattekar.UI.Journal.SearchNoMatchState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcJournalWidgetSearchNoMatchTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcJournalWidgetTests;
	FHudLayoutTestViewport Viewport;
	FOpenJournal Open;
	if (!OpenJournal(*this, Viewport, Open))
	{
		return false;
	}
	ON_SCOPE_EXIT { Open.Journal->RemoveFromParent(); };
	FAcJournalPageValue Written;
	Written.PageNumber = 1;
	Written.Title = TEXT("Drudge hideout");
	FAcJournalPageValue Other;
	Other.PageNumber = 2;
	Other.Label = TEXT("Errand");
	FAcUiModelTestAccess::SetJournalPages(*Open.Domain->GetModel(), {Written, Other}, 1, true);
	Open.Journal->SetActiveTabForVerification(2);
	UAcUiTextField* Search = Find<UAcUiTextField>(*Open.Journal, TEXT("JournalSearch"));
	UAcUiStateBlock* State = Find<UAcUiStateBlock>(*Open.Journal, TEXT("JournalPageState"));
	UAcUiListRow* First = Find<UAcUiListRow>(*Open.Journal, TEXT("JournalPageRow0"));
	if (!TestTrue(TEXT("the search, the state block and the rows are built"), Search && State && First))
	{
		return false;
	}
	TestTrue(TEXT("the search is a kit Search field"), Search->GetRole() == EAcUiTextFieldRole::Search);
	TestTrue(TEXT("with rows to show, no state block"), !State->IsVisible() && First->IsVisible());
	Search->SetText(FText::FromString(TEXT("drudge")));
	Search->OnTextChanged.Broadcast(Search->GetText());
	TestTrue(TEXT("a search that matches a page shows its row and no state block"), !State->IsVisible() &&
		First->IsVisible() && First->GetPayload().Id == 1);

	Search->SetText(FText::FromString(TEXT("olthoi")));
	Search->OnTextChanged.Broadcast(Search->GetText());
	TestTrue(TEXT("a search that matches none shows the state block"), State->IsVisible() &&
		State->GetKind() == EAcUiStateKind::Empty && !State->GetTitle().IsEmpty());
	TestFalse(TEXT("in the rows' place"), First->IsVisible());
	UAcUiButton* Clear = Cast<UAcUiButton>(AcUiKitChrome::Resolve(*Open.Journal->WidgetTree,
		Open.Journal->GetWindowFrame(), TEXT("JournalPageState/Action")));
	if (!TestNotNull(TEXT("its action is reachable as JournalPageState/Action"), Clear))
	{
		return false;
	}
	Clear->OnClicked.Broadcast();
	TestTrue(TEXT("the action clears the search"), Search->GetText().IsEmpty());
	TestTrue(TEXT("and the rows come back"), !State->IsVisible() && First->IsVisible());
	return true;
}

namespace AcJournalWidgetTests
{
	/** Paint the owned overlay a few times, so text that wraps learns its box and settles. */
	void Paint(const FHudLayoutTestViewport& Viewport)
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}
	}

	/** Every text-check finding in Text (none for player text). */
	TArray<FAcUiTextFinding> Findings(const FString& Text)
	{
		TArray<FAcUiTextFinding> Out;
		AcUiTextCheck::FindLeaks(Text, Out);
		return Out;
	}

	/** Points the page store at a scratch account scope for one test, then removes its files. */
	class FJournalTestScope
	{
	public:
		explicit FJournalTestScope(const TCHAR* InToken)
			: Token(InToken), Previous(FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_ACCOUNT_SCOPE")))
		{
			FPlatformMisc::SetEnvironmentVar(TEXT("MATTEKAR_ACCOUNT_SCOPE"), *Token);
			IFileManager::Get().DeleteDirectory(*Directory(), false, true);
		}
		~FJournalTestScope()
		{
			IFileManager::Get().DeleteDirectory(*Directory(), false, true);
			FPlatformMisc::SetEnvironmentVar(TEXT("MATTEKAR_ACCOUNT_SCOPE"), *Previous);
		}
		FString Directory() const
		{
			return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Mattekar"), TEXT("Accounts"), Token);
		}
		FString JournalFile(uint32 PlayerIid) const
		{
			return FPaths::Combine(Directory(), TEXT("Journal"), FString::Printf(TEXT("%08X.json"), PlayerIid));
		}

	private:
		FString Token;
		FString Previous;
	};
}

// Nothing selected, the contract sheet says to select one; a selection fills it with the contract's
// name, facts and text on vellum. Read-only pages say so on the Journal tab's page, with the reason,
// and turn its fields and New page off; the Pages tab's status line carries the reason instead.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcJournalWidgetEmptyStatesTest,
	"Mattekar.UI.Journal.EmptyStates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcJournalWidgetEmptyStatesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcJournalWidgetTests;
	FHudLayoutTestViewport Viewport;
	FOpenJournal Open;
	if (!OpenJournal(*this, Viewport, Open))
	{
		return false;
	}
	ON_SCOPE_EXIT { Open.Journal->RemoveFromParent(); };
	TArray<FAcContractValue> Values = Contracts();
	Values[0].ContactName = TEXT("Buckminster");
	Values[0].QuestLocation = TEXT("42.2N, 33.6E");
	Values[0].Detail = TEXT("Locate Buckminster in the town tavern.");
	FAcUiModelTestAccess::SetJournalContracts(*Open.Domain->GetModel(), Values);
	UAcUiPage* Sheet = Find<UAcUiPage>(*Open.Journal, TEXT("JournalContractSheet"));
	UAcUiStateBlock* None = Find<UAcUiStateBlock>(*Open.Journal, TEXT("JournalContractNone"));
	UWidget* Detail = Open.Journal->WidgetTree->FindWidget(TEXT("JournalContractDetail"));
	if (!TestTrue(TEXT("the contract sheet, its state block and its detail are built"), Sheet && None && Detail))
	{
		return false;
	}
	TestTrue(TEXT("nothing selected: the sheet asks for a selection"), Sheet->IsVisible() && None->IsVisible() &&
		!Detail->IsVisible() && None->GetKind() == EAcUiStateKind::Empty && None->GetSurface() == EAcUiSurface::Vellum);
	Open.Journal->ActivateContract(101);
	TestTrue(TEXT("a selection shows its detail instead"), Detail->IsVisible() && !None->IsVisible());
	const auto Shown = [&Open](const TCHAR* Name)
	{
		const UTextBlock* Block = Find<UTextBlock>(*Open.Journal, Name);
		return Block != nullptr ? Block->GetText().ToString() : FString();
	};
	TestEqual(TEXT("its name"), Shown(TEXT("JournalContractName")), FString(TEXT("Test contract 0")));
	TestEqual(TEXT("its status"), Shown(TEXT("JournalContractStatus")), FString(TEXT("In progress")));
	TestEqual(TEXT("its contact"), Shown(TEXT("JournalContractContact")), FString(TEXT("Buckminster")));
	TestEqual(TEXT("an unknown contact location says so"), Shown(TEXT("JournalContractContactLocation")),
		FString(TEXT("Unknown")));
	TestEqual(TEXT("its quest location"), Shown(TEXT("JournalContractQuestLocation")), FString(TEXT("42.2N, 33.6E")));
	TestEqual(TEXT("its text"), Shown(TEXT("JournalContractText")),
		FString(TEXT("Locate Buckminster in the town tavern.")));

	// Read-only pages: the page says why, and nothing on it can change.
	const FString Reason = TEXT("Your journal can't be saved in this session.");
	FAcUiModelTestAccess::SetJournalPages(*Open.Domain->GetModel(), {FAcJournalPageValue()}, 1, false, Reason);
	Open.Journal->SetActiveTabForVerification(1);
	UAcUiStateBlock* ReadOnly = Find<UAcUiStateBlock>(*Open.Journal, TEXT("JournalPageReadOnly"));
	UAcUiTextField* Label = Find<UAcUiTextField>(*Open.Journal, TEXT("JournalLabel"));
	UAcUiTextArea* Notes = Find<UAcUiTextArea>(*Open.Journal, TEXT("JournalNotes"));
	UAcUiButton* NewPage = Find<UAcUiButton>(*Open.Journal, TEXT("JournalNewPage"));
	if (!TestTrue(TEXT("the read-only notice, the fields and New page are built"), ReadOnly && Label && Notes && NewPage))
	{
		return false;
	}
	TestTrue(TEXT("read-only: the page says so, with the reason"), ReadOnly->IsVisible() &&
		ReadOnly->GetKind() == EAcUiStateKind::Unavailable && ReadOnly->GetDetail().ToString() == Reason);
	TestTrue(TEXT("and its fields and New page are off"), !Label->GetIsEnabled() && !Notes->GetIsEnabled() &&
		!NewPage->GetIsEnabled());
	TestTrue(TEXT("the page's fields are drawn for vellum"), Label->GetSurface() == EAcUiSurface::Vellum &&
		Notes->GetSurface() == EAcUiSurface::Vellum);
	TestTrue(TEXT("the status line does not say it twice"), Open.Journal->GetWindowFrame()->GetStatus().IsEmpty());
	Open.Journal->SetActiveTabForVerification(2);
	TestEqual(TEXT("the Pages tab's status line carries the reason"),
		Open.Journal->GetWindowFrame()->GetStatus().ToString(), Reason);

	FAcUiModelTestAccess::SetJournalPages(*Open.Domain->GetModel(), {FAcJournalPageValue()}, 1, true);
	Open.Journal->SetActiveTabForVerification(1);
	TestTrue(TEXT("writable pages: no notice, and the fields are on"), !ReadOnly->IsVisible() &&
		Label->GetIsEnabled() && NewPage->GetIsEnabled());
	return true;
}

// What the page store says reaches the player as player text (the text check's rules, no file,
// scope token or id): a journal restored from its backup, one with no account scope, one whose file
// and backup are both damaged, and a change that could not be saved. A new journal says nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcJournalStoreTextTest,
	"Mattekar.UI.Journal.StoreDiagnosticsArePlayerText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcJournalStoreTextTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcJournalWidgetTests;
	// The developer's detail (which file, what failed) goes to the log.
	AddExpectedMessage(TEXT("Journal: "), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0, false);
	const uint32 PlayerIid = 0x50000017u;
	const TCHAR* const Token = TEXT("v1-00000000a70f1308");
	const auto Check = [this, Token](const TCHAR* When, const UAcJournalDomain& Domain, bool bExpectWritable)
	{
		const FString Message = Domain.GetModel()->GetPageStatusMessage();
		TestEqual(FString::Printf(TEXT("%s: writable"), When), Domain.GetModel()->ArePagesWritable(), bExpectWritable);
		TestFalse(FString::Printf(TEXT("%s: the player is told"), When), Message.IsEmpty());
		for (const FAcUiTextFinding& Finding : Findings(Message))
		{
			AddError(FString::Printf(TEXT("%s: '%s' is flagged %s ('%s')"), When, *Message, *Finding.Rule.ToString(),
				*Finding.Match));
		}
		for (const TCHAR* Leak : {TEXT(".json"), TEXT(".lkg"), TEXT("Accounts"), Token, TEXT("50000017"),
			TEXT("scope"), TEXT("valid")})
		{
			TestFalse(FString::Printf(TEXT("%s: '%s' does not say '%s'"), When, *Message, Leak),
				Message.Contains(Leak, ESearchCase::IgnoreCase));
		}
	};
	{
		const FJournalTestScope Scope(Token);
		UAcJournalDomain* Domain = FAcUiModelTestAccess::MakeJournalDomain();
		FAcUiModelTestAccess::LoadJournalPages(*Domain, PlayerIid);
		TestTrue(TEXT("a new journal is writable and says nothing"), Domain->GetModel()->ArePagesWritable() &&
			Domain->GetModel()->GetPageStatusMessage().IsEmpty());
		TestTrue(TEXT("its first change saves"), Domain->UpdateCurrentPage(TEXT("Errand"), TEXT("Drudges"), TEXT("Notes"),
			0, 1, 0) && Domain->GetModel()->GetPageStatusMessage().IsEmpty());

		// The file damaged, its backup whole: restored from the backup.
		const FString File = Scope.JournalFile(PlayerIid);
		TestTrue(TEXT("the journal file is damaged"), FFileHelper::SaveStringToFile(TEXT("{"), *File));
		UAcJournalDomain* Restored = FAcUiModelTestAccess::MakeJournalDomain();
		FAcUiModelTestAccess::LoadJournalPages(*Restored, PlayerIid);
		Check(TEXT("restored from its backup"), *Restored, true);
		TestEqual(TEXT("with the backup's pages"), Restored->GetModel()->GetPageValues()[0].Title, FString(TEXT("Drudges")));

		// Both damaged: read-only, and the files are left alone.
		TestTrue(TEXT("its backup is damaged too"), FFileHelper::SaveStringToFile(TEXT("{"), *(File + TEXT(".lkg"))));
		TestTrue(TEXT("and the file again"), FFileHelper::SaveStringToFile(TEXT("{"), *File));
		UAcJournalDomain* Damaged = FAcUiModelTestAccess::MakeJournalDomain();
		FAcUiModelTestAccess::LoadJournalPages(*Damaged, PlayerIid);
		Check(TEXT("both damaged"), *Damaged, false);

		// A save that fails: the journal's folder is a file.
		const FString Blocked = FPaths::Combine(Scope.Directory(), TEXT("Blocked"));
		TestTrue(TEXT("a file where the folder would be"), FFileHelper::SaveStringToFile(TEXT("x"), *Blocked));
		UAcJournalDomain* Unsaved = FAcUiModelTestAccess::MakeJournalDomain();
		FAcUiModelTestAccess::SetJournalWritablePages(*Unsaved, FPaths::Combine(Blocked, TEXT("50000017.json")), PlayerIid,
			{FAcJournalPageValue()});
		Unsaved->UpdateCurrentPage(TEXT("Errand"), TEXT("Drudges"), TEXT("Notes"), 0, 1, 0);
		Check(TEXT("a change not saved"), *Unsaved, true);
	}
	{
		// No account scope to keep a journal under.
		const FJournalTestScope Scope(TEXT("not a scope"));
		UAcJournalDomain* Domain = FAcUiModelTestAccess::MakeJournalDomain();
		FAcUiModelTestAccess::LoadJournalPages(*Domain, PlayerIid);
		Check(TEXT("no account"), *Domain, false);
	}
	return true;
}

// The Journal's rendered text is player text: no developer leak, jargon or all-caps word on any tab,
// with contracts listed and one selected, none, and unavailable for the reasons the game gives, and
// with pages writable and read-only (the text check's advisory rules are asserted for the Journal,
// ADR 0046 P3-08).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcJournalTextCheckCleanTest,
	"Mattekar.UI.Journal.TextCheckClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcJournalTextCheckCleanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcJournalWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the rendered text checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	FOpenJournal Open;
	if (!OpenJournal(*this, Viewport, Open))
	{
		return false;
	}
	ON_SCOPE_EXIT { Open.Journal->RemoveFromParent(); };
	const auto Check = [this, &Open, &Viewport](const TCHAR* When, int32 Tab)
	{
		Open.Journal->SetActiveTabForVerification(Tab);
		Paint(Viewport);
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Open.Journal->GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
		}
		for (const FAcUiTextRun& Run : Runs)
		{
			for (const FAcUiTextFinding& Finding : Run.Findings)
			{
				AddError(FString::Printf(TEXT("%s, tab %d: '%s' is flagged %s ('%s')"), When, Tab, *Run.Text,
					*Finding.Rule.ToString(), *Finding.Match));
			}
		}
		TestTrue(FString::Printf(TEXT("%s, tab %d: the check read the Journal's text (%d runs)"), When, Tab, Runs.Num()),
			Runs.Num() > 3);
	};
	FAcUiModelTestAccess::SetJournalContracts(*Open.Domain->GetModel(), TArray<FAcContractValue>());
	Check(TEXT("no contracts"), 0);
	TArray<FAcContractValue> Values = Contracts();
	Values[0].bTimed = true;
	Values[0].TimerRemainingSeconds = 5025.0;
	FAcUiModelTestAccess::SetJournalContracts(*Open.Domain->GetModel(), Values);
	Check(TEXT("contracts, none selected"), 0);
	Open.Journal->ActivateContract(101);
	Check(TEXT("a contract selected"), 0);
	for (const TCHAR* Reason : {TEXT("Contracts are unavailable."),
		TEXT("Your contracts couldn't be read. They return when the game sends them again.")})
	{
		FAcUiModelTestAccess::SetJournalUnavailable(*Open.Domain->GetModel(), Reason);
		Check(Reason, 0);
	}
	FAcJournalPageValue Page;
	Page.PageNumber = 1;
	Page.Title = TEXT("Drudge hideout");
	Page.Label = TEXT("Errand");
	Page.Notes = TEXT("Bring a shield.");
	Page.bLocationSet = true;
	Page.EastWest = 33.6;
	Page.NorthSouth = 42.1;
	FAcUiModelTestAccess::SetJournalPages(*Open.Domain->GetModel(), {Page}, 1, false,
		TEXT("Your journal and its backup copy are damaged, so they are left as they are."));
	Check(TEXT("read-only pages"), 1);
	Check(TEXT("read-only pages"), 2);
	FAcUiModelTestAccess::SetJournalPages(*Open.Domain->GetModel(), {Page}, 1, true,
		TEXT("Your journal was restored from its backup copy."));
	Check(TEXT("writable pages"), 2);
	return true;
}

// #2475: the Journal lays out on its first paint, opened and through each tab, a contract and a page.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSettleJournalTest,
	"Mattekar.UI.Settle.Journal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSettleJournalTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcJournalWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted settle checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	FOpenJournal Open;
	if (!OpenJournal(*this, Viewport, Open))
	{
		return false;
	}
	const FString Scratch = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("JournalSettle"));
	ON_SCOPE_EXIT
	{
		Open.Journal->RemoveFromParent();
		IFileManager::Get().DeleteDirectory(*Scratch, false, true);
	};
	const FString LongText = TEXT("Locate Buckminster in the town tavern and ask him about the drudges in the hills, ")
		TEXT("so that the text runs over several lines on the sheet and has to wrap on its first paint.");
	TArray<FAcContractValue> Values = Contracts();
	for (FAcContractValue& Contract : Values)
	{
		Contract.ContactName = TEXT("Buckminster");
		Contract.QuestLocation = TEXT("42.2N, 33.6E");
		Contract.Detail = LongText;
	}
	FAcUiModelTestAccess::SetJournalContracts(*Open.Domain->GetModel(), Values);
	TArray<FAcJournalPageValue> Pages;
	for (int32 Number = 1; Number <= 3; ++Number)
	{
		FAcJournalPageValue& Page = Pages.AddDefaulted_GetRef();
		Page.PageNumber = Number;
		Page.Title = FString::Printf(TEXT("Drudge hideout %d"), Number);
		Page.Label = TEXT("Errand");
		Page.Notes = LongText;
	}
	FAcUiModelTestAccess::SetJournalWritablePages(*Open.Domain, FPaths::Combine(Scratch, TEXT("50000001.json")),
		0x50000001u, MoveTemp(Pages));
	// Opened with no paint between: the first step's paint is the window's first.
	TArray<AcUiSettleTests::FStep> Steps;
	Steps.Add({TEXT("open on Contracts"), []() {}});
	Steps.Add({TEXT("select a contract"), [&]() { Open.Journal->ActivateContract(101); }});
	Steps.Add({TEXT("the Journal tab"), [&]() { Open.Journal->SetActiveTabForVerification(1); }});
	Steps.Add({TEXT("the Pages tab"), [&]() { Open.Journal->SetActiveTabForVerification(2); }});
	Steps.Add({TEXT("select another page"), [&]()
	{
		if (UAcUiListRow* Row = Find<UAcUiListRow>(*Open.Journal, TEXT("JournalPageRow1")))
		{
			Row->OnClicked.Broadcast();
		}
	}});
	Steps.Add({TEXT("the Journal tab on that page"), [&]() { Open.Journal->SetActiveTabForVerification(1); }});
	Steps.Add({TEXT("back to Contracts"), [&]() { Open.Journal->SetActiveTabForVerification(0); }});
	AcUiSettleTests::CheckSteps(*this, *Open.Journal, [&]()
	{
		PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	}, Steps);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
