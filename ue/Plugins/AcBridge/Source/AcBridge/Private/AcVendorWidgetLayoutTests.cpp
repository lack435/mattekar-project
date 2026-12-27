#include "AcVendorWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Misc/App.h"

#include "AcVendorWidgetTestFixture.h"

// #2403: the trade list is the Vendor's bottom part, full width, at a fixed share of the window (the goods
// 3 : the trade 2, at most 196 units): staging never moves it or the goods. Its totals stay in its header
// and its lines ("Selling", then "Buying") scroll inside it, a newly staged line into view.

namespace AcVendorWidgetLayoutTests
{
	using namespace AcVendorWidgetTests;

	/** Where a widget is on screen (its top-left and size, in layout units of the painted viewport). */
	struct FPlace
	{
		FVector2D Position = FVector2D::ZeroVector;
		FVector2D Size = FVector2D::ZeroVector;

		bool Matches(const FPlace& Other) const
		{
			return Position.Equals(Other.Position, 0.5) && Size.Equals(Other.Size, 0.5);
		}

		bool Contains(const FPlace& Inner) const
		{
			return Inner.Size.X > 0.0 && Inner.Size.Y > 0.0 && Inner.Position.X >= Position.X - 0.5 &&
				Inner.Position.Y >= Position.Y - 0.5 && Inner.Position.X + Inner.Size.X <= Position.X + Size.X + 0.5 &&
				Inner.Position.Y + Inner.Size.Y <= Position.Y + Size.Y + 0.5;
		}

		FString ToString() const { return FString::Printf(TEXT("%s %s"), *Position.ToString(), *Size.ToString()); }
	};

	inline FPlace PlaceOf(const FVendorWindow& Window, const TCHAR* Name)
	{
		const UWidget* Widget = Window.Find<UWidget>(Name);
		if (!Widget)
		{
			return FPlace();
		}
		const FGeometry& Geometry = Widget->GetCachedGeometry();
		return FPlace{FVector2D(Geometry.GetAbsolutePosition()), FVector2D(Geometry.GetAbsoluteSize())};
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorTradeAreaFixedTest,
	"Mattekar.UI.Vendor.TradeAreaFixed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorTradeAreaFixedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetLayoutTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted layout checks are skipped"));
		return true;
	}
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.Inventory->SetInventoryOpen(false);
	// Eight of the player's items the vendor buys, and its two goods.
	TArray<FAcUiInventoryItem> Pack = {MakePack(PackIid, TEXT("Pack"), 0)};
	TArray<FAcUiVendorItem> Candidates;
	for (int32 Index = 0; Index < 8; ++Index)
	{
		const int64 Iid = 0x80002060 + Index;
		const FString Name = FString::Printf(TEXT("Dagger %d"), Index + 1);
		Pack.Add(MakeItem(Iid, *Name, PackIid, Index));
		Candidates.Add(MakeSellCandidate(Iid, 314, *Name, 40, 1, 40));
	}
	Publish(Window.Model(), Pack);
	PublishVendorSelling(*Window.Domain, 40, Candidates, 100000);
	const auto Paint = [&Window]()
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			Window.Tick();
			PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
		}
	};
	Paint();
	const FPlace Trade = PlaceOf(Window, TEXT("VendorTrade"));
	const FPlace Goods = PlaceOf(Window, TEXT("VendorStockList"));
	const FPlace Body = PlaceOf(Window, TEXT("VendorBody"));
	if (!TestTrue(FString::Printf(TEXT("the trade list is laid out (%s)"), *Trade.ToString()), Trade.Size.Y > 0.0 &&
		Goods.Size.Y > 0.0 && Body.Size.Y > 0.0))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("full width, at the body's bottom (%s in %s)"), *Trade.ToString(), *Body.ToString()),
		FMath::IsNearlyEqual(Trade.Size.X, Body.Size.X, 0.5) &&
		FMath::IsNearlyEqual(Trade.Position.Y + Trade.Size.Y, Body.Position.Y + Body.Size.Y, 0.5));
	const double Share = FMath::RoundToDouble(FMath::Min(196.0, (Body.Size.Y - 8.0) * 0.4));
	TestTrue(FString::Printf(TEXT("its share of the window, at most 196 (%f, expected %f)"), Trade.Size.Y, Share),
		FMath::IsNearlyEqual(Trade.Size.Y, Share, 0.5));

	const auto Check = [this, &Window, &Trade, &Goods](const TCHAR* Case)
	{
		const FPlace Now = PlaceOf(Window, TEXT("VendorTrade"));
		TestTrue(FString::Printf(TEXT("%s: the trade list keeps its top and height (%s, was %s)"), Case, *Now.ToString(),
			*Trade.ToString()), Now.Matches(Trade));
		TestTrue(FString::Printf(TEXT("%s: the goods don't move"), Case), PlaceOf(Window, TEXT("VendorStockList")).Matches(Goods));
	};
	Check(TEXT("no lines"));
	Window.Vendor->TakeDoubleClickedItem(0x80002060);
	Paint();
	Check(TEXT("one line"));
	for (int32 Index = 1; Index < 8; ++Index)
	{
		Window.Vendor->TakeDoubleClickedItem(0x80002060 + Index);
	}
	Window.DoubleClickRow(TEXT("VendorStockRow0"));
	Window.DoubleClickRow(TEXT("VendorStockRow1"));
	if (!TestEqual(TEXT("ten lines"), Window.Model().GetVendorStage().Num(), 10))
	{
		return false;
	}
	Paint();
	Check(TEXT("ten lines"));
	const UScrollBox* Scroll = Window.Find<UScrollBox>(TEXT("VendorTradeScroll"));
	TestTrue(TEXT("its lines scroll inside it"), Scroll && Scroll->GetScrollOffsetOfEnd() > 0.0f);
	TestTrue(TEXT("the newest line (the last purchase) was scrolled into view"), Scroll &&
		Scroll->GetScrollOffset() > 0.0f && Trade.Contains(PlaceOf(Window, TEXT("VendorStagedRow9"))));
	const UTextBlock* Selling = Window.Find<UTextBlock>(TEXT("VendorStagedHeading0"));
	const UTextBlock* Buying = Window.Find<UTextBlock>(TEXT("VendorStagedHeading8"));
	TestTrue(TEXT("the sales go under Selling, then the purchases under Buying"), Selling && Buying &&
		Selling->GetText().ToString() == TEXT("Selling") && Buying->GetText().ToString() == TEXT("Buying") &&
		PlaceOf(Window, TEXT("VendorStagedHeading0")).Position.Y < PlaceOf(Window, TEXT("VendorStagedRow0")).Position.Y &&
		PlaceOf(Window, TEXT("VendorStagedRow7")).Position.Y < PlaceOf(Window, TEXT("VendorStagedHeading8")).Position.Y &&
		PlaceOf(Window, TEXT("VendorStagedHeading8")).Position.Y < PlaceOf(Window, TEXT("VendorStagedRow8")).Position.Y);
	const UTextBlock* Between = Window.Find<UTextBlock>(TEXT("VendorStagedHeading9"));
	TestTrue(TEXT("one label for each"), Between && !Between->IsVisible());
	TestTrue(TEXT("both totals stay on screen, in its header"), Trade.Contains(PlaceOf(Window, TEXT("VendorSellTotal"))) &&
		Trade.Contains(PlaceOf(Window, TEXT("VendorBuyTotal"))));

	Window.Click(TEXT("VendorClear"));
	Paint();
	Check(TEXT("cleared"));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
