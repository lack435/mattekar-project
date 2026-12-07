#include "AcActionBarSpellDrop.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcActionBar.h"
#include "AcActionBarDomain.h"
#include "AcActionBarSlotWidget.h"
#include "AcBridgeInput.h"
#include "AcBridgeInputWriter.h"
#include "AcHudLayoutTestViewport.h"
#include "AcInputActionCatalog.h"
#include "AcNotificationsDomain.h"
#include "AcSpellDragOperation.h"
#include "AcUiModel.h"
#include "Components/ScrollBox.h"
#include "Components/VerticalBox.h"
#include "HAL/PlatformTime.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiTabStrip.h"
#include "InputCoreTypes.h"
#include "AcUiWindowManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// ADR 0035 P1 (#2191): the pure parts of editing the spell bar by drag and drop -- what a drop would do,
// the one edit in flight and its feedback line, the tab stepper and the spell arrows.

namespace AcActionBarSpellDropTests
{
	/** The spell bar on tab ActiveTab, which holds Ids (every favorite shown). */
	FAcUiActionBarState SpellBar(const TArray<int64>& Ids, int32 ActiveTab = 0)
	{
		FAcUiActionBarState Bar;
		Bar.bValid = true;
		Bar.bSpellsValid = true;
		Bar.Presentation = EAcUiActionBarPresentation::Spell;
		Bar.ActiveTab = ActiveTab;
		Bar.Tabs.SetNum(8);
		FAcUiActionBarTab& Tab = Bar.Tabs[ActiveTab];
		for (const int64 Id : Ids)
		{
			Tab.Spells.AddDefaulted_GetRef().SpellId = Id;
		}
		Tab.SourceCount = Ids.Num();
		return Bar;
	}

	UAcSpellDragOperation* Drag(int64 SpellId, EAcSpellDragSource Source = EAcSpellDragSource::Spellbook,
		int32 SourceIndex = INDEX_NONE)
	{
		UAcSpellDragOperation* Operation = NewObject<UAcSpellDragOperation>();
		Operation->SpellId = SpellId;
		Operation->Source = Source;
		Operation->SourceTab = 0;
		Operation->SourceIndex = SourceIndex;
		return Operation;
	}
}

// A learned spell lands anywhere along the bar or past its end; the bar refuses while it is not the
// spell bar, while a tab is truncated or an edit is pending, and for an unlearned spell; a spell dropped
// next to its own place does nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarSpellDropVerdictTest,
	"Mattekar.UI.ActionBar.SpellDropVerdict",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarSpellDropVerdictTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcActionBarSpellDropTests;
	const FAcUiActionBarState Bar = SpellBar({10, 20, 30});
	UAcSpellDragOperation* NewSpell = Drag(50);
	TestTrue(TEXT("no drag, no verdict"),
		AcActionBarSpellDropVerdict(Bar, 0, nullptr, false, 1) == EAcUiItemSlotDrop::None);
	TestTrue(TEXT("a new spell inserts before the first slot"),
		AcActionBarSpellDropVerdict(Bar, 0, NewSpell, false, 1) == EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("or before slot 2"),
		AcActionBarSpellDropVerdict(Bar, 2, NewSpell, false, 1) == EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("and past the last slot appends"),
		AcActionBarSpellDropVerdict(Bar, 3, NewSpell, false, 1) == EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("an index off the bar does nothing"),
		AcActionBarSpellDropVerdict(Bar, 4, NewSpell, false, 1) == EAcUiItemSlotDrop::None);
	TestTrue(TEXT("an unknown learned state leaves the bridge to decide"),
		AcActionBarSpellDropVerdict(Bar, 1, NewSpell, false, -1) == EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("an unlearned spell is refused"),
		AcActionBarSpellDropVerdict(Bar, 1, NewSpell, false, 0) == EAcUiItemSlotDrop::Reject);
	TestTrue(TEXT("so is any drop while an edit is pending"),
		AcActionBarSpellDropVerdict(Bar, 1, NewSpell, true, 1) == EAcUiItemSlotDrop::Reject);

	FAcUiActionBarState Peace = Bar;
	Peace.Presentation = EAcUiActionBarPresentation::None;
	TestTrue(TEXT("outside the spell bar every drop is refused"),
		AcActionBarSpellDropVerdict(Peace, 1, NewSpell, false, 1) == EAcUiItemSlotDrop::Reject);
	FAcUiActionBarState Truncated = Bar;
	Truncated.Tabs[0].SourceCount = 300;
	TestTrue(TEXT("a tab showing fewer spells than it holds is refused (its indexes are not the client's)"),
		AcActionBarSpellDropVerdict(Truncated, 1, NewSpell, false, 1) == EAcUiItemSlotDrop::Reject);

	UAcSpellDragOperation* Second = Drag(20, EAcSpellDragSource::ActionBar, 1);
	TestTrue(TEXT("a bar spell dropped before itself stays put"),
		AcActionBarSpellDropVerdict(Bar, 1, Second, false, 1) == EAcUiItemSlotDrop::None);
	TestTrue(TEXT("or just after itself"),
		AcActionBarSpellDropVerdict(Bar, 2, Second, false, 1) == EAcUiItemSlotDrop::None);
	TestTrue(TEXT("anywhere else it moves"),
		AcActionBarSpellDropVerdict(Bar, 0, Second, false, 1) == EAcUiItemSlotDrop::Accept &&
		AcActionBarSpellDropVerdict(Bar, 3, Second, false, 1) == EAcUiItemSlotDrop::Accept);
	// A refusal the bar makes itself sends nothing, so its feedback line says why.
	TestEqual(TEXT("an unlearned spell's refusal"), AcActionBarSpellDropRefusal(Bar, false, 0).ToString(),
		FString(TEXT("You haven't learned that spell.")));
	TestEqual(TEXT("a pending edit's"), AcActionBarSpellDropRefusal(Bar, true, 1).ToString(),
		FString(TEXT("Wait for your last change to the spell bar.")));
	TestTrue(TEXT("a truncated tab's names the tab"),
		AcActionBarSpellDropRefusal(Truncated, false, 1).ToString().Contains(TEXT("tab")));
	TestFalse(TEXT("outside the spell bar, still a line"), AcActionBarSpellDropRefusal(Peace, false, 1).IsEmpty());

	TestTrue(TEXT("a Magic spell already on the bar is the same move"),
		AcActionBarSpellDropVerdict(Bar, 2, Drag(20), false, 1) == EAcUiItemSlotDrop::None &&
		AcActionBarSpellDropVerdict(Bar, 0, Drag(20), false, 1) == EAcUiItemSlotDrop::Accept);
	return true;
}

// One edit is in flight at a time; only the ack for its own sequence settles it, else the timeout does;
// the feedback line says why an edit did not land, and nothing for one that did.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarFavoriteEditTrackerTest,
	"Mattekar.UI.ActionBar.FavoriteEditInFlight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarFavoriteEditTrackerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcSpellFavoriteEditTracker Edit;
	uint32 Result = 99u;
	bool bTimedOut = true;
	TestFalse(TEXT("nothing pending settles nothing"), Edit.Settle(true, 4u, AC_SPELL_FAVORITE_RESULT_APPLIED, 1.0,
		Result, bTimedOut));
	TestFalse(TEXT("sequence 0 is never an edit"), Edit.Begin(0u, 1.0));
	TestTrue(TEXT("an edit begins"), Edit.Begin(4u, 1.0));
	TestFalse(TEXT("a second waits for the first"), Edit.Begin(6u, 1.1));
	TestEqual(TEXT("the first stays the one in flight"), Edit.GetPendingSeq(), 4u);
	TestFalse(TEXT("an older request's ack does not settle it"),
		Edit.Settle(true, 2u, AC_SPELL_FAVORITE_RESULT_APPLIED, 1.2, Result, bTimedOut));
	TestFalse(TEXT("nor does a torn read"), Edit.Settle(false, 4u, AC_SPELL_FAVORITE_RESULT_APPLIED, 1.2, Result,
		bTimedOut));
	TestTrue(TEXT("its own ack does"), Edit.Settle(true, 4u, AC_SPELL_FAVORITE_RESULT_NOT_LEARNED, 1.3, Result,
		bTimedOut));
	TestTrue(TEXT("with the bridge's answer"), Result == AC_SPELL_FAVORITE_RESULT_NOT_LEARNED && !bTimedOut);
	TestFalse(TEXT("and the next edit may begin"), Edit.IsPending());

	TestTrue(TEXT("another edit begins"), Edit.Begin(6u, 5.0));
	TestFalse(TEXT("unanswered, it waits"), Edit.Settle(false, 0u, 0u,
		5.0 + FAcSpellFavoriteEditTracker::TimeoutSeconds - 0.1, Result, bTimedOut));
	TestTrue(TEXT("until the timeout"), Edit.Settle(false, 0u, 0u, 5.0 + FAcSpellFavoriteEditTracker::TimeoutSeconds,
		Result, bTimedOut));
	TestTrue(TEXT("which says no answer came"), bTimedOut && !Edit.IsPending());

	TestTrue(TEXT("a landed edit says nothing (the bar shows it)"),
		AcActionBarSpellFeedback(AC_SPELL_FAVORITE_RESULT_APPLIED, false).IsEmpty() &&
		AcActionBarSpellFeedback(AC_SPELL_FAVORITE_RESULT_UNCHANGED, false).IsEmpty());
	TestEqual(TEXT("an unlearned spell"), AcActionBarSpellFeedback(AC_SPELL_FAVORITE_RESULT_NOT_LEARNED, false).ToString(),
		FString(TEXT("You haven't learned that spell.")));
	TestEqual(TEXT("a stale bar"), AcActionBarSpellFeedback(AC_SPELL_FAVORITE_RESULT_STALE, false).ToString(),
		FString(TEXT("Your spell bar changed. Try again.")));
	TestEqual(TEXT("no answer"), AcActionBarSpellFeedback(AC_SPELL_FAVORITE_RESULT_NONE, true).ToString(),
		FString(TEXT("The game didn't answer. Try again.")));
	for (uint32 Refusal = AC_SPELL_FAVORITE_RESULT_STALE; Refusal <= AC_SPELL_FAVORITE_RESULT_UNAVAILABLE; ++Refusal)
	{
		if (Refusal != AC_SPELL_FAVORITE_RESULT_UNCHANGED)
		{
			TestFalse(FString::Printf(TEXT("refusal %u says why"), Refusal),
				AcActionBarSpellFeedback(Refusal, false).IsEmpty());
		}
	}
	return true;
}

// P4-3 (#2216): a spell slot's key label is the committed binding of action_bar.<n>: "1" by default, blank
// when unbound or past the ninth slot (only .1 to .9 exist), and a rebind moves the bindings' generation
// so the bar relabels, here onto a slot's tile.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarHotkeyLabelsTest,
	"Mattekar.UI.ActionBar.HotkeyLabels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarHotkeyLabelsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	FAcInputBindingSet Bindings;
	Bindings.ResetToDefaults();
	TestTrue(TEXT("the defaults commit"), Input->ApplyCommittedBindings(Bindings));
	const uint64 Committed = Input->GetCommittedBindingsGeneration();
	TestEqual(TEXT("slot 1 is cast by 1"), Input->GetSlotHotkeyLabel(TEXT("action_bar"), 1).ToString(), FString(TEXT("1")));
	TestEqual(TEXT("item shortcut 1 by its full chord"), Input->GetSlotHotkeyLabel(TEXT("item_shortcut"), 1).ToString(),
		FString(TEXT("Ctrl+1")));
	TestTrue(TEXT("there is no tenth"), Input->GetSlotHotkeyLabel(TEXT("action_bar"), 10).IsEmpty() &&
		Input->GetSlotHotkeyLabel(TEXT("action_bar"), 0).IsEmpty());

	FAcInputChord* Second = Bindings.FindMutable(TEXT("action_bar.2"), EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Primary);
	FAcInputChord* First = Bindings.FindMutable(TEXT("action_bar.1"), EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Primary);
	if (!TestTrue(TEXT("both slots have a keyboard binding"), Second && First))
	{
		return false;
	}
	*Second = FAcInputChord();
	First->Key = EKeys::F9;
	Input->ApplyCommittedBindings(Bindings);
	TestTrue(TEXT("a rebind moves the generation"), Input->GetCommittedBindingsGeneration() != Committed);
	TestTrue(TEXT("an unbound slot is blank"), Input->GetSlotHotkeyLabel(TEXT("action_bar"), 2).IsEmpty());
	const FText Rebound = Input->GetSlotHotkeyLabel(TEXT("action_bar"), 1);
	TestEqual(TEXT("a rebound slot shows its new key"), Rebound.ToString(), EKeys::F9.GetDisplayName().ToString());
	const uint64 Rebind = Input->GetCommittedBindingsGeneration();
	Input->ApplyCommittedBindings(Bindings);
	TestEqual(TEXT("committing the same set again does not"), Input->GetCommittedBindingsGeneration(), Rebind);

	FHudLayoutTestViewport Viewport;
	UAcActionBarSlotWidget* SpellSlot = CreateWidget<UAcActionBarSlotWidget>(Viewport.World,
		UAcActionBarSlotWidget::StaticClass());
	if (!TestNotNull(TEXT("a spell slot"), SpellSlot))
	{
		return false;
	}
	SpellSlot->TakeWidget();
	ON_SCOPE_EXIT { SpellSlot->ReleaseSlateResources(true); };
	SpellSlot->SetHotkeyLabel(Rebound);
	const UAcUiItemSlot* Tile = SpellSlot->GetTile();
	TestTrue(TEXT("its tile is the kit's item slot, and shows the key"), Tile &&
		Tile->GetKeyLabel().ToString() == Rebound.ToString());
	SpellSlot->SetHotkeyLabel(Input->GetSlotHotkeyLabel(TEXT("action_bar"), 2));
	TestTrue(TEXT("and none once unbound"), Tile && Tile->GetKeyLabel().IsEmpty());
	return true;
}

// P4-4 (#2217): the bar has no footer, so a refused drop or edit is one centre-screen Warning (the bar's
// red marker already showed where), and an edit that landed posts nothing (the bar shows it).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarNotificationsTest,
	"Mattekar.UI.ActionBar.Notifications",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarNotificationsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcActionBarSpellDropTests;
	UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>(GetTransientPackage());
	Domain->SetNotificationsForTesting(Notifications);
	int32 Posted = 0;
	Notifications->OnPosted().AddLambda([&Posted](const FText&) { ++Posted; });

	FHudLayoutTestViewport Viewport;
	UAcActionBarWidget* Bar = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
	if (!TestNotNull(TEXT("an action bar"), Bar))
	{
		return false;
	}
	Bar->SetActionBarDomain(Domain);
	// With no spell bar shown, every drop is refused before anything is sent.
	TestTrue(TEXT("a drop the bar refuses"), Bar->DeliverSpellDrop(*Drag(50), 0) == EAcUiItemSlotDrop::Reject);
	const TArray<FAcNotificationLine>& Lines = Notifications->GetStack().GetLines();
	TestTrue(TEXT("posts one Warning, saying why"), Posted == 1 && Lines.Num() == 1 &&
		Lines[0].Severity == EAcNotificationSeverity::Warning && !Lines[0].Text.IsEmpty());

	TestTrue(TEXT("an edit that landed posts nothing"),
		Domain->PostFavoriteOutcome(AC_SPELL_FAVORITE_RESULT_APPLIED, false).IsEmpty() &&
		Domain->PostFavoriteOutcome(AC_SPELL_FAVORITE_RESULT_UNCHANGED, false).IsEmpty() && Posted == 1);
	const FText Refused = Domain->PostFavoriteOutcome(AC_SPELL_FAVORITE_RESULT_NOT_LEARNED, false);
	TestTrue(TEXT("a refused one posts its line once"), Posted == 2 &&
		Lines[0].Text.ToString() == Refused.ToString() && Refused.ToString() == TEXT("You haven't learned that spell."));
	Domain->PostFavoriteOutcome(AC_SPELL_FAVORITE_RESULT_NONE, true);
	TestTrue(TEXT("and no answer says so"), Posted == 3 &&
		Lines[0].Text.ToString() == TEXT("The game didn't answer. Try again."));
	return true;
}

// #2227: the tab numbers are buttons. A click on number N asks the client for tab N - 1 and the bar
// does not switch until a snapshot shows that tab open; one request is in flight at a time; a refusal or
// no answer posts one Warning; outside the spell bar nothing is sent. Retail's tab keys step from the
// open tab with retail's wrap, on retail's default keys.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarSpellTabsTest,
	"Mattekar.UI.ActionBar.SpellTabs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarSpellTabsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcActionBarSpellDropTests;
	UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>(GetTransientPackage());
	Domain->SetNotificationsForTesting(Notifications);
	int32 Posted = 0;
	Notifications->OnPosted().AddLambda([&Posted](const FText&) { ++Posted; });
	FAcUiActionBarState Snapshot = SpellBar({10, 20, 30}, 0);
	Domain->TestActionBar = &Snapshot;
	TArray<uint32> Sent;
	uint32 NextSeq = 2u;
	Domain->TestSpellTabSender = [&Sent, &NextSeq](uint32 Tab)
	{
		Sent.Add(Tab);
		const uint32 Seq = NextSeq;
		NextSeq += 2u;
		return Seq;
	};
	auto Answer = [Domain](uint32 Result, double Now)
	{
		FAcSpellFavoriteAckState Ack;
		Ack.RequestSeq = Domain->FavoriteEdit.GetPendingSeq();
		Ack.Op = AC_SPELL_FAVORITE_OP_SELECT_TAB;
		Ack.Result = Result;
		Domain->SettleFavoriteEdit(true, Ack, Now);
	};

	FHudLayoutTestViewport Viewport;
	UAcActionBarWidget* Bar = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
	if (!TestNotNull(TEXT("an action bar"), Bar))
	{
		return false;
	}
	Bar->TakeWidget();
	ON_SCOPE_EXIT { Bar->ReleaseSlateResources(true); };
	Bar->SetActionBarDomain(Domain);
	Bar->ApplyActionBar(Snapshot);
	UAcUiTabStrip* Tabs = Bar->GetSpellTabStrip();
	if (!TestNotNull(TEXT("the spell bar shows its tab numbers as a strip"), Tabs))
	{
		return false;
	}
	TestEqual(TEXT("one button per retail tab"), Tabs->GetTabCount(), 8);
	TestEqual(TEXT("numbered from 1"), Tabs->GetLabels()[3].ToString(), FString(TEXT("4")));
	TestEqual(TEXT("the open tab is selected"), Tabs->GetSelectedIndex(), 0);

	Tabs->SelectTab(3);
	TestTrue(TEXT("clicking number 4 asks for tab 3"), Sent.Num() == 1 && Sent[0] == 3u);
	TestEqual(TEXT("and the bar does not switch on its own"), Tabs->GetSelectedIndex(), 0);
	TestTrue(TEXT("the request is in flight"), Domain->IsSpellTabSwitchPending());
	Tabs->SelectTab(5);
	TestTrue(TEXT("a second click waits for the first, queued (#2272)"), Sent.Num() == 1 && Domain->QueuedSpellTab == 5);
	Tabs->SelectTab(3);
	TestEqual(TEXT("a click on the tab already on its way takes the queued one back"), Domain->QueuedSpellTab,
		static_cast<int32>(INDEX_NONE));
	Tabs->SelectTab(5);
	Tabs->SelectTab(0);
	TestEqual(TEXT("so does one on the open tab while a switch is on its way"), Domain->QueuedSpellTab,
		static_cast<int32>(INDEX_NONE));
	TestFalse(TEXT("a favorite edit waits too"), Domain->RequestRemoveFavorite(10));

	Answer(AC_SPELL_FAVORITE_RESULT_APPLIED, FPlatformTime::Seconds());
	TestTrue(TEXT("an answered switch says nothing"), Posted == 0 && !Domain->IsSpellTabSwitchPending());
	TestEqual(TEXT("the bar still waits for the snapshot"), Tabs->GetSelectedIndex(), 0);
	Snapshot = SpellBar({40}, 3);
	Bar->ApplyActionBar(Snapshot);
	TestEqual(TEXT("then follows it"), Tabs->GetSelectedIndex(), 3);
	Tabs->SelectTab(3);
	TestEqual(TEXT("the open tab's number sends nothing"), Sent.Num(), 1);
	const UAcActionBarSlotWidget* First = Bar->GetSpellSlot(0);
	TestTrue(TEXT("its slots show the new tab's spells"), First && First->GetDisplayedSpell().SpellId == 40 &&
		Bar->GetSpellSlot(1) == nullptr);
	// A tab with no spells, then one with some. A slot made again under a removed slot's name must be a new
	// object: NewObject over a still-live namesake rebuilds it in place, and live its Slate tree stayed the
	// removed slot's, art frozen (#2227).
	Bar->ApplyActionBar(SpellBar({}, 3));
	Bar->ApplyActionBar(SpellBar({50, 60}, 3));
	const UAcActionBarSlotWidget* Remade = Bar->GetSpellSlot(0);
	TestTrue(TEXT("a slot made again is a new slot"), Remade != nullptr && Remade != First);
	TestTrue(TEXT("showing its spell"), Remade && Remade->GetDisplayedSpell().SpellId == 50);
	Bar->ApplyActionBar(Snapshot);

	Tabs->SelectTab(5);
	TestTrue(TEXT("another tab is asked for"), Sent.Num() == 2 && Sent[1] == 5u);
	Answer(AC_SPELL_FAVORITE_RESULT_STALE, FPlatformTime::Seconds());
	const TArray<FAcNotificationLine>& Lines = Notifications->GetStack().GetLines();
	TestTrue(TEXT("a refusal posts one Warning"), Posted == 1 && Lines.Num() == 1 &&
		Lines[0].Severity == EAcNotificationSeverity::Warning &&
		Lines[0].Text.ToString() == TEXT("Spell tabs change only in magic stance."));
	Answer(AC_SPELL_FAVORITE_RESULT_STALE, FPlatformTime::Seconds());
	TestEqual(TEXT("once"), Posted, 1);
	TestEqual(TEXT("and the bar stays on the open tab"), Tabs->GetSelectedIndex(), 3);

	TestTrue(TEXT("a key asks too"), Domain->RequestSelectSpellTab(
		AcActionBarSpellTabTarget(Snapshot.ActiveTab, Snapshot.Tabs.Num(), EAcSpellTabStep::Next)) &&
		Sent.Last() == 4u);
	Domain->SettleFavoriteEdit(false, FAcSpellFavoriteAckState(),
		FPlatformTime::Seconds() + FAcSpellFavoriteEditTracker::TimeoutSeconds + 1.0);
	TestTrue(TEXT("no answer posts once"), Posted == 2 &&
		Lines[0].Text.ToString() == TEXT("The game didn't answer. Try again."));

	TestFalse(TEXT("a tab past the eighth is never asked for"), Domain->RequestSelectSpellTab(8));
	FAcUiActionBarState Peace = Snapshot;
	Peace.Presentation = EAcUiActionBarPresentation::None;
	Domain->TestActionBar = &Peace;
	TestFalse(TEXT("outside the spell bar nothing is sent (retail's keys do nothing there)"),
		Domain->RequestSelectSpellTab(1));
	TestEqual(TEXT("nothing more went out"), Sent.Num(), 3);

	TestEqual(TEXT("next wraps from the last tab"), AcActionBarSpellTabTarget(7, 8, EAcSpellTabStep::Next), 0);
	TestEqual(TEXT("previous from the first"), AcActionBarSpellTabTarget(0, 8, EAcSpellTabStep::Previous), 7);
	TestEqual(TEXT("first"), AcActionBarSpellTabTarget(5, 8, EAcSpellTabStep::First), 0);
	TestEqual(TEXT("last"), AcActionBarSpellTabTarget(2, 8, EAcSpellTabStep::Last), 7);
	TestEqual(TEXT("no open tab, no step"), AcActionBarSpellTabTarget(INDEX_NONE, 8, EAcSpellTabStep::Next), INDEX_NONE);

	FAcInputBindingSet Bindings;
	Bindings.ResetToDefaults();
	auto Primary = [&Bindings](const TCHAR* Id)
	{
		const FAcInputChord* Chord = Bindings.Find(Id, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary);
		return Chord != nullptr ? Chord->ToDisplayString() : FString();
	};
	auto Bare = [](const FKey& Key)
	{
		FAcInputChord Chord;
		Chord.Key = Key;
		return Chord.ToDisplayString();
	};
	TestEqual(TEXT("previous tab is Insert, as retail's"), Primary(TEXT("spell_tab.previous")), Bare(EKeys::Insert));
	TestEqual(TEXT("next tab Page Up"), Primary(TEXT("spell_tab.next")), Bare(EKeys::PageUp));
	TestTrue(TEXT("first and last are those with Ctrl"), Primary(TEXT("spell_tab.first")).StartsWith(TEXT("Ctrl+")) &&
		Primary(TEXT("spell_tab.last")).StartsWith(TEXT("Ctrl+")));
	FString CatalogError;
	TestTrue(TEXT("the catalog stays valid"), AcInputActionCatalog::ValidateCatalog(CatalogError));
	TestFalse(TEXT("and the defaults conflict with nothing"), Bindings.ValidateAndRepair());
	return true;
}

// #2272: a tab click while a request is in flight is no longer dropped. It is queued one deep (the newest
// click wins) and sent once the request settles, still one request in flight; it waits behind a move's
// second step, and a lost bridge forgets it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarTabQueueTest,
	"Mattekar.UI.ActionBar.TabClickDuringEdit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarTabQueueTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcActionBarSpellDropTests;
	UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>(GetTransientPackage());
	Domain->SetNotificationsForTesting(Notifications);
	int32 Posted = 0;
	Notifications->OnPosted().AddLambda([&Posted](const FText&) { ++Posted; });
	FAcUiActionBarState Snapshot = SpellBar({10, 20, 30}, 0);
	Snapshot.Tabs[2].Spells.AddDefaulted_GetRef().SpellId = 40;
	Snapshot.Tabs[2].SourceCount = 1;
	Domain->TestActionBar = &Snapshot;
	TArray<FString> Sent;
	uint32 NextSeq = 2u;
	Domain->TestSpellTabSender = [&Sent, &NextSeq](uint32 Tab)
	{
		Sent.Add(FString::Printf(TEXT("tab %u"), Tab));
		const uint32 Seq = NextSeq;
		NextSeq += 2u;
		return Seq;
	};
	Domain->TestFavoriteSender = [&Sent, &NextSeq](uint32 Op, uint32 SpellId, uint32 Tab, uint32 Position, uint32 Count,
		uint32 /* SourceTabPlusOne */)
	{
		(void)Position;
		(void)Count;
		Sent.Add(FString::Printf(TEXT("op %u spell %u tab %u"), Op, SpellId, Tab));
		const uint32 Seq = NextSeq;
		NextSeq += 2u;
		return Seq;
	};
	auto Answer = [Domain](uint32 Op, uint32 Result)
	{
		FAcSpellFavoriteAckState Ack;
		Ack.RequestSeq = Domain->FavoriteEdit.GetPendingSeq();
		Ack.Op = Op;
		Ack.Result = Result;
		Domain->SettleFavoriteEdit(true, Ack, FPlatformTime::Seconds());
	};

	// A favorite edit in flight; two tab clicks meanwhile: nothing goes, the newest is kept.
	TestTrue(TEXT("an edit goes out"), Domain->RequestRemoveFavorite(20) && Sent.Num() == 1);
	TestFalse(TEXT("a tab click during it sends nothing now"), Domain->RequestSelectSpellTab(3));
	TestFalse(TEXT("nor does a second"), Domain->RequestSelectSpellTab(5));
	TestTrue(TEXT("one request in flight, the newest click queued"), Sent.Num() == 1 && Domain->QueuedSpellTab == 5);
	Answer(AC_SPELL_FAVORITE_OP_REMOVE, AC_SPELL_FAVORITE_RESULT_APPLIED);
	TestTrue(TEXT("once the edit settles, the queued tab goes"), Sent.Num() == 2 && Sent[1] == TEXT("tab 5") &&
		Domain->IsSpellTabSwitchPending() && Domain->QueuedSpellTab == INDEX_NONE);
	TestEqual(TEXT("silently"), Posted, 0);
	Answer(AC_SPELL_FAVORITE_OP_SELECT_TAB, AC_SPELL_FAVORITE_RESULT_APPLIED);
	TestEqual(TEXT("and nothing more"), Sent.Num(), 2);

	// A click back on the open tab while a tab is queued takes the queued one back.
	TestTrue(TEXT("another edit"), Domain->RequestRemoveFavorite(30) && Sent.Num() == 3);
	Domain->RequestSelectSpellTab(4);
	Domain->RequestSelectSpellTab(0);
	TestEqual(TEXT("the open tab's click clears the queue"), Domain->QueuedSpellTab, static_cast<int32>(INDEX_NONE));
	Answer(AC_SPELL_FAVORITE_OP_REMOVE, AC_SPELL_FAVORITE_RESULT_APPLIED);
	TestEqual(TEXT("so nothing goes"), Sent.Num(), 3);

	// A move to another tab is two requests; a click during the first waits for the second as well.
	TestTrue(TEXT("a move's append"), Domain->RequestAppendToTab(10, 2, true) && Sent.Num() == 4);
	Domain->RequestSelectSpellTab(6);
	Answer(AC_SPELL_FAVORITE_OP_APPEND_TO_TAB, AC_SPELL_FAVORITE_RESULT_APPLIED);
	TestTrue(TEXT("its removal goes next, the click still queued"), Sent.Num() == 5 &&
		Sent[4].StartsWith(TEXT("op 2 ")) && Domain->QueuedSpellTab == 6);
	Answer(AC_SPELL_FAVORITE_OP_REMOVE, AC_SPELL_FAVORITE_RESULT_APPLIED);
	TestTrue(TEXT("then the tab"), Sent.Num() == 6 && Sent[5] == TEXT("tab 6"));
	Answer(AC_SPELL_FAVORITE_OP_SELECT_TAB, AC_SPELL_FAVORITE_RESULT_APPLIED);

	// A refused or unanswered request still sends the queued tab after its one Warning.
	TestTrue(TEXT("an edit the game refuses"), Domain->RequestRemoveFavorite(30) && Sent.Num() == 7);
	Domain->RequestSelectSpellTab(1);
	Answer(AC_SPELL_FAVORITE_OP_REMOVE, AC_SPELL_FAVORITE_RESULT_STALE);
	TestTrue(TEXT("one Warning, then the tab"), Posted == 1 && Sent.Num() == 8 && Sent[7] == TEXT("tab 1"));
	Answer(AC_SPELL_FAVORITE_OP_SELECT_TAB, AC_SPELL_FAVORITE_RESULT_APPLIED);

	// A lost bridge forgets the queued click.
	TestTrue(TEXT("one more edit"), Domain->RequestRemoveFavorite(30) && Sent.Num() == 9);
	Domain->RequestSelectSpellTab(7);
	Domain->OnBridgeLost();
	TestTrue(TEXT("nothing pending or queued after the bridge goes"), !Domain->IsFavoriteEditPending() &&
		Domain->QueuedSpellTab == INDEX_NONE);
	return true;
}

// #2528 S2: a bar narrower than the tab strip steps its tabs by a compact "< n >" stepper. Its arrows are kit buttons on
// the tab keys' own path (StepSpellTab): they wrap as retail's GetNextTabID / GetPrevTabID do, share the one request in
// flight and its queue, send nothing outside magic stance (where the spell pane, stepper and all, is not shown), and
// name the key that does the same in their tooltips.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarTabArrowsTest,
	"Mattekar.UI.ActionBar.CompactTabStepper",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarTabArrowsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcActionBarSpellDropTests;
	UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>(GetTransientPackage());
	Domain->SetNotificationsForTesting(Notifications);
	FAcUiActionBarState Snapshot = SpellBar({10, 20}, 0);
	Domain->TestActionBar = &Snapshot;
	TArray<uint32> Sent;
	uint32 NextSeq = 2u;
	Domain->TestSpellTabSender = [&Sent, &NextSeq](uint32 Tab)
	{
		Sent.Add(Tab);
		const uint32 Seq = NextSeq;
		NextSeq += 2u;
		return Seq;
	};
	auto Answer = [Domain]()
	{
		FAcSpellFavoriteAckState Ack;
		Ack.RequestSeq = Domain->FavoriteEdit.GetPendingSeq();
		Ack.Op = AC_SPELL_FAVORITE_OP_SELECT_TAB;
		Ack.Result = AC_SPELL_FAVORITE_RESULT_APPLIED;
		Domain->SettleFavoriteEdit(true, Ack, FPlatformTime::Seconds());
	};

	FHudLayoutTestViewport Viewport;
	UAcActionBarWidget* Bar = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
	if (!TestNotNull(TEXT("an action bar"), Bar))
	{
		return false;
	}
	Bar->TakeWidget();
	ON_SCOPE_EXIT { Bar->ReleaseSlateResources(true); };
	Bar->SetActionBarDomain(Domain);
	Bar->ApplyActionBar(Snapshot);
	// #2528 S2: the tab arrows are the compact stepper's, on a bar narrower than the tab strip (an edge bar).
	Bar->PreviewGridForTooling(FIntPoint(1, 4), true);
	TestTrue(TEXT("an edge bar's header is the compact tab stepper"), Bar->IsCompactTabStepper());
	UAcUiButton* Previous = Bar->GetPreviousTabButton();
	UAcUiButton* Next = Bar->GetNextTabButton();
	if (!TestTrue(TEXT("the bar has both tab arrows"), Previous && Next))
	{
		return false;
	}
	TestTrue(TEXT("shown in the stepper"), Previous->GetVisibility() == ESlateVisibility::Visible &&
		Previous->GetParent() && Previous->GetParent()->GetParent());
	TestEqual(TEXT("named for tooling"), Previous->GetFName(), FName(TEXT("ActionBarPreviousTab")));
	TestEqual(TEXT("both"), Next->GetFName(), FName(TEXT("ActionBarNextTab")));
	TestTrue(TEXT("kit Compact buttons"), Previous->GetRole() == EAcUiButtonRole::Compact &&
		Next->GetRole() == EAcUiButtonRole::Compact);
	TestTrue(TEXT("on while a tab is open"), Previous->GetIsEnabled() && Next->GetIsEnabled());

	Previous->OnClicked.Broadcast();
	TestTrue(TEXT("previous from the first tab wraps to the last, as retail's"), Sent.Num() == 1 && Sent[0] == 7u);
	TestTrue(TEXT("through the tab request"), Domain->IsSpellTabSwitchPending());
	Answer();
	Snapshot = SpellBar({30}, 7);
	Bar->ApplyActionBar(Snapshot);
	Next->OnClicked.Broadcast();
	TestTrue(TEXT("next from the last wraps to the first"), Sent.Num() == 2 && Sent[1] == 0u);
	Answer();
	Snapshot = SpellBar({10, 20}, 3);
	Bar->ApplyActionBar(Snapshot);
	Next->OnClicked.Broadcast();
	TestTrue(TEXT("next steps one on"), Sent.Num() == 3 && Sent[2] == 4u);
	Previous->OnClicked.Broadcast();
	TestTrue(TEXT("a click while it is on its way waits in the tab queue, as a key's does (#2272)"),
		Sent.Num() == 3 && Domain->QueuedSpellTab == 2);
	Answer();
	TestTrue(TEXT("and goes once the first settles"), Sent.Num() == 4 && Sent[3] == 2u);
	Answer();

	// The tooltip names the action and the key that does the same, from the committed bindings.
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	FAcInputBindingSet Bindings;
	Bindings.ResetToDefaults();
	Input->ApplyCommittedBindings(Bindings);
	const FString PreviousKey = Input->GetCommittedActionDisplayString(TEXT("spell_tab.previous"));
	const FString NextKey = Input->GetCommittedActionDisplayString(TEXT("spell_tab.next"));
	TestTrue(TEXT("both keys are bound by default"), !PreviousKey.IsEmpty() && !NextKey.IsEmpty());
	Bar->SetTabStepKeyLabels(FText::FromString(PreviousKey), FText::FromString(NextKey));
	TestEqual(TEXT("the previous arrow names its key"), Previous->GetTooltipText().ToString(),
		FString::Printf(TEXT("Previous tab (%s)"), *PreviousKey));
	TestEqual(TEXT("the next arrow its own"), Next->GetTooltipText().ToString(),
		FString::Printf(TEXT("Next tab (%s)"), *NextKey));
	Bar->SetTabStepKeyLabels(FText::GetEmpty(), FText::FromString(NextKey));
	TestEqual(TEXT("an unbound key leaves the action alone"), Previous->GetTooltipText().ToString(),
		FString(TEXT("Previous tab")));

	// Out of magic stance the spell pane is not shown, and nothing would be sent.
	FAcUiActionBarState Peace = Snapshot;
	Peace.Presentation = EAcUiActionBarPresentation::None;
	Domain->TestActionBar = &Peace;
	Bar->ApplyActionBar(Peace);
	TestTrue(TEXT("out of magic stance the arrows are not shown"), Bar->SpellPane &&
		Bar->SpellPane->GetVisibility() == ESlateVisibility::Collapsed);
	Next->OnClicked.Broadcast();
	TestEqual(TEXT("and a click sends nothing"), Sent.Num(), 4);

	// No open tab: nothing to step from, so both are off.
	FAcUiActionBarState NoTab = Snapshot;
	NoTab.ActiveTab = INDEX_NONE;
	Domain->TestActionBar = &NoTab;
	Bar->ApplyActionBar(NoTab);
	TestTrue(TEXT("without an open tab both are off"), !Previous->GetIsEnabled() && !Next->GetIsEnabled());
	return true;
}

// #2536 (review 28): the spell arrows select the spell before or after the selected one on the open tab, as a click on
// its slot does, wrapping at either end as retail's spell-selection step does (none selected: the first), and never
// switch tabs; the newly selected spell is scrolled into view. An empty tab has nothing to select, so both are off.
// #2588 (review 29): on a block they step in reading order, across the row and then the next, whatever the fill.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarSpellArrowsTest,
	"Mattekar.UI.ActionBar.SpellArrows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarSpellArrowsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcActionBarSpellDropTests;
	UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	TArray<int64> Ids;
	for (int64 Id = 100; Id < 120; ++Id)
	{
		Ids.Add(Id);
	}
	FAcUiActionBarState Snapshot = SpellBar(Ids, 2);
	Snapshot.Tabs[2].SelectedSpellId = 100;
	Domain->TestActionBar = &Snapshot;
	TArray<int64> Selected;
	Domain->TestSpellSelectionSender = [&Selected](int64 SpellId)
	{
		Selected.Add(SpellId);
		return true;
	};
	TArray<uint32> TabsSent;
	Domain->TestSpellTabSender = [&TabsSent](uint32 Tab)
	{
		TabsSent.Add(Tab);
		return 2u;
	};
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted bar is not scrolled"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcActionBarWidget* Bar = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
	if (!TestNotNull(TEXT("an action bar"), Bar))
	{
		return false;
	}
	ON_SCOPE_EXIT { Bar->RemoveFromParent(); };
	Manager->Present(Bar);
	Bar->SetActionBarDomain(Domain);
	Bar->ApplyActionBar(Snapshot);
	const auto Paint = [&Viewport]()
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}
	};
	Paint();
	UAcUiButton* Previous = Bar->GetPreviousSpellButton();
	UAcUiButton* Next = Bar->GetNextSpellButton();
	if (!TestTrue(TEXT("the bar has both spell arrows"), Previous && Next))
	{
		return false;
	}
	TestEqual(TEXT("named for tooling"), Previous->GetFName(), FName(TEXT("ActionBarPreviousSpell")));
	TestEqual(TEXT("both"), Next->GetFName(), FName(TEXT("ActionBarNextSpell")));
	TestEqual(TEXT("the tooltip names the action"), Previous->GetTooltipText().ToString(), FString(TEXT("Previous spell")));
	TestEqual(TEXT("both of them"), Next->GetTooltipText().ToString(), FString(TEXT("Next spell")));
	TestTrue(TEXT("on while the tab has spells"), Previous->GetIsEnabled() && Next->GetIsEnabled());

	Previous->OnClicked.Broadcast();
	TestTrue(TEXT("previous from the first spell selects the last"), Selected.Num() == 1 && Selected[0] == 119);
	TestTrue(TEXT("and never switches tabs"), TabsSent.IsEmpty());
	TestTrue(TEXT("the last spell is scrolled into view"), Bar->SpellScroll &&
		FMath::IsNearlyEqual(Bar->SpellScroll->GetScrollOffset(), static_cast<float>((20 - 12) * 54), 0.5f));
	Snapshot.Tabs[2].SelectedSpellId = 119;
	Bar->ApplyActionBar(Snapshot);
	Next->OnClicked.Broadcast();
	TestTrue(TEXT("next from the last wraps to the first"), Selected.Num() == 2 && Selected[1] == 100);
	TestTrue(TEXT("scrolled back to the start"), FMath::IsNearlyEqual(Bar->SpellScroll->GetScrollOffset(), 0.0f, 0.5f));
	Snapshot.Tabs[2].SelectedSpellId = 0;
	Bar->ApplyActionBar(Snapshot);
	Next->OnClicked.Broadcast();
	TestTrue(TEXT("with none selected, the first"), Selected.Num() == 3 && Selected[2] == 100);
	TestTrue(TEXT("still no tab request"), TabsSent.IsEmpty());

	// #2588: sideways, 3x2, twenty spells in ten columns: the arrows read across the row (every column, the seven
	// scrolled out too), then the next row's first, never down a column.
	Bar->PreviewGridForTooling(FIntPoint(3, 2), false);
	Snapshot.Tabs[2].SelectedSpellId = 104;
	Bar->ApplyActionBar(Snapshot);
	Paint();
	Next->OnClicked.Broadcast();
	TestTrue(TEXT("sideways: the next spell across the row, not the one under it"), Selected.Num() == 4 && Selected[3] == 106);
	TestTrue(FString::Printf(TEXT("its column is scrolled into view (%.1f)"), Bar->SpellScroll->GetScrollOffset()),
		FMath::IsNearlyEqual(Bar->SpellScroll->GetScrollOffset(), static_cast<float>(54), 0.5f));
	Snapshot.Tabs[2].SelectedSpellId = 118;
	Bar->ApplyActionBar(Snapshot);
	Next->OnClicked.Broadcast();
	TestTrue(TEXT("sideways: the row's end goes to the next row's first"), Selected.Num() == 5 && Selected[4] == 101);
	TestTrue(TEXT("scrolled back to its column"), FMath::IsNearlyEqual(Bar->SpellScroll->GetScrollOffset(), 0.0f, 0.5f));
	Snapshot.Tabs[2].SelectedSpellId = 101;
	Bar->ApplyActionBar(Snapshot);
	Previous->OnClicked.Broadcast();
	TestTrue(TEXT("sideways: back to the row above's last"), Selected.Num() == 6 && Selected[5] == 118);
	TestTrue(FString::Printf(TEXT("the last column is scrolled into view (%.1f)"), Bar->SpellScroll->GetScrollOffset()),
		FMath::IsNearlyEqual(Bar->SpellScroll->GetScrollOffset(), static_cast<float>((10 - 3) * 54), 0.5f));

	// Up and down, three columns: the twelfth spell is row 4, scrolled down into the two rows shown.
	Bar->PreviewGridForTooling(FIntPoint(3, 2), true);
	Snapshot.Tabs[2].SelectedSpellId = 110;
	Bar->ApplyActionBar(Snapshot);
	Paint();
	Next->OnClicked.Broadcast();
	TestTrue(TEXT("up and down: the next spell"), Selected.Num() == 7 && Selected[6] == 111);
	TestTrue(FString::Printf(TEXT("its row is scrolled into view (%.1f)"), Bar->SpellScroll->GetScrollOffset()),
		FMath::IsNearlyEqual(Bar->SpellScroll->GetScrollOffset(), static_cast<float>(2 * 54), 0.5f));
	Bar->ClearGridPreview();

	Snapshot = SpellBar({}, 2);
	Domain->TestActionBar = &Snapshot;
	Bar->ApplyActionBar(Snapshot);
	TestTrue(TEXT("an empty tab: both are off"), !Previous->GetIsEnabled() && !Next->GetIsEnabled());
	return true;
}

#endif
