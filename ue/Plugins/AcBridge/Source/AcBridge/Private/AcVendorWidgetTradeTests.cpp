#include "AcVendorWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInventoryDragOperation.h"
#include "AcInventoryHelpers.h"
#include "AcTargetedUseDomain.h"
#include "AcUiKitConformance.h"
#include "AcUiTextCheck.h"
#include "AcVendorWidgetParts.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiCurrency.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTextField.h"
#include "Kit/SAcUiWindowFrame.h"

#include "Components/HorizontalBox.h"
#include "Components/TextBlock.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"

#include "AcVendorWidgetTestFixture.h"

// ADR 0046 P3-19, the Vendor's trade: a double-click on the vendor's goods puts one more on the trade
// list, the player's items go on it whole from the Inventory (#2403), a purchase's quantity is a stepper capped at retail's 5,000, the
// commit asks in the footer when it gives something up, and the footer says only what the game does
// not (a refusal, not enough money) in the player's words.

namespace AcVendorWidgetTradeTests
{
	using namespace AcVendorWidgetTests;

	constexpr int64 DaggerIid = 0x80002010;
	constexpr int64 StoneIid = 0x80002011;
	constexpr int64 ArrowIid = 0x80002012;

	/** The player's Dagger (the vendor pays 40) in the pack, published with the vendor's answer. */
	inline void PublishWithDagger(FVendorWindow& Window, int32 Session, int64 Available, bool bWorn = false,
		bool bAlternateCurrency = false)
	{
		Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(DaggerIid, TEXT("Dagger"), PackIid, 0)});
		FAcUiVendorItem Dagger = MakeSellCandidate(DaggerIid, 314, TEXT("Dagger"), 40, 1, 40);
		if (bWorn)
		{
			Dagger.Flags |= AC_VENDOR_ITEM_WIELDED;
		}
		PublishVendorSelling(*Window.Domain, Session, {Dagger}, Available, bAlternateCurrency);
	}

	inline const FAcUiVendorStageEntry* Line(const FVendorWindow& Window, int64 Iid, bool bSell)
	{
		static TArray<FAcUiVendorStageEntry> Stage;
		Stage = Window.Model().GetVendorStage();
		return Stage.FindByPredicate([Iid, bSell](const FAcUiVendorStageEntry& Entry)
		{
			return Entry.Iid == Iid && Entry.bSell == bSell;
		});
	}

	/** No digits and no "error": the player's words, never a code. */
	inline bool IsPlayerCopy(const FString& Text)
	{
		for (const TCHAR Character : Text)
		{
			if (FChar::IsDigit(Character))
			{
				return false;
			}
		}
		return !Text.IsEmpty() && !Text.Contains(TEXT("error"));
	}
}

// A double-click on the vendor's goods puts one on the buy list, and another double-click one more; a
// click only selects. The player's items are not listed (#2403): staged from the Inventory, the whole of
// one goes on the sell list (once), and one the vendor will not buy stages nothing, the footer saying why.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorStageByDoubleClickTest,
	"Mattekar.UI.Vendor.StageByDoubleClick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorStageByDoubleClickTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTradeTests;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(DaggerIid, TEXT("Dagger"), PackIid, 0),
		MakeItem(StoneIid, TEXT("Mana Stone"), PackIid, 1)});
	FAcUiVendorItem Stone = MakeSellCandidate(StoneIid, 2436, TEXT("Mana Stone"), 30, 1, 30);
	Stone.Flags = AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE | AC_VENDOR_ITEM_REJECTED_MAGIC;
	PublishVendorSelling(*Window.Domain, 20,
		{MakeSellCandidate(DaggerIid, 314, TEXT("Dagger"), 40, 1, 40), Stone}, 1000);

	UAcUiListRow* Potion = Window.Find<UAcUiListRow>(TEXT("VendorStockRow0"));
	if (!TestTrue(TEXT("the vendor's goods are rows, the potion first"), Potion != nullptr &&
		Potion->GetCellText(1).ToString() == TEXT("Healing Potion")))
	{
		return false;
	}
	Potion->OnClicked.Broadcast();
	TestTrue(TEXT("a click selects the row"), Potion->IsSelected());
	TestEqual(TEXT("and stages nothing"), Window.Model().GetVendorStage().Num(), 0);
	TestTrue(TEXT("a double-click puts one on the buy list"), Window.DoubleClickRow(TEXT("VendorStockRow0")) &&
		Line(Window, PotionIid, false) != nullptr && Line(Window, PotionIid, false)->Quantity == 1);
	TestTrue(TEXT("another double-click one more"), Window.DoubleClickRow(TEXT("VendorStockRow0")) &&
		Line(Window, PotionIid, false)->Quantity == 2);
	const UAcUiItemSlot* StagedItem = Window.Find<UAcUiItemSlot>(TEXT("VendorStagedItem0"));
	const UAcUiItemSlot* ListedItem = Potion->GetCellItemSlot(0);
	TestTrue(TEXT("the line shows the item's art, as its row does"), StagedItem != nullptr && ListedItem != nullptr &&
		!StagedItem->IsEmpty() && StagedItem->GetArt().Base == ListedItem->GetArt().Base &&
		StagedItem->GetArt().Backdrop == ListedItem->GetArt().Backdrop);
	TestEqual(TEXT("how many the vendor has is the row's slot count"), ListedItem != nullptr
		? ListedItem->GetCountText().ToString() : FString(), FString(TEXT("20")));
	const UTextBlock* Buying = Window.Find<UTextBlock>(TEXT("VendorStagedHeading0"));
	TestTrue(TEXT("under the purchases' label"), Buying && Buying->IsVisible() && Buying->GetText().ToString() == TEXT("Buying"));

	TestNull(TEXT("the player's items are not listed (the Inventory sells them)"),
		Window.Find<UAcUiListRow>(TEXT("VendorSellRow0")));
	TestTrue(TEXT("staged from the Inventory, the whole of the dagger goes on the sell list"), Window.StageSale(DaggerIid) &&
		Line(Window, DaggerIid, true) != nullptr && Line(Window, DaggerIid, true)->Quantity == 1);
	Window.StageSale(DaggerIid);
	TestEqual(TEXT("once"), Window.Model().GetVendorStage().Num(), 2);
	TestTrue(TEXT("one the vendor won't buy stages nothing"), Window.StageSale(StoneIid) && !Line(Window, StoneIid, true));
	TestEqual(TEXT("and the footer says why"), Window.Footer(), FString(TEXT("This vendor doesn't buy magical items.")));
	return true;
}

// A purchase line holds at most retail's 5,000 (and no more than the vendor has): the stepper's range,
// a typed 9999, the model and the commit all agree. A sale's line has no stepper.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorStepperCaps5000Test,
	"Mattekar.UI.Vendor.StepperCaps5000",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorStepperCaps5000Test::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTradeTests;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcInventoryDomainTestAccess::ApplyVendor(*Window.Domain, MakeVendor(21, true, false, 10000000),
		{MakeUnlimitedStock(ArrowIid, 300, TEXT("Arrow"), 1), MakeStock(LockpickIid, 513, TEXT("Lockpick"), 400, 5)});
	Window.Domain->StageVendorBuy(ArrowIid, 1);
	UAcUiStepper* Stepper = Window.Find<UAcUiStepper>(TEXT("VendorStagedQty0"));
	if (!TestTrue(TEXT("a purchase's quantity is a stepper"), Stepper != nullptr && Stepper->IsVisible()))
	{
		return false;
	}
	TestTrue(TEXT("unlimited stock: from 1 to retail's 5,000"), Stepper->GetMinimum() == 1 && Stepper->GetMaximum() == 5000);
	UAcUiTextField* Field = Stepper->GetField();
	if (!TestNotNull(TEXT("its field is built"), Field))
	{
		return false;
	}
	Field->SetText(FText::FromString(TEXT("9999")));
	Field->OnTextCommitted.Broadcast(Field->GetText(), ETextCommit::OnEnter);
	TestEqual(TEXT("a typed 9999 stages 5,000"), Line(Window, ArrowIid, false)->Quantity, int64(5000));
	TestEqual(TEXT("and reads back 5,000"), Stepper->GetValue(), 5000);
	TestTrue(TEXT("the model caps a larger ask too"), Window.Domain->AdjustVendorStage(ArrowIid, false, 7000) &&
		Line(Window, ArrowIid, false)->Quantity == 5000);
	Window.Domain->StageVendorBuy(LockpickIid, 1);
	const UAcUiStepper* Second = Window.Find<UAcUiStepper>(TEXT("VendorStagedQty1"));
	TestTrue(TEXT("finite stock: up to what the vendor has"), Second != nullptr && Second->GetMaximum() == 5);
	Window.ClickCommit();
	TestTrue(TEXT("the commit asks for the capped line"), Window.Sent.Num() == 1 &&
		Window.Sent[0].VendorLines.ContainsByPredicate([](const AcVendorTransactionLine& Sent)
		{
			return Sent.iid == static_cast<uint32>(ArrowIid) && Sent.quantity == 5000u;
		}));
	return true;
}

// A commit that gives up something the player wears asks first, in the footer, and holds the keyboard:
// nothing is sent. Escape ("Vendor (confirmation)") answers it no and the sell list stays; Confirm sends
// the sale. Giving up a worn item is Destructive, and Cancel reads "Keep".
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorCommitConfirmClaimTest,
	"Mattekar.UI.Vendor.CommitConfirmClaim",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorCommitConfirmClaimTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTradeTests;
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
	PublishWithDagger(Window, 22, 1000, true);
	Window.StageSale(DaggerIid);
	UAcUiConfirmation* Prompt = Window.Find<UAcUiConfirmation>(TEXT("VendorCommitPrompt"));
	const UAcUiButton* Commit = Window.Find<UAcUiButton>(TEXT("VendorCommit"));
	if (!TestTrue(TEXT("the commit reads Sell"), Prompt != nullptr && Commit != nullptr &&
		Commit->GetLabel().ToString() == TEXT("Sell") && Commit->GetIsEnabled()))
	{
		return false;
	}
	Window.ClickCommit();
	TestTrue(TEXT("selling a worn item asks first"), Prompt->IsPending() &&
		Prompt->GetQuestion().ToString() == TEXT("Sell your equipped Dagger?"));
	TestTrue(TEXT("Destructive, with Keep"), Prompt->GetConfirmButton() != nullptr &&
		Prompt->GetConfirmButton()->GetRole() == EAcUiButtonRole::Destructive &&
		Prompt->GetCancelButton()->GetLabel().ToString() == TEXT("Keep"));
	TestTrue(TEXT("holding the keyboard"), Window.WindowManager->GetKeyboardClaimOwner() == Window.Vendor);
	TestEqual(TEXT("nothing is sent"), Window.Sent.Num(), 0);
	TestEqual(TEXT("the domain says the same"), Window.Domain->GetVendorTransactionStatus().Message,
		FString(TEXT("Sell your equipped Dagger?")));
	TestEqual(TEXT("Escape answers the prompt"), Window.PressEscape(), FString(TEXT("Vendor (confirmation)")));
	TestTrue(TEXT("no: nothing sent, the sell list stays"), Window.Sent.Num() == 0 &&
		Window.State() == EAcVendorTransactionState::Idle && Line(Window, DaggerIid, true) != nullptr);
	TestFalse(TEXT("and the keyboard goes back"), Window.WindowManager->GetKeyboardClaimOwner() == Window.Vendor);
	Window.ClickCommit();
	TestTrue(TEXT("asked again"), Prompt->IsPending());
	Prompt->Confirm();
	TestTrue(TEXT("Confirm sends the sale"), Window.Sent.Num() == 1 &&
		(Window.Sent[0].Flags & AC_INVENTORY_REQUEST_VENDOR_SELL) != 0u &&
		Window.State() == EAcVendorTransactionState::Running);
	TestFalse(TEXT("and the prompt is gone"), Prompt->IsPending());

	// A question left open when the session ends goes with it: the next session asks nothing.
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
	PublishWithDagger(Window, 32, 1000, true);
	Window.StageSale(DaggerIid);
	Window.ClickCommit();
	TestTrue(TEXT("asked in the next session"), Prompt->IsPending());
	FAcInventoryDomainTestAccess::ApplyVendor(*Window.Domain, MakeVendor(32, false, false, 1000), {});
	TestTrue(TEXT("the session's end answers nothing and waits for nothing"), !Prompt->IsPending() &&
		Window.State() == EAcVendorTransactionState::Idle);
	PublishWithDagger(Window, 33, 1000, true);
	TestTrue(TEXT("the next session starts with no question"), !Prompt->IsPending() &&
		Window.State() == EAcVendorTransactionState::Idle && Window.Sent.Num() == 1);
	return true;
}

// A refused step says what happened in the player's words (no codes): a refused purchase, a purchase
// refused after its sale went through, and an outcome nobody reported. What did not go stays staged.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorRefusalCopyTest,
	"Mattekar.UI.Vendor.RefusalCopy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorRefusalCopyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTradeTests;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	PublishVendor(Window.Model(), 23);
	Window.DoubleClickRow(TEXT("VendorStockRow0"));
	Window.ClickCommit();
	if (!TestEqual(TEXT("the purchase goes"), Window.Sent.Num(), 1))
	{
		return false;
	}
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain,
		Answer(Window.Sent[0], AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED));
	Window.Tick();
	TestEqual(TEXT("a refused purchase"), Window.Footer(), FString(TEXT("The vendor wouldn't sell you that. Nothing was bought.")));
	TestTrue(TEXT("as a refusal, in words"), Window.FooterTone() == EAcUiTone::Negative && IsPlayerCopy(Window.Footer()));
	TestTrue(TEXT("the buy list stays"), Line(Window, PotionIid, false) != nullptr);

	Window.ClickCommit();
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_INDETERMINATE));
	Window.Tick();
	TestEqual(TEXT("an outcome nobody reported"), Window.Footer(),
		FString(TEXT("Couldn't confirm the purchase. Check your pack.")));

	// A refused sale names what the vendor wouldn't buy, and keeps it on the sell list.
	Window.Domain->ClearVendorStage();
	PublishWithDagger(Window, 24, 1000);
	Window.StageSale(DaggerIid);
	Window.ClickCommit();
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain,
		Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED));
	Window.Tick();
	TestEqual(TEXT("a refused sale names the item"), Window.Footer(),
		FString(TEXT("The vendor won't buy your Dagger. Nothing was sold.")));
	TestTrue(TEXT("the refused item stays on the sell list"), Line(Window, DaggerIid, true) != nullptr);

	using AcInventoryHelpers::VendorRefusalText;
	FAcUiVendorStageEntry Arrow;
	Arrow.bSell = true;
	Arrow.Name = TEXT("Arrow");
	FAcUiVendorStageEntry Dart = Arrow;
	Dart.Name = TEXT("Dart");
	FAcUiVendorStageEntry Rock = Arrow;
	Rock.Name = TEXT("Rock");
	FAcUiVendorStageEntry Unnamed = Arrow;
	Unnamed.Name.Reset();
	const auto RefusedSale = [](TConstArrayView<FAcUiVendorStageEntry> Lines)
	{
		return VendorRefusalText(AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED, true, false, Lines)
			.ToString();
	};
	TestEqual(TEXT("two refused items are both named"), RefusedSale({Arrow, Dart}),
		FString(TEXT("The vendor won't buy your Arrow and Dart. Nothing was sold.")));
	TestEqual(TEXT("past two, the rest are counted"), RefusedSale({Arrow, Dart, Rock}),
		FString(TEXT("The vendor won't buy your Arrow and 2 more. Nothing was sold.")));
	TestEqual(TEXT("one more is still a count"), RefusedSale({Arrow, Unnamed}),
		FString(TEXT("The vendor won't buy your Arrow and 1 more. Nothing was sold.")));
	TestEqual(TEXT("a name staged twice is said once"), RefusedSale({Arrow, Arrow}),
		FString(TEXT("The vendor won't buy your Arrow. Nothing was sold.")));
	TestEqual(TEXT("no names: the whole list, never an id"), RefusedSale({Unnamed}),
		FString(TEXT("The vendor wouldn't take your sell list. Nothing was sold.")));
	TestEqual(TEXT("a server refusal names the item"), VendorRefusalText(AC_INVENTORY_OPERATION_FAILED,
		AC_INVENTORY_ERROR_SERVER_REFUSED, true, false, {Arrow}).ToString(),
		FString(TEXT("The vendor won't buy your Arrow. Nothing was sold.")));
	TestEqual(TEXT("a request the vendor never saw names nothing"), VendorRefusalText(AC_INVENTORY_OPERATION_FAILED,
		AC_INVENTORY_ERROR_INVALID_REQUEST, true, false, {Arrow}).ToString(),
		FString(TEXT("The vendor wouldn't take your sell list. Nothing was sold.")));
	TestEqual(TEXT("a busy game names nothing"), VendorRefusalText(AC_INVENTORY_OPERATION_FAILED,
		AC_INVENTORY_ERROR_NATIVE_NOT_READY, true, false, {Arrow}).ToString(), FString(TEXT("The game is busy. Try again.")));
	TestEqual(TEXT("a purchase refused after its sale"), VendorRefusalText(AC_INVENTORY_OPERATION_FAILED,
		AC_INVENTORY_ERROR_NATIVE_REJECTED, false, true, {}).ToString(),
		FString(TEXT("Sold. The vendor wouldn't sell you your buy list; it's still here.")));
	TestEqual(TEXT("goods that changed first"), VendorRefusalText(AC_INVENTORY_OPERATION_FAILED,
		AC_INVENTORY_ERROR_STALE_GENERATION, false, false, {}).ToString(),
		FString(TEXT("The vendor's goods changed first. Check your lists and try again.")));
	for (const int32 Error : {AC_INVENTORY_ERROR_NATIVE_NOT_READY, AC_INVENTORY_ERROR_INVALID_REQUEST,
		AC_INVENTORY_ERROR_TIMEOUT, AC_INVENTORY_ERROR_HOOK_INCOMPATIBLE})
	{
		const FString Text = VendorRefusalText(AC_INVENTORY_OPERATION_FAILED, Error, false, false, {}).ToString();
		TestTrue(FString::Printf(TEXT("error %d reads as words: '%s'"), Error, *Text), IsPlayerCopy(Text));
	}
	return true;
}

// A trade is reported whole: a sale of several items is one summary in the footer ("Sold 3 items for
// 70 pyreals."), never its first item; one item is named. A sale nobody reported on is settled from the
// pack and the purse: all of it gone (or the whole payout in the purse) is the sale, part of it gone says
// what sold and keeps the rest staged, nothing changed can't be confirmed. The question names the list too.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorSaleSummaryTest,
	"Mattekar.UI.Vendor.SaleSummary",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorSaleSummaryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTradeTests;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	const TArray<FAcUiInventoryItem> Pack = {MakePack(PackIid, TEXT("Pack"), 0),
		MakeItem(DaggerIid, TEXT("Dagger"), PackIid, 0), MakeItem(StoneIid, TEXT("Mana Stone"), PackIid, 1),
		MakeItem(ArrowIid, TEXT("Arrows"), PackIid, 2, 10)};
	const TArray<FAcUiVendorItem> Candidates = {MakeSellCandidate(DaggerIid, 314, TEXT("Dagger"), 40, 1, 40),
		MakeSellCandidate(StoneIid, 2436, TEXT("Mana Stone"), 20, 1, 20),
		MakeSellCandidate(ArrowIid, 300, TEXT("Arrows"), 1, 10, 10)};
	const auto StageAll = [&Window, &Pack, &Candidates](int32 Session, int64 Purse)
	{
		Publish(Window.Model(), Pack);
		PublishVendorSelling(*Window.Domain, Session, Candidates, Purse);
		// Staged by name: the summary names what the vendor refused in staging order.
		for (const int64 Iid : {ArrowIid, DaggerIid, StoneIid})
		{
			Window.StageSale(Iid);
		}
		Window.ClickCommit();
	};

	StageAll(40, 1000);
	if (!TestEqual(TEXT("the sale goes as one request"), Window.Sent.Num(), 1))
	{
		return false;
	}
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));
	Window.Tick();
	TestEqual(TEXT("a sale of three is one summary"), Window.Footer(), FString(TEXT("Sold 3 items for 70 pyreals.")));
	TestEqual(TEXT("said as a success"), Window.FooterTone(), EAcUiTone::Positive);

	// Nobody said, and the pack shows all of it gone: that is the sale.
	StageAll(41, 1000);
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0)});
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_INDETERMINATE,
		AC_INVENTORY_ERROR_TIMEOUT));
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	Window.Tick();
	TestEqual(TEXT("an unreported sale the pack shows gone"), Window.Footer(), FString(TEXT("Sold 3 items for 70 pyreals.")));

	// Nothing gone, but the purse holds the whole payout: the pack has not caught up; the sale landed.
	StageAll(42, 1000);
	PublishVendorSelling(*Window.Domain, 42, Candidates, 1070);
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_INDETERMINATE,
		AC_INVENTORY_ERROR_TIMEOUT));
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	Window.Tick();
	TestEqual(TEXT("an unreported sale the purse shows paid"), Window.Footer(), FString(TEXT("Sold 3 items for 70 pyreals.")));

	// Part of it gone: say what sold, keep the rest on the sell list.
	StageAll(43, 1000);
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(StoneIid, TEXT("Mana Stone"), PackIid, 0),
		MakeItem(ArrowIid, TEXT("Arrows"), PackIid, 1, 10)});
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_INDETERMINATE,
		AC_INVENTORY_ERROR_TIMEOUT));
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	Window.Tick();
	TestEqual(TEXT("a sale the vendor only partly took"), Window.Footer(),
		FString(TEXT("Sold 1 of 3 items for 40 pyreals. The vendor won't buy: Arrows and Mana Stone.")));
	TestEqual(TEXT("as a warning"), Window.FooterTone(), EAcUiTone::Warning);
	TestTrue(TEXT("what sold leaves the sell list, the rest stays"), !Line(Window, DaggerIid, true) &&
		Line(Window, StoneIid, true) && Line(Window, ArrowIid, true));

	// Nothing gone and nothing paid: it can't be confirmed.
	StageAll(44, 1000);
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_INDETERMINATE,
		AC_INVENTORY_ERROR_TIMEOUT));
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	Window.Tick();
	TestEqual(TEXT("an unknown sale"), Window.Footer(), FString(TEXT("Couldn't confirm the sale. Check your pack.")));
	TestEqual(TEXT("as a refusal"), Window.FooterTone(), EAcUiTone::Negative);

	// The result can come before the snapshots it saw (a frame reads results first): the sale waits for
	// them, then is settled from what they show.
	StageAll(46, 1000);
	FAcUiInventoryOperationResult Early = Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_INDETERMINATE,
		AC_INVENTORY_ERROR_TIMEOUT);
	Early.ObservedInventoryGeneration = Window.Model().GetGeneration() + 1;
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Early);
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestEqual(TEXT("an unreported sale waits for the pack it saw"), Window.State(), EAcVendorTransactionState::Running);
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0)});
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	Window.Tick();
	TestEqual(TEXT("then settles from it"), Window.Footer(), FString(TEXT("Sold 3 items for 70 pyreals.")));

	// The words go with the vendor.
	FAcInventoryDomainTestAccess::ApplyVendor(*Window.Domain, MakeVendor(46, false, false, 1070), {});
	TestTrue(TEXT("a finished trade's words end with the vendor"),
		Window.Domain->GetVendorTransactionStatus().State == EAcVendorTransactionState::Idle &&
		Window.Domain->GetVendorTransactionStatus().Message.IsEmpty());

	// One item is named.
	Window.Domain->ClearVendorStage();
	PublishWithDagger(Window, 47, 1000);
	Window.StageSale(DaggerIid);
	Window.ClickCommit();
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent.Last(), AC_INVENTORY_OPERATION_SUCCEEDED));
	Window.Tick();
	TestEqual(TEXT("one item is named"), Window.Footer(), FString(TEXT("Sold the Dagger for 40 pyreals.")));

	// The question names the list, never just its first item.
	FAcUiVendorStageEntry Sword;
	Sword.bSell = true;
	Sword.Name = TEXT("Sword");
	Sword.TotalPrice = 300000;
	FAcUiVendorStageEntry Worn = Sword;
	Worn.Name = TEXT("Shield");
	Worn.TotalPrice = 50;
	Worn.bEquipped = true;
	FAcUiVendorStageEntry Plain = Sword;
	Plain.Name = TEXT("Rock");
	Plain.TotalPrice = 5;
	const FAcUiVendor Vendor = Window.Model().GetVendor();
	using AcInventoryHelpers::VendorConfirmationQuestion;
	TestEqual(TEXT("a valuable sale of several names the total"),
		VendorConfirmationQuestion(Vendor, {Sword, Plain}, 0).ToString(), FString(TEXT("Sell 2 items for 300,005 pyreals?")));
	TestEqual(TEXT("one valuable item is named"),
		VendorConfirmationQuestion(Vendor, {Sword}, 0).ToString(), FString(TEXT("Sell Sword for 300,000 pyreals?")));
	TestEqual(TEXT("a worn item among several says so"),
		VendorConfirmationQuestion(Vendor, {Plain, Worn}, 0).ToString(),
		FString(TEXT("Sell 2 items, including your equipped Shield?")));

	// A partial sale names what stayed; past two names it counts the rest, and with no name it says "the rest".
	using AcInventoryHelpers::VendorPartialSaleText;
	FAcUiVendorStageEntry Arrow = Plain;
	Arrow.Name = TEXT("Arrow");
	FAcUiVendorStageEntry Unnamed = Plain;
	Unnamed.Name.Reset();
	TestEqual(TEXT("one unsold item is named"), VendorPartialSaleText(9, 10, 1234, {Arrow}).ToString(),
		FString(TEXT("Sold 9 of 10 items for 1,234 pyreals. The vendor won't buy: Arrow.")));
	TestEqual(TEXT("past two, counted"), VendorPartialSaleText(2, 5, 50, {Arrow, Sword, Plain}).ToString(),
		FString(TEXT("Sold 2 of 5 items for 50 pyreals. The vendor won't buy: Arrow and 2 more.")));
	TestEqual(TEXT("no names, never an id"), VendorPartialSaleText(1, 2, 40, {Unnamed}).ToString(),
		FString(TEXT("Sold 1 of 2 items for 40 pyreals. The vendor didn't take the rest.")));

	// #1992: the unit agrees with the amount; one pyreal is "1 pyreal" (a split-off dart at Renald).
	using AcInventoryHelpers::VendorTradeSummary;
	FAcUiVendorStageEntry Dart = Plain;
	Dart.Name = TEXT("Throwing Dart");
	Dart.TotalPrice = 1;
	TestEqual(TEXT("one item for 1 pyreal"), VendorTradeSummary(Vendor, {Dart}, true).ToString(),
		FString(TEXT("Sold the Throwing Dart for 1 pyreal.")));
	FAcUiVendorStageEntry Bought = Dart;
	Bought.bSell = false;
	Bought.Quantity = 2;
	TestEqual(TEXT("a purchase for 1 pyreal"), VendorTradeSummary(Vendor, {Bought}, false).ToString(),
		FString(TEXT("Bought 2 items for 1 pyreal.")));
	TestEqual(TEXT("a partial sale for 1 pyreal"), VendorPartialSaleText(1, 2, 1, {Arrow}).ToString(),
		FString(TEXT("Sold 1 of 2 items for 1 pyreal. The vendor won't buy: Arrow.")));
	FAcUiVendor Bounded = Vendor;
	Bounded.MinimumValue = 1;
	Bounded.MaximumValue = 5000;
	TestEqual(TEXT("a minimum of 1 pyreal"),
		AcVendorWidgetParts::RefusalDetail(AC_VENDOR_ITEM_REJECTED_BELOW_MIN, Bounded).ToString(),
		FString(TEXT("This vendor buys only items worth at least 1 pyreal.")));
	TestEqual(TEXT("a maximum of several"),
		AcVendorWidgetParts::RefusalDetail(AC_VENDOR_ITEM_REJECTED_ABOVE_MAX, Bounded).ToString(),
		FString(TEXT("This vendor buys only items worth up to 5,000 pyreals.")));
	return true;
}

namespace AcVendorWidgetTradeTests
{
	constexpr int64 DartsIid = 0x80002030;
	constexpr int64 SplitDartsIid = 0x80002031;
	constexpr int64 DartWcid = 300;

	/** The player's Throwing Darts, Stack of them in the pack (the vendor pays 1 each), and SplitStack more split off. */
	inline void PublishDarts(FVendorWindow& Window, int32 Stack, int32 SplitStack = 0)
	{
		TArray<FAcUiInventoryItem> Items = {MakePack(PackIid, TEXT("Pack"), 0),
			MakeItem(DartsIid, TEXT("Throwing Dart"), PackIid, 0, Stack)};
		TArray<FAcUiVendorItem> Candidates = {MakeSellCandidate(DartsIid, DartWcid, TEXT("Throwing Dart"), 1, Stack, Stack)};
		if (SplitStack > 0)
		{
			Items.Add(MakeItem(SplitDartsIid, TEXT("Throwing Dart"), PackIid, 1, SplitStack));
			Candidates.Add(MakeSellCandidate(SplitDartsIid, DartWcid, TEXT("Throwing Dart"), 1, SplitStack, SplitStack));
		}
		Publish(Window.Model(), MoveTemp(Items));
		PublishVendorSelling(*Window.Domain, 10, MoveTemp(Candidates), 1000);
	}
}

// Part of a stack sells as a stack of its own (#1968), as retail's sell list does. Staging 5 of 10 splits
// the 5 off into the stack's own pack. Nothing is staged, and the commit waits, until the split succeeds
// and the new stack shows among the player's items; then it is staged whole, so the commit names it and
// all 5. Taking a staged stack's line down splits too, the part's line taking the whole's place. A split
// that fails stages nothing, sends nothing more and says so; a split-off stack that never shows, or two
// that could be it, is left for the player; clearing the list drops it; a refused item is not split.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorSellsPartOfAStackTest,
	"Mattekar.UI.Vendor.SellsPartOfAStack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorSellsPartOfAStackTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTradeTests;
	{
		FVendorWindow Window;
		if (!Window.Open(*this))
		{
			return false;
		}
		PublishDarts(Window, 10);
		if (!TestTrue(TEXT("staging 5 of the 10 is taken"), Window.Domain->StageVendorSell(DartsIid, 5)) ||
			!TestEqual(TEXT("as one request"), Window.Sent.Num(), 1))
		{
			return false;
		}
		const FAcInventoryOperationRequest Split = Window.Sent[0];
		TestTrue(TEXT("a split of 5 into the stack's own pack, after what it holds"),
			Split.Action == AC_INVENTORY_ACTION_SPLIT && Split.SourceIid == static_cast<uint32>(DartsIid) &&
			Split.DestinationIid == static_cast<uint32>(PackIid) && Split.OrdinalOrWieldLocation == 1u &&
			Split.Quantity == 5u);
		TestEqual(TEXT("nothing is staged yet"), Window.Model().GetVendorStage().Num(), 0);
		Window.Tick();
		TestEqual(TEXT("the footer says what is happening"), Window.Footer(), FString(TEXT("Splitting off 5 to sell.")));
		TestEqual(TEXT("plainly, not as a warning"), Window.FooterTone(), EAcUiTone::Normal);

		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Split, AC_INVENTORY_OPERATION_SUCCEEDED));
		FAcInventoryDomainTestAccess::Tick(*Window.Domain);
		TestTrue(TEXT("until the new stack shows, nothing is staged"), Window.Model().GetVendorStage().Num() == 0 &&
			Window.Domain->IsVendorSplitSalePending());
		TestTrue(TEXT("and a commit waits"), Window.Domain->StageVendorBuy(PotionIid, 1) &&
			!Window.Domain->CommitVendorTransaction(true) && Window.Sent.Num() == 1);
		Window.Domain->UnstageVendorItem(PotionIid, false);

		PublishDarts(Window, 5, 5);
		FAcInventoryDomainTestAccess::Tick(*Window.Domain);
		const FAcUiVendorStageEntry* Part = Line(Window, SplitDartsIid, true);
		TestTrue(TEXT("the new stack is staged whole"), Part != nullptr && Part->Quantity == 5 &&
			Window.Model().GetVendorStage().Num() == 1 && !Window.Domain->IsVendorSplitSalePending());
		Window.ClickCommit();
		TestTrue(TEXT("the commit sells the new stack, all 5"), Window.Sent.Num() == 2 &&
			Window.Sent[1].Action == AC_INVENTORY_ACTION_VENDOR_COMMIT && Window.Sent[1].VendorLines.Num() == 1 &&
			Window.Sent[1].VendorLines[0].iid == static_cast<uint32>(SplitDartsIid) &&
			Window.Sent[1].VendorLines[0].quantity == 5u);
	}
	{
		FVendorWindow Window;
		if (!Window.Open(*this))
		{
			return false;
		}
		PublishDarts(Window, 10);
		Window.Domain->StageVendorSell(DartsIid);
		TestTrue(TEXT("taking the whole stack's line down to 4 splits 4 off"),
			Window.Domain->AdjustVendorStage(DartsIid, true, 4) && Window.Sent.Num() == 1 &&
			Window.Sent[0].Action == AC_INVENTORY_ACTION_SPLIT && Window.Sent[0].Quantity == 4u);
		TestTrue(TEXT("the whole stack's line stays meanwhile"), Line(Window, DartsIid, true) != nullptr);
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
		PublishDarts(Window, 6, 4);
		FAcInventoryDomainTestAccess::Tick(*Window.Domain);
		const FAcUiVendorStageEntry* Part = Line(Window, SplitDartsIid, true);
		TestTrue(TEXT("the part's line takes its place"), Part != nullptr && Part->Quantity == 4 &&
			Line(Window, DartsIid, true) == nullptr && Window.Model().GetVendorStage().Num() == 1);
	}
	{
		FVendorWindow Window;
		if (!Window.Open(*this))
		{
			return false;
		}
		PublishDarts(Window, 10);
		Window.Domain->StageVendorSell(DartsIid, 5);
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain,
			Answer(Window.Sent[0], AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED));
		Window.Tick();
		TestEqual(TEXT("a split that fails says so"), Window.Footer(),
			FString(TEXT("Couldn't split the stack to sell part of it.")));
		TestTrue(TEXT("stages nothing and sends nothing more"), Window.Model().GetVendorStage().Num() == 0 &&
			Window.Sent.Num() == 1 && !Window.Domain->IsVendorSplitSalePending());
	}
	{
		FVendorWindow Window;
		if (!Window.Open(*this))
		{
			return false;
		}
		PublishDarts(Window, 10);
		Window.Domain->StageVendorSell(DartsIid, 5);
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
		FAcInventoryDomainTestAccess::ExpireVendorSplitSale(*Window.Domain);
		FAcInventoryDomainTestAccess::Tick(*Window.Domain);
		Window.Tick();
		TestEqual(TEXT("a split-off stack that never shows is given up on, saying so"), Window.Footer(),
			FString(TEXT("The stack was split. Put the new stack on your sell list yourself.")));
		TestTrue(TEXT("with nothing staged"), Window.Model().GetVendorStage().Num() == 0 &&
			!Window.Domain->IsVendorSplitSalePending());
	}
	{
		// Two new stacks of the part's weenie and size (one came from elsewhere meanwhile): neither is sold
		// in the other's place.
		constexpr int64 OtherDartsIid = 0x80002032;
		FVendorWindow Window;
		if (!Window.Open(*this))
		{
			return false;
		}
		PublishDarts(Window, 10);
		Window.Domain->StageVendorSell(DartsIid, 5);
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
		Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(DartsIid, TEXT("Throwing Dart"), PackIid, 0, 5),
			MakeItem(SplitDartsIid, TEXT("Throwing Dart"), PackIid, 1, 5), MakeItem(OtherDartsIid, TEXT("Throwing Dart"), PackIid, 2, 5)});
		PublishVendorSelling(*Window.Domain, 10, {MakeSellCandidate(DartsIid, DartWcid, TEXT("Throwing Dart"), 1, 5, 5),
			MakeSellCandidate(SplitDartsIid, DartWcid, TEXT("Throwing Dart"), 1, 5, 5),
			MakeSellCandidate(OtherDartsIid, DartWcid, TEXT("Throwing Dart"), 1, 5, 5)}, 1000);
		FAcInventoryDomainTestAccess::Tick(*Window.Domain);
		Window.Tick();
		TestTrue(TEXT("two stacks that could be the part stage neither"), Window.Model().GetVendorStage().Num() == 0 &&
			!Window.Domain->IsVendorSplitSalePending());
		TestEqual(TEXT("and say so"), Window.Footer(), FString(TEXT("The stack was split. Put the new stack on your sell list yourself.")));
	}
	{
		// A stack of the part's weenie and size the player already owned, which the vendor's list had not
		// shown yet, is never taken for the part: the split's own stack is staged once it is listed.
		constexpr int64 OwnedDartsIid = 0x80002033;
		FVendorWindow Window;
		if (!Window.Open(*this))
		{
			return false;
		}
		Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(DartsIid, TEXT("Throwing Dart"), PackIid, 0, 10),
			MakeItem(OwnedDartsIid, TEXT("Throwing Dart"), PackIid, 1, 5)});
		PublishVendorSelling(*Window.Domain, 10, {MakeSellCandidate(DartsIid, DartWcid, TEXT("Throwing Dart"), 1, 10, 10)}, 1000);
		Window.Domain->StageVendorSell(DartsIid, 5);
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
		const auto PublishSplit = [&Window](bool bListSplit)
		{
			Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(DartsIid, TEXT("Throwing Dart"), PackIid, 0, 5),
				MakeItem(OwnedDartsIid, TEXT("Throwing Dart"), PackIid, 1, 5), MakeItem(SplitDartsIid, TEXT("Throwing Dart"), PackIid, 2, 5)});
			TArray<FAcUiVendorItem> Listed = {MakeSellCandidate(DartsIid, DartWcid, TEXT("Throwing Dart"), 1, 5, 5),
				MakeSellCandidate(OwnedDartsIid, DartWcid, TEXT("Throwing Dart"), 1, 5, 5)};
			if (bListSplit)
			{
				Listed.Add(MakeSellCandidate(SplitDartsIid, DartWcid, TEXT("Throwing Dart"), 1, 5, 5));
			}
			PublishVendorSelling(*Window.Domain, 10, MoveTemp(Listed), 1000);
		};
		PublishSplit(false);
		FAcInventoryDomainTestAccess::Tick(*Window.Domain);
		TestTrue(TEXT("the stack already owned is not the part"), Window.Model().GetVendorStage().Num() == 0 &&
			Window.Domain->IsVendorSplitSalePending());
		PublishSplit(true);
		FAcInventoryDomainTestAccess::Tick(*Window.Domain);
		TestTrue(TEXT("the split's own stack is, once listed"), Line(Window, SplitDartsIid, true) != nullptr &&
			Window.Model().GetVendorStage().Num() == 1);
	}
	{
		// Clearing the list while a taken-down line's split is out: the player's choice stands.
		FVendorWindow Window;
		if (!Window.Open(*this))
		{
			return false;
		}
		PublishDarts(Window, 10);
		Window.Domain->StageVendorSell(DartsIid);
		Window.Domain->AdjustVendorStage(DartsIid, true, 4);
		Window.Domain->ClearVendorStage();
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
		PublishDarts(Window, 6, 4);
		FAcInventoryDomainTestAccess::Tick(*Window.Domain);
		TestTrue(TEXT("a cleared list stays clear when the split lands"), Window.Model().GetVendorStage().Num() == 0 &&
			!Window.Domain->IsVendorSplitSalePending());
	}
	{
		// An item the vendor won't buy is not split for it.
		FVendorWindow Window;
		if (!Window.Open(*this))
		{
			return false;
		}
		Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(DartsIid, TEXT("Throwing Dart"), PackIid, 0, 10)});
		FAcUiVendorItem Refused = MakeSellCandidate(DartsIid, DartWcid, TEXT("Throwing Dart"), 1, 10, 10);
		Refused.Flags = AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE | AC_VENDOR_ITEM_REJECTED_MAGIC;
		PublishVendorSelling(*Window.Domain, 10, {Refused}, 1000);
		TestFalse(TEXT("part of a refused item is not taken"), Window.Domain->StageVendorSell(DartsIid, 5));
		Window.Tick();
		TestTrue(TEXT("nothing is split"), Window.Sent.Num() == 0);
		TestEqual(TEXT("and the footer says why"), Window.Footer(), FString(TEXT("The vendor won't buy your Throwing Dart.")));
	}
	return true;
}

namespace AcVendorWidgetTradeTests
{
	/** A drag of the player's Iids, as the Inventory starts one. */
	inline UAcInventoryDragOperation* DragOf(UAcVendorWidget& Vendor, TArray<int64> Iids)
	{
		UAcInventoryDragOperation* Operation = NewObject<UAcInventoryDragOperation>(&Vendor);
		Operation->PrimaryIid = Iids[0];
		Operation->SourceIids = MoveTemp(Iids);
		return Operation;
	}
}

// #1989: a stack dropped on the window (or double-clicked in the Inventory, or its menu's Sell) asks how many
// to sell in the footer, 1 to the stack, starting at all of it. Five of ten split off and the five go on the
// sell list, "You Get" their price; all of it goes whole with nothing sent; Cancel and Escape stage nothing.
// The question follows its stack (#2320's rule): a lower count re-clamps, and a stack that leaves, is staged
// meanwhile or is down to one closes it, nothing staged or sent. One item and several items go whole.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorSellSomeOfAStackTest,
	"Mattekar.UI.Vendor.SellSomeOfAStack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorSellSomeOfAStackTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTradeTests;
	{
		FVendorWindow Window;
		if (!Window.Open(*this))
		{
			return false;
		}
		PublishDarts(Window, 10);
		TestTrue(TEXT("the window takes the drop of the stack"),
			FAcVendorWidgetTestAccess::Drop(*Window.Vendor, DragOf(*Window.Vendor, {DartsIid})));
		UAcUiConfirmation* Prompt = Window.SellPrompt();
		UAcUiStepper* Stepper = Prompt ? Prompt->GetQuantityStepper() : nullptr;
		if (!TestNotNull(TEXT("a stack of 10 asks how many"), Stepper))
		{
			return false;
		}
		TestEqual(TEXT("in the player's words"), Prompt->GetQuestion().ToString(),
			FString(TEXT("Sell how many Throwing Dart?")));
		TestTrue(TEXT("1 to all 10, starting at all of it"), Stepper->GetMinimum() == 1 && Stepper->GetMaximum() == 10 &&
			Prompt->GetQuantity() == 10);
		TestTrue(TEXT("its answer is the prompt's own"), Prompt->GetConfirmButton() &&
			Prompt->GetConfirmButton()->GetLabel().ToString() == TEXT("Add to Sale"));
		TestTrue(TEXT("nothing is staged or sent while it asks"), Window.Model().GetVendorStage().IsEmpty() &&
			Window.Sent.IsEmpty());
		TestTrue(TEXT("the footer gives it the room"), Window.Footer().IsEmpty());

		Stepper->SetValue(5);
		Prompt->Confirm();
		if (!TestEqual(TEXT("5 of the 10 goes as one split"), Window.Sent.Num(), 1))
		{
			return false;
		}
		TestTrue(TEXT("a split of 5 off the stack"), Window.Sent[0].Action == AC_INVENTORY_ACTION_SPLIT &&
			Window.Sent[0].SourceIid == static_cast<uint32>(DartsIid) && Window.Sent[0].Quantity == 5u);
		Window.Tick();
		TestEqual(TEXT("the footer says what is happening"), Window.Footer(), FString(TEXT("Splitting off 5 to sell.")));
		FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
		PublishDarts(Window, 5, 5);
		FAcInventoryDomainTestAccess::Tick(*Window.Domain);
		Window.Tick();
		const FAcUiVendorStageEntry* Part = Line(Window, SplitDartsIid, true);
		TestTrue(TEXT("the 5 split off are on the sell list, the rest not"), Part != nullptr && Part->Quantity == 5 &&
			Window.Model().GetVendorStage().Num() == 1);
		const UTextBlock* Count = Window.Find<UTextBlock>(TEXT("VendorStagedCount0"));
		TestEqual(TEXT("the line shows 5"), Count ? Count->GetText().ToString() : FString(), FString(TEXT("5")));
		const UAcUiCurrency* YouGet = Window.Find<UAcUiCurrency>(TEXT("VendorSellTotal"));
		TestTrue(TEXT("and You get is their price"), YouGet && YouGet->GetAmount() == 5);
	}
	{
		FVendorWindow Window;
		if (!Window.Open(*this))
		{
			return false;
		}
		PublishDarts(Window, 10);
		Window.Vendor->TakeDoubleClickedItem(DartsIid);
		UAcUiConfirmation* Prompt = Window.SellPrompt();
		TestTrue(TEXT("an Inventory double-click asks too, and Enter's answer is all of it"), Prompt && Prompt->Confirm());
		const FAcUiVendorStageEntry* Whole = Line(Window, DartsIid, true);
		TestTrue(TEXT("the whole stack is staged, nothing split"), Whole && Whole->Quantity == 10 && Window.Sent.IsEmpty());

		Window.Domain->ClearVendorStage();
		Window.Vendor->TakeDoubleClickedItem(DartsIid);
		Prompt = Window.SellPrompt();
		TestTrue(TEXT("Cancel stages nothing"), Prompt && Prompt->Dismiss() && Window.Model().GetVendorStage().IsEmpty() &&
			Window.Sent.IsEmpty());
		Window.Vendor->TakeDoubleClickedItem(DartsIid);
		TestNotNull(TEXT("asked again"), Window.SellPrompt());
		const FString Escaped = Window.PressEscape();
		TestTrue(FString::Printf(TEXT("Escape answers it first (%s)"), *Escaped), !Escaped.IsEmpty() &&
			Escaped != TEXT("SystemMenu(opened)"));
		TestTrue(TEXT("no, with nothing staged, and the window stays"), !Window.SellPrompt() &&
			Window.Model().GetVendorStage().IsEmpty() && Window.Vendor->IsEffectivelyShown());
	}
	{
		// The question follows its stack.
		FVendorWindow Window;
		if (!Window.Open(*this))
		{
			return false;
		}
		PublishDarts(Window, 10);
		Window.Vendor->TakeDoubleClickedItem(DartsIid);
		PublishDarts(Window, 6);
		Window.Tick();
		UAcUiConfirmation* Prompt = Window.SellPrompt();
		UAcUiStepper* Stepper = Prompt ? Prompt->GetQuantityStepper() : nullptr;
		TestTrue(TEXT("down to 6: the most it asks is 6, the value with it"), Stepper && Stepper->GetMaximum() == 6 &&
			Prompt->GetQuantity() == 6);
		PublishDarts(Window, 1);
		Window.Tick();
		TestNull(TEXT("down to one: it closes"), Window.SellPrompt());
		TestTrue(TEXT("answered no, nothing staged or sent"), Window.Model().GetVendorStage().IsEmpty() && Window.Sent.IsEmpty());

		PublishDarts(Window, 10);
		Window.Vendor->TakeDoubleClickedItem(DartsIid);
		PublishDarts(Window, 1);
		Prompt = Window.SellPrompt();
		TestTrue(TEXT("down to one and answered before the next frame: nothing staged or sent, nothing said"),
			Prompt && Prompt->Confirm() && Window.Model().GetVendorStage().IsEmpty() && Window.Sent.IsEmpty() &&
			Window.Footer().IsEmpty());

		PublishDarts(Window, 10);
		Window.Vendor->TakeDoubleClickedItem(DartsIid);
		Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0)});
		PublishVendorSelling(*Window.Domain, 10, {}, 1000);
		Window.Tick();
		TestNull(TEXT("the stack leaving closes it"), Window.SellPrompt());
		TestTrue(TEXT("with nothing staged or sent"), Window.Model().GetVendorStage().IsEmpty() && Window.Sent.IsEmpty());

		PublishDarts(Window, 10);
		Window.Vendor->TakeDoubleClickedItem(DartsIid);
		Window.Domain->StageVendorSell(DartsIid);
		Window.Tick();
		TestNull(TEXT("staged meanwhile (the tooling): it closes"), Window.SellPrompt());
		TestTrue(TEXT("and the line is the one staged"), Line(Window, DartsIid, true) && Window.Model().GetVendorStage().Num() == 1);
	}
	{
		// A stack in a dropped selection of several goes whole, as before.
		constexpr int64 DaggerOfManyIid = 0x80002034;
		FVendorWindow Window;
		if (!Window.Open(*this))
		{
			return false;
		}
		Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(DartsIid, TEXT("Throwing Dart"), PackIid, 0, 10),
			MakeItem(DaggerOfManyIid, TEXT("Dagger"), PackIid, 1)});
		PublishVendorSelling(*Window.Domain, 10, {MakeSellCandidate(DartsIid, DartWcid, TEXT("Throwing Dart"), 1, 10, 10),
			MakeSellCandidate(DaggerOfManyIid, 314, TEXT("Dagger"), 40, 1, 40)}, 1000);
		FAcVendorWidgetTestAccess::Drop(*Window.Vendor, DragOf(*Window.Vendor, {DartsIid, DaggerOfManyIid}));
		TestNull(TEXT("several items ask nothing"), Window.SellPrompt());
		const FAcUiVendorStageEntry* Darts = Line(Window, DartsIid, true);
		TestTrue(TEXT("and go whole"), Darts && Darts->Quantity == 10 && Line(Window, DaggerOfManyIid, true));
	}
	return true;
}

// A buy list the player cannot pay for turns the commit off and says so; a sale pays for it where the
// vendor takes pyreals, but not where it takes another currency (a sale always pays pyreals).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorNotEnoughMoneyTest,
	"Mattekar.UI.Vendor.NotEnoughMoney",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorNotEnoughMoneyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTradeTests;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	PublishWithDagger(Window, 24, 380);
	Window.Domain->StageVendorBuy(LockpickIid, 1);
	const UAcUiButton* Commit = Window.Find<UAcUiButton>(TEXT("VendorCommit"));
	const UAcUiCurrency* Total = Window.Find<UAcUiCurrency>(TEXT("VendorBuyTotal"));
	TestTrue(TEXT("400 with 380 to spend: the commit is off"), Commit != nullptr && !Commit->GetIsEnabled());
	TestEqual(TEXT("and the footer says why"), Window.Footer(), FString(TEXT("You don't have enough money.")));
	TestTrue(TEXT("with the total as a warning"), Total != nullptr && Total->GetAmount() == 400 &&
		Total->GetTone() == EAcUiTone::Warning);
	Window.StageSale(DaggerIid);
	TestTrue(TEXT("selling the dagger (40) pays the rest"), Commit->GetIsEnabled() && Window.Footer().IsEmpty() &&
		Total->GetTone() == EAcUiTone::Normal);
	TestEqual(TEXT("and it reads Sell and buy"), Commit->GetLabel().ToString(), FString(TEXT("Sell and Buy")));

	PublishWithDagger(Window, 25, 380, false, true);
	Window.Domain->StageVendorBuy(LockpickIid, 1);
	Window.StageSale(DaggerIid);
	TestTrue(TEXT("where the vendor takes another currency the sale pays nothing toward it"),
		Window.Model().GetVendorStage().Num() == 2 && !Commit->GetIsEnabled() &&
		Window.Footer() == TEXT("You don't have enough money."));
	TestEqual(TEXT("nor counts in what is left of that purse"), Window.Model().GetVendorProjectedBalance(), int64(-20));
	return true;
}

// A currency shows its own item's icon: a stack of it in the pack (the largest), else one among the
// vendor's goods, else one seen earlier this session; with none known the amount reads with its unit.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorCurrencyIconsTest,
	"Mattekar.UI.Vendor.CurrencyIcons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorCurrencyIconsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTradeTests;
	constexpr int64 NoteWcid = 20630;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcUiInventoryItem Small = MakeItem(0x80002030, TEXT("Pyreal"), PackIid, 0, 12);
	Small.Wcid = PyrealWcid;
	Small.BaseIconDid = 0x06001111;
	FAcUiInventoryItem Large = MakeItem(0x80002031, TEXT("Pyreal"), PackIid, 1, 900);
	Large.Wcid = PyrealWcid;
	Large.BaseIconDid = 0x06002222;
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), Small, Large});
	FAcUiVendorItem Note = MakeStock(0x80002032, NoteWcid, TEXT("Trade Note"), 1, 3);
	Note.BaseIconDid = 0x06003333;
	FAcInventoryDomainTestAccess::ApplyVendor(*Window.Domain, MakeVendor(26, true, true, 7), {Note});
	TestEqual(TEXT("pyreals: the player's largest stack's art"),
		FAcVendorWidgetTestAccess::CurrencyIconDid(*Window.Vendor, PyrealWcid), int64(0x06002222));
	TestEqual(TEXT("the vendor's currency: its own goods' art"),
		FAcVendorWidgetTestAccess::CurrencyIconDid(*Window.Vendor, NoteWcid), int64(0x06003333));
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0)});
	TestEqual(TEXT("spent to the last coin, it is remembered"),
		FAcVendorWidgetTestAccess::CurrencyIconDid(*Window.Vendor, PyrealWcid), int64(0x06002222));
	TestEqual(TEXT("an unknown currency has none"), FAcVendorWidgetTestAccess::CurrencyIconDid(*Window.Vendor, 999), int64(0));

	// No art resolves without the game's icons: the amount reads with its unit instead.
	const UAcUiCurrency* Purse = Window.Find<UAcUiCurrency>(TEXT("VendorPurse"));
	TestTrue(TEXT("the purse in the vendor's currency, with its unit"), Purse != nullptr && Purse->GetAmount() == 7 &&
		Purse->IsShowingUnitLabel() && Purse->GetUnitLabel().ToString() == TEXT("Trade Notes"));
	PublishVendor(Window.Model(), 27);
	TestTrue(TEXT("at a pyreal vendor, in pyreals"), Purse->GetUnitLabel().ToString() == TEXT("pyreals") &&
		Purse->GetCurrencyName().ToString() == TEXT("Pyreals") && Purse->GetAmountText().ToString() == TEXT("100,000"));
	// #1992: the unit agrees with the amount.
	Window.Model().ReplaceVendorSnapshot(MakeVendor(28, true, false, 1), MakeVendorItems());
	TestTrue(TEXT("one pyreal reads 1 pyreal"), Purse->GetAmountText().ToString() == TEXT("1") &&
		Purse->GetUnitLabel().ToString() == TEXT("pyreal"));
	return true;
}

// The Vendor conforms empty, with goods, with both lists staged and while its commit asks; the walk
// reaches its rows' slots, a stepper's buttons, remove, the footer's actions and the frame's close.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConformanceVendorTest,
	"Mattekar.UI.Kit.Conformance.Vendor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConformanceVendorTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTradeTests;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	TSet<FString> Walked;
	const auto Report = [this, &Window, &Walked](const FString& When)
	{
		TArray<AcUiKitConformance::FFinding> Findings;
		AcUiKitConformance::Check(*Window.Vendor, Findings);
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			AddError(FString::Printf(TEXT("%s: Vendor %s: %s"), *When, *Finding.Widget, *Finding.Rule.ToString()));
		}
		TestEqual(FString::Printf(TEXT("%s: the Vendor has no conformance finding"), *When), Findings.Num(), 0);
		AcUiKitChrome::ForEachNamedWidgetAndKitControl(*Window.Vendor->WidgetTree,
			[&Walked](UWidget&, const FString& Name) { Walked.Add(Name); });
	};
	Report(TEXT("before any vendor"));
	PublishWithDagger(Window, 28, 100000, true, true);
	Report(TEXT("with goods"));
	Window.DoubleClickRow(TEXT("VendorStockRow0"));
	Report(TEXT("a purchase staged"));
	Window.StageSale(DaggerIid);
	Window.ClickCommit();
	Report(TEXT("both staged, the commit asking"));
	for (const TCHAR* Expected : {TEXT("VendorStockRow0"), TEXT("VendorStockRow0/Item"), TEXT("VendorStagedQty1/Increase"),
		TEXT("VendorStagedRemove0"), TEXT("VendorStagedRemove1"), TEXT("VendorCommit"), TEXT("VendorClear"),
		TEXT("VendorSellTotal"), TEXT("VendorBuyTotal"), TEXT("VendorCommitPrompt/Confirm"), TEXT("VendorPurse"),
		TEXT("WindowClose")})
	{
		TestTrue(FString::Printf(TEXT("the conformance walk reaches %s"), Expected), Walked.Contains(Expected));
	}
	return true;
}

// The Vendor's words read clean, goods, the trade list's sales and purchases and the commit's question included: no developer
// text, jargon or shouted capitals.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorTextCheckCleanTest,
	"Mattekar.UI.Vendor.TextCheckClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorTextCheckCleanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTradeTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the rendered text checks are skipped"));
		return true;
	}
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.Inventory->SetInventoryOpen(false);
	const auto Check = [this, &Window](const TCHAR* When)
	{
		for (int32 Paint = 0; Paint < 3; ++Paint)
		{
			PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
		}
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Window.Vendor->GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
		}
		for (const FAcUiTextRun& Run : Runs)
		{
			for (const FAcUiTextFinding& Finding : Run.Findings)
			{
				AddError(FString::Printf(TEXT("%s: '%s' is flagged %s ('%s')"), When, *Run.Text,
					*Finding.Rule.ToString(), *Finding.Match));
			}
		}
		TestTrue(FString::Printf(TEXT("%s: the check read the window (%d runs)"), When, Runs.Num()), Runs.Num() > 8);
	};
	PublishWithDagger(Window, 29, 100000, true, true);
	Check(TEXT("goods"));
	Window.DoubleClickRow(TEXT("VendorStockRow0"));
	Window.StageSale(DaggerIid);
	Check(TEXT("a sale and a purchase"));
	Window.ClickCommit();
	Check(TEXT("the commit asking"));
	return true;
}

// The frame's FooterActions slot: the window's own actions sit right of the status line, clear of the
// resize grip, in the panel's tree (the audio, conformance and tooling walk and tooling's plain names
// reach them), and a press there never drags the window. Replacing them releases the old; with no
// status and no actions the footer takes no room.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowFrameFooterActionsSlotTest,
	"Mattekar.UI.WindowFrame.FooterActionsSlot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowFrameFooterActionsSlotTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTradeTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted footer checks are skipped"));
		return true;
	}
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.Inventory->SetInventoryOpen(false);
	PublishVendor(Window.Model(), 30);
	Window.Domain->StageVendorBuy(LockpickIid, 1);
	UAcUiWindowFrame* Frame = Window.Vendor->GetWindowFrame();
	UAcUiButton* Commit = Window.Find<UAcUiButton>(TEXT("VendorCommit"));
	UWidget* Actions = Frame != nullptr ? Frame->GetFooterActions() : nullptr;
	if (!TestTrue(TEXT("the Vendor's footer holds its prompt and buttons"), Commit != nullptr && Actions != nullptr &&
		Actions->GetName() == TEXT("VendorFooter")))
	{
		return false;
	}
	TestTrue(TEXT("the slot is named"), Frame->GetContentForSlot(UAcUiWindowFrame::FooterActionsSlotName) == Actions);
	TestTrue(TEXT("tooling resolves the commit's plain name"),
		AcUiKitChrome::Resolve(*Window.Vendor->WidgetTree, Frame, TEXT("VendorCommit")) == Commit);
	bool bVisited = false;
	AcUiKitChrome::ForEachWidgetAndKitControl(*Window.Vendor->WidgetTree, [&bVisited, Commit](UWidget& Widget)
	{
		bVisited |= &Widget == Commit;
	});
	TestTrue(TEXT("the audio and conformance walk visits it"), bVisited);
	Frame->SetStatus(FText::FromString(TEXT("A line in the footer.")), EAcUiTone::Warning);
	const auto Paint = [&Window]()
	{
		for (int32 Pass = 0; Pass < 3; ++Pass)
		{
			PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
		}
	};
	Paint();
	const FGeometry& CommitGeometry = Commit->GetCachedGeometry();
	const FGeometry& FrameGeometry = Frame->GetCachedGeometry();
	const FVector2D CommitCentre = CommitGeometry.GetAbsolutePositionAtCoordinates(FVector2D(0.5, 0.5));
	const double CommitRight = CommitGeometry.GetAbsolutePositionAtCoordinates(FVector2D(1.0, 0.5)).X;
	const double FrameRight = FrameGeometry.GetAbsolutePositionAtCoordinates(FVector2D(1.0, 0.5)).X;
	const double Scale = FrameGeometry.Scale;
	TestFalse(TEXT("a press on it is not a title drag"), Frame->IsTitleDragHit(CommitCentre));
	TestTrue(FString::Printf(TEXT("it sits clear of the resize grip (its right %.1f, the frame's %.1f, scale %.2f)"),
		CommitRight, FrameRight, Scale), CommitRight <= FrameRight - SAcUiWindowFrame::GripSize * Scale + 0.5);
	TestTrue(TEXT("in the footer, under the body"), CommitGeometry.GetAbsolutePosition().Y >
		Window.Find<UWidget>(TEXT("VendorTrade"))->GetCachedGeometry().GetAbsolutePosition().Y);
	TestTrue(TEXT("right of the status line"), Frame->GetStatus().ToString() == TEXT("A line in the footer.") &&
		CommitGeometry.GetAbsolutePosition().X > FrameGeometry.GetAbsolutePosition().X + FrameGeometry.GetAbsoluteSize().X * 0.5);

	UWidget* Root = Window.Find<UWidget>(TEXT("VendorRoot"));
	const double BodyBottom = Root->GetCachedGeometry().GetAbsolutePositionAtCoordinates(FVector2D(0.5, 1.0)).Y;
	Frame->SetFooterActions(nullptr);
	TestFalse(TEXT("replacing the actions releases the old"), Actions->GetCachedWidget().IsValid());
	Frame->SetStatus(FText::GetEmpty());
	Paint();
	const double Bottom = Root->GetCachedGeometry().GetAbsolutePositionAtCoordinates(FVector2D(0.5, 1.0)).Y;
	TestTrue(FString::Printf(TEXT("with neither, the footer takes no room (body ends at %.0f, was %.0f)"), Bottom, BodyBottom),
		Bottom > BodyBottom + 10.0);
	Frame->SetFooterActions(Actions);
	return true;
}

// Review S1, a Mattekar extension (retail sells only by a drop): while the Vendor is open, an item
// double-clicked in the Inventory goes on the sell list, as a drop of it would, and is not used. One the
// vendor won't buy is claimed too: the footer says so and nothing is sent. Once the vendor closes, a
// double-click is the client's Use again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcVendorInventoryDoubleClickSellsTest,
	"Mattekar.UI.Vendor.InventoryDoubleClickSells",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcVendorInventoryDoubleClickSellsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcVendorWidgetTradeTests;
	FVendorWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(DaggerIid, TEXT("Dagger"), PackIid, 0),
		MakeItem(StoneIid, TEXT("Mana Stone"), PackIid, 1)});
	FAcUiVendorItem Stone = MakeSellCandidate(StoneIid, 2436, TEXT("Mana Stone"), 30, 1, 30);
	Stone.Flags = AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE | AC_VENDOR_ITEM_REJECTED_MAGIC;
	PublishVendorSelling(*Window.Domain, 20, {MakeSellCandidate(DaggerIid, 314, TEXT("Dagger"), 40, 1, 40), Stone}, 1000);
	if (!TestTrue(TEXT("the Vendor is open"), Window.Vendor->IsEffectivelyShown()))
	{
		return false;
	}
	Window.Inventory->UseItemFromDoubleClick(DaggerIid);
	TestTrue(TEXT("the double-clicked dagger goes on the sell list"), Line(Window, DaggerIid, true) != nullptr);
	TestTrue(TEXT("and is not used"), Window.Sent.IsEmpty());
	Window.Inventory->UseItemFromDoubleClick(StoneIid);
	TestTrue(TEXT("an item the vendor won't buy stays off it and is not used"),
		Line(Window, StoneIid, true) == nullptr && Window.Sent.IsEmpty());
	TestEqual(TEXT("the Vendor's footer says why"), Window.Footer(), FString(TEXT("This vendor doesn't buy magical items.")));

	PublishVendor(Window.Model(), 20, false);
	FAcInventoryDomainTestAccess::Tick(*Window.Domain);
	TestFalse(TEXT("the vendor closes"), Window.Vendor->IsEffectivelyShown());
	Window.Inventory->UseItemFromDoubleClick(DaggerIid);
	TestTrue(TEXT("with nothing open: the client's Use of the dagger"), Window.Sent.Num() == 1 &&
		Window.Sent[0].Action == AC_INVENTORY_ACTION_USE && Window.Sent[0].SourceIid == static_cast<uint32>(DaggerIid));
	FAcInventoryDomainTestAccess::Deliver(*Window.Domain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
	Window.Sent.Reset();

	// Target mode comes first: armed by a healing kit, a double-clicked item is its target even with the
	// Vendor open, and nothing goes on the sell list.
	constexpr int64 KitIid = 0x80002013;
	FAcUiInventoryItem Kit = MakeItem(KitIid, TEXT("Handy Healing Kit"), PackIid, 2);
	Kit.Useability = 0x00220008;
	Kit.ItemType = 0x80;
	Publish(Window.Model(), {MakePack(PackIid, TEXT("Pack"), 0), MakeItem(DaggerIid, TEXT("Dagger"), PackIid, 0), Kit});
	UAcTargetedUseDomain* TargetedUse = NewObject<UAcTargetedUseDomain>();
	TargetedUse->ConnectForTesting(*Window.Domain);
	ON_SCOPE_EXIT
	{
		TargetedUse->Cancel();
		TargetedUse->Deinitialize();
	};
	Window.Inventory->UseItemFromDoubleClick(KitIid);
	if (!TestTrue(TEXT("with nothing open the kit's Use arms target mode"), TargetedUse->IsArmed() && Window.Sent.IsEmpty()))
	{
		return false;
	}
	PublishVendorSelling(*Window.Domain, 21, {MakeSellCandidate(DaggerIid, 314, TEXT("Dagger"), 40, 1, 40)}, 1000);
	TestTrue(TEXT("the Vendor opens again"), Window.Vendor->IsEffectivelyShown());
	Window.Inventory->UseItemFromDoubleClick(DaggerIid);
	TestTrue(TEXT("armed: the dagger is the kit's target, not a sale"), Line(Window, DaggerIid, true) == nullptr &&
		Window.Sent.Num() == 1 && Window.Sent[0].Action == AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET &&
		Window.Sent[0].SourceIid == static_cast<uint32>(KitIid) && Window.Sent[0].TargetIid == static_cast<uint32>(DaggerIid));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
