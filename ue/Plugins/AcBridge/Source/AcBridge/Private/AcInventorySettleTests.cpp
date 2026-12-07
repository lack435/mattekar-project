#include "AcInventoryWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcExternalContainerTestFixture.h"
#include "AcUiSettleTestHelpers.h"
#include "AcVendorWidgetTestFixture.h"

#include "AcUiPresentation.h"
#include "Kit/AcUiConfirmation.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "Misc/AutomationTest.h"

// #2475 S2: the Inventory, the Vendor and the loot window lay out on their first paint. Each sized part of its
// layout from the last paint's geometry in its tick (the grid's columns and empty slots, the trade list's height),
// a frame late; the settle pass now gives them this paint's geometry (UAcHudPanel::NativeSettleMeasure).

namespace AcInventorySettleTests
{
	inline void PaintOnce(const FHudLayoutTestViewport& Viewport)
	{
		PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSettleInventoryTest,
	"Mattekar.UI.Settle.Inventory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSettleInventoryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted settle checks are skipped"));
		return true;
	}
	using namespace AcInventoryWidgetTests;
	FSinkWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	TArray<FAcUiInventoryItem> Items = {MakePack(SackIid, TEXT("Synthetic Sack"), 0)};
	for (int32 Index = 0; Index < 9; ++Index)
	{
		Items.Add(MakeItem(0x80000200 + Index, *FString::Printf(TEXT("Dagger %d"), Index + 1), PlayerIid, Index));
	}
	Items.Add(MakeItem(0x80000300, TEXT("Scroll"), SackIid, 0));
	TArray<AcUiSettleTests::FStep> Steps;
	// Opened with no paint between: the first step's paint is the window's first.
	Steps.Add({TEXT("open with nine items"), [&]() { Publish(Window.Model(), Items); }});
	Steps.Add({TEXT("open the sack"), [&]() { Window.Inventory->SelectContainer(SackIid); }});
	Steps.Add({TEXT("back to the main pack"), [&]() { Window.Inventory->SelectContainer(PlayerIid); }});
	Steps.Add({TEXT("large icons"), [&]() { FAcInventoryWidgetTestAccess::ChooseIconSize(*Window.Inventory, 2); }});
	Steps.Add({TEXT("small icons"), [&]() { FAcInventoryWidgetTestAccess::ChooseIconSize(*Window.Inventory, 0); }});
	Steps.Add({TEXT("medium icons"), [&]() { FAcInventoryWidgetTestAccess::ChooseIconSize(*Window.Inventory, 1); }});
	// Enough to scroll: the grid's bar shows, and its room was left for it (the columns keep their width).
	Steps.Add({TEXT("a pack that scrolls"), [&]()
	{
		TArray<FAcUiInventoryItem> Many = Items;
		for (int32 Index = 9; Index < 90; ++Index)
		{
			Many.Add(MakeItem(0x80000200 + Index, *FString::Printf(TEXT("Dagger %d"), Index + 1), PlayerIid, Index));
		}
		Publish(Window.Model(), Many);
	}});
	Steps.Add({TEXT("back to a pack that fits"), [&]() { Publish(Window.Model(), Items); }});
	AcUiSettleTests::CheckSteps(*this, *Window.Inventory, [&]() { AcInventorySettleTests::PaintOnce(Window.Viewport); },
		Steps);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSettleVendorTest,
	"Mattekar.UI.Settle.Vendor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSettleVendorTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted settle checks are skipped"));
		return true;
	}
	using namespace AcVendorWidgetTests;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.Inventory->SetInventoryOpen(false);
	constexpr int64 DaggerIid = 0x80002010;
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(DaggerIid, TEXT("Dagger"), PackIid, 0)});
	FAcUiVendorItem Dagger = MakeSellCandidate(DaggerIid, 314, TEXT("Dagger"), 40, 1, 40);
	Dagger.Flags |= AC_VENDOR_ITEM_WIELDED;
	UAcUiConfirmation* Prompt = Window.Find<UAcUiConfirmation>(TEXT("VendorCommitPrompt"));
	if (!TestNotNull(TEXT("the commit prompt"), Prompt))
	{
		return false;
	}
	TArray<AcUiSettleTests::FStep> Steps;
	Steps.Add({TEXT("open"), [&]() { PublishVendorSelling(*Window.Domain, 40, {Dagger}, 100000); }});
	Steps.Add({TEXT("stage a purchase"), [&]() { Window.DoubleClickRow(TEXT("VendorStockRow0")); }});
	Steps.Add({TEXT("stage the worn dagger's sale"), [&]() { Window.StageSale(DaggerIid); }});
	Steps.Add({TEXT("the commit asks first"), [&]()
	{
		Window.ClickCommit();
		TestTrue(TEXT("the commit asks"), Prompt->IsPending());
	}});
	Steps.Add({TEXT("the question answered no"), [&]() { Prompt->Dismiss(); }});
	Steps.Add({TEXT("cleared"), [&]() { Window.Click(TEXT("VendorClear")); }});
	AcUiSettleTests::CheckSteps(*this, *Window.Vendor, [&]() { AcInventorySettleTests::PaintOnce(Window.Viewport); },
		Steps);
	return true;
}

// The kit confirmation in a window's footer: a long question, asked before the window's first paint and again later,
// wraps in the footer on the paint that shows it (the frame gives the footer's actions its width from that paint).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSettleConfirmationTest,
	"Mattekar.UI.Settle.Confirmation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSettleConfirmationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted settle checks are skipped"));
		return true;
	}
	using namespace AcVendorWidgetTests;
	const TOptional<float> PriorTextScale = AcUiPresentation::GetTextScaleOverride();
	AcUiPresentation::SetTextScaleOverride(1.5f);
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorTextScale); };
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.Inventory->SetInventoryOpen(false);
	constexpr int64 SwordIid = 0x80002020;
	const TCHAR* Name = TEXT("Ancient Ceremonial Longsword of the Seventh Lugian Warlord");
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(SwordIid, Name, PackIid, 0)});
	FAcUiVendorItem Sword = MakeSellCandidate(SwordIid, 314, Name, 40, 1, 40);
	Sword.Flags |= AC_VENDOR_ITEM_WIELDED;
	PublishVendorSelling(*Window.Domain, 41, {Sword}, 100000);
	Window.StageSale(SwordIid);
	UAcUiConfirmation* Prompt = Window.Find<UAcUiConfirmation>(TEXT("VendorCommitPrompt"));
	Window.ClickCommit();
	if (!TestTrue(TEXT("the commit asks before the window's first paint"), Prompt && Prompt->IsPending()))
	{
		return false;
	}
	// A footer line beside it: the footer's actions take their own width, at most the frame's.
	if (UAcUiWindowFrame* Frame = Window.Vendor->GetWindowFrame())
	{
		Frame->SetStatus(FText::FromString(TEXT("Not enough room.")), EAcUiTone::Warning);
	}
	TArray<AcUiSettleTests::FStep> Steps;
	Steps.Add({TEXT("the first paint, asking"), []() {}});
	Steps.Add({TEXT("answered no"), [Prompt]() { Prompt->Dismiss(); }});
	Steps.Add({TEXT("asked again"), [&Window]() { Window.ClickCommit(); }});
	AcUiSettleTests::CheckSteps(*this, *Window.Vendor, [&]() { AcInventorySettleTests::PaintOnce(Window.Viewport); },
		Steps);
	TestTrue(TEXT("still asking"), Prompt->IsPending());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSettleExternalContainerTest,
	"Mattekar.UI.Settle.ExternalContainer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSettleExternalContainerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted settle checks are skipped"));
		return true;
	}
	using namespace AcExternalContainerWidgetTests;
	FLootWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	constexpr int64 PackIid = 0x80000300;
	const auto Contents = [PackIid](int32 Coins)
	{
		TArray<FAcUiInventoryItem> Items = ThreeCoins();
		Items.SetNum(Coins);
		Items.Add(MakePack(PackIid, TEXT("Sack"), 3, 24));
		Items.Add(MakeItem(CoinIid + 10, TEXT("Iron Coin"), PackIid, 0));
		return Items;
	};
	const auto ClickPack = [&Window]()
	{
		const TArray<TObjectPtr<UAcInventoryItemWidget>>& Packs = FAcExternalContainerWidgetTestAccess::Packs(*Window.Container);
		if (!Packs.IsEmpty() && Packs[0] && Packs[0]->GetTile())
		{
			Click(*Packs[0]->GetTile());
		}
	};
	TArray<AcUiSettleTests::FStep> Steps;
	Steps.Add({TEXT("open a chest"), [&]() { PublishContainer(Window.Model(), 30, Contents(3)); }});
	Steps.Add({TEXT("open its sack"), ClickPack});
	Steps.Add({TEXT("back to the chest"), [&]()
	{
		if (UAcUiItemSlot* Root = FAcExternalContainerWidgetTestAccess::RootTile(*Window.Container))
		{
			Click(*Root);
		}
	}});
	Steps.Add({TEXT("a coin taken"), [&]() { PublishContainer(Window.Model(), 31, Contents(2)); }});
	AcUiSettleTests::CheckSteps(*this, *Window.Container, [&]() { AcInventorySettleTests::PaintOnce(Window.Viewport); },
		Steps);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
