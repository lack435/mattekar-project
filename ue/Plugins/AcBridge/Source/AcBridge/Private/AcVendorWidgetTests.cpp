#include "AcVendorWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcTooltipWidget.h"
#include "AcUiPanelRegistry.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiStepper.h"

#include "Components/TextBlock.h"
#include "Misc/App.h"

#include "AcVendorWidgetTestFixture.h"

// ADR 0046 P3-18, the Vendor on the kit's window frame. Its close (the frame's close control, Escape)
// ends the session through the client, and the window collapses when the snapshot says the session
// ended; Escape answers a pending commit question before it closes; while a commit runs the close
// waits: the first Escape says why and a second opens the System Menu. The trade itself (P3-19) is
// AcVendorWidgetTradeTests.cpp's.

// The frame's close and Escape each end the session through the client: VENDOR_CLOSE names the vendor
// and the session the window shows. The window waits for the session's end, collapses when the
// snapshot says so and drops what was staged; talking again opens the next session, empty.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorCloseEndsSessionTest,
	"Mattekar.UI.Vendor.CloseEndsSession",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorCloseEndsSessionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTests;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	PublishVendor(Window.Model(), 3);
	TestTrue(TEXT("the vendor's answer opens the window"), Window.Vendor->IsEffectivelyShown());
	const UAcUiWindowFrame* Frame = Window.Vendor->GetWindowFrame();
	if (!TestTrue(TEXT("on the kit's frame, titled Vendor"), Frame != nullptr &&
		Frame->GetTitle().ToString() == TEXT("Vendor") && Frame->GetCloseButton() != nullptr))
	{
		return false;
	}
	const UTextBlock* Name = Window.Find<UTextBlock>(TEXT("VendorName"));
	TestTrue(TEXT("the vendor's name is a line of the body, as the game spells it"), Name != nullptr &&
		Name->GetText().ToString() == TEXT("Sedor Wystan the Blacksmith"));
	TestTrue(TEXT("a purchase is staged"), Window.Domain->StageVendorBuy(PotionIid, 2) &&
		Window.Model().GetVendorStage().Num() == 1);

	Window.ClickClose();
	if (!TestEqual(TEXT("the frame's close sends one request"), Window.Sent.Num(), 1))
	{
		return false;
	}
	TestTrue(TEXT("VENDOR_CLOSE, naming the vendor and its session"),
		Window.Sent[0].Action == AC_INVENTORY_ACTION_VENDOR_CLOSE &&
		Window.Sent[0].SourceIid == static_cast<uint32>(VendorIid) && Window.Sent[0].VendorSessionGeneration == 3u);
	TestTrue(TEXT("the window waits for the session's end"), Window.Vendor->IsEffectivelyShown());
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
	PublishVendor(Window.Model(), 3, false);
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestFalse(TEXT("the ended session collapses it"), Window.Vendor->IsEffectivelyShown());
	TestEqual(TEXT("and drops what was staged"), Window.Model().GetVendorStage().Num(), 0);
	TestEqual(TEXT("nothing more is sent"), Window.Sent.Num(), 1);

	PublishVendor(Window.Model(), 4);
	TestTrue(TEXT("talking to the vendor again opens the next session"), Window.Vendor->IsEffectivelyShown());
	TestEqual(TEXT("with nothing staged"), Window.Model().GetVendorStage().Num(), 0);
	TestEqual(TEXT("Escape closes it too"), Window.PressEscape(), FString(TEXT("Vendor (close)")));
	TestTrue(TEXT("naming the new session"), Window.Sent.Num() == 2 &&
		Window.Sent[1].Action == AC_INVENTORY_ACTION_VENDOR_CLOSE && Window.Sent[1].VendorSessionGeneration == 4u);
	return true;
}

// A commit that asks first (here the vendor takes another currency) asks in the footer and claims the
// keyboard: the first Escape answers the prompt no, keeps what was staged and sends nothing (asked for
// by the tooling, the question shows on the window's next tick); with nothing left of its own the next
// Escape closes it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorEscapeCancelsConfirmFirstTest,
	"Mattekar.UI.Vendor.EscapeCancelsConfirmFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorEscapeCancelsConfirmFirstTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the claim checks are skipped"));
		return true;
	}
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.WindowManager->SetKeyboardClaimStateOverride(true, false);
	FVendorFocusHost Host(Window.Viewport);
	PublishVendor(Window.Model(), 5, true, true);
	Window.Domain->StageVendorBuy(PotionIid, 2);
	Window.ClickCommit();
	if (!TestEqual(TEXT("the commit asks first"), Window.State(), EAcVendorTransactionState::AwaitingConfirmation))
	{
		return false;
	}
	const UAcUiConfirmation* Prompt = Window.Find<UAcUiConfirmation>(TEXT("VendorCommitPrompt"));
	TestTrue(TEXT("in the footer's prompt, holding the keyboard"), Prompt != nullptr && Prompt->IsPending() &&
		Window.WindowManager->GetKeyboardClaimOwner() == Window.Vendor);
	TestEqual(TEXT("and sends nothing yet"), Window.Sent.Num(), 0);
	TestEqual(TEXT("the first Escape answers the prompt"), Window.PressEscape(), FString(TEXT("Vendor (confirmation)")));
	TestEqual(TEXT("it answers the question no"), Window.State(), EAcVendorTransactionState::Idle);
	TestEqual(TEXT("nothing is committed"), Window.Sent.Num(), 0);
	TestEqual(TEXT("the staged purchase stays"), Window.Model().GetVendorStage().Num(), 1);
	TestTrue(TEXT("and the window stays"), Window.Vendor->IsEffectivelyShown());

	// The same question asked from outside the window (ac_inventory vendor_commit) shows on its next
	// tick, and Escape answers it too.
	Window.Domain->CommitVendorTransaction(false);
	Window.Tick();
	TestTrue(TEXT("a commit asked for outside the window shows on its next tick"), Prompt != nullptr &&
		Prompt->IsPending() && Prompt->GetQuestion().ToString().StartsWith(TEXT("Pay this vendor in Trade Notes")));
	TestEqual(TEXT("Escape answers that one no too"), Window.PressEscape(), FString(TEXT("Vendor (confirmation)")));
	TestEqual(TEXT("still sending nothing"), Window.State(), EAcVendorTransactionState::Idle);
	TestEqual(TEXT("with nothing left of its own, the next Escape closes it"), Window.PressEscape(),
		FString(TEXT("Vendor (close)")));
	TestTrue(TEXT("through the client"), Window.Sent.Num() == 1 && Window.Sent[0].Action == AC_INVENTORY_ACTION_VENDOR_CLOSE);
	return true;
}

// While a commit runs the session cannot end. The frame's close sends nothing and the footer says why;
// the first Escape is consumed and says why, a second on the same commit opens the System Menu, and a
// third says why again. Once the trade is over the footer clears, and a new commit blocks the close
// again (its first Escape says why, not the menu).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorCommitBlocksEscapeTest,
	"Mattekar.UI.Vendor.CommitBlocksEscape",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorCommitBlocksEscapeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTests;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	PublishVendor(Window.Model(), 6);
	Window.Domain->StageVendorBuy(PotionIid, 2);
	Window.ClickCommit();
	if (!TestTrue(TEXT("the commit goes to the client"), Window.Sent.Num() == 1 &&
		Window.Sent[0].Action == AC_INVENTORY_ACTION_VENDOR_COMMIT &&
		Window.State() == EAcVendorTransactionState::Running))
	{
		return false;
	}
	FText Reason;
	TestTrue(TEXT("the running commit blocks the close"), Window.Vendor->GetCloseBlockingOperation(Reason) != 0u);

	Window.ClickClose();
	TestEqual(TEXT("the frame's close sends nothing while it runs"), Window.Sent.Num(), 1);
	TestEqual(TEXT("and the footer says why"), Window.Footer(), FString(TEXT("Finishing the trade with the vendor.")));
	TestTrue(TEXT("as a warning"), Window.Vendor->GetWindowFrame()->GetStatusTone() == EAcUiTone::Warning);

	TestEqual(TEXT("the first Escape is the close step's"), Window.PressEscape(), FString(TEXT("Vendor (close)")));
	TestEqual(TEXT("which says why"), Window.Footer(),
		FString(TEXT("Finishing the trade with the vendor. Press Escape again for the menu.")));
	TestTrue(TEXT("and keeps the window, sending nothing"), Window.Vendor->IsEffectivelyShown() && Window.Sent.Num() == 1);
	TestEqual(TEXT("a second Escape on the same commit opens the System Menu"), Window.PressEscape(),
		FString(TEXT("SystemMenu(opened)")));
	TestEqual(TEXT("a third says why again"), Window.PressEscape(), FString(TEXT("Vendor (close)")));

	FAcInventoryDomainTestAccess::Deliver(*Window.Domain,
		Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
	TestEqual(TEXT("the trade is done"), Window.State(), EAcVendorTransactionState::Completed);
	TestTrue(FString::Printf(TEXT("and the footer names the trade, not why the close waited ('%s')"), *Window.Footer()),
		Window.Footer().StartsWith(TEXT("Bought 2 items for ")) && Window.FooterTone() == EAcUiTone::Positive);
	TestEqual(TEXT("nothing blocks the close now"), Window.Vendor->GetCloseBlockingOperation(Reason), uint64(0));

	Window.Domain->StageVendorBuy(LockpickIid, 1);
	Window.ClickCommit();
	if (!TestTrue(TEXT("a second commit runs"), Window.Sent.Num() == 2 &&
		Window.State() == EAcVendorTransactionState::Running))
	{
		return false;
	}
	TestEqual(TEXT("its first Escape says why, not the menu"), Window.PressEscape(), FString(TEXT("Vendor (close)")));
	TestEqual(TEXT("and sends nothing"), Window.Sent.Num(), 2);
	return true;
}

// A sell and a buy commit in two steps (#1855). The vendor answers the sale with its next session, which
// can land before the sale's result and keeps the staged purchase. The purchase goes only once the model
// holds both that refresh and the inventory the sale left (coins in, the item out): the bridge refuses a
// purchase naming an older inventory as stale, which stopped the trade after every sale.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorSellThenBuyAfterRefreshTest,
	"Mattekar.UI.Vendor.SellThenBuyAfterRefresh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorSellThenBuyAfterRefreshTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTests;
	constexpr int64 DaggerIid = 0x80002010;
	constexpr int64 CoinsIid = 0x80002011;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(DaggerIid, TEXT("Dagger"), PackIid, 0)});
	PublishVendorSelling(*Window.Domain, 8, {MakeSellCandidate(DaggerIid, 314, TEXT("Dagger"), 40, 1, 40)}, 1000);
	TestTrue(TEXT("a sale and a purchase are staged"), Window.Domain->StageVendorSell(DaggerIid) &&
		Window.Domain->StageVendorBuy(PotionIid, 1) && Window.Model().GetVendorStage().Num() == 2);
	Window.ClickCommit();
	if (!TestTrue(TEXT("the sale goes first"), Window.Sent.Num() == 1 &&
		Window.Sent[0].Action == AC_INVENTORY_ACTION_VENDOR_COMMIT &&
		(Window.Sent[0].Flags & AC_INVENTORY_REQUEST_VENDOR_SELL) != 0u &&
		Window.State() == EAcVendorTransactionState::Running))
	{
		return false;
	}

	PublishVendorSelling(*Window.Domain, 9, {}, 1040);
	TestTrue(TEXT("the vendor's refresh, landing before the result, keeps the purchase"),
		Window.Model().GetVendorStage().ContainsByPredicate(
			[](const FAcUiVendorStageEntry& Entry) { return !Entry.bSell && Entry.Iid == PotionIid; }));
	FAcUiInventoryOperationResult Sold = Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED);
	Sold.ObservedVendorGeneration = Window.Model().GetVendor().Generation;
	Sold.ObservedInventoryGeneration = Window.Model().GetGeneration() + 1;
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Sold);
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestEqual(TEXT("the purchase waits for the inventory the sale left"), Window.Sent.Num(), 1);
	TestEqual(TEXT("the trade still runs"), Window.State(), EAcVendorTransactionState::Running);

	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(CoinsIid, TEXT("Pyreal"), PackIid, 0, 40)});
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	if (!TestTrue(TEXT("then the purchase goes"), Window.Sent.Num() == 2 &&
		(Window.Sent[1].Flags & AC_INVENTORY_REQUEST_VENDOR_BUY) != 0u))
	{
		return false;
	}
	TestTrue(TEXT("naming the refreshed session and the current generations"),
		Window.Sent[1].VendorSessionGeneration == 9u &&
		Window.Sent[1].VendorGeneration == static_cast<uint64>(Window.Model().GetVendor().Generation) &&
		Window.Sent[1].InventoryGeneration == static_cast<uint64>(Window.Model().GetGeneration()));
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[1], AC_INVENTORY_OPERATION_SUCCEEDED));
	const FAcVendorTransactionStatus Status = Window.Domain->GetVendorTransactionStatus();
	TestTrue(TEXT("both steps complete"), Status.State == EAcVendorTransactionState::Completed &&
		Status.CompletedSteps == 2 && Status.TotalSteps == 2);
	TestEqual(TEXT("nothing is left staged"), Window.Model().GetVendorStage().Num(), 0);
	return true;
}

// A vendor buys whole items (#1855): retail's sell list carries each item's whole stack and the server
// takes the whole item whatever a line says. The staged sale is the stack at retail's price for it (less
// than unit price x quantity); part of a stack is split off first (SellsPartOfAStack).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorSellsWholeStacksTest,
	"Mattekar.UI.Vendor.SellsWholeStacks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorSellsWholeStacksTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTests;
	constexpr int64 ArrowsIid = 0x80002020;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(ArrowsIid, TEXT("Arrow"), PackIid, 0, 10)});
	PublishVendorSelling(*Window.Domain, 10, {MakeSellCandidate(ArrowsIid, 300, TEXT("Arrow"), 1, 10, 9)}, 1000);
	if (!TestTrue(TEXT("the whole stack is"), Window.Domain->StageVendorSell(ArrowsIid) &&
		Window.Model().GetVendorStage().Num() == 1))
	{
		return false;
	}
	const FAcUiVendorStageEntry Entry = Window.Model().GetVendorStage()[0];
	TestTrue(TEXT("all ten, at retail's price for the stack"), Entry.Quantity == 10 && Entry.TotalPrice == 9 &&
		Window.Model().GetVendorSellTotal() == 9);
	const UAcUiStepper* Stepper = Window.Find<UAcUiStepper>(TEXT("VendorStagedQty0"));
	const UTextBlock* Count = Window.Find<UTextBlock>(TEXT("VendorStagedCount0"));
	TestTrue(TEXT("the sale's line offers no quantity to change"), Stepper != nullptr && !Stepper->IsVisible());
	TestTrue(TEXT("it reads the whole stack"), Count != nullptr && Count->IsVisible() &&
		Count->GetText().ToString() == TEXT("10"));

	Window.ClickCommit();
	TestTrue(TEXT("the commit names the whole stack"), Window.Sent.Num() == 1 &&
		Window.Sent[0].VendorLines.Num() == 1 && Window.Sent[0].VendorLines[0].quantity == 10u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorPurchaseStackPriceTest,
	"Mattekar.UI.Vendor.PurchaseStackPrice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorPurchaseStackPriceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTests;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcUiVendor View = MakeVendor(11, true, false, 13);
	View.SellPriceMultiplier = 1.25f;
	FAcUiVendorItem Darts = MakeStock(PotionIid, 300, TEXT("Throwing Dart"), 3, 100);
	Darts.UnitValue = 2;
	FAcInventoryDomainTestAccess::ApplyVendor(*Window.Domain, View, {Darts});
	TestTrue(TEXT("five darts staged"), Window.Domain->StageVendorBuy(PotionIid, 5));
	TestEqual(TEXT("rounded stack price, not five unit prices"), Window.Model().GetVendorBuyTotal(), int64(13));
	TestTrue(TEXT("quantity can be adjusted"), Window.Domain->AdjustVendorStage(PotionIid, false, 4));
	TestEqual(TEXT("four darts cost ten"), Window.Model().GetVendorBuyTotal(), int64(10));
	Window.Domain->AdjustVendorStage(PotionIid, false, 5);
	// A same-session snapshot refresh also recomputes the staged quote.
	++View.Generation;
	FAcInventoryDomainTestAccess::ApplyVendor(*Window.Domain, View, {Darts});
	TestEqual(TEXT("refresh preserves stack rounding"), Window.Model().GetVendorBuyTotal(), int64(13));
	Window.ClickCommit();
	TestTrue(TEXT("exactly thirteen currency is enough to send the purchase"),
		Window.Sent.Num() == 1 && Window.Sent[0].VendorTotal == 13u &&
		Window.Sent[0].VendorLines.Num() == 1 && Window.Sent[0].VendorLines[0].quantity == 5u);
	return true;
}

// The Vendor's size comes from the panel registry (840x620) and it resizes by its frame's grip: it
// grows, and a drag past the minimum holds it at the registry's minimum (640x500, where the goods and
// the trade list each keep a few rows, #2403).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorResizableAtRegistryMinimumTest,
	"Mattekar.UI.Vendor.ResizableAtRegistryMinimum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorResizableAtRegistryMinimumTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTests;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Vendor"));
	if (!TestNotNull(TEXT("the Vendor has a registry row"), Descriptor))
	{
		return false;
	}
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted resize checks are skipped"));
		return true;
	}
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.Inventory->SetInventoryOpen(false);
	PublishVendor(Window.Model(), 7);
	const auto Paint = [&Window]()
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
		}
	};
	Paint();
	UAcHudPanel* Panel = Window.Vendor;
	FVector2D Size = FVector2D::ZeroVector;
	TestTrue(TEXT("the Vendor is resizable"), Window.Vendor->GetHudPanelDiagnostics().bResizable);
	TestTrue(FString::Printf(TEXT("at its registry size (%s)"), *Size.ToString()),
		Window.Vendor->GetResizableSize(Size) && Size.Equals(Descriptor->DefaultSize, 0.5));
	FAcHudPanelResizeFacts Facts;
	TSharedPtr<SWidget> Target;
	if (!TestTrue(TEXT("its frame shows a grip"), Window.Vendor->FindLayoutResizePoint(Facts, Target)))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("a resize stops at the registry minimum (%s)"), *Facts.MinimumSize.ToString()),
		Facts.MinimumSize.Equals(Descriptor->MinSize, 0.5));
	const auto DragGrip = [this, &Window, Panel](const FVector2D& Delta)
	{
		FAcHudPanelResizeFacts Grip;
		TSharedPtr<SWidget> Unused;
		if (!Window.Vendor->FindLayoutResizePoint(Grip, Unused))
		{
			AddError(TEXT("no grip to drag"));
			return;
		}
		const FGeometry& Geometry = Window.Vendor->GetCachedGeometry();
		const FVector2D Release = Grip.PressScreen + Delta * Grip.LayoutScale;
		Panel->NativeOnPreviewMouseButtonDown(Geometry, LeftButton(Grip.PressScreen, true));
		Panel->NativeOnMouseMove(Geometry, LeftButton(Release, true, true));
		Panel->NativeOnMouseButtonUp(Geometry, LeftButton(Release, false));
	};
	DragGrip(FVector2D(80.0, 60.0));
	Window.Vendor->GetResizableSize(Size);
	TestTrue(FString::Printf(TEXT("the grip grows the window (%s)"), *Size.ToString()),
		Size.Equals(Descriptor->DefaultSize + FVector2D(80.0, 60.0), 0.5));
	Paint();
	DragGrip(FVector2D(-400.0, -400.0));
	Window.Vendor->GetResizableSize(Size);
	TestTrue(FString::Printf(TEXT("and a drag past the minimum holds it there (%s)"), *Size.ToString()),
		Size.Equals(Descriptor->MinSize, 0.5));
	return true;
}

// #2321: a row of the vendor's goods shows the Inventory's item tooltip with its price. Before an
// appraisal it has the name, the price and "Appraising..." (the row's hover asks for it; nothing to
// Inspect); the appraisal (off the UI-event ring, which the domain used to drop for an item the player
// does not own) fills in its make and weapon lines, survives the next inventory snapshot, and goes
// when the session ends. The player's own items' offer is their Inventory tooltip's (#2403,
// Mattekar.UI.Inventory.VendorOfferTooltip).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorSaleItemTooltipTest,
	"Mattekar.UI.Vendor.SaleItemTooltip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorSaleItemTooltipTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTests;
	constexpr int64 DaggerIid = 0x80003001;
	constexpr int64 ArrowsIid = 0x80003002;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	const auto Has = [](const FAcUiRichTooltipContent& Content, const TCHAR* Text, const TCHAR* Value = TEXT(""))
	{
		return Content.Lines.ContainsByPredicate([Text, Value](const FAcUiRichTooltipLine& Line)
		{
			return Line.Text.ToString() == Text && Line.Value.ToString() == Value;
		});
	};
	const auto RowFor = [&Window](const TCHAR* Prefix, int64 Iid) -> UAcUiListRow*
	{
		for (int32 Index = 0; Index < 8; ++Index)
		{
			UAcUiListRow* Row = Window.Find<UAcUiListRow>(*FString::Printf(TEXT("%s%d"), Prefix, Index));
			if (Row != nullptr && Row->IsVisible() && Row->GetPayload().Id == Iid)
			{
				return Row;
			}
		}
		return nullptr;
	};
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(ArrowsIid, TEXT("Arrow"), PackIid, 0, 10)});
	FAcUiVendorItem Dagger = MakeUnlimitedStock(DaggerIid, 314, TEXT("Dagger"), 50);
	PublishVendorSelling(*Window.Domain, 3, {Dagger, MakeSellCandidate(ArrowsIid, 300, TEXT("Arrow"), 1, 10, 9)}, 1000);
	UAcUiListRow* DaggerRow = RowFor(TEXT("VendorStockRow"), DaggerIid);
	if (!TestNotNull(TEXT("the dagger has a row in For sale"), DaggerRow))
	{
		return false;
	}

	const FAcUiRichTooltipContent Bare = UAcTooltipWidget::GetRichContent(DaggerRow);
	TestTrue(TEXT("the row's tooltip is the item tooltip, titled by its name"), !Bare.Lines.IsEmpty() &&
		Bare.Lines[0].Kind == EAcUiRichTooltipLineKind::Title && Bare.Lines[0].Text.ToString() == TEXT("Dagger"));
	TestTrue(TEXT("with the vendor's price"), Has(Bare, TEXT("Price"), TEXT("50")));
	TestTrue(TEXT("before its appraisal it says one is coming"), Has(Bare, TEXT("Appraising...")));
	TestFalse(TEXT("and points at no Inspect (the vendor's goods have none)"), Bare.ToText().ToString().Contains(TEXT("Inspect")));
	DaggerRow->OnPayloadHovered().Broadcast(*DaggerRow, DaggerRow->GetPayload());

	FAcUiAppraisal Appraisal;
	Appraisal.Iid = DaggerIid;
	Appraisal.bSuccess = true;
	Appraisal.bHasValue = true;
	Appraisal.Value = 40;
	Appraisal.bHasEncumbrance = true;
	Appraisal.Encumbrance = 135;
	Appraisal.bHasWeapon = true;
	Appraisal.WeaponDamage = 4;
	Appraisal.WeaponTime = 20;
	Appraisal.DamageType = 0x003;
	FAcInventoryDomainTestAccess::Appraise(*Window.Domain, Appraisal);
	const FAcUiRichTooltipContent Rich = UAcTooltipWidget::GetRichContent(DaggerRow);
	TestTrue(TEXT("its appraisal is kept although the player doesn't own it"),
		Has(Rich, TEXT("Value"), TEXT("40")) && Has(Rich, TEXT("Burden"), TEXT("135")));
	TestTrue(TEXT("its weapon lines show"), Rich.Lines.ContainsByPredicate([](const FAcUiRichTooltipLine& Line)
	{
		return Line.Text.ToString() == TEXT("Damage");
	}));
	TestTrue(TEXT("the price stays"), Has(Rich, TEXT("Price"), TEXT("50")));
	TestFalse(TEXT("and nothing is coming any more"), Has(Rich, TEXT("Appraising...")));
	DaggerRow->OnPayloadUnhovered().Broadcast(*DaggerRow, DaggerRow->GetPayload());

	FAcUiInventoryDetail Kept;
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(ArrowsIid, TEXT("Arrow"), PackIid, 0, 10)});
	TestTrue(TEXT("the next inventory snapshot keeps the vendor's item's appraisal"),
		Window.Model().GetItemDetail(DaggerIid, Kept));

	PublishVendor(Window.Model(), 3, false);
	TestFalse(TEXT("the session's end drops the vendor's item's appraisal"), Window.Model().GetItemDetail(DaggerIid, Kept));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
