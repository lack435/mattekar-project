#include "AcRetailVendorPage.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcEnvPanelRetailLayout.h"
#include "AcBridgeSubsystem.h"
#include "AcChatDomain.h"
#include "AcInventoryDomain.h"
#include "AcInventoryTestAccess.h"
#include "AcNotificationsDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "AcUiModelTestAccess.h"
#include "AcVendorWidgetTestFixture.h"
#include "AcWorldTooltipDomain.h"
#include "Blueprint/DragDropOperation.h"
#include "Input/Events.h"
#include "Misc/AutomationTest.h"

namespace AcRetailVendorPageTests
{
	class FRecordedWindow final : public IAcOriginalViewRetailWindow
	{
	public:
		void SetMeterValue(uint32 ElementId, float Value) override {}
		void SetText(uint32 ElementId, const FString& Text) override { Texts.Add(ElementId, Text); }
		void SetState(uint32 ElementId, uint32 State) override {}
		void SetVisible(uint32 ElementId, bool bVisible) override {}
		void SetItemList(uint32 ElementId, const TArray<FAcOriginalViewItemSlot>& Slots) override
		{
			if (ElementId == AcVendorRetail::GoodsList)
			{
				Goods = Slots;
			}
		}
		const FSlateBrush& GetBrush() override { return Brush; }
		FString Text(uint32 ElementId) const { return Texts.FindRef(ElementId); }
		bool IsFirstGoodSelected() const { return !Goods.IsEmpty() && Goods[0].bSelected; }

	private:
		TArray<FAcOriginalViewItemSlot> Goods;
		TMap<uint32, FString> Texts;
		FSlateBrush Brush;
	};

	static constexpr int64 ArrowId = 0x80001000;
	static constexpr int64 BowId = 0x80001001;
	static constexpr int64 FiniteId = 0x80001002;
	static constexpr int64 DraughtId = 0x80001004;

	static FAcUiVendorItem Stock(int64 Iid, const TCHAR* Name, int64 Quantity, int64 Value, int64 Price)
	{
		FAcUiVendorItem Item;
		Item.Iid = Iid;
		Item.Wcid = Iid == BowId ? 307 : 300;
		Item.ItemType = 0x100;
		Item.Flags = AC_VENDOR_ITEM_STOCK;
		Item.Quantity = Quantity;
		Item.MaximumQuantity = Quantity;
		Item.UnitValue = Value;
		Item.UnitPrice = Price;
		Item.Name = Name;
		return Item;
	}

	static void NameStack(UAcWorldTooltipDomain& Tooltip, uint32 Iid, uint32 Count, const TCHAR* Name)
	{
		FAcWorldNameQuery& Query = Tooltip.GetNameQueryForTesting();
		Query.SetEpoch(7);
		Query.NoteRequested(Iid, 1, 1.0);
		FAcWorldNameAckState Answer;
		Answer.BridgeEpoch = 7;
		Answer.RequestSeq = 1;
		Answer.Iid = Iid;
		Answer.Result = AC_WORLD_NAME_NAMED;
		Answer.StackSize = Count;
		Answer.MaxStackSize = 1000;
		Answer.Name = Name;
		Query.ObserveAck(Answer, 1.1);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailVendorDisplayStackTest,
	"Mattekar.UI.OriginalView.RetailUiHost.VendorDisplayStack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailVendorDisplayStackTest::RunTest(const FString& Parameters)
{
	using namespace AcRetailVendorPageTests;
	using Access = FAcInventoryDomainTestAccess;
	UAcInventoryDomain* Inventory = NewObject<UAcInventoryDomain>();
	UAcUiInventoryModel& Model = Access::EnsureModel(*Inventory);
	Model.ReplaceSnapshot(true, true, 0, 7, 1, 0x50000001, 1, 0, 10000, 0, 100, 10, 100, 10, 0, 0, 0, {});
	UAcWorldTooltipDomain* Tooltip = NewObject<UAcWorldTooltipDomain>();
	Access::ConnectWorldTooltip(*Inventory, Tooltip);
	NameStack(*Tooltip, ArrowId, 1000, TEXT("Arrows"));
	NameStack(*Tooltip, FiniteId, 1000, TEXT("Arrows"));
	NameStack(*Tooltip, DraughtId, 100, TEXT("Health Draughts"));
	FAcUiVendor Vendor;
	Vendor.bValid = true;
	Vendor.bComplete = true;
	Vendor.bActive = true;
	Vendor.Generation = 1;
	Vendor.SessionGeneration = 1;
	Vendor.VendorIid = 0x70000001;
	Vendor.CurrencyWcid = 273;
	Vendor.AvailableCurrency = 100000;
	Vendor.SellPriceMultiplier = 1.35f;
	FAcUiVendorItem Draught = Stock(DraughtId, TEXT("Health Draught"), 100, 100, 135);
	Draught.ItemType = 0x80;
	Model.ReplaceVendorSnapshot(Vendor, {Stock(ArrowId, TEXT("Arrow"), UINT32_MAX, 1, 2),
		Stock(BowId, TEXT("Shortbow"), UINT32_MAX, 200, 270), Stock(FiniteId, TEXT("Arrow"), 120, 1, 2), Draught});
	FRecordedWindow Window;
	FAcRetailVendorPage Page;
	const auto Sync = [&](int64 Iid) { Page.Sync(Window, Model, *Inventory, Iid); };
	const auto ExpectLine = [&](int64 Quantity, int64 Total)
	{
		const TArray<FAcUiVendorStageEntry> Lines = Model.GetVendorStage();
		if (TestEqual(TEXT("one buy line"), Lines.Num(), 1))
		{
			TestEqual(TEXT("the line uses the selected quantity"), Lines[0].Quantity, Quantity);
			TestEqual(TEXT("the line rounds the extended price once"), Lines[0].TotalPrice, Total);
		}
	};
	Sync(0);
	TestTrue(TEXT("the vendor selects the draught on the first paint"), Window.IsFirstGoodSelected());
	TestEqual(TEXT("the draught defaults to one before the toolbar sees the selection"), Window.Text(AcVendorRetail::GoodsName),
		FString(TEXT("Health Draught")));
	TestEqual(TEXT("the first quote is for one draught"), Window.Text(AcVendorRetail::GoodsCost),
		FString(TEXT("costs 135p (you have 100,000p)")));
	Page.HandleButton(AcVendorRetail::AddToListButton, *Inventory);
	ExpectLine(1, 135);
	Inventory->ClearVendorStage();
	Inventory->SetStackSplit(DraughtId, 3);
	Sync(DraughtId);
	Page.HandleButton(AcVendorRetail::AddToListButton, *Inventory);
	ExpectLine(3, 405);
	Inventory->ClearVendorStage();
	Page.ChooseType(1);
	Sync(ArrowId);
	TestEqual(TEXT("the default name is the display stack"), Window.Text(AcVendorRetail::GoodsName), FString(TEXT("1000 Arrows")));
	TestEqual(TEXT("the quote rounds once for the stack"), Window.Text(AcVendorRetail::GoodsCost),
		FString(TEXT("cost 1,350p (you have 100,000p)")));
	Page.HandleButton(AcVendorRetail::AddToListButton, *Inventory);
	ExpectLine(1000, 1350);
	Sync(ArrowId);
	Page.HandleButton(AcVendorRetail::AddToListButton, *Inventory);
	ExpectLine(2000, 2700);
	Inventory->ClearVendorStage();
	Inventory->SetStackSplit(ArrowId, 439);
	Sync(ArrowId);
	TestEqual(TEXT("a manual split survives refresh"), Window.Text(AcVendorRetail::GoodsName), FString(TEXT("439 Arrows")));
	Page.HandleButton(AcVendorRetail::AddToListButton, *Inventory);
	ExpectLine(439, 593);
	Inventory->ClearVendorStage();
	Inventory->StageVendorBuy(ArrowId, 4900);
	Sync(ArrowId);
	Page.HandleButton(AcVendorRetail::AddToListButton, *Inventory);
	ExpectLine(5000, 6750);
	Inventory->ClearVendorStage();
	Inventory->SetStackSplit(FiniteId, 200);
	Sync(FiniteId);
	Page.HandleButton(AcVendorRetail::AddToListButton, *Inventory);
	ExpectLine(120, 162);
	Inventory->ClearVendorStage();
	Inventory->StageVendorBuy(FiniteId, 50);
	Sync(FiniteId);
	Page.HandleButton(AcVendorRetail::AddToListButton, *Inventory);
	ExpectLine(120, 162);
	Inventory->ClearVendorStage();
	Sync(BowId);
	TestEqual(TEXT("non-stack name stays singular"), Window.Text(AcVendorRetail::GoodsName), FString(TEXT("Shortbow")));
	TestEqual(TEXT("non-stack quote stays one"), Window.Text(AcVendorRetail::GoodsCost),
		FString(TEXT("costs 270p (you have 100,000p)")));
	Page.HandleButton(AcVendorRetail::AddToListButton, *Inventory);
	ExpectLine(1, 270);
	Inventory->ClearVendorStage();
	TArray<FAcInventoryOperationRequest> Sent;
	Access::ConnectSink(*Inventory, Sent);
	Inventory->SetStackSplit(ArrowId, 439);
	Sync(ArrowId);
	Page.HandleButton(AcVendorRetail::BuyButton, *Inventory);
	if (TestEqual(TEXT("Buy submits one transaction"), Sent.Num(), 1))
	{
		TestEqual(TEXT("Buy quotes the reduced stack"), Sent[0].VendorTotal, 593u);
		TestEqual(TEXT("Buy carries one line"), Sent[0].VendorLines.Num(), 1);
		if (!Sent[0].VendorLines.IsEmpty())
		{
			TestEqual(TEXT("Buy uses the toolbar quantity"), Sent[0].VendorLines[0].quantity, 439u);
		}
	}
	Access::Disconnect(*Inventory);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailVendorSellDragTest,
	"Mattekar.UI.OriginalView.RetailUiHost.VendorSellDrag",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailVendorSellDragTest::RunTest(const FString& Parameters)
{
	using namespace AcVendorWidgetTests;
	using AcRetailVendorPageTests::FRecordedWindow;
	constexpr int64 ParchmentIid = 0x80002020;
	constexpr int64 ArrowIid = 0x80002021;
	FVendorWindow Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Publish(Fixture.Model(), {MakePack(PackIid, TEXT("Pack"), 0),
		MakeItem(ParchmentIid, TEXT("Parchment"), PackIid, 0, 1),
		MakeItem(ArrowIid, TEXT("Arrow"), PackIid, 1, 7)});
	PublishVendorSelling(*Fixture.Domain, 10, {MakeSellCandidate(ParchmentIid, 365, TEXT("Parchment"), 1, 1, 9),
		MakeSellCandidate(ArrowIid, 300, TEXT("Arrow"), 1, 7, 6)}, 373);
	if (!TestTrue(TEXT("both owned items are staged"), Fixture.Domain->StageVendorSell(ParchmentIid) &&
		Fixture.Domain->StageVendorSell(ArrowIid)))
	{
		return false;
	}
	FRecordedWindow Window;
	FAcRetailVendorPage Page;
	Page.Sync(Window, Fixture.Model(), *Fixture.Domain, ParchmentIid);
	Page.HandleButton(AcVendorRetail::SellingTab, *Fixture.Domain);
	Page.Sync(Window, Fixture.Model(), *Fixture.Domain, ParchmentIid);
	if (!TestEqual(TEXT("Parchment is the first visible sell line"),
		Page.FindSlotIid(AcVendorRetail::SellList, 0), ParchmentIid))
	{
		return false;
	}
	UDragDropOperation* Operation = Page.BeginSellDrag(*Fixture.Vendor, 0, *Fixture.Domain);
	if (!TestNotNull(TEXT("the Selling row supplies a carried tile"), Operation))
	{
		return false;
	}
	TestFalse(TEXT("the exact line is removed while the drag is active"), Fixture.Model().IsStagedForSale(ParchmentIid));
	TestTrue(TEXT("the other line is preserved"), Fixture.Model().IsStagedForSale(ArrowIid));
	Operation->DragCancelled(FPointerEvent());
	TestFalse(TEXT("cancellation leaves the line removed"), Fixture.Model().IsStagedForSale(ParchmentIid));
	FAcUiInventoryItem Item;
	TestTrue(TEXT("the exact Parchment stays owned in the same slot"), Fixture.Model().FindItem(ParchmentIid, Item) &&
		Item.ParentIid == PackIid && Item.Ordinal == 0);
	TestEqual(TEXT("the purse does not change"), Fixture.Model().GetVendor().AvailableCurrency, int64{373});
	TestTrue(TEXT("no inventory or sale operation is submitted"), Fixture.Sent.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailVendorFirstGoodsPaintTest,
	"Mattekar.UI.OriginalView.RetailUiHost.VendorFirstGoodsPaint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailVendorFirstGoodsPaintTest::RunTest(const FString&)
{
	using namespace AcRetailVendorPageTests;
	UAcInventoryDomain* Inventory = NewObject<UAcInventoryDomain>();
	UAcUiInventoryModel& Model = FAcInventoryDomainTestAccess::EnsureModel(*Inventory);
	FAcUiVendor Vendor;
	Vendor.bValid = true;
	Vendor.bComplete = true;
	Vendor.bActive = true;
	Vendor.VendorIid = 0x70000001;
	Vendor.AvailableCurrency = 1000;
	Vendor.SellPriceMultiplier = 1.0f;
	constexpr int64 ArmorId = 0x80001003;
	FAcUiVendorItem Armor = Stock(ArmorId, TEXT("Leather Cap"), UINT32_MAX, 10, 10);
	Armor.ItemType = 0x2;
	Model.ReplaceVendorSnapshot(Vendor, {Armor, Stock(BowId, TEXT("Shortbow"), UINT32_MAX, 200, 200)});
	FRecordedWindow Window;
	FAcRetailVendorPage Page;
	Page.Sync(Window, Model, *Inventory, 0);
	TestTrue(TEXT("the first category opens with its first row selected"), Window.IsFirstGoodSelected());
	TestEqual(TEXT("the name appears on open"), Window.Text(AcVendorRetail::GoodsName), FString(TEXT("Leather Cap")));
	TestEqual(TEXT("the initial selection is also sent to gameplay"), Page.TakePendingSelection(), ArmorId);

	Page.ChooseType(1);
	Page.Sync(Window, Model, *Inventory, ArmorId);
	TestTrue(TEXT("the new category starts with its first row selected"), Window.IsFirstGoodSelected());
	TestEqual(TEXT("the name changes with its row"), Window.Text(AcVendorRetail::GoodsName), FString(TEXT("Shortbow")));
	TestEqual(TEXT("the quote changes with its row"), Window.Text(AcVendorRetail::GoodsCost),
		FString(TEXT("costs 200p (you have 1,000p)")));
	TestEqual(TEXT("the category selection is also sent to gameplay"), Page.TakePendingSelection(), BowId);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorSelectedStackQueryTest,
	"Mattekar.UI.OriginalView.RetailUiHost.VendorSelectedStackQuery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorSelectedStackQueryTest::RunTest(const FString& Parameters)
{
	FHudLayoutTestViewport Viewport(UGameViewportClient::StaticClass(), EWorldType::Game);
	UAcBridgeSubsystem* Subsystem = Viewport.World->GetSubsystem<UAcBridgeSubsystem>();
	if (!TestNotNull(TEXT("game subsystem"), Subsystem))
	{
		return false;
	}
	UAcUiInventoryModel* Model = Subsystem->GetInventoryDomain()->GetModel();
	UAcWorldTooltipDomain* Tooltip = Subsystem->GetDomain<UAcWorldTooltipDomain>();
	UAcUiModel* Ui = Subsystem->GetUiModel();
	if (!TestTrue(TEXT("selection and inventory domains exist"), Model && Tooltip && Ui))
	{
		return false;
	}
	FAcUiVendor Vendor;
	Vendor.bValid = true;
	Vendor.bComplete = true;
	Vendor.bActive = true;
	Vendor.VendorIid = 0x70000001;
	Model->ReplaceVendorSnapshot(Vendor, {AcRetailVendorPageTests::Stock(
		AcRetailVendorPageTests::ArrowId, TEXT("Arrow"), UINT32_MAX, 1, 2)});
	FAcUiSelection Selection;
	Selection.bValid = true;
	Selection.bHasTarget = true;
	Selection.SelectedIid = AcRetailVendorPageTests::ArrowId;
	FAcUiModelTestAccess::SetSelection(*Ui, Selection);
	const TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	TestEqual(TEXT("selected vendor goods request their stack without a ground object"),
		Tooltip->FindSelectionNeedingCount(0x50000001, Frame.Get()), static_cast<uint32>(Selection.SelectedIid));
	Model->ReplaceVendorSnapshot({}, {});
	TestEqual(TEXT("closed stock no longer requests a stack"),
		Tooltip->FindSelectionNeedingCount(0x50000001, Frame.Get()), 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailVendorFundsNoticeTest,
	"Mattekar.UI.OriginalView.RetailUiHost.VendorFundsNotice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailVendorFundsNoticeTest::RunTest(const FString&)
{
	using namespace AcRetailVendorPageTests;
	using Access = FAcInventoryDomainTestAccess;
	// Each route starts with a fresh log, so duplicate-line suppression cannot hide a second notice.
	struct FPurchaseRoute
	{
		uint32 Button = 0;
		bool bDoubleClick = false;
		bool bPrestage = false;
	};
	const FPurchaseRoute Routes[] = {
		{AcVendorRetail::BuyButton, false, false},
		{AcVendorRetail::BuyButton, false, true},
		{0, true, false},
		{AcVendorRetail::BuyItemButton, false, true},
		{AcVendorRetail::BuyAllButton, false, true},
	};
	for (const FPurchaseRoute& Route : Routes)
	{
		FHudLayoutTestViewport Viewport(UGameViewportClient::StaticClass(), EWorldType::Game);
		UAcBridgeSubsystem* Subsystem = Viewport.World->GetSubsystem<UAcBridgeSubsystem>();
		if (!TestNotNull(TEXT("game subsystem"), Subsystem))
		{
			return false;
		}
		UAcInventoryDomain* Inventory = Subsystem->GetInventoryDomain();
		UAcChatDomain* Chat = Subsystem->GetDomain<UAcChatDomain>();
		UAcNotificationsDomain* Notices = Subsystem->GetDomain<UAcNotificationsDomain>();
		if (!TestTrue(TEXT("purchase and notice domains exist"), Inventory && Chat && Notices))
		{
			return false;
		}
		UAcUiInventoryModel& Model = Access::EnsureModel(*Inventory);
		Model.ReplaceSnapshot(true, true, 0, 7, 1, 0x50000001, 1, 0, 10000, 0, 100, 10, 100, 10, 0, 0, 0, {});
		FAcUiVendor Vendor;
		Vendor.bValid = true;
		Vendor.bComplete = true;
		Vendor.bActive = true;
		Vendor.Generation = 1;
		Vendor.SessionGeneration = 1;
		Vendor.VendorIid = 0x70000001;
		Vendor.CurrencyWcid = 273;
		Vendor.AvailableCurrency = 269;
		Vendor.SellPriceMultiplier = 1.35f;
		Model.ReplaceVendorSnapshot(Vendor, {Stock(BowId, TEXT("Shortbow"), UINT32_MAX, 200, 270)});
		TArray<FAcInventoryOperationRequest> Sent;
		Access::ConnectSink(*Inventory, Sent);
		FAcRetailVendorPage Page;
		FRecordedWindow Window;
		Page.Sync(Window, Model, *Inventory, BowId);
		if (Route.bPrestage)
		{
			TestTrue(TEXT("a line can be staged without enough money"), Inventory->StageVendorBuy(BowId, 1));
			Page.Sync(Window, Model, *Inventory, BowId);
		}
		if (Route.bDoubleClick)
		{
			Page.HandleSlotDoubleClicked(AcVendorRetail::GoodsList, 0, *Inventory);
		}
		else
		{
			Page.HandleButton(Route.Button, *Inventory);
		}
		TestTrue(TEXT("unaffordable purchase sends no transaction"), Sent.IsEmpty());
		TestEqual(TEXT("refusal preserves the user's original Buying list"), Model.GetVendorStage().Num(),
			Route.bPrestage ? 1 : 0);
		const TArray<FAcChatLogLine>& Lines = Chat->GetChatLog().GetLines();
		if (TestEqual(TEXT("one refusal reaches chat"), Lines.Num(), 1))
		{
			TestEqual(TEXT("exact retail wording"), Lines[0].Line, FString(TEXT("You don't have enough money")));
			TestEqual(TEXT("retail notice category"), Lines[0].ChatType, 26);
		}
		const TArray<FAcNotificationLine>& Screen = Notices->GetStack().GetLines();
		if (TestEqual(TEXT("one refusal reaches centre screen"), Screen.Num(), 1))
		{
			TestEqual(TEXT("screen wording matches chat"), Screen[0].Text.ToString(), FString(TEXT("You don't have enough money")));
		}
		Access::Disconnect(*Inventory);
	}

	FHudLayoutTestViewport Viewport(UGameViewportClient::StaticClass(), EWorldType::Game);
	UAcBridgeSubsystem* Subsystem = Viewport.World->GetSubsystem<UAcBridgeSubsystem>();
	if (!TestNotNull(TEXT("boundary game subsystem"), Subsystem))
	{
		return false;
	}
	UAcInventoryDomain* Inventory = Subsystem->GetInventoryDomain();
	UAcChatDomain* Chat = Subsystem->GetDomain<UAcChatDomain>();
	if (!TestTrue(TEXT("boundary domains exist"), Inventory && Chat))
	{
		return false;
	}
	UAcUiInventoryModel& Model = Access::EnsureModel(*Inventory);
	Model.ReplaceSnapshot(true, true, 0, 7, 1, 0x50000001, 1, 0, 10000, 0, 100, 10, 100, 10, 0, 0, 0, {});
	FAcUiVendor Vendor;
	Vendor.bValid = true;
	Vendor.bComplete = true;
	Vendor.bActive = true;
	Vendor.Generation = 1;
	Vendor.SessionGeneration = 1;
	Vendor.VendorIid = 0x70000001;
	Vendor.CurrencyWcid = 273;
	Vendor.AvailableCurrency = 270;
	Vendor.SellPriceMultiplier = 1.35f;
	Model.ReplaceVendorSnapshot(Vendor, {Stock(BowId, TEXT("Shortbow"), UINT32_MAX, 200, 270)});
	TArray<FAcInventoryOperationRequest> Sent;
	Access::ConnectSink(*Inventory, Sent);
	TestFalse(TEXT("empty purchase is not a funds refusal"), Inventory->CommitVendorLines(EAcVendorCommitSides::BuyOnly));
	TestFalse(TEXT("stale item cannot stage"), Inventory->StageVendorBuy(0x80009999, 1));
	FAcRetailVendorPage Page;
	FRecordedWindow Window;
	Page.Sync(Window, Model, *Inventory, BowId);
	Page.HandleButton(AcVendorRetail::BuyButton, *Inventory);
	TestEqual(TEXT("one affordable transaction"), Sent.Num(), 1);
	TestTrue(TEXT("unrelated rejection and affordable purchase emit no funds notice"), Chat->GetChatLog().GetLines().IsEmpty());
	Access::Disconnect(*Inventory);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRetailVendorStagedNoticesTest,
	"Mattekar.UI.OriginalView.RetailUiHost.VendorStagedNotices",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRetailVendorStagedNoticesTest::RunTest(const FString&)
{
	using namespace AcRetailVendorPageTests;
	using Access = FAcInventoryDomainTestAccess;
	FHudLayoutTestViewport Viewport(UGameViewportClient::StaticClass(), EWorldType::Game);
	UAcBridgeSubsystem* Subsystem = Viewport.World->GetSubsystem<UAcBridgeSubsystem>();
	UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetInventoryDomain() : nullptr;
	UAcChatDomain* Chat = Subsystem ? Subsystem->GetDomain<UAcChatDomain>() : nullptr;
	if (!TestTrue(TEXT("inventory and chat domains exist"), Inventory && Chat))
	{
		return false;
	}
	UAcUiInventoryModel& Model = Access::EnsureModel(*Inventory);
	Model.ReplaceSnapshot(true, true, 0, 7, 1, 0x50000001, 1, 0, 10000, 0, 100, 10, 100, 10, 0, 0, 0, {});
	FAcUiVendor Vendor;
	Vendor.bValid = true;
	Vendor.bComplete = true;
	Vendor.bActive = true;
	Vendor.Generation = 1;
	Vendor.SessionGeneration = 1;
	Vendor.VendorIid = 0x70000001;
	Vendor.CurrencyWcid = 273;
	Vendor.AvailableCurrency = 26;
	Vendor.SellPriceMultiplier = 1.0f;
	Model.ReplaceVendorSnapshot(Vendor, {Stock(BowId, TEXT("Shortbow"), UINT32_MAX, 200, 200)});
	TArray<FAcInventoryOperationRequest> Sent;
	Access::ConnectSink(*Inventory, Sent);
	FAcRetailVendorPage Page;
	FRecordedWindow Window;
	const TArray<FAcChatLogLine>& Lines = Chat->GetChatLog().GetLines();
	TestFalse(TEXT("an unstaged good uses ordinary shortcut routing"), Inventory->HandleRetailStagedVendorShortcut(BowId, true));
	TestTrue(TEXT("the single good is staged"), Inventory->StageVendorBuy(BowId, 1));
	TestTrue(TEXT("R on a staged good is handled"), Inventory->HandleRetailStagedVendorShortcut(BowId, false));
	TestTrue(TEXT("R is silent"), Lines.IsEmpty());
	TestTrue(TEXT("F on a staged good is handled"), Inventory->HandleRetailStagedVendorShortcut(BowId, true));
	if (TestEqual(TEXT("F gives two refusal lines"), Lines.Num(), 2))
	{
		TestEqual(TEXT("availability wording"), Lines[0].Line, FString(TEXT("Not all the items are avaliable.")));
		TestEqual(TEXT("item wording"), Lines[1].Line, FString(TEXT("The Shortbow can't be put in the container")));
		TestTrue(TEXT("both refusals use the retail notice category"), Lines[0].ChatType == 26 && Lines[1].ChatType == 26);
	}
	TestEqual(TEXT("neither shortcut changes the stage"), Model.GetVendorStage().Num(), 1);
	Page.HandleButton(AcVendorRetail::BuyingTab, *Inventory);
	Page.Sync(Window, Model, *Inventory, BowId);
	Page.HandleSlotDoubleClicked(AcVendorRetail::BuyList, 0, *Inventory);
	TestTrue(TEXT("double-click unstages the good"), Model.GetVendorStage().IsEmpty());
	if (TestEqual(TEXT("successful removal gives one notice"), Lines.Num(), 3))
	{
		TestEqual(TEXT("removal wording"), Lines[2].Line, FString(TEXT("Removing Shortbow from shopping list")));
		TestEqual(TEXT("removal category"), Lines[2].ChatType, 26);
	}
	Page.HandleSlotDoubleClicked(AcVendorRetail::BuyList, 0, *Inventory);
	TestTrue(TEXT("the same good can be restaged"), Inventory->StageVendorBuy(BowId, 1));
	Page.Sync(Window, Model, *Inventory, BowId);
	Page.HandleButton(AcVendorRetail::BuyClearItemButton, *Inventory);
	TestTrue(TEXT("Clear Item still unstages the good"), Model.GetVendorStage().IsEmpty());
	TestEqual(TEXT("stale removal and Clear Item add no notices"), Lines.Num(), 3);
	TestTrue(TEXT("no inventory or vendor transaction is sent"), Sent.IsEmpty());
	Access::Disconnect(*Inventory);
	return true;
}

#endif
