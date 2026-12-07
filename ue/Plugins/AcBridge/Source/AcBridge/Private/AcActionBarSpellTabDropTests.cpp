#include "AcActionBarSpellDrop.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcActionBar.h"
#include "AcActionBarDomain.h"
#include "AcBridgeInputWriter.h"
#include "AcHudLayoutTestViewport.h"
#include "AcNotificationsDomain.h"
#include "AcSpellDragOperation.h"
#include "AcUiModel.h"
#include "HAL/PlatformTime.h"
#include "Kit/AcUiKitButton.h"
#include "Kit/AcUiTabStrip.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// #2196 (v119): a spell dropped on another tab's number appends to that tab, as retail's drop on a tab
// button does, and the open tab stays open.

namespace AcActionBarSpellTabDropTests
{
	/** The spell bar with tab 0 open holding {10, 20}, tab 2 holding {30}, tab 7 holding {40}. */
	FAcUiActionBarState Bar()
	{
		FAcUiActionBarState State;
		State.bValid = true;
		State.bSpellsValid = true;
		State.Presentation = EAcUiActionBarPresentation::Spell;
		State.ActiveTab = 0;
		State.Tabs.SetNum(8);
		auto Fill = [&State](int32 Tab, const TArray<int64>& Ids)
		{
			for (const int64 Id : Ids)
			{
				State.Tabs[Tab].Spells.AddDefaulted_GetRef().SpellId = Id;
			}
			State.Tabs[Tab].SourceCount = State.Tabs[Tab].Spells.Num();
		};
		Fill(0, {10, 20});
		Fill(2, {30});
		Fill(7, {40});
		return State;
	}

	UAcSpellDragOperation* Drag(int64 SpellId, EAcSpellDragSource Source = EAcSpellDragSource::Spellbook)
	{
		UAcSpellDragOperation* Operation = NewObject<UAcSpellDragOperation>();
		Operation->SpellId = SpellId;
		Operation->Source = Source;
		Operation->SourceTab = 0;
		Operation->SourceIndex = Source == EAcSpellDragSource::ActionBar ? 1 : INDEX_NONE;
		return Operation;
	}
}

// A learned spell dropped on another tab's number is taken; the open tab's number, a spell the tab already
// holds, a truncated tab, a pending edit, an unlearned spell and a bar that is not the spell bar refuse.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarSpellTabDropVerdictTest,
	"Mattekar.UI.ActionBar.SpellTabDropVerdict",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarSpellTabDropVerdictTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcActionBarSpellTabDropTests;
	const FAcUiActionBarState State = Bar();
	UAcSpellDragOperation* New = Drag(50);
	TestTrue(TEXT("no drag, no verdict"),
		AcActionBarSpellTabDropVerdict(State, 2, nullptr, false, 1) == EAcUiItemSlotDrop::None);
	TestTrue(TEXT("a learned spell on tab 3's number appends there"),
		AcActionBarSpellTabDropVerdict(State, 2, New, false, 1) == EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("an empty tab takes it"),
		AcActionBarSpellTabDropVerdict(State, 5, New, false, 1) == EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("an unknown learned state leaves the bridge to decide"),
		AcActionBarSpellTabDropVerdict(State, 2, New, false, -1) == EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("a spell from the open tab may go to another"),
		AcActionBarSpellTabDropVerdict(State, 2, Drag(20, EAcSpellDragSource::ActionBar), false, 1) ==
		EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("no such tab, no verdict"),
		AcActionBarSpellTabDropVerdict(State, 8, New, false, 1) == EAcUiItemSlotDrop::None);

	TestTrue(TEXT("the open tab's number refuses (a drop on the bar places there)"),
		AcActionBarSpellTabDropVerdict(State, 0, New, false, 1) == EAcUiItemSlotDrop::Reject);
	TestTrue(TEXT("a spell the tab already holds"),
		AcActionBarSpellTabDropVerdict(State, 2, Drag(30), false, 1) == EAcUiItemSlotDrop::Reject);
	TestTrue(TEXT("an unlearned spell"),
		AcActionBarSpellTabDropVerdict(State, 2, New, false, 0) == EAcUiItemSlotDrop::Reject);
	TestTrue(TEXT("while an edit is pending"),
		AcActionBarSpellTabDropVerdict(State, 2, New, true, 1) == EAcUiItemSlotDrop::Reject);
	FAcUiActionBarState Truncated = State;
	Truncated.Tabs[2].SourceCount = 300;
	TestTrue(TEXT("a tab showing fewer spells than it holds"),
		AcActionBarSpellTabDropVerdict(Truncated, 2, New, false, 1) == EAcUiItemSlotDrop::Reject);
	FAcUiActionBarState OtherTruncated = State;
	OtherTruncated.bTruncated = true;
	OtherTruncated.Tabs[0].SourceCount = 300;
	TestTrue(TEXT("another tab's truncation does not block a complete target"),
		AcActionBarSpellTabDropVerdict(OtherTruncated, 2, New, false, 1) == EAcUiItemSlotDrop::Accept);
	FAcUiActionBarState Peace = State;
	Peace.Presentation = EAcUiActionBarPresentation::None;
	TestTrue(TEXT("outside the spell bar"),
		AcActionBarSpellTabDropVerdict(Peace, 2, New, false, 1) == EAcUiItemSlotDrop::Reject);

	TestEqual(TEXT("a duplicate's refusal names the tab, numbered from 1"),
		AcActionBarSpellTabDropRefusal(State, 2, Drag(30), false, 1).ToString(),
		FString(TEXT("Tab 3 already has that spell.")));
	TestTrue(TEXT("the open tab's says to drop on the bar"),
		AcActionBarSpellTabDropRefusal(State, 0, New, false, 1).ToString().Contains(TEXT("bar")));
	TestEqual(TEXT("an unlearned spell's"), AcActionBarSpellTabDropRefusal(State, 2, New, false, 0).ToString(),
		FString(TEXT("You haven't learned that spell.")));
	TestEqual(TEXT("a pending edit's"), AcActionBarSpellTabDropRefusal(State, 2, New, true, 1).ToString(),
		FString(TEXT("Wait for your last change to the spell bar.")));

	TestTrue(TEXT("an append that landed says nothing"),
		AcActionBarSpellTabDropFeedback(AC_SPELL_FAVORITE_RESULT_APPLIED, false).IsEmpty());
	TestEqual(TEXT("the bridge's duplicate answer"),
		AcActionBarSpellTabDropFeedback(AC_SPELL_FAVORITE_RESULT_ALREADY_IN_TAB, false).ToString(),
		FString(TEXT("That tab already has that spell.")));
	TestEqual(TEXT("no answer"), AcActionBarSpellTabDropFeedback(AC_SPELL_FAVORITE_RESULT_NONE, true).ToString(),
		FString(TEXT("The game didn't answer. Try again.")));
	return true;
}

// The bar rings the tab number under a spell drag with its verdict, a drop sends one APPEND_TO_TAB for that
// tab with the tab's count, the open tab stays open, a refusal posts once, and a spell dragged off the open
// tab is taken off it once the append lands.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcActionBarSpellTabDropTest,
	"Mattekar.UI.ActionBar.SpellTabDrop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarSpellTabDropTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcActionBarSpellTabDropTests;
	struct FSent
	{
		uint32 Op = 0u;
		uint32 SpellId = 0u;
		uint32 Tab = 0u;
		uint32 Position = 0u;
		uint32 Count = 0u;
	};
	UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>(GetTransientPackage());
	Domain->SetNotificationsForTesting(Notifications);
	int32 Posted = 0;
	Notifications->OnPosted().AddLambda([&Posted](const FText&) { ++Posted; });
	FAcUiActionBarState Snapshot = Bar();
	Domain->TestActionBar = &Snapshot;
	TArray<FSent> Sent;
	uint32 NextSeq = 2u;
	Domain->TestFavoriteSender = [&Sent, &NextSeq](uint32 Op, uint32 SpellId, uint32 Tab, uint32 Position, uint32 Count,
		uint32 /* SourceTabPlusOne */)
	{
		Sent.Add(FSent{Op, SpellId, Tab, Position, Count});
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

	FHudLayoutTestViewport Viewport;
	UAcActionBarWidget* Widget = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
	if (!TestNotNull(TEXT("an action bar"), Widget))
	{
		return false;
	}
	Widget->TakeWidget();
	ON_SCOPE_EXIT { Widget->ReleaseSlateResources(true); };
	Widget->SetActionBarDomain(Domain);
	Widget->ApplyActionBar(Snapshot);
	UAcUiTabStrip* Tabs = Widget->GetSpellTabStrip();
	if (!TestNotNull(TEXT("the tab numbers"), Tabs))
	{
		return false;
	}
	// The strip makes its tab buttons when its own widget is built.
	Tabs->TakeWidget();
	TestNotNull(TEXT("with a button per tab"), Tabs->GetTabButton(2));

	UAcSpellDragOperation* New = Drag(50);
	Widget->PreviewSpellTabDrop(New, 2);
	const UAcUiKitButton* Third = Cast<UAcUiKitButton>(Tabs->GetTabButton(2));
	TestTrue(TEXT("a drag over tab 3's number rings it Accept"), Tabs->GetDropVerdictTab() == 2 &&
		Tabs->GetTabDropVerdict() == EAcUiItemSlotDrop::Accept && Third &&
		Third->GetDropVerdict() == EAcUiItemSlotDrop::Accept);
	Widget->PreviewSpellTabDrop(New, 0);
	const UAcUiKitButton* First = Cast<UAcUiKitButton>(Tabs->GetTabButton(0));
	TestTrue(TEXT("over the open tab's, Reject, and only there"), Tabs->GetDropVerdictTab() == 0 &&
		First && First->GetDropVerdict() == EAcUiItemSlotDrop::Reject && Third &&
		Third->GetDropVerdict() == EAcUiItemSlotDrop::None);
	Widget->PreviewSpellTabDrop(nullptr, INDEX_NONE);
	TestTrue(TEXT("leaving clears it"), Tabs->GetDropVerdictTab() == INDEX_NONE && First &&
		First->GetDropVerdict() == EAcUiItemSlotDrop::None);

	TestTrue(TEXT("a drop on tab 3's number is taken"),
		Widget->DeliverSpellTabDrop(*New, 2) == EAcUiItemSlotDrop::Accept);
	TestTrue(TEXT("and sends one append for that tab, with its count"), Sent.Num() == 1 &&
		Sent[0].Op == AC_SPELL_FAVORITE_OP_APPEND_TO_TAB && Sent[0].SpellId == 50u && Sent[0].Tab == 2u &&
		Sent[0].Position == 0u && Sent[0].Count == 1u);
	TestEqual(TEXT("the open tab stays open"), Tabs->GetSelectedIndex(), 0);
	TestTrue(TEXT("one request in flight"), Domain->IsFavoriteEditPending());
	TestTrue(TEXT("a second drop waits for it, and says so"),
		Widget->DeliverSpellTabDrop(*Drag(60), 5) == EAcUiItemSlotDrop::Reject && Sent.Num() == 1 && Posted == 1);
	Answer(AC_SPELL_FAVORITE_OP_APPEND_TO_TAB, AC_SPELL_FAVORITE_RESULT_APPLIED);
	TestTrue(TEXT("a landed append says nothing, and sends nothing more"), Posted == 1 && Sent.Num() == 1 &&
		!Domain->IsFavoriteEditPending());

	TestTrue(TEXT("a spell the tab already holds is refused here"),
		Widget->DeliverSpellTabDrop(*Drag(30), 2) == EAcUiItemSlotDrop::Reject);
	const TArray<FAcNotificationLine>& Lines = Notifications->GetStack().GetLines();
	TestTrue(TEXT("nothing sent, one Warning naming the tab"), Sent.Num() == 1 && Posted == 2 &&
		Lines[0].Severity == EAcNotificationSeverity::Warning &&
		Lines[0].Text.ToString() == TEXT("Tab 3 already has that spell."));

	TestTrue(TEXT("tab 8 takes another"), Widget->DeliverSpellTabDrop(*Drag(60), 7) == EAcUiItemSlotDrop::Accept &&
		Sent.Num() == 2 && Sent[1].Tab == 7u && Sent[1].Count == 1u);
	Answer(AC_SPELL_FAVORITE_OP_APPEND_TO_TAB, AC_SPELL_FAVORITE_RESULT_ALREADY_IN_TAB);
	TestTrue(TEXT("the bridge's refusal posts once"), Posted == 3 &&
		Lines[0].Text.ToString() == TEXT("That tab already has that spell."));
	Answer(AC_SPELL_FAVORITE_OP_APPEND_TO_TAB, AC_SPELL_FAVORITE_RESULT_ALREADY_IN_TAB);
	TestEqual(TEXT("once"), Posted, 3);

	// A spell dragged off the open tab moves: appended there, then taken off the open tab.
	UAcSpellDragOperation* FromBar = Drag(20, EAcSpellDragSource::ActionBar);
	TestTrue(TEXT("a bar spell on tab 6's number is taken"),
		Widget->DeliverSpellTabDrop(*FromBar, 5) == EAcUiItemSlotDrop::Accept && Sent.Num() == 3 &&
		Sent[2].Op == AC_SPELL_FAVORITE_OP_APPEND_TO_TAB && Sent[2].Tab == 5u && Sent[2].Count == 0u);
	Answer(AC_SPELL_FAVORITE_OP_APPEND_TO_TAB, AC_SPELL_FAVORITE_RESULT_APPLIED);
	TestTrue(TEXT("once it lands, it leaves the open tab"), Sent.Num() == 4 &&
		Sent[3].Op == AC_SPELL_FAVORITE_OP_REMOVE && Sent[3].SpellId == 20u && Sent[3].Tab == 0u);
	Answer(AC_SPELL_FAVORITE_OP_REMOVE, AC_SPELL_FAVORITE_RESULT_APPLIED);
	UAcSpellDragOperation* Refused = Drag(10, EAcSpellDragSource::ActionBar);
	TestTrue(TEXT("a move the bridge refuses"), Widget->DeliverSpellTabDrop(*Refused, 5) == EAcUiItemSlotDrop::Accept);
	Answer(AC_SPELL_FAVORITE_OP_APPEND_TO_TAB, AC_SPELL_FAVORITE_RESULT_STALE);
	TestTrue(TEXT("keeps the spell where it was"), Sent.Num() == 5 && Posted == 4);
	// A move whose second step cannot be sent says the spell is now on both tabs.
	TestTrue(TEXT("another move"), Widget->DeliverSpellTabDrop(*Drag(10, EAcSpellDragSource::ActionBar), 6) ==
		EAcUiItemSlotDrop::Accept && Sent.Num() == 6);
	Snapshot.Tabs[0].SourceCount = 300;  // the open tab no longer shows all it holds: no removal can be planned
	Answer(AC_SPELL_FAVORITE_OP_APPEND_TO_TAB, AC_SPELL_FAVORITE_RESULT_APPLIED);
	TestTrue(TEXT("a removal it cannot send is said once"), Sent.Num() == 6 && Posted == 5 &&
		Lines[0].Text.ToString() == TEXT("The spell was added to the other tab but is still on this one."));
	Snapshot.Tabs[0].SourceCount = 2;

	FAcUiActionBarState Peace = Snapshot;
	Peace.Presentation = EAcUiActionBarPresentation::None;
	Domain->TestActionBar = &Peace;
	TestFalse(TEXT("outside the spell bar the domain sends nothing"), Domain->RequestAppendToTab(50, 2, false));
	Domain->TestActionBar = &Snapshot;
	TestFalse(TEXT("nor to the open tab"), Domain->RequestAppendToTab(50, 0, false));
	TestEqual(TEXT("nothing more went out"), Sent.Num(), 6);
	return true;
}

#endif
