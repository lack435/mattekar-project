#include "AcChatDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChatTestFixture.h"
#include "AcUiZBands.h"

#include "Components/Button.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"

// ADR 0046 P3-27c: chat windows as tab groups. Every chat window's strip takes tabs; a window's first tab
// is its main tab, which moves the whole window (and, dropped on another window's strip, merges it
// there); a window whose main tab leaves passes to its next tab, which inherits its place and size.

namespace AcChatGroupTests
{
	using AcChatDragTests::FDragFixture;
	using AcChatDragTests::FTabGesture;

	const FAcLayoutChatTab* FindRecorded(const TArray<FAcLayoutChatTab>& Recorded, const FString& Id)
	{
		return Recorded.FindByPredicate([&Id](const FAcLayoutChatTab& Tab) { return Tab.Id == Id; });
	}

	FVector2D AnchorOf(const FDragFixture& Fixture, const FString& TabId)
	{
		const FAcLayoutEntry* Entry = Fixture.Manager->GetLayoutProfiles().Find(UAcChatDomain::TabPanelId(TabId));
		return Entry != nullptr && Entry->bHasAnchor ? Entry->Anchor : FVector2D(-1.0, -1.0);
	}
}

// The profile's windows as read: a tab whose `window` names an earlier detached main tab is docked there
// (its name matched ignoring case); a `window` naming a later tab, a tab not detached or no tab reads as
// the Chat window, even when the tab's own entry is detached; the Chat window keeps a tab.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLayoutProfileChatTabWindowsTest,
	"Mattekar.UI.LayoutProfile.ChatTabWindowsResolve",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLayoutProfileChatTabWindowsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatGroupTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat group checks are skipped"));
		return true;
	}
	{
		FDragFixture Fixture(TEXT(R"("Chat":{"tabs":[{"id":"Main","name":"Chat","filters":["chat"]},)")
			TEXT(R"({"id":"tA","name":"A","filters":[],"window":"Combat"},{"id":"Combat","name":"Combat","filters":["combat"]},)")
			TEXT(R"({"id":"tB","name":"B","filters":[],"window":"combat"},{"id":"tC","name":"C","filters":[],"window":"Gone"},)")
			TEXT(R"({"id":"tD","name":"D","filters":[],"window":"Main"}]},)")
			TEXT(R"("Chat.Combat":{"detached":true,"anchor":[0.4,0.4]},"Chat.tC":{"detached":true,"anchor":[0.6,0.4]})"));
		UAcChatDomain& Domain = *Fixture.Domain;
		TestEqual(TEXT("a window naming a later tab, no tab, or a tab on Chat reads as Chat's"), Domain.GetAttachedTabIds(),
			TArray<FString>({TEXT("Main"), TEXT("tA"), TEXT("tC"), TEXT("tD")}));
		TestEqual(TEXT("a tab naming an earlier detached tab is docked to it"), Domain.GetWindowTabIds(TEXT("Combat")),
			TArray<FString>({TEXT("Combat"), TEXT("tB")}));
		TestTrue(TEXT("in the list's own spelling"), Domain.GetTabWindow(TEXT("tB")).Equals(TEXT("Combat"), ESearchCase::CaseSensitive));
		UAcChatWidget* Combat = Domain.FindTabWindow(TEXT("tB"));
		TestTrue(TEXT("one window, Chat.Combat, shows both"), Combat != nullptr && Combat == Domain.FindTabWindow(TEXT("Combat")) &&
			Combat->GetHudPanelId() == FName(TEXT("Chat.Combat")) && Combat->GetStripTabIds().Num() == 2);
		TestNull(TEXT("a dangling window's own detached entry makes no window"), Domain.FindWindow(TEXT("tC")));
	}
	{
		FDragFixture Fixture(TEXT(R"("Chat":{"tabs":[{"id":"tX","name":"X","filters":[]},{"id":"tY","name":"Y","filters":[],"window":"tX"}]},)")
			TEXT(R"("Chat.tX":{"detached":true})"));
		TestEqual(TEXT("every tab off Chat: the first stays on it, and the tab docked to it with it"),
			Fixture.Domain->GetAttachedTabIds(), TArray<FString>({TEXT("tX"), TEXT("tY")}));
		TestNull(TEXT("and no window opens"), Fixture.Domain->FindWindow(TEXT("tX")));
	}
	return true;
}

// Any window's strip takes a tab: over it the bar shows the gap, and the drop docks the tab there
// (recorded with its `window`). A tab that is not its window's first, dragged off every strip, becomes a
// window of its own, and its old window keeps the rest.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatTabGroupDockTest,
	"Mattekar.UI.Chat.TabGroupDock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatTabGroupDockTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatGroupTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat group checks are skipped"));
		return true;
	}
	FDragFixture Fixture;
	UAcChatDomain& Domain = *Fixture.Domain;
	UAcChatWidget* Chat = Fixture.Chat();
	const FString Added = Domain.AddTab();
	const FVector2D CombatDrop(700.0, 300.0);
	if (!TestTrue(TEXT("Chat, a new tab, and Combat as a window of its own"), Chat != nullptr && !Added.IsEmpty() &&
		Domain.DetachTab(AcChatTabs::CombatTabId, &CombatDrop)))
	{
		return false;
	}
	UAcChatWidget* Combat = Domain.FindTabWindow(AcChatTabs::CombatTabId);
	Fixture.Settle(Combat);
	if (!TestNotNull(TEXT("Combat's window"), Combat))
	{
		return false;
	}

	// The new tab (Chat's second) dropped after Combat on Combat's strip.
	{
		const FTabGesture Tab(*Chat, 1);
		const FVector2D Grab = FDragFixture::TabPoint(*Chat, 1, 0.5);
		const FVector2D AfterCombat = FDragFixture::TabPoint(*Combat, 0, 0.9);
		Tab.Press(Grab);
		Tab.Move(Grab + FVector2D(0.0, -60.0));
		Tab.Move(AfterCombat);
		TestEqual(TEXT("over Combat's strip its bar shows the gap"), FDragFixture::Strip(*Combat)->GetInsertMarkerIndex(), 1);
		TestEqual(TEXT("and Chat's shows none"), FDragFixture::Strip(*Chat)->GetInsertMarkerIndex(), INDEX_NONE);
		TestTrue(TEXT("the tab's window hides"), Domain.GetTabDragPreview() == nullptr ||
			Domain.GetTabDragPreview()->GetRenderOpacity() == 0.0f);
		Tab.Release(AfterCombat);
	}
	TestEqual(TEXT("the drop docks it after Combat"), Domain.GetWindowTabIds(AcChatTabs::CombatTabId),
		TArray<FString>({AcChatTabs::CombatTabId, Added}));
	TestTrue(TEXT("in Combat's own window, which stays"), Domain.FindTabWindow(Added) == Combat && Combat->IsInViewport() &&
		Combat->GetStripTabIds().Num() == 2);
	TestEqual(TEXT("Chat keeps its own tab"), Domain.GetAttachedTabIds(), TArray<FString>{AcChatTabs::MainTabId});
	TArray<FAcLayoutChatTab> Recorded;
	Fixture.Manager->GetChatTabs(Recorded);
	const FAcLayoutChatTab* Docked = FindRecorded(Recorded, Added);
	TestTrue(TEXT("the player's dock is recorded: its window is Combat"), Docked != nullptr && Docked->Window == TEXT("Combat"));
	TestTrue(TEXT("Combat stays a window"), Fixture.Manager->IsPanelDetached(TEXT("Chat.Combat")));
	Fixture.Paint();

	// Dragged out of Combat's window (it is not its first), the tab is a window of its own.
	{
		const FTabGesture Tab(*Combat, 1);
		const FVector2D Grab = FDragFixture::TabPoint(*Combat, 1, 0.5);
		const FVector2D Off(1400.0, 200.0);
		Tab.Press(Grab);
		Tab.Move(Off);
		UAcChatWidget* Preview = Domain.GetTabDragPreview();
		TestTrue(TEXT("off every strip its window follows"), Preview != nullptr && Preview->GetShownTabId() == Added);
		TestTrue(TEXT("while Combat's window stays put"), !Combat->IsDragPreview());
		Tab.Release(Off);
		TestTrue(TEXT("released, it is a window's main tab"), Domain.IsMainTab(Added) && Domain.GetTabWindow(Added) == Added &&
			Domain.FindTabWindow(Added) == Preview);
	}
	TestEqual(TEXT("and Combat's window keeps Combat"), Domain.GetWindowTabIds(AcChatTabs::CombatTabId),
		TArray<FString>{AcChatTabs::CombatTabId});
	Fixture.Manager->GetChatTabs(Recorded);
	Docked = FindRecorded(Recorded, Added);
	TestTrue(TEXT("recorded: no window, its own entry detached"), Docked != nullptr && Docked->Window.IsEmpty() &&
		Fixture.Manager->IsPanelDetached(UAcChatDomain::TabPanelId(Added)));
	return true;
}

// A window whose main tab leaves (removed, or returned to Chat from its menu) passes to its next tab: one
// window, the new main tab's (`Chat.<id>`), where the old one was and at its size, the rest re-pointed to
// it, and its shown tab kept. The player's hand-over is recorded (the new main tab's entry inherits the
// anchor and size); tooling's lasts the session only.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatTabGroupHandOverTest,
	"Mattekar.UI.Chat.TabGroupMainHandOver",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatTabGroupHandOverTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatGroupTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat group checks are skipped"));
		return true;
	}
	const FString Profile = TEXT(R"("Chat":{"tabs":[{"id":"Main","name":"Chat","filters":["chat"]},)")
		TEXT(R"({"id":"Combat","name":"Combat","filters":["combat"]},{"id":"tA","name":"A","filters":["chat"],"window":"Combat"},)")
		TEXT(R"({"id":"tB","name":"B","filters":["chat"],"window":"Combat"}]},)")
		TEXT(R"("Chat.Combat":{"detached":true,"anchor":[0.3,0.4],"size":[500,300]})");
	const FVector2D Anchor(0.3, 0.4);
	const FVector2D Size(500.0, 300.0);

	// Tooling: the session's window passes to tA where it was, and nothing is recorded.
	{
		FDragFixture Fixture(Profile);
		UAcChatDomain& Domain = *Fixture.Domain;
		UAcChatWidget* Old = Domain.FindWindow(AcChatTabs::CombatTabId);
		if (!TestTrue(TEXT("one window of three tabs"), Old != nullptr && Old->GetStripTabIds().Num() == 3))
		{
			return false;
		}
		Fixture.Settle(Old);
		Domain.SelectTab(TEXT("tB"));
		{
			const FAcUiToolingLayoutScope ToolingLayout;
			TestTrue(TEXT("tooling removes the main tab"), Domain.RemoveTab(AcChatTabs::CombatTabId));
		}
		UAcChatWidget* Window = Domain.FindWindow(TEXT("tA"));
		FVector2D SessionAnchor = FVector2D::ZeroVector;
		TestTrue(TEXT("the next tab is the main tab, the other docked to it"), Domain.IsMainTab(TEXT("tA")) &&
			Domain.GetTabWindow(TEXT("tB")) == TEXT("tA") && Domain.GetWindowTabIds(TEXT("tA")).Num() == 2);
		TestTrue(TEXT("its window is Chat.tA, the old one gone"), Window != nullptr &&
			Window->GetHudPanelId() == FName(TEXT("Chat.tA")) && !Old->IsInViewport());
		TestTrue(TEXT("where the old one was, at its size"), Window != nullptr && Window->GetSavedLayoutAnchor(SessionAnchor) &&
			SessionAnchor.Equals(Anchor, 1e-3) && Window->GetDockOwnSize().Equals(Size, 0.5));
		TestEqual(TEXT("still showing the tab it showed"), Domain.GetShownTabId(TEXT("tA")), FString(TEXT("tB")));
		TestNull(TEXT("tooling records no entry for it"), Fixture.Manager->GetLayoutProfiles().Find(TEXT("Chat.tA")));
		TArray<FAcLayoutChatTab> Recorded;
		Fixture.Manager->GetChatTabs(Recorded);
		TestTrue(TEXT("nor the list"), Recorded.Num() == 4 && Fixture.Manager->IsPanelDetached(TEXT("Chat.Combat")));
	}

	// A window with a size but no place of its own (at its authored place) hands its size over alone.
	{
		FDragFixture Fixture(TEXT(R"("Chat":{"tabs":[{"id":"Main","name":"Chat","filters":["chat"]},)")
			TEXT(R"({"id":"Combat","name":"Combat","filters":["combat"]},{"id":"tA","name":"A","filters":["chat"],"window":"Combat"}]},)")
			TEXT(R"("Chat.Combat":{"detached":true,"size":[500,300]})"));
		UAcChatDomain& Domain = *Fixture.Domain;
		FVector2D Placed = FVector2D::ZeroVector;
		UAcChatWidget* Old = Domain.FindWindow(AcChatTabs::CombatTabId);
		if (TestTrue(TEXT("a window of two with no saved place"), Old != nullptr && !Old->GetSavedLayoutAnchor(Placed)))
		{
			TestTrue(TEXT("the player removes its main tab"), Domain.RemoveTab(AcChatTabs::CombatTabId));
			const FAcLayoutEntry* Sized = Fixture.Manager->GetLayoutProfiles().Find(TEXT("Chat.tA"));
			TestTrue(TEXT("the next tab's entry takes the size alone, detached"), Sized != nullptr && !Sized->bHasAnchor &&
				Sized->bHasSize && Sized->Size.Equals(Size, 0.5) && Fixture.Manager->IsPanelDetached(TEXT("Chat.tA")));
			const UAcChatWidget* Window = Domain.FindWindow(TEXT("tA"));
			TestTrue(TEXT("and its window is that size"), Window != nullptr && Window->GetDockOwnSize().Equals(Size, 0.5));
		}
	}

	// The player: removed, then returned; each hand-over is recorded.
	FDragFixture Fixture(Profile);
	UAcChatDomain& Domain = *Fixture.Domain;
	Fixture.Settle(Domain.FindWindow(AcChatTabs::CombatTabId));
	TestTrue(TEXT("the player removes the main tab"), Domain.RemoveTab(AcChatTabs::CombatTabId));
	FAcLayoutProfileStore& Profiles = Fixture.Manager->GetLayoutProfiles();
	const FAcLayoutEntry* Inherited = Profiles.Find(TEXT("Chat.tA"));
	TestTrue(TEXT("the next tab's entry inherits the anchor and size, detached"), Inherited != nullptr &&
		Inherited->bHasAnchor && Inherited->Anchor.Equals(Anchor, 1e-3) && Inherited->bHasSize && Inherited->Size.Equals(Size, 0.5) &&
		Fixture.Manager->IsPanelDetached(TEXT("Chat.tA")));
	TestNull(TEXT("the removed tab's entry goes"), Profiles.Find(TEXT("Chat.Combat")));
	TArray<FAcLayoutChatTab> Recorded;
	Fixture.Manager->GetChatTabs(Recorded);
	const FAcLayoutChatTab* A = FindRecorded(Recorded, TEXT("tA"));
	const FAcLayoutChatTab* B = FindRecorded(Recorded, TEXT("tB"));
	TestTrue(TEXT("the list is re-pointed: the main tab ahead, the other docked to it"), Recorded.Num() == 3 && A != nullptr &&
		B != nullptr && A->Window.IsEmpty() && B->Window == TEXT("tA") && A < B);
	UAcChatWidget* Window = Domain.FindWindow(TEXT("tA"));
	Fixture.Settle(Window);

	// The menu's Return to Chat takes the main tab alone: the window passes to tB.
	if (TestNotNull(TEXT("tA's window"), Window))
	{
		Window->OpenTabMenu(TEXT("tA"), FVector2D(600.0, 400.0));
		UAcUiContextMenu* Menu = Cast<UAcUiContextMenu>(Window->WidgetTree->FindWidget(TEXT("ChatTabMenu")));
		const FAcUiMenuItem* Return = Menu != nullptr ? Menu->GetItems().FindByPredicate([](const FAcUiMenuItem& Item)
		{
			return Item.Payload.Key == FName(TEXT("Return"));
		}) : nullptr;
		if (TestTrue(TEXT("its menu offers Return to Chat"), Return != nullptr && Return->bEnabled))
		{
			const FAcUiPayload Payload = Return->Payload;
			Menu->Close();
			Menu->OnItemChosen().Broadcast(*Menu, Payload);
		}
	}
	TestTrue(TEXT("tA is back on Chat's strip"), Domain.GetAttachedTabIds().Contains(TEXT("tA")) &&
		!Fixture.Manager->IsPanelDetached(TEXT("Chat.tA")));
	const FAcLayoutEntry* Next = Profiles.Find(TEXT("Chat.tB"));
	TestTrue(TEXT("tB's window, in the same place, recorded"), Domain.IsMainTab(TEXT("tB")) && Domain.FindWindow(TEXT("tB")) != nullptr &&
		Next != nullptr && Next->bHasAnchor && Next->Anchor.Equals(Anchor, 1e-3) && Fixture.Manager->IsPanelDetached(TEXT("Chat.tB")));
	return true;
}

// A main tab's drag moves its whole window, the grabbed tab under the pointer and the others with it,
// over every window and recorded only when released. Dropped on another window's strip, the whole window
// merges there (in its order, at the bar) and closes. The Chat window's main tab moves Chat and never
// merges: no bar shows on another strip.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatTabGroupMoveAndMergeTest,
	"Mattekar.UI.Chat.TabGroupMoveAndMerge",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatTabGroupMoveAndMergeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatGroupTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat group checks are skipped"));
		return true;
	}
	FDragFixture Fixture;
	UAcChatDomain& Domain = *Fixture.Domain;
	UAcChatWidget* Chat = Fixture.Chat();
	const FString Other = Domain.AddTab();
	const FString Docked = Domain.AddTab();
	const FVector2D CombatDrop(500.0, 300.0);
	const FVector2D OtherDrop(1200.0, 300.0);
	Domain.DetachTab(AcChatTabs::CombatTabId, &CombatDrop);
	Domain.DetachTab(Other, &OtherDrop);
	Domain.MoveTabToWindow(Docked, AcChatTabs::CombatTabId, 1);
	UAcChatWidget* Combat = Domain.FindWindow(AcChatTabs::CombatTabId);
	UAcChatWidget* OtherWindow = Domain.FindWindow(Other);
	if (!TestTrue(TEXT("Combat's window of two, and another window"), Chat != nullptr && Combat != nullptr &&
		OtherWindow != nullptr && Combat->GetStripTabIds().Num() == 2))
	{
		return false;
	}
	Fixture.Settle(Combat);
	Fixture.Settle(OtherWindow);

	// Moved: the window follows with its first tab under the pointer; recorded on release.
	const FVector2D SavedBefore = AnchorOf(Fixture, AcChatTabs::CombatTabId);
	{
		const FTabGesture Main(*Combat, 0);
		const FVector2D TabOrigin = AcChatDragTests::FirstTabOrigin(*Combat);
		const FVector2D Grab = FDragFixture::TabPoint(*Combat, 0, 0.3);
		const FVector2D Moved = Grab + FVector2D(-120.0, 260.0);
		Main.Press(Grab);
		Main.Move(Grab + FVector2D(-60.0, 130.0));
		TestNull(TEXT("no other window follows"), Domain.GetTabDragPreview());
		TestEqual(TEXT("the window paints over every window"), ReadPanelHostZOrder(*Fixture.Viewport.Layer, *Combat),
			AcUiZBands::HostedUmg(AcUiZBands::DraggedPanel));
		Main.Move(Moved);
		Fixture.Paint();
		const FVector2D Expected = AcChatDragTests::FirstTabOrigin(*Combat) + (Grab - TabOrigin);
		TestTrue(FString::Printf(TEXT("the grabbed tab stays under the pointer (%s at %s)"), *Expected.ToString(), *Moved.ToString()),
			Expected.Equals(Moved, 1.5));
		TestTrue(TEXT("its docked tab goes with it"), Combat->GetStripTabIds().Num() == 2);
		TestTrue(TEXT("following records nothing"), AnchorOf(Fixture, AcChatTabs::CombatTabId).Equals(SavedBefore, 1e-6));
		Main.Release(Moved);
		Fixture.Settle(Combat);
		TestFalse(TEXT("released, the player's move is recorded"), AnchorOf(Fixture, AcChatTabs::CombatTabId).Equals(SavedBefore, 1e-3));
		TestEqual(TEXT("back on its HUD row"), ReadPanelHostZOrder(*Fixture.Viewport.Layer, *Combat),
			AcUiZBands::HostedUmg(UAcUiWindowManager::ResolvePanelZ(TEXT("Chat.Combat"), EAcUiPresentSource::FirstParty).Normal));
	}

	// Merged: dropped after the other window's tab, the whole window lands there and closes.
	{
		const FTabGesture Main(*Combat, 0);
		const FVector2D Grab = FDragFixture::TabPoint(*Combat, 0, 0.3);
		const FVector2D AfterOther = FDragFixture::TabPoint(*OtherWindow, 0, 0.9);
		Main.Press(Grab);
		Main.Move(Grab + FVector2D(40.0, 40.0));
		Main.Move(AfterOther);
		TestEqual(TEXT("over another window's strip its bar shows the gap"), FDragFixture::Strip(*OtherWindow)->GetInsertMarkerIndex(), 1);
		TestEqual(TEXT("and the moving window hides"), Combat->GetRenderOpacity(), 0.0f);
		Main.Release(AfterOther);
	}
	TestEqual(TEXT("the whole window merges there, in its order"), Domain.GetWindowTabIds(Other),
		TArray<FString>({Other, AcChatTabs::CombatTabId, Docked}));
	TestTrue(TEXT("and its window closes"), Domain.FindWindow(AcChatTabs::CombatTabId) == nullptr && !Combat->IsInViewport());
	TArray<FAcLayoutChatTab> Recorded;
	Fixture.Manager->GetChatTabs(Recorded);
	const FAcLayoutChatTab* CombatTab = FindRecorded(Recorded, AcChatTabs::CombatTabId);
	const FAcLayoutChatTab* DockedTab = FindRecorded(Recorded, Docked);
	TestTrue(TEXT("recorded: both docked to the other window, Combat's entry no longer detached"), CombatTab != nullptr &&
		DockedTab != nullptr && CombatTab->Window == Other && DockedTab->Window == Other &&
		!Fixture.Manager->IsPanelDetached(TEXT("Chat.Combat")));
	Fixture.Paint();

	// Chat's main tab moves Chat and never merges.
	{
		const TArray<FString> Before = Domain.GetWindowTabIds(Other);
		const FTabGesture Main(*Chat, 0);
		const FVector2D Grab = FDragFixture::TabPoint(*Chat, 0, 0.3);
		const FVector2D OverOther = FDragFixture::TabPoint(*OtherWindow, 1, 0.5);
		Main.Press(Grab);
		Main.Move(Grab + FVector2D(40.0, -40.0));
		Main.Move(OverOther);
		TestEqual(TEXT("no bar on another window's strip"), FDragFixture::Strip(*OtherWindow)->GetInsertMarkerIndex(), INDEX_NONE);
		TestTrue(TEXT("Chat follows, shown"), Chat->IsDragPreview() && Chat->GetRenderOpacity() == 1.0f);
		Main.Release(OverOther);
		Fixture.Settle(Chat);
		TestEqual(TEXT("nothing merged"), Domain.GetWindowTabIds(Other), Before);
		TestEqual(TEXT("Chat keeps its tab"), Domain.GetAttachedTabIds(), TArray<FString>{AcChatTabs::MainTabId});
		const FAcLayoutEntry* ChatEntry = Fixture.Manager->GetLayoutProfiles().Find(TEXT("Chat"));
		TestTrue(TEXT("and the player's move of Chat is recorded"), ChatEntry != nullptr && ChatEntry->bHasAnchor);
	}
	return true;
}

// Unread per window: a line counts on every tab that shows it and is not the one its window shows, and
// every window's strip shows the counts and the tell alert. A window's close control returns its whole
// group to Chat.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatTabGroupUnreadAndCloseTest,
	"Mattekar.UI.Chat.TabGroupUnreadAndClose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatTabGroupUnreadAndCloseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatGroupTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat group checks are skipped"));
		return true;
	}
	FDragFixture Fixture;
	UAcChatDomain& Domain = *Fixture.Domain;
	const FString Talk = Domain.AddTab();
	Domain.SelectTab(AcChatTabs::MainTabId);
	const FVector2D Drop(700.0, 300.0);
	Domain.DetachTab(AcChatTabs::CombatTabId, &Drop);
	Domain.MoveTabToWindow(Talk, AcChatTabs::CombatTabId);
	UAcChatWidget* Combat = Domain.FindWindow(AcChatTabs::CombatTabId);
	UAcUiTabStrip* Strip = Combat != nullptr ? FDragFixture::Strip(*Combat) : nullptr;
	if (!TestTrue(TEXT("Combat's window holds Combat and a chat tab"), Strip != nullptr &&
		Domain.GetWindowTabIds(AcChatTabs::CombatTabId) == TArray<FString>({AcChatTabs::CombatTabId, Talk})))
	{
		return false;
	}
	TestEqual(TEXT("the window shows its main tab"), Domain.GetShownTabId(AcChatTabs::CombatTabId), FString(AcChatTabs::CombatTabId));

	FAcUiChatMessage Speech;
	Speech.SenderName = TEXT("Ann");
	Speech.Text = TEXT("hail");
	Fixture.Model->OnChatMessage.Broadcast(Speech);
	TestEqual(TEXT("a line counts on the group's tab its window does not show"), Domain.GetUnreadCount(Talk), 1);
	TestEqual(TEXT("and its strip shows it"), Strip->GetTabItemCount(1), 1);
	TestEqual(TEXT("never on Chat's tab on view"), Domain.GetUnreadCount(AcChatTabs::MainTabId), 0);
	Speech.bDirect = true;
	Fixture.Model->OnChatMessage.Broadcast(Speech);
	TestTrue(TEXT("an unread tell marks the group's tab"), Domain.HasTellAlert(Talk) && Strip->IsTabAlerted(1));
	FAcUiCombatHit Hit;
	Hit.bOutgoing = true;
	Hit.Name = TEXT("Drudge");
	Hit.Amount = 5;
	Fixture.Model->OnCombatHit.Broadcast(Hit);
	TestEqual(TEXT("the tab the window shows counts nothing"), Domain.GetUnreadCount(AcChatTabs::CombatTabId), 0);

	Domain.SelectTab(Talk);
	TestTrue(TEXT("showing it clears its count and mark"), Strip->GetTabItemCount(1) == -1 && !Strip->IsTabAlerted(1) &&
		Domain.GetShownTabId(AcChatTabs::CombatTabId) == Talk);
	TestEqual(TEXT("Chat's own tab on view is unchanged"), Domain.GetSelectedTabId(), FString(AcChatTabs::MainTabId));
	// Combat counts nothing by default (#2621): the player turns it on.
	Domain.SetTabCountsUnread(AcChatTabs::CombatTabId, true);
	Fixture.Model->OnCombatHit.Broadcast(Hit);
	TestEqual(TEXT("now a hit counts on Combat"), Strip->GetTabItemCount(0), 1);

	// The window's close control: every tab returns to Chat.
	UButton* Close = Cast<UButton>(Combat->WidgetTree->FindWidget(TEXT("DetachedCloseButton")));
	if (TestNotNull(TEXT("the window's return control"), Close))
	{
		Close->OnClicked.Broadcast();
	}
	TestEqual(TEXT("returns the whole group to Chat"), Domain.GetAttachedTabIds(),
		TArray<FString>({AcChatTabs::MainTabId, AcChatTabs::CombatTabId, Talk}));
	TestTrue(TEXT("its window closes and Combat is no longer detached"), Domain.FindWindow(AcChatTabs::CombatTabId) == nullptr &&
		!Fixture.Manager->IsPanelDetached(TEXT("Chat.Combat")));
	TArray<FAcLayoutChatTab> Recorded;
	Fixture.Manager->GetChatTabs(Recorded);
	const FAcLayoutChatTab* Returned = FindRecorded(Recorded, Talk);
	TestTrue(TEXT("recorded without a window"), Returned != nullptr && Returned->Window.IsEmpty());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
