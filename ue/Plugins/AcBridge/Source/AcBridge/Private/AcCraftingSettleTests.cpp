#include "AcCraftingWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCraftingWidgetTestFixture.h"
#include "AcUiSettleTestHelpers.h"

#include "Misc/App.h"
#include "Misc/AutomationTest.h"

// #2475: the salvage window lays out on its first paint, opened empty and as items stage, the list clears and
// results come in (the footer, then the earlier result's line above it).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSettleCraftingTest,
	"Mattekar.UI.Settle.Crafting",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSettleCraftingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted settle checks are skipped"));
		return true;
	}
	using namespace AcCraftingWidgetTests;
	FCraftingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	// Opened with no paint between: the first step's paint is the window's first.
	FAcUiModelTestAccess::ApplyCraftingSession(*Window.Domain, 7u);
	if (!TestTrue(TEXT("a session opens the window"), Window.Window->IsEffectivelyShown()))
	{
		return false;
	}
	FString Note;
	TArray<AcUiSettleTests::FStep> Steps;
	Steps.Add({TEXT("open with nothing staged"), []() {}});
	Steps.Add({TEXT("stage one item"), [&]() { Window.Domain->SetItemStaged(DaggerIid, true, Note); }});
	Steps.Add({TEXT("stage several"), [&]()
	{
		Window.Domain->SetItemStaged(SwordIid, true, Note);
		Window.Domain->SetItemStaged(BagIid, true, Note);
		TestEqual(TEXT("three items are staged"), Window.Staged().Num(), 3);
	}});
	Steps.Add({TEXT("clear the list"), [&]() { Window.Click(TEXT("CraftingClear")); }});
	Steps.Add({TEXT("a result in the footer"), [&]()
	{
		FAcUiModelTestAccess::SetCraftingSucceeded(*Window.Domain, 1, {SalvageRow(3)});
		PublishPack(Window, {MakeBag(NewBagIid, TEXT("Steel Salvage (3)"), 9, 3)});
		FAcUiModelTestAccess::TickCraftingReconciliation(*Window.Domain);
		TestFalse(TEXT("the footer shows it"), Window.Footer().IsEmpty());
	}});
	Steps.Add({TEXT("the next result, the earlier one listed above it"), [&]()
	{
		FAcUiModelTestAccess::SetCraftingSucceeded(*Window.Domain, 1, {SalvageRow(2)});
		PublishPack(Window, {MakeBag(NewBagIid, TEXT("Steel Salvage (3)"), 9, 3),
			MakeBag(SecondNewBagIid, TEXT("Steel Salvage (2)"), 10, 2)});
		FAcUiModelTestAccess::TickCraftingReconciliation(*Window.Domain);
		TestFalse(TEXT("the earlier result's line shows"), History(Window).IsEmpty());
	}});
	AcUiSettleTests::CheckSteps(*this, *Window.Window, [&]()
	{
		PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
	}, Steps);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
