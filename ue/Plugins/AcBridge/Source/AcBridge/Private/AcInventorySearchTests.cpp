#include "AcInventoryWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInventoryDomain.h"
#include "AcInventoryItemWidget.h"
#include "AcUiEscape.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiTextField.h"

#include "Blueprint/WidgetTree.h"
#include "Misc/AutomationTest.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"
#include "AcUiSlateTestHost.h"

// The Inventory's search clears as the player expects: BackSpace edits it, its clear control and Escape empty
// it (the grid shows every item again), and closing the window drops it, so the next opening shows the whole
// pack rather than a filter left behind.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventorySearchClearsTest,
	"Mattekar.UI.Inventory.SearchClears",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventorySearchClearsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInventoryWidgetTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the search checks are skipped"));
		return true;
	}
	constexpr int64 BowIid = 0x80000101;
	constexpr int64 AxeIid = 0x80000102;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	Publish(Window.Model(), {MakeItem(BowIid, TEXT("Yew Bow"), PlayerIid, 0), MakeItem(AxeIid, TEXT("Battle Axe"), PlayerIid, 1)});
	Window.Paint();
	UAcUiTextField* Search = Find<UAcUiTextField>(Inventory, TEXT("InventorySearch"));
	if (!TestTrue(TEXT("the window has its search field"), Search != nullptr && Search->GetRole() == EAcUiTextFieldRole::Search))
	{
		return false;
	}
	FAcUiSlateTestHost Host(Window.Viewport.Layer, FVector2D(1920.0, 1080.0));
	const auto Shows = [&Window](int64 Iid) { return Window.Slot(Iid) != nullptr; };
	TestTrue(TEXT("both items show"), Shows(BowIid) && Shows(AxeIid));

	Search->SetKeyboardFocus();
	FAcUiSlateTestHost::Type(TEXT("bowx"));
	TestFalse(TEXT("a search no item matches shows neither"), Shows(BowIid) || Shows(AxeIid));
	FAcUiSlateTestHost::PressBackSpace();
	TestEqual(TEXT("BackSpace deletes the last character"), Search->GetText().ToString(), FString(TEXT("bow")));
	TestTrue(TEXT("and the grid follows: the bow"), Shows(BowIid) && !Shows(AxeIid));

	TestTrue(TEXT("the clear control empties the search"), Search->ClearSearch() && Search->GetText().IsEmpty());
	TestTrue(TEXT("and every item shows again"), Shows(BowIid) && Shows(AxeIid));

	FAcUiSlateTestHost::Type(TEXT("axe"));
	TestTrue(TEXT("a new search: the axe"), !Shows(BowIid) && Shows(AxeIid));
	FAcUiEscapeInputs Inputs;
	Window.WindowManager->DescribeEscapeWindows(Inputs.WindowsBottomFirst);
	Window.WindowManager->DescribeEscapeFocus(Inputs);
	TArray<FAcUiEscapeStep> Steps;
	AcUiEscape::BuildEscapePlan(Inputs, Steps);
	UObject* Consumer = nullptr;
	TestTrue(TEXT("Escape in the search is the window's text entry step"), Steps.Num() > 0 &&
		Steps[0].Kind == EAcUiEscapeStepKind::TextEntry &&
		Window.WindowManager->RunEscapeWindowStep(Steps[0], Consumer) && Consumer == &Inventory);
	TestTrue(TEXT("it empties the search"), Search->GetText().IsEmpty());
	TestTrue(TEXT("every item shows again"), Shows(BowIid) && Shows(AxeIid));
	TestTrue(TEXT("and the window stays open"), Inventory.IsInventoryOpen());

	FAcUiSlateTestHost::Type(TEXT("bow"));
	Inventory.SetInventoryOpen(false);
	Inventory.SetInventoryOpen(true);
	Host.Prepass();
	TestTrue(TEXT("closing the window drops its search"), Search->GetText().IsEmpty());
	TestTrue(TEXT("so it reopens showing every item"), Shows(BowIid) && Shows(AxeIid));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
