#include "AcChatDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChatTestFixture.h"
#include "AcUiZBands.h"

#include "AcUiPresentation.h"

#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// ADR 0046 P3-27c: a Chat tab's drag, driven by its tab button's own Slate events as a player's
// drag is. Off every strip the tab's window follows the pointer (a new window, unrecorded, over every
// other window); over Chat's strip its insert bar shows where the tab lands; the release keeps the
// window where it was shown, or moves the tab into the gap.

// Off every strip the dragged tab's window follows the pointer with the grabbed tab under it: a window
// made for the drag that passes the pointer through, paints over every window and is recorded nowhere,
// while the tab stays (dimmed) on Chat's strip. Released, that same window is the tab's window where it
// was shown, back on its HUD row, and the player's drop is recorded as a tear-off always was.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatTabDragFollowsPointerTest,
	"Mattekar.UI.Chat.TabDragFollowsPointer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatTabDragFollowsPointerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatDragTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat drag checks are skipped"));
		return true;
	}
	FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("the Chat window"), Chat))
	{
		return false;
	}
	const FTabGesture Combat(*Chat, 1);
	if (!TestTrue(TEXT("its Combat tab"), Combat.IsValid()))
	{
		return false;
	}
	FAcLayoutProfileStore& Profiles = Fixture.Manager->GetLayoutProfiles();
	FVector2D CombatOrigin = FVector2D::ZeroVector;
	Chat->GetTabScreenOrigin(AcChatTabs::CombatTabId, CombatOrigin);
	const FVector2D Grab = FDragFixture::TabPoint(*Chat, 1, 0.3);
	const FVector2D Off = Grab + FVector2D(400.0, -300.0);
	Combat.Press(Grab);
	Combat.Move(Off);
	UAcChatWidget* Preview = Fixture.Domain->GetTabDragPreview();
	if (!TestNotNull(TEXT("off every strip the tab's window follows the drag"), Preview))
	{
		return false;
	}
	TestTrue(TEXT("a window for the Combat tab, passing the pointer through"), Preview->GetShownTabId() == AcChatTabs::CombatTabId &&
		Preview->GetVisibility() == ESlateVisibility::HitTestInvisible && Preview->IsDragPreview());
	TestTrue(TEXT("the tab is still on Chat's strip, not detached, and no tab window is recorded"),
		!Fixture.Domain->IsTabDetached(AcChatTabs::CombatTabId) && Fixture.Domain->FindTabWindow(AcChatTabs::CombatTabId) == nullptr);
	TestEqual(TEXT("the tab on the strip is dimmed"), FDragFixture::Strip(*Chat)->GetDraggedTabIndex(), 1);
	TestEqual(TEXT("the window paints over every window"), ReadPanelHostZOrder(*Fixture.Viewport.Layer, *Preview),
		AcUiZBands::HostedUmg(AcUiZBands::DraggedPanel));

	Fixture.Paint();
	Preview->NativeTick(Preview->GetCachedGeometry(), 0.0f);
	const FVector2D Later = Off + FVector2D(24.0, 16.0);
	Combat.Move(Later);
	Fixture.Paint();
	const FVector2D ShownTabOrigin = FirstTabOrigin(*Preview);
	const FVector2D Expected = ShownTabOrigin + (Grab - CombatOrigin);
	TestTrue(FString::Printf(TEXT("the grabbed tab stays under the pointer (%s at %s)"), *Expected.ToString(), *Later.ToString()),
		Expected.Equals(Later, 1.5));
	TestTrue(TEXT("and it shows"), Preview->GetRenderOpacity() == 1.0f);
	TestTrue(TEXT("following records nothing"), Profiles.Find(TEXT("Chat.Combat")) == nullptr && !Profiles.HasPendingWrite());

	Combat.Release(Later);
	TestTrue(TEXT("released, the same window is the tab's window"), Fixture.Domain->FindTabWindow(AcChatTabs::CombatTabId) == Preview &&
		Fixture.Domain->IsTabDetached(AcChatTabs::CombatTabId) && Fixture.Domain->GetTabDragPreview() == nullptr);
	TestTrue(TEXT("it takes the pointer again"), !Preview->IsDragPreview() &&
		Preview->GetVisibility() == ESlateVisibility::SelfHitTestInvisible);
	TestEqual(TEXT("back on its HUD row"), ReadPanelHostZOrder(*Fixture.Viewport.Layer, *Preview),
		AcUiZBands::HostedUmg(UAcUiWindowManager::ResolvePanelZ(TEXT("Chat.Combat"), EAcUiPresentSource::FirstParty).Normal));
	TestEqual(TEXT("the strip's dim goes"), FDragFixture::Strip(*Chat)->GetDraggedTabIndex(), INDEX_NONE);
	Fixture.Paint();
	Preview->NativeTick(Preview->GetCachedGeometry(), 0.0f);
	Fixture.Paint();
	TestTrue(FString::Printf(TEXT("it stays where it was shown (%s, shown at %s)"), *FirstTabOrigin(*Preview).ToString(),
		*ShownTabOrigin.ToString()), FirstTabOrigin(*Preview).Equals(ShownTabOrigin, 1.5));
	const FAcLayoutEntry* Entry = Profiles.Find(TEXT("Chat.Combat"));
	TestTrue(TEXT("and the player's drop is recorded: detached, with its place"),
		Fixture.Manager->IsPanelDetached(TEXT("Chat.Combat")) && Entry != nullptr && Entry->bHasAnchor);
	return true;
}

// Released before the window that followed was ever laid out, the tab's window still lands with the
// grabbed tab under the release point, once it has geometry.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatTabDragQuickReleaseTest,
	"Mattekar.UI.Chat.TabDragQuickRelease",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatTabDragQuickReleaseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatDragTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat drag checks are skipped"));
		return true;
	}
	FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("the Chat window"), Chat))
	{
		return false;
	}
	const FTabGesture Combat(*Chat, 1);
	FVector2D CombatOrigin = FVector2D::ZeroVector;
	Chat->GetTabScreenOrigin(AcChatTabs::CombatTabId, CombatOrigin);
	const FVector2D Grab = FDragFixture::TabPoint(*Chat, 1, 0.3);
	const FVector2D Drop = Grab + FVector2D(420.0, -280.0);
	Combat.Press(Grab);
	Combat.Move(Drop);
	UAcChatWidget* Preview = Fixture.Domain->GetTabDragPreview();
	Combat.Release(Drop);
	if (!TestTrue(TEXT("released at once, the window that followed is the tab's window"), Preview != nullptr &&
		Fixture.Domain->FindTabWindow(AcChatTabs::CombatTabId) == Preview))
	{
		return false;
	}
	Fixture.Paint();
	Preview->NativeTick(Preview->GetCachedGeometry(), 0.0f);
	Fixture.Paint();
	const FVector2D Landed = FirstTabOrigin(*Preview) + (Grab - CombatOrigin);
	TestTrue(FString::Printf(TEXT("the grabbed tab is under the release point (%s at %s)"), *Landed.ToString(),
		*Drop.ToString()), Landed.Equals(Drop, 1.5));

	// Released off the strip before any move off it (no window followed): the same place.
	Fixture.Domain->ReattachTab(AcChatTabs::CombatTabId);
	Fixture.Paint();
	const FTabGesture Again(*Chat, 1);
	const FVector2D SecondDrop = Grab + FVector2D(360.0, -240.0);
	Again.Press(Grab);
	Again.Move(FDragFixture::TabPoint(*Chat, 1, 0.9));
	TestNull(TEXT("on the strip no window follows"), Fixture.Domain->GetTabDragPreview());
	Again.Release(SecondDrop);
	UAcChatWidget* Made = Fixture.Domain->FindTabWindow(AcChatTabs::CombatTabId);
	if (!TestNotNull(TEXT("released off it, the tab is its own window"), Made))
	{
		return false;
	}
	Fixture.Paint();
	Made->NativeTick(Made->GetCachedGeometry(), 0.0f);
	Fixture.Paint();
	const FVector2D MadeLanded = FirstTabOrigin(*Made) + (Grab - CombatOrigin);
	TestTrue(FString::Printf(TEXT("with the grabbed tab under the release point (%s at %s)"), *MadeLanded.ToString(),
		*SecondDrop.ToString()), MadeLanded.Equals(SecondDrop, 1.5));
	TestTrue(TEXT("shown and taking the pointer"), Made->GetRenderOpacity() == 1.0f && !Made->IsDragPreview());
	return true;
}

// A drag that loses its capture changes nothing and records nothing. Over Chat's strip the insert bar
// shows the gap (none at the dragged tab's own two gaps) and a release there moves the tab into it; a
// tab's own window's tab returns into the gap it is dropped at. A pushed profile ends a drag.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatTabDragReorderTest,
	"Mattekar.UI.Chat.TabDragReorderAndCancel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatTabDragReorderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatDragTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat drag checks are skipped"));
		return true;
	}
	FDragFixture Fixture;
	UAcChatDomain& Domain = *Fixture.Domain;
	FAcLayoutProfileStore& Profiles = Fixture.Manager->GetLayoutProfiles();
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("the Chat window"), Chat))
	{
		return false;
	}
	const auto Order = [&Fixture]() { return Fixture.Order(); };

	// Cancelled: the window goes and nothing is recorded.
	{
		const FTabGesture Combat(*Chat, 1);
		const FVector2D Grab = FDragFixture::TabPoint(*Chat, 1, 0.5);
		Combat.Press(Grab);
		Combat.Move(Grab + FVector2D(300.0, -300.0));
		UAcChatWidget* Preview = Domain.GetTabDragPreview();
		TestNotNull(TEXT("a drag off the strip shows the tab's window"), Preview);
		Combat.LoseCapture();
		TestTrue(TEXT("a lost capture ends the drag"), !Domain.IsTabDragActive() && Domain.GetTabDragPreview() == nullptr);
		TestTrue(TEXT("its window is gone"), Preview != nullptr && !Preview->IsInViewport());
		TestTrue(TEXT("and nothing changed or was recorded"), !Domain.IsTabDetached(AcChatTabs::CombatTabId) &&
			Profiles.Find(TEXT("Chat.Combat")) == nullptr && !Profiles.HasPendingWrite());
	}

	// Reorder: Combat dropped before Chat.
	{
		const FTabGesture Combat(*Chat, 1);
		const FVector2D Grab = FDragFixture::TabPoint(*Chat, 1, 0.5);
		const FVector2D BeforeChat = FDragFixture::TabPoint(*Chat, 0, 0.1);
		Combat.Press(Grab);
		Combat.Move(BeforeChat);
		TestEqual(TEXT("over the strip the bar shows the gap"), FDragFixture::Strip(*Chat)->GetInsertMarkerIndex(), 0);
		TestNull(TEXT("and no window follows"), Domain.GetTabDragPreview());
		Combat.Release(BeforeChat);
		TestEqual(TEXT("released there, the tab moves into the gap"), Order(),
			TArray<FString>{AcChatTabs::CombatTabId, AcChatTabs::MainTabId});
		TArray<FAcLayoutChatTab> Recorded;
		TestTrue(TEXT("the player's reorder is recorded"), Fixture.Manager->GetChatTabs(Recorded) && Recorded.Num() == 2 &&
			Recorded[0].Id == AcChatTabs::CombatTabId);
		TestEqual(TEXT("and the bar goes"), FDragFixture::Strip(*Chat)->GetInsertMarkerIndex(), INDEX_NONE);
	}
	Fixture.Paint();

	// The dragged tab's own gaps show no bar, and a drop there changes nothing.
	{
		const FTabGesture Second(*Chat, 1);
		const FVector2D Grab = FDragFixture::TabPoint(*Chat, 1, 0.3);
		const FVector2D OwnRight = FDragFixture::TabPoint(*Chat, 1, 0.9);
		Second.Press(Grab);
		Second.Move(OwnRight);
		TestEqual(TEXT("its own gap shows no bar"), FDragFixture::Strip(*Chat)->GetInsertMarkerIndex(), INDEX_NONE);
		Second.Release(OwnRight);
		TestEqual(TEXT("and a drop there changes nothing"), Order(),
			TArray<FString>{AcChatTabs::CombatTabId, AcChatTabs::MainTabId});
	}

	// A window of one tab moves with its tab (P3-27c: its main tab), and dropped on Chat's strip returns
	// into the gap it is dropped at.
	const FString Added = Domain.AddTab();
	TestTrue(TEXT("a third tab pops out"), !Added.IsEmpty() && Domain.DetachTab(Added, nullptr));
	Fixture.Paint();
	UAcChatWidget* AddedWindow = Domain.FindTabWindow(Added);
	if (!TestNotNull(TEXT("its window"), AddedWindow))
	{
		return false;
	}
	Fixture.Paint();
	{
		const FTabGesture Own(*AddedWindow, 0);
		const FVector2D Grab = FDragFixture::TabPoint(*AddedWindow, 0, 0.5);
		const FVector2D Between = FDragFixture::TabPoint(*Chat, 1, 0.1);
		Own.Press(Grab);
		Own.Move(Grab + FVector2D(0.0, 40.0));
		TestNull(TEXT("a tab window's own tab does not make another window: its window moves"), Domain.GetTabDragPreview());
		Own.Move(Between);
		TestEqual(TEXT("over Chat's strip the bar shows the gap"), FDragFixture::Strip(*Chat)->GetInsertMarkerIndex(), 1);
		Own.Release(Between);
		TestTrue(TEXT("dropped there it returns into the gap"), !Domain.IsTabDetached(Added) && Order() ==
			TArray<FString>({AcChatTabs::CombatTabId, Added, AcChatTabs::MainTabId}));
	}
	Fixture.Paint();

	// A pushed profile ends a drag in progress.
	{
		const FTabGesture Tab(*Chat, 1);
		const FVector2D Grab = FDragFixture::TabPoint(*Chat, 1, 0.5);
		Tab.Press(Grab);
		Tab.Move(Grab + FVector2D(300.0, -300.0));
		TestTrue(TEXT("a drag is under way"), Domain.IsTabDragActive() && Domain.GetTabDragPreview() != nullptr);
		FString Message;
		Fixture.Manager->RunLayoutProfileAction(EAcLayoutProfileAction::ResetToGameDefault, 0u, Message);
		TestTrue(TEXT("a profile push cancels it"), !Domain.IsTabDragActive() && Domain.GetTabDragPreview() == nullptr);
		Tab.Release(Grab + FVector2D(300.0, -300.0));
		TestTrue(TEXT("and the release after it detaches nothing"), Domain.GetWindowTabIds(FString()) == Fixture.Order());
	}
	return true;
}

// The room beside Chat's tabs is the world's in Classic, where nothing is drawn there (#7687): the world's press
// and hover (IsPointerOverHud) pass it, while the tabs and the log stay the window's. Elsewhere the panel's ground
// is drawn there, and the whole frame is the window's.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatTabRoomPassesPointerTest,
	"Mattekar.UI.Chat.TabRoomPassesPointer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatTabRoomPassesPointerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatDragTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat pointer checks are skipped"));
		return true;
	}
	const TOptional<EAcUiStyle> PriorStyle = AcUiPresentation::GetUiStyleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetUiStyleOverride(PriorStyle); };
	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Classic);
	FDragFixture Fixture;
	UAcChatWidget* Chat = Fixture.Chat();
	if (!TestNotNull(TEXT("the Chat window"), Chat))
	{
		return false;
	}
	Fixture.Settle(Chat);
	const UAcUiTabStrip* Strip = FDragFixture::Strip(*Chat);
	const int32 Last = Strip != nullptr ? Strip->GetTabCount() - 1 : INDEX_NONE;
	const UWidget* LastTab = Last >= 0 ? Strip->GetTabButton(Last) : nullptr;
	const UWidget* Log = Chat->WidgetTree->FindWidget(TEXT("ChatScroll"));
	if (!TestNotNull(TEXT("Chat's last strip tab"), LastTab) || !TestNotNull(TEXT("Chat's log"), Log))
	{
		return false;
	}
	const auto Points = [LastTab, Log](FVector2D& OutOnTab, FVector2D& OutBeside, FVector2D& OutOnLog)
	{
		const FGeometry& Tab = LastTab->GetCachedGeometry();
		OutOnTab = FVector2D(Tab.LocalToAbsolute(Tab.GetLocalSize() * 0.5));
		OutBeside = FVector2D(Tab.LocalToAbsolute(FVector2D(Tab.GetLocalSize().X + 40.0, Tab.GetLocalSize().Y * 0.5)));
		const FGeometry& LogGeometry = Log->GetCachedGeometry();
		OutOnLog = FVector2D(LogGeometry.LocalToAbsolute(LogGeometry.GetLocalSize() * 0.5));
	};
	FVector2D OnTab;
	FVector2D Beside;
	FVector2D OnLog;
	Points(OnTab, Beside, OnLog);
	FVector2D FrameOrigin;
	FVector2D FrameSize;
	TestTrue(TEXT("the point beside the tabs is inside Chat's frame"), Chat->GetFrameScreenRect(FrameOrigin, FrameSize) &&
		FBox2D(FrameOrigin, FrameOrigin + FrameSize).IsInside(Beside));
	TestTrue(TEXT("Classic: a tab is the window's"), UAcHudPanel::IsPointerOverHud(OnTab));
	TestTrue(TEXT("Classic: the log is the window's"), UAcHudPanel::IsPointerOverHud(OnLog));
	TestFalse(TEXT("Classic: the clear room beside the tabs is the world's"), UAcHudPanel::IsPointerOverHud(Beside));

	AcUiPresentation::SetUiStyleOverride(EAcUiStyle::Mattekar);
	Fixture.Settle(Chat);
	Points(OnTab, Beside, OnLog);
	TestTrue(TEXT("Mattekar: the panel's ground beside the tabs is the window's"), UAcHudPanel::IsPointerOverHud(Beside));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
