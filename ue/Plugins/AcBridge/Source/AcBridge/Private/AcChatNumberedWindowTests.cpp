#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcChatTestFixture.h"

#include "Kit/AcUiButton.h"
#include "Misc/App.h"

// #10035: the Toggle Chat Window 1-4 keys in Remastered. Each owns one chat window: it makes the window, hides it and
// shows it again, and the window keeps its number whatever happens to the others. And the Chat window's "+" button.

namespace AcChatNumberedWindowTests
{
	using AcChatDragTests::FDragFixture;

	int32 NumberOf(const FDragFixture& Fixture, const FString& TabId)
	{
		const FAcLayoutChatTab* Tab = Fixture.Domain->FindTab(TabId);
		return Tab != nullptr ? Tab->FloatingWindow : INDEX_NONE;
	}

	FString TabOf(const FDragFixture& Fixture, int32 Number)
	{
		const FAcLayoutChatTab* Tab = Fixture.Domain->FindNumberedTab(Number);
		return Tab != nullptr ? Tab->Id : FString();
	}

	/** The key Number, its window laid out after it. */
	bool Press(const FDragFixture& Fixture, int32 Number)
	{
		const bool bUsed = Fixture.Domain->ToggleNumberedWindow(Number);
		Fixture.Settle(Fixture.Domain->FindTabWindow(TabOf(Fixture, Number)));
		return bUsed;
	}

	bool IsShown(const FDragFixture& Fixture, int32 Number)
	{
		const UAcChatWidget* Window = Fixture.Domain->FindTabWindow(TabOf(Fixture, Number));
		return Window != nullptr && Window->IsInViewport() && !Window->IsElementHidden();
	}

	/** Pushed again as a new login reads it: the saved profile alone decides what the domain then has. */
	void Relog(const FDragFixture& Fixture)
	{
		FAcLocalAccountScope Scope;
		Scope.Token = TEXT("v1-00000000000000c8");
		Scope.bWritable = true;
		Fixture.Domain->OnBridgeLost();
		Fixture.Manager->GetLayoutProfiles().Deactivate();
		Fixture.Manager->ActivateLayoutProfile(Scope, AcChatDragTests::Gid);
		Fixture.Domain->BindForTesting(Fixture.Viewport.World, Fixture.Manager);
		Fixture.Domain->EnsureWindowsForTesting();
		Fixture.Paint();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatNumberedWindowTest,
	"Mattekar.UI.Chat.NumberedWindows", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatNumberedWindowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatNumberedWindowTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the numbered chat window checks are skipped"));
		return true;
	}
	FDragFixture Fixture;
	UAcChatDomain& Domain = *Fixture.Domain;

	// The key makes its window.
	TestTrue(TEXT("Key 2 makes window 2"), Press(Fixture, 2));
	const FString Second = TabOf(Fixture, 2);
	const FAcLayoutChatTab* Made = Domain.FindTab(Second);
	if (!TestNotNull(TEXT("a tab with the number 2"), Made))
	{
		return false;
	}
	TestEqual(TEXT("named for its key"), Made->Name, FString(TEXT("Window 2")));
	TestTrue(TEXT("it shows chat and the plugins' lines for that window, and no other window's"),
		AcChatTabs::Selects(Made->Filters, EAcChatKind::Tell) && AcChatTabs::Selects(Made->Filters, EAcChatKind::PluginFloating2) &&
		!AcChatTabs::Selects(Made->Filters, EAcChatKind::PluginFloating1));
	TestTrue(TEXT("in a window of its own, shown"), Domain.IsMainTab(Second) && IsShown(Fixture, 2));
	TestEqual(TEXT("Chat keeps the tab it shows"), Domain.GetSelectedTabId(), FString(AcChatTabs::MainTabId));

	// A second one stands clear of the first, and of Chat.
	TestTrue(TEXT("Key 1 makes window 1"), Press(Fixture, 1));
	const FString First = TabOf(Fixture, 1);
	const auto RectOf = [](const UAcChatWidget* Window)
	{
		FVector2D Origin = FVector2D::ZeroVector;
		FVector2D Size = FVector2D::ZeroVector;
		if (Window != nullptr)
		{
			Window->GetFrameScreenRect(Origin, Size);
		}
		return FBox2D(Origin + FVector2D(1.0, 1.0), Origin + Size - FVector2D(1.0, 1.0));
	};
	const FBox2D FirstRect = RectOf(Domain.FindTabWindow(First));
	TestFalse(TEXT("window 1 does not stand on window 2"), FirstRect.Intersect(RectOf(Domain.FindTabWindow(Second))));
	TestFalse(TEXT("nor on Chat"), FirstRect.Intersect(RectOf(Fixture.Chat())));

	{
		// Chat at the top left of the screen: there is no room above it, so its new windows stand beside it.
		FDragFixture Top(TEXT(R"("Chat":{"anchor":[0.12,0.12]})"));
		Press(Top, 1);
		const FBox2D Chat = RectOf(Top.Chat());
		const FBox2D Made1 = RectOf(Top.Domain->FindTabWindow(TabOf(Top, 1)));
		TestTrue(TEXT("beside a Chat window at the top of the screen"), Made1.Min.X > Chat.Max.X && !Made1.Intersect(Chat));
	}

	// Hidden, it still takes its lines; shown again, it is where it was.
	TestTrue(TEXT("Key 2 hides window 2"), Press(Fixture, 2) && !IsShown(Fixture, 2));
	TestTrue(TEXT("window 1 stays"), IsShown(Fixture, 1));
	Domain.AddToolingLine(EAcChatKind::PluginFloating2, -1, TEXT("Looted a Pyreal Mote."));
	TestTrue(TEXT("Key 2 shows it again"), Press(Fixture, 2) && IsShown(Fixture, 2));
	TestTrue(TEXT("with the line it got while hidden"),
		Domain.FindTabWindow(Second)->GetShownLogText().Contains(TEXT("Looted a Pyreal Mote.")));
	Press(Fixture, 2);

	// The profile keeps the numbers and the hidden state.
	Relog(Fixture);
	TestEqual(TEXT("After a relog window 1 is the same tab"), TabOf(Fixture, 1), First);
	TestEqual(TEXT("and window 2"), TabOf(Fixture, 2), Second);
	TestTrue(TEXT("Window 1 is shown, window 2 still hidden"), IsShown(Fixture, 1) && !IsShown(Fixture, 2));

	// Window 1 goes: 2 keeps its number, and key 1 makes a new window.
	TestTrue(TEXT("Window 1's tab is removed"), Domain.RemoveTab(First));
	TestEqual(TEXT("Window 2 keeps its number"), TabOf(Fixture, 2), Second);
	TestTrue(TEXT("Key 1 makes another window"), Press(Fixture, 1) && TabOf(Fixture, 1) != First && IsShown(Fixture, 1));

	// Window 1 returned to Chat: its key pops the same tab out again.
	const FString Again = TabOf(Fixture, 1);
	TestTrue(TEXT("Window 1 returns to Chat"), Domain.ReturnWindow(Again) && !Domain.IsTabDetached(Again));
	const int32 TabCount = Domain.GetTabs().Num();
	TestTrue(TEXT("Key 1 makes it a window again"), Press(Fixture, 1) && TabOf(Fixture, 1) == Again && IsShown(Fixture, 1));
	TestEqual(TEXT("with no new tab"), Domain.GetTabs().Num(), TabCount);

	// Two windows merged are one window, and either key works it.
	TestTrue(TEXT("Window 2 docks into window 1"), Domain.MergeWindow(Second, Again));
	TestTrue(TEXT("Key 2 hides the window both are in"), Press(Fixture, 2) && !IsShown(Fixture, 1));
	TestTrue(TEXT("Key 1 shows it, on its own tab"), Press(Fixture, 1) && IsShown(Fixture, 2) &&
		Domain.GetShownTabId(Domain.GetTabWindow(Again)) == Again);

	// No room for another tab: said in chat, and nothing is made.
	while (!Domain.AddTab().IsEmpty())
	{
	}
	const int32 Full = Domain.GetTabs().Num();
	TestTrue(TEXT("Key 3 is used"), Press(Fixture, 3));
	TestEqual(TEXT("but makes no tab"), Domain.GetTabs().Num(), Full);
	TestTrue(TEXT("and Chat says why"), Domain.GetChatLog().GetLines().Num() > 0 &&
		Domain.GetChatLog().GetLines().Last().Line.Contains(TEXT("window 3")));
	return true;
}

// Windows the player popped out themselves answer to the keys too, in an old profile and a new one, and the default tabs
// stay the defaults' while no edit needs the list saved.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatWindowNumberingTest,
	"Mattekar.UI.Chat.WindowNumbering", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatWindowNumberingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatNumberedWindowTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat window number checks are skipped"));
		return true;
	}
	{
		// Before the numbers: two windows, numbered in list order; the tab docked to one has none.
		FDragFixture Fixture(TEXT(R"("Chat":{"tabs":[{"id":"Main","name":"Chat","filters":["chat"]},)")
			TEXT(R"({"id":"tB","name":"B","filters":["chat"]},{"id":"tC","name":"C","filters":[],"window":"tB"},)")
			TEXT(R"({"id":"tA","name":"A","filters":["combat"]}]},)")
			TEXT(R"("Chat.tA":{"detached":true},"Chat.tB":{"detached":true})"));
		TestTrue(TEXT("An old profile's windows are 1 and 2 in list order"), NumberOf(Fixture, TEXT("tB")) == 1 &&
			NumberOf(Fixture, TEXT("tA")) == 2 && NumberOf(Fixture, TEXT("tC")) == 0 && NumberOf(Fixture, TEXT("Main")) == 0);
		TestTrue(TEXT("Key 2 hides A's window"), Press(Fixture, 2) && !IsShown(Fixture, 2) && IsShown(Fixture, 1));
		// B leaves its window to C: B keeps its number in Chat, and C's window gets the next free one.
		TestTrue(TEXT("B returns to Chat"), Fixture.Domain->ReattachTab(TEXT("tB")));
		TestTrue(TEXT("C's window gets a number of its own"), NumberOf(Fixture, TEXT("tB")) == 1 &&
			NumberOf(Fixture, TEXT("tC")) == 3 && NumberOf(Fixture, TEXT("tA")) == 2);
		Relog(Fixture);
		TestTrue(TEXT("and a relog reads the same"), NumberOf(Fixture, TEXT("tB")) == 1 &&
			NumberOf(Fixture, TEXT("tC")) == 3 && NumberOf(Fixture, TEXT("tA")) == 2);
	}
	{
		// A bad or repeated number is no number; the first tab with one keeps it.
		FDragFixture Fixture(TEXT(R"("Chat":{"tabs":[{"id":"Main","name":"Chat","filters":["chat"],"floatingWindow":"two"},)")
			TEXT(R"({"id":"tA","name":"A","filters":[],"floatingWindow":3},{"id":"tB","name":"B","filters":[],"floatingWindow":3},)")
			TEXT(R"({"id":"tC","name":"C","filters":[],"floatingWindow":9}]},)")
			TEXT(R"("Chat.tA":{"detached":true},"Chat.tB":{"detached":true})"));
		TestTrue(TEXT("A keeps 3, B gets a free one, the rest have none"), NumberOf(Fixture, TEXT("tA")) == 3 &&
			NumberOf(Fixture, TEXT("tB")) == 1 && NumberOf(Fixture, TEXT("tC")) == 0 && NumberOf(Fixture, TEXT("Main")) == 0);
	}
	{
		FDragFixture Fixture;
		TestTrue(TEXT("Combat pops out"), Fixture.Domain->DetachTab(AcChatTabs::CombatTabId, nullptr));
		TestEqual(TEXT("as window 1"), NumberOf(Fixture, AcChatTabs::CombatTabId), 1);
		TArray<FAcLayoutChatTab> Saved;
		TestFalse(TEXT("with the default tabs still the defaults'"), Fixture.Manager->GetChatTabs(Saved));
		TestTrue(TEXT("Key 1 hides it"), Press(Fixture, 1) && !IsShown(Fixture, 1));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatWindowPlaceTest,
	"Mattekar.UI.Chat.WindowPlace", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatWindowPlaceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	static constexpr double Gap = 8.0;
	const auto At = [](double X, double Y) { return FBox2D(FVector2D(X, Y), FVector2D(X + 400.0, Y + 300.0)); };
	const FBox2D Screen(FVector2D(0.0, 0.0), FVector2D(1310.0, 800.0));
	const FBox2D Low = At(100.0, 450.0);
	TestEqual(TEXT("Above the window it came from"), AcChatTabs::FindWindowPlace(Screen, Low, Gap, {Low}), FVector2D(100.0, 142.0));
	TestEqual(TEXT("then beside that one"), AcChatTabs::FindWindowPlace(Screen, Low, Gap, {Low, At(100.0, 142.0)}),
		FVector2D(508.0, 142.0));

	// The steps from the window are all taken, and there is room against the screen's edge only.
	const FBox2D Top = At(100.0, 100.0);
	TArray<FBox2D> Taken = {Top, At(508.0, 100.0), At(100.0, 408.0), At(508.0, 408.0)};
	const FVector2D Edge = AcChatTabs::FindWindowPlace(Screen, Top, Gap, Taken);
	const FBox2D Place(Edge, Edge + Top.GetSize());
	TestTrue(TEXT("Room at the screen's edge is found"), Place.Min.X >= 908.0 && Place.Max.X <= Screen.Max.X &&
		Place.Min.Y >= Screen.Min.Y && Place.Max.Y <= Screen.Max.Y);

	const FBox2D Short(FVector2D(0.0, 0.0), FVector2D(800.0, 600.0));
	const FBox2D Middle = At(100.0, 300.0);
	TestEqual(TEXT("Short of a whole step above, it still lines up with the window it came from"),
		AcChatTabs::FindWindowPlace(Short, Middle, Gap, {Middle}), FVector2D(100.0, 0.0));

	Taken.Append({At(910.0, 100.0), At(910.0, 408.0)});
	TestEqual(TEXT("On a full screen it still stands on the screen"), AcChatTabs::FindWindowPlace(Screen, Top, Gap, Taken),
		FVector2D(100.0, 0.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcChatAddButtonTest,
	"Mattekar.UI.Chat.AddButton", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcChatAddButtonTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcChatNumberedWindowTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the chat add button checks are skipped"));
		return true;
	}
	FDragFixture Fixture;
	UAcChatDomain& Domain = *Fixture.Domain;
	UAcUiButton* Add = Cast<UAcUiButton>(Fixture.Chat()->WidgetTree->FindWidget(TEXT("ChatAdd")));
	UAcUiContextMenu* Menu = Cast<UAcUiContextMenu>(Fixture.Chat()->WidgetTree->FindWidget(TEXT("ChatAddMenu")));
	if (!TestTrue(TEXT("Chat has the button and its menu"), Add != nullptr && Menu != nullptr))
	{
		return false;
	}
	TestTrue(TEXT("the button is on view"), Add->IsVisible() && Add->GetCachedGeometry().GetLocalSize().X > 0.0);
	const auto Choose = [&Add, &Menu](const TCHAR* Key)
	{
		Add->OnClicked.Broadcast();
		const FAcUiMenuItem* Item = Menu->GetItems().FindByPredicate([Key](const FAcUiMenuItem& Candidate)
		{
			return Candidate.Payload.Key == Key;
		});
		if (!Menu->IsOpen() || Item == nullptr || !Item->bEnabled)
		{
			return false;
		}
		const FAcUiPayload Payload = Item->Payload;
		Menu->Close();
		Menu->OnItemChosen().Broadcast(*Menu, Payload);
		return true;
	};
	TestTrue(TEXT("New Window makes window 1"), Choose(TEXT("NewWindow")) && IsShown(Fixture, 1));
	Fixture.Settle(Domain.FindTabWindow(TabOf(Fixture, 1)));
	const UAcChatWidget* Window = Domain.FindTabWindow(TabOf(Fixture, 1));
	TestTrue(TEXT("whose own strip has no add button"), Window != nullptr &&
		Window->WidgetTree->FindWidget(TEXT("ChatAdd")) == nullptr);
	const int32 Before = Domain.GetAttachedTabIds().Num();
	TestTrue(TEXT("New Tab adds one to Chat, on view"), Choose(TEXT("NewTab")) &&
		Domain.GetAttachedTabIds().Num() == Before + 1 && Domain.GetSelectedTabId() == Domain.GetAttachedTabIds().Last());
	while (!Domain.AddTab().IsEmpty())
	{
	}
	TestFalse(TEXT("With no room both choices are off"), Choose(TEXT("NewWindow")) || Choose(TEXT("NewTab")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
