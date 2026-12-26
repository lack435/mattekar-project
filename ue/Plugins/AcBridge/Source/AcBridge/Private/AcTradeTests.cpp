#include "AcTradeDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGamepadWindow.h"
#include "AcInventoryTestAccess.h"
#include "AcTradeWidget.h"
#include "AcUiEscape.h"
#include "AcUiKitConformance.h"
#include "AcUiPanelRegistry.h"
#include "AcUiTextCheck.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiWindowFrame.h"
#include "AcCore/AcVendorTradeGameplay.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/TextBlock.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"

// #3019: the Trade window, driven through its domain with no bridge. The Inventory is open on a domain whose model
// holds the player's items (AcInventoryWidgetTests::FSinkWindow); the trade session comes through the test access as
// the bridge would publish it, and requests go to a recorder that hands out publish seqs (and can be "busy", as a
// bridge that has not taken the last request is). The bridge's answer is the session's last request seq and result.

namespace AcTradeTests
{
	using namespace AcInventoryWidgetTests;

	constexpr uint32 Epoch = 5u;
	constexpr uint32 PartnerIid = 0x50000016u;
	constexpr int64 SwordIid = 0x80000101;
	constexpr int64 ShieldIid = 0x80000102;
	constexpr int64 EmptySackIid = 0x80000103;
	constexpr int64 GemInSackIid = 0x80000104;
	constexpr uint32 PartnerGemIid = 0x80000201u;
	constexpr uint32 StrangerIid = 0x80000999u;

	struct FSentRequest
	{
		uint32 BridgeEpoch = 0u;
		uint32 SessionGeneration = 0u;
		uint32 Operation = 0u;
		uint32 TargetIid = 0u;
		uint32 Seq = 0u;
	};

	inline FAcInventoryNodeState Node(uint32 Iid, const TCHAR* Name)
	{
		FAcInventoryNodeState Out;
		Out.Iid = Iid;
		Out.SlotKind = AC_INVENTORY_SLOT_ITEM;
		Out.StackSize = 1;
		Out.MaxStackSize = 1;
		Out.MetadataFlags = AC_INVENTORY_META_NAME;
		Out.Name = Name;
		return Out;
	}

	struct FTradeFixture
	{
		FSinkWindow Inventory;
		UAcTradeDomain* Domain = NewObject<UAcTradeDomain>();
		UAcTradeWidget* Window = nullptr;
		TArray<FSentRequest> Sent;
		bool bBridgeFree = true;
		uint32 NextSeq = 70u;
	uint64 ConfirmedSplitRequestId = 0;
	uint32 ConfirmedSplitItemId = 0;
		FAcTradeSessionState Session;

		bool Open(FAutomationTestBase& Test)
		{
			if (!Inventory.Open(Test))
			{
				return false;
			}
			UAcUiInventoryModel& Model = *Inventory.Domain->GetModel();
			FAcUiInventoryItem Sack = MakePack(EmptySackIid, TEXT("Sack"), 2);
			FAcUiInventoryItem Pouch = MakePack(0x80000105, TEXT("Pouch"), 3);
			AcInventoryWidgetTests::Publish(Model, {MakeItem(SwordIid, TEXT("Long Sword"), PlayerIid, 0), MakeItem(ShieldIid, TEXT("Buckler"), PlayerIid, 1),
				Sack, Pouch, MakeItem(GemInSackIid, TEXT("Gem"), 0x80000105, 0)});
			Window = CreateWidget<UAcTradeWidget>(Inventory.Viewport.World, UAcTradeWidget::StaticClass());
			Domain->RegisterWindowHooks(*Inventory.WindowManager);
			Domain->ConnectForTesting(Window, Inventory.Domain, Inventory.Notifications,
				[this](uint32 BridgeEpoch, uint32 Generation, uint32 Operation, uint32 TargetIid, uint32& OutSeq)
				{
					if (!bBridgeFree)
					{
						return false;
					}
					OutSeq = ++NextSeq;
					Sent.Add({BridgeEpoch, Generation, Operation, TargetIid, OutSeq});
					return true;
			},
			[this](uint64 RequestId)
			{
				return RequestId == ConfirmedSplitRequestId ? ConfirmedSplitItemId : 0u;
				});
			Inventory.WindowManager->Present(Window);
			Session.bValid = true;
			Session.BridgeEpoch = Epoch;
			return true;
		}

		~FTradeFixture()
		{
			if (Window)
			{
				Window->RemoveFromParent();
			}
		}

		/** The server registered a trade with the partner (a new generation). */
		void OpenTrade()
		{
			Session.bOpen = true;
			Session.PartnerIid = PartnerIid;
			Session.PartnerName = TEXT("Ander");
			++Session.SessionGeneration;
			Publish();
		}

		void Publish(bool bInWorld = true) { Domain->ApplyForTesting(&Session, bInWorld); }
		void Tick(float Dt = 0.0f) { Domain->ApplyForTesting(nullptr, true, Dt); }

		/** The bridge took the newest request with Result (and Refusal). */
		void Answer(uint32 Result = AC_TRADE_RESULT_SENT, uint32 Refusal = AC_TRADE_REFUSAL_NONE)
		{
			Session.LastRequestSeq = Sent.Last().Seq;
			Session.LastResult = Result;
			Session.LastRefusal = Refusal;
			Publish();
		}

		uint32 LastOperation() const { return Sent.IsEmpty() ? 0u : Sent.Last().Operation; }

		template <typename WidgetType>
		WidgetType* Find(const TCHAR* Name) const
		{
			return Cast<WidgetType>(AcUiKitChrome::Resolve(*Window->WidgetTree, nullptr, Name));
		}

		void Click(const TCHAR* Name) const
		{
			if (UAcUiButton* Button = Find<UAcUiButton>(Name))
			{
				Button->OnClicked.Broadcast();
			}
		}

		FString Text(const TCHAR* Name) const
		{
			const UTextBlock* Block = Find<UTextBlock>(Name);
			return Block && Block->GetVisibility() != ESlateVisibility::Collapsed ? Block->GetText().ToString() : FString();
		}

		FString Footer() const
		{
			const UAcUiWindowFrame* Frame = Window->GetWindowFrame();
			return Frame ? Frame->GetStatus().ToString() : FString();
		}

		bool IsShown() const { return Window->IsEffectivelyShown(); }

		/** One Escape through the window steps: the label of the step that consumed it. */
		FString PressEscape() const
		{
			FAcUiEscapeInputs Inputs;
			Inventory.WindowManager->DescribeEscapeWindows(Inputs.WindowsBottomFirst);
			Inventory.WindowManager->DescribeEscapeFocus(Inputs);
			TArray<FAcUiEscapeStep> Steps;
			AcUiEscape::BuildEscapePlan(Inputs, Steps);
			for (const FAcUiEscapeStep& Step : Steps)
			{
				UObject* Consumer = nullptr;
				bool bOpenSystemMenu = false;
				if (Step.Kind != EAcUiEscapeStepKind::OpenSystemMenu &&
					Inventory.WindowManager->RunEscapeWindowStep(Step, Consumer, &bOpenSystemMenu))
				{
					return AcUiEscape::DescribeStep(Step);
				}
			}
			return FString();
		}

		void Paint() const
		{
			for (int32 Frame = 0; Frame < 3; ++Frame)
			{
				PaintHudLayoutTestViewport(Inventory.Viewport, FIntPoint(1920, 1080));
			}
		}
	};
}

// The server's RegisterTrade opens the window beside the Inventory with both offers: your items with a slot to drop on,
// the partner's under their name, Accept off while nothing is offered.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradeOpensTest,
	"Mattekar.UI.Trade.OpensWithBothOffers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradeOpensTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.Publish();
	TestFalse(TEXT("no window while no trade is open"), Fixture.IsShown());
	Fixture.Inventory.Inventory->SetInventoryOpen(false);

	Fixture.OpenTrade();
	TestTrue(TEXT("a registered trade shows the window"), Fixture.IsShown());
	TestTrue(TEXT("and opens the Inventory to drag from"), Fixture.Inventory.Inventory->IsInventoryOpen());
	TestEqual(TEXT("your side"), Fixture.Text(TEXT("TradeSelfTitle")), FString(TEXT("Your Offer")));
	TestEqual(TEXT("their side, by name"), Fixture.Text(TEXT("TradePartnerTitle")), FString(TEXT("Ander's offer")));
	TestFalse(TEXT("Accept is off with nothing offered"), Fixture.Window->GetAcceptButton()->GetIsEnabled());

	Fixture.Session.SelfItems = {Node(static_cast<uint32>(SwordIid), TEXT("Long Sword"))};
	Fixture.Session.PartnerItems = {Node(PartnerGemIid, TEXT("Sapphire"))};
	Fixture.Publish();
	TestEqual(TEXT("your item shows"), Fixture.Window->GetShownSelfIids(), TArray<int64>{SwordIid});
	TestEqual(TEXT("their item shows"), Fixture.Window->GetShownPartnerIids(), TArray<int64>{static_cast<int64>(PartnerGemIid)});
	TestNotNull(TEXT("their item's slot is named by place"), Fixture.Find<UWidget>(TEXT("TradePartnerItem0")));
	TestTrue(TEXT("Accept is on"), Fixture.Window->GetAcceptButton()->GetIsEnabled());
	const UAcUiInventoryModel& Model = *Fixture.Inventory.Domain->GetModel();
	TestTrue(TEXT("the partner's item is in the trade, on the model"), Model.IsTradeItem(PartnerGemIid));
	TestFalse(TEXT("a stranger's item is not"), Model.IsTradeItem(StrangerIid));
	return true;
}

// Your items go on by a drop or an Inventory double-click, one request each; what retail refuses is refused here, in
// retail's words, without a request.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradeAddsTest,
	"Mattekar.UI.Trade.AddsByDropAndDoubleClick",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradeAddsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenTrade();
	Fixture.Window->DropOwnedItemsForTooling({SwordIid});
	TestEqual(TEXT("a drop sends ADD"), Fixture.LastOperation(), static_cast<uint32>(AC_TRADE_OP_ADD));
	TestEqual(TEXT("for the item"), Fixture.Sent.Last().TargetIid, static_cast<uint32>(SwordIid));
	TestEqual(TEXT("of this trade"), Fixture.Sent.Last().SessionGeneration, Fixture.Session.SessionGeneration);
	Fixture.Answer();
	Fixture.Session.SelfItems = {Node(static_cast<uint32>(SwordIid), TEXT("Long Sword"))};
	Fixture.Publish();

	TestTrue(TEXT("an Inventory double-click is the trade's"), Fixture.Window->TakeDoubleClickedItem(ShieldIid));
	TestEqual(TEXT("and adds it"), Fixture.Sent.Last().TargetIid, static_cast<uint32>(ShieldIid));
	Fixture.Answer();

	const int32 Before = Fixture.Sent.Num();
	Fixture.Window->DropOwnedItemsForTooling({SwordIid});
	TestEqual(TEXT("an item already offered is refused"), Fixture.Footer(), FString(TEXT("That's already in the trade.")));
	Fixture.Window->DropOwnedItemsForTooling({StrangerIid});
	TestEqual(TEXT("an item you don't carry, in retail's words"), Fixture.Footer(),
		FString(TEXT("You can only trade items you are carrying.")));
	Fixture.Window->DropOwnedItemsForTooling({0x80000105});
	TestEqual(TEXT("a pack with something in it"), Fixture.Footer(), FString(TEXT("Empty the pack before trading it.")));
	TestEqual(TEXT("none of them sent anything"), Fixture.Sent.Num(), Before);
	Fixture.Window->DropOwnedItemsForTooling({EmptySackIid});
	TestEqual(TEXT("an empty pack goes"), Fixture.Sent.Last().TargetIid, static_cast<uint32>(EmptySackIid));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradePartialOfferTest,
	"Mattekar.UI.Trade.PartialStackOffer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradePartialOfferTest::RunTest(const FString&)
{
	using namespace AcTradeTests;
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenTrade();
	Fixture.Session.PartnerItems = {Node(PartnerGemIid, TEXT("Gem"))};
	Fixture.Publish();

	constexpr int64 ArrowsIid = 0x80000121;
	constexpr int64 OtherArrowsIid = 0x80000122;
	constexpr int64 NewArrowsIid = 0x80000123;
	FAcUiInventoryItem Arrows = MakeItem(ArrowsIid, TEXT("Arrow"), PlayerIid, 1, 10);
	Arrows.Wcid = 300;
	FAcUiInventoryItem OtherArrows = MakeItem(OtherArrowsIid, TEXT("Arrow"), PlayerIid, 0, 3);
	OtherArrows.Wcid = Arrows.Wcid;
	FAcUiInventoryItem NewArrows = MakeItem(NewArrowsIid, TEXT("Arrow"), PlayerIid, 0, 3);
	NewArrows.Wcid = Arrows.Wcid;
	UAcUiInventoryModel& Model = Fixture.Inventory.Model();
	AcInventoryWidgetTests::Publish(Model, {Arrows, OtherArrows});
	Fixture.Inventory.Domain->SetStackSplit(ArrowsIid, 3);

	Fixture.Domain->AddDraggedItems({ArrowsIid}, false);
	if (!TestEqual(TEXT("One inventory split is sent"), Fixture.Inventory.Sent.Num(), 1))
	{
		return false;
	}
	const FAcInventoryOperationRequest& Split = Fixture.Inventory.Sent[0];
	TestTrue(TEXT("The split takes three into the first slot of its own pack"),
		Split.Action == AC_INVENTORY_ACTION_SPLIT && Split.Quantity == 3u &&
		Split.SourceIid == static_cast<uint32>(ArrowsIid) && Split.DestinationIid == PlayerIid &&
		Split.OrdinalOrWieldLocation == 0u);
	Fixture.Domain->Accept();
	TestTrue(TEXT("Neither an offer nor an acceptance is sent while splitting"), Fixture.Sent.IsEmpty());
	FAcInventoryDomainTestAccess::Deliver(*Fixture.Inventory.Domain,
		AcInventoryWidgetTests::Answer(Split, AC_INVENTORY_OPERATION_FAILED, AC_INVENTORY_ERROR_NATIVE_REJECTED));
	Fixture.Tick();
	TestTrue(TEXT("A refused split does not offer the original stack"), Fixture.Sent.IsEmpty());

	Fixture.Domain->AddDraggedItems({ArrowsIid}, false);
	if (!TestEqual(TEXT("Retry sends a new split"), Fixture.Inventory.Sent.Num(), 2))
	{
		return false;
	}
	Fixture.Domain->Clear();
	TestEqual(TEXT("Clear can cancel a pending offer"), Fixture.LastOperation(), static_cast<uint32>(AC_TRADE_OP_RESET));
	Fixture.Answer();
	Fixture.ConfirmedSplitRequestId = Fixture.Inventory.Sent[1].RequestId;
	Fixture.ConfirmedSplitItemId = static_cast<uint32>(NewArrowsIid);
	FAcInventoryDomainTestAccess::Deliver(*Fixture.Inventory.Domain,
		AcInventoryWidgetTests::Answer(Fixture.Inventory.Sent[1], AC_INVENTORY_OPERATION_SUCCEEDED));
	Arrows.StackSize = 7;
	Arrows.Ordinal = 2;
	OtherArrows.Ordinal = 1;
	AcInventoryWidgetTests::Publish(Model, {Arrows, OtherArrows, NewArrows});
	Fixture.Tick();
	TestEqual(TEXT("The late new stack is never added after Clear"), Fixture.Sent.Num(), 1);

	Arrows.StackSize = 10;
	Arrows.Ordinal = 1;
	OtherArrows.Ordinal = 0;
	AcInventoryWidgetTests::Publish(Model, {Arrows, OtherArrows});
	Fixture.Domain->AddDraggedItems({ArrowsIid}, false);
	if (!TestEqual(TEXT("A fresh drop sends the split"), Fixture.Inventory.Sent.Num(), 3))
	{
		return false;
	}
	FAcInventoryDomainTestAccess::Deliver(*Fixture.Inventory.Domain,
		AcInventoryWidgetTests::Answer(Fixture.Inventory.Sent[2], AC_INVENTORY_OPERATION_SUCCEEDED));
	Arrows.StackSize = 7;
	AcInventoryWidgetTests::Publish(Model, {Arrows, OtherArrows});
	Fixture.Tick();
	TestEqual(TEXT("The existing same-size stack is not offered"), Fixture.Sent.Num(), 1);
	FAcUiInventoryItem ConcurrentArrows = MakeItem(0x80000125, TEXT("Arrow"), PlayerIid, 0, 3);
	ConcurrentArrows.Wcid = Arrows.Wcid;
	Arrows.Ordinal = 2;
	OtherArrows.Ordinal = 1;
	AcInventoryWidgetTests::Publish(Model, {Arrows, OtherArrows, ConcurrentArrows});
	Fixture.Tick();
	TestEqual(TEXT("A matching arrival in the destination is not offered without the split identity"), Fixture.Sent.Num(), 1);

	Fixture.ConfirmedSplitRequestId = Fixture.Inventory.Sent[2].RequestId;
	Fixture.ConfirmedSplitItemId = static_cast<uint32>(NewArrowsIid);
	Fixture.Tick();
	TestEqual(TEXT("An acknowledged placement is not offered before the exact item is described"), Fixture.Sent.Num(), 1);
	Arrows.Ordinal = 3;
	OtherArrows.Ordinal = 2;
	ConcurrentArrows.Ordinal = 1;
	AcInventoryWidgetTests::Publish(Model, {Arrows, OtherArrows, ConcurrentArrows, NewArrows});
	Fixture.Tick();
	if (!TestEqual(TEXT("The new split stack adds exactly one offer"), Fixture.Sent.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("Only the new stack is offered"), Fixture.Sent.Last().TargetIid, static_cast<uint32>(NewArrowsIid));
	Fixture.Answer();

	constexpr int64 WieldedIid = 0x80000124;
	FAcUiInventoryItem Wielded = MakeItem(WieldedIid, TEXT("Throwing Axe"), PlayerIid, 0, 10);
	Wielded.bWielded = true;
	AcInventoryWidgetTests::Publish(Model, {Wielded});
	Fixture.Inventory.Domain->SetStackSplit(WieldedIid, 3);
	Fixture.Domain->AddDraggedItems({WieldedIid}, false);
	TestEqual(TEXT("A wielded stack does not split"), Fixture.Inventory.Sent.Num(), 3);
	TestEqual(TEXT("A wielded stack still uses the whole-item offer path"),
		Fixture.Sent.Last().TargetIid, static_cast<uint32>(WieldedIid));
	return true;
}

// Accept becomes "Withdraw Acceptance" once the game says you accepted, and each side's heading says so.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradeAcceptTest,
	"Mattekar.UI.Trade.AcceptAndWithdraw",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradeAcceptTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenTrade();
	Fixture.Session.PartnerItems = {Node(PartnerGemIid, TEXT("Sapphire"))};
	Fixture.Publish();
	const auto Describe = [&Fixture]()
	{
		FAcGamepadWindow Offer;
		Fixture.Window->DescribeForGamepad(Offer);
		return Offer;
	};
	TestTrue(TEXT("a gamepad's Y is held to accept"), Describe().Main && Describe().bMainHeld);
	Fixture.Click(TEXT("TradeAccept"));
	TestEqual(TEXT("Accept sends ACCEPT"), Fixture.LastOperation(), static_cast<uint32>(AC_TRADE_OP_ACCEPT));
	TestEqual(TEXT("the heading waits for the game"), Fixture.Text(TEXT("TradeSelfAccepted")), FString());
	Fixture.Session.bAccepted = true;
	Fixture.Answer();
	TestEqual(TEXT("then says Accepted"), Fixture.Text(TEXT("TradeSelfAccepted")), FString(TEXT("Accepted")));
	TestEqual(TEXT("the button takes it back"), Fixture.Window->GetAcceptButton()->GetLabel().ToString(),
		FString(TEXT("Withdraw Acceptance")));
	TestTrue(TEXT("and Y does at a press"), Describe().Main && !Describe().bMainHeld);
	Fixture.Session.bPartnerAccepted = true;
	Fixture.Publish();
	TestEqual(TEXT("their acceptance shows too"), Fixture.Text(TEXT("TradePartnerAccepted")), FString(TEXT("Accepted")));
	Fixture.Click(TEXT("TradeAccept"));
	TestEqual(TEXT("Withdraw sends DECLINE"), Fixture.LastOperation(), static_cast<uint32>(AC_TRADE_OP_DECLINE));
	return true;
}

// Clear sends retail's reset. The player's own close (the frame's, Escape, the window hook ac_ui uses) hides the window
// at once and ends the trade; it stays hidden while the trade reads open until the server closes it, and comes back
// when the game never answers (the trade is still open).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradeClearCloseTest,
	"Mattekar.UI.Trade.ClearAndClose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradeClearCloseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	FAcUiControlOutcome Outcome;
	TestFalse(TEXT("with no trade the close hook declines"), Fixture.Inventory.WindowManager->RunWindowHook(
		TEXT("Trade"), EAcUiControlDecision::CallClose, INDEX_NONE, Outcome));
	Fixture.OpenTrade();
	Fixture.Session.SelfItems = {Node(static_cast<uint32>(SwordIid), TEXT("Long Sword"))};
	Fixture.Publish();
	Fixture.Click(TEXT("TradeClear"));
	TestEqual(TEXT("Clear sends RESET"), Fixture.LastOperation(), static_cast<uint32>(AC_TRADE_OP_RESET));
	Fixture.Answer();

	if (const UAcUiWindowFrame* Frame = Fixture.Window->GetWindowFrame(); Frame && Frame->GetCloseButton())
	{
		Frame->GetCloseButton()->OnClicked.Broadcast();
	}
	TestEqual(TEXT("the frame's close sends CLOSE"), Fixture.LastOperation(), static_cast<uint32>(AC_TRADE_OP_CLOSE));
	TestFalse(TEXT("and hides the window at once"), Fixture.IsShown());
	Fixture.Answer();
	TestFalse(TEXT("it stays hidden while the trade reads open, until the server closes it"), Fixture.IsShown());
	Fixture.Session.bOpen = false;
	Fixture.Session.PartnerIid = 0u;
	Fixture.Session.SelfItems.Reset();
	Fixture.Publish();
	TestFalse(TEXT("the game's close leaves it closed"), Fixture.IsShown());
	TestFalse(TEXT("and takes the trade off the model"), Fixture.Inventory.Domain->GetModel()->GetTrade().bOpen);

	Fixture.OpenTrade();
	TestTrue(TEXT("the next trade shows it again"), Fixture.IsShown());
	TestEqual(TEXT("Escape closes it too"), Fixture.PressEscape(), FString(TEXT("Trade (close)")));
	TestEqual(TEXT("ending the trade"), Fixture.LastOperation(), static_cast<uint32>(AC_TRADE_OP_CLOSE));
	TestFalse(TEXT("at once"), Fixture.IsShown());
	Fixture.Tick(4.0f);
	TestTrue(TEXT("a close the game never answers brings the open trade's window back"), Fixture.IsShown());
	TestEqual(TEXT("saying so"), Fixture.Footer(), FString(TEXT("The game didn't answer. Try again.")));

	const int32 Before = Fixture.Sent.Num();
	TestTrue(TEXT("the window hook (ac_ui) closes it"), Fixture.Inventory.WindowManager->RunWindowHook(TEXT("Trade"),
		EAcUiControlDecision::CallClose, INDEX_NONE, Outcome));
	TestEqual(TEXT("through the domain"), Outcome.Via, FString(TEXT("UAcTradeDomain::Close")));
	TestFalse(TEXT("at once (ac_ui reports it closed)"), Outcome.bHasSubmitted);
	TestFalse(TEXT("hidden"), Fixture.IsShown());
	TestEqual(TEXT("ending the trade"), Fixture.Sent.Num(), Before + 1);

	// Review f4: the close went, but the server never closes the trade: it is still open, so its window comes back.
	Fixture.Answer();
	Fixture.Tick(1.0f);
	TestFalse(TEXT("hidden while the server closes it"), Fixture.IsShown());
	Fixture.Tick(5.0f);
	TestTrue(TEXT("a close the server never carries out brings the open trade's window back"), Fixture.IsShown());
	TestEqual(TEXT("saying so"), Fixture.Footer(), FString(TEXT("The trade didn't close. Try again.")));

	// Review f5: a close still waiting for a busy bridge when the window comes back never goes after it.
	Fixture.bBridgeFree = false;
	const int32 BeforeBusy = Fixture.Sent.Num();
	Fixture.Domain->Close();
	Fixture.Tick(6.0f);
	TestTrue(TEXT("the window comes back"), Fixture.IsShown());
	Fixture.bBridgeFree = true;
	Fixture.Tick();
	TestEqual(TEXT("and the close it waited on is not sent"), Fixture.Sent.Num(), BeforeBusy);
	return true;
}

// The user's call (12 October), as retail's: a trade the other side or the server ends leaves the window up, empty and
// saying so, so an item dragged at it as it vanished is refused and kept rather than dropped on the ground for the
// other player to take. Only the player's own close hides it, and that sends nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradeEndedStaysUpTest,
	"Mattekar.UI.Trade.EndedByOtherSideStaysUp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradeEndedStaysUpTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenTrade();
	Fixture.Session.SelfItems = {Node(static_cast<uint32>(SwordIid), TEXT("Long Sword"))};
	Fixture.Session.PartnerItems = {Node(PartnerGemIid, TEXT("Sapphire"))};
	Fixture.Session.bPartnerAccepted = true;
	Fixture.Publish();

	// The partner cancels (or walks out of range): the server's CloseTrade.
	Fixture.Session.bOpen = false;
	Fixture.Session.PartnerIid = 0u;
	Fixture.Session.PartnerName.Reset();
	Fixture.Session.SelfItems.Reset();
	Fixture.Session.PartnerItems.Reset();
	Fixture.Session.bPartnerAccepted = false;
	Fixture.Publish();
	TestTrue(TEXT("the window stays up"), Fixture.IsShown());
	TestEqual(TEXT("saying the trade ended"), Fixture.Footer(), FString(TEXT("The trade has ended.")));
	TestEqual(TEXT("still naming the partner"), Fixture.Text(TEXT("TradePartnerTitle")), FString(TEXT("Ander's offer")));
	TestTrue(TEXT("empty"), Fixture.Window->GetShownSelfIids().IsEmpty() && Fixture.Window->GetShownPartnerIids().IsEmpty());
	TestFalse(TEXT("no side set apart"), Fixture.Window->IsSectionAccepted(true) || Fixture.Window->IsSectionAccepted(false));
	TestFalse(TEXT("Accept is off"), Fixture.Window->GetAcceptButton()->GetIsEnabled());
	TestFalse(TEXT("Clear is off"), Fixture.Window->GetClearButton()->GetIsEnabled());
	TestFalse(TEXT("and the trade is off the model"), Fixture.Inventory.Domain->GetModel()->GetTrade().bOpen);

	const int32 Before = Fixture.Sent.Num();
	TestTrue(TEXT("a drop on it is kept, never let through to the world"), Fixture.Window->DropOwnedItemsForTooling({ShieldIid}));
	TestTrue(TEXT("an Inventory double-click is kept too"), Fixture.Window->TakeDoubleClickedItem(ShieldIid));
	TestEqual(TEXT("refused, saying why"), Fixture.Footer(), FString(TEXT("The trade has ended.")));
	TestEqual(TEXT("and nothing is sent"), Fixture.Sent.Num(), Before);
	Fixture.Tick(1.0f);
	TestTrue(TEXT("it stays up as time passes"), Fixture.IsShown());

	FAcUiControlOutcome Outcome;
	TestTrue(TEXT("the player's close closes it"), Fixture.Inventory.WindowManager->RunWindowHook(TEXT("Trade"),
		EAcUiControlDecision::CallClose, INDEX_NONE, Outcome));
	TestFalse(TEXT("hidden"), Fixture.IsShown());
	TestEqual(TEXT("with no request: the trade has ended already"), Fixture.Sent.Num(), Before);
	TestFalse(TEXT("closed, the hook declines"), Fixture.Inventory.WindowManager->RunWindowHook(TEXT("Trade"),
		EAcUiControlDecision::CallClose, INDEX_NONE, Outcome));
	TestFalse(TEXT("a drop where it was is not the trade's"), Fixture.Window->DropOwnedItemsForTooling({ShieldIid}));

	Fixture.OpenTrade();
	TestTrue(TEXT("the next trade shows it"), Fixture.IsShown());
	TestEqual(TEXT("with a clean footer"), Fixture.Footer(), FString());

	// Ended, then out of the world: the window goes, and does not come back on return.
	Fixture.Session.bOpen = false;
	Fixture.Publish();
	TestTrue(TEXT("ended again, it stays"), Fixture.IsShown());
	Fixture.Publish(false);
	TestFalse(TEXT("leaving the world takes it"), Fixture.IsShown());
	Fixture.Publish();
	TestFalse(TEXT("and it does not come back"), Fixture.IsShown());
	return true;
}

// Refusals read in the player's words: in the footer while the window is open, centre-screen otherwise; the peace-mode
// refusal is the client's own line, so nothing more is said.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradeRefusalsTest,
	"Mattekar.UI.Trade.RefusalsInPlayersWords",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradeRefusalsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.Publish();
	TestTrue(TEXT("the target frame's Trade asks the game"), Fixture.Domain->RequestOpen(PartnerIid));
	TestEqual(TEXT("an OPEN for the player"), Fixture.Sent.Last().TargetIid, PartnerIid);
	Fixture.Answer(AC_TRADE_RESULT_REFUSED, AC_TRADE_REFUSAL_NOT_PEACE);
	TestEqual(TEXT("out of peace mode the client says it"), Fixture.Inventory.Line(), FString());
	Fixture.Domain->RequestOpen(StrangerIid);
	Fixture.Answer(AC_TRADE_RESULT_REFUSED, AC_TRADE_REFUSAL_BAD_TARGET);
	TestEqual(TEXT("not a player, centre-screen"), Fixture.Inventory.Line(),
		FString(TEXT("You can only trade with another player.")));

	Fixture.OpenTrade();
	TestFalse(TEXT("no second trade while one is open"), Fixture.Domain->RequestOpen(StrangerIid));
	Fixture.Window->DropOwnedItemsForTooling({SwordIid});
	Fixture.Answer(AC_TRADE_RESULT_REFUSED, AC_TRADE_REFUSAL_LIST_FULL);
	TestEqual(TEXT("a refusal in the window's footer"), Fixture.Footer(), FString(TEXT("The trade can't hold any more items.")));
	return true;
}

// An item dropped on a player with "Drag item on player opens secure trade" on: the trade is asked for and the item goes
// on it once it opens with that player, and with no other.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradeDroppedItemTest,
	"Mattekar.UI.Trade.DropOnPlayer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradeDroppedItemTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.Publish();
	Fixture.Domain->OfferDroppedItem(PartnerIid, SwordIid, false);
	TestTrue(TEXT("the drop asks for the trade first"),
		Fixture.Sent.Num() == 1 && Fixture.LastOperation() == AC_TRADE_OP_OPEN && Fixture.Sent[0].TargetIid == PartnerIid);
	Fixture.Answer();
	Fixture.OpenTrade();
	TestTrue(TEXT("the item goes on the trade that opened"),
		Fixture.LastOperation() == AC_TRADE_OP_ADD && Fixture.Sent.Last().TargetIid == static_cast<uint32>(SwordIid));
	Fixture.Answer();
	const int32 SentWithTrade = Fixture.Sent.Num();
	Fixture.Domain->OfferDroppedItem(PartnerIid, ShieldIid, false);
	Fixture.Tick();
	TestTrue(TEXT("a second drop on the partner adds at once"), Fixture.Sent.Num() == SentWithTrade + 1 &&
		Fixture.Sent.Last().TargetIid == static_cast<uint32>(ShieldIid));
	Fixture.Answer();

	Fixture.Session.bOpen = false;
	Fixture.Publish();
	Fixture.Domain->OfferDroppedItem(StrangerIid, SwordIid, false);
	Fixture.Answer(AC_TRADE_RESULT_REFUSED, AC_TRADE_REFUSAL_BAD_TARGET);
	const int32 SentBefore = Fixture.Sent.Num();
	Fixture.OpenTrade();
	Fixture.Tick();
	TestEqual(TEXT("a refused trade forgets the item"), Fixture.Sent.Num(), SentBefore);

	Fixture.Session.bOpen = false;
	Fixture.Publish();
	Fixture.Domain->OfferDroppedItem(StrangerIid, SwordIid, false);
	Fixture.Answer();
	const int32 SentToStranger = Fixture.Sent.Num();
	Fixture.OpenTrade();
	Fixture.Tick();
	TestEqual(TEXT("a trade with someone else does not take the item"), Fixture.Sent.Num(), SentToStranger);

	// The server walks the character to the player before it answers, which can outlast the request's own deadline.
	Fixture.Session.bOpen = false;
	Fixture.Publish();
	Fixture.Domain->OfferDroppedItem(PartnerIid, SwordIid, false);
	Fixture.Answer(AC_TRADE_RESULT_REFUSED, static_cast<uint32>(AcCore::ETradeRefusal::ResponseTimeout));
	const int32 SentWhileWalking = Fixture.Sent.Num();
	Fixture.OpenTrade();
	TestTrue(TEXT("a trade that opens after a walk still takes the item"), Fixture.Sent.Num() == SentWhileWalking + 1 &&
		Fixture.LastOperation() == AC_TRADE_OP_ADD && Fixture.Sent.Last().TargetIid == static_cast<uint32>(SwordIid));
	return true;
}

// Both accepted and the lists emptied: the items moved, and the footer says so until the next item goes on.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradeCompleteTest,
	"Mattekar.UI.Trade.CompleteSaysSo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradeCompleteTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenTrade();
	Fixture.Session.SelfItems = {Node(static_cast<uint32>(SwordIid), TEXT("Long Sword"))};
	Fixture.Session.bAccepted = true;
	Fixture.Session.bPartnerAccepted = true;
	Fixture.Publish();
	Fixture.Session.SelfItems.Reset();
	Fixture.Session.bAccepted = false;
	Fixture.Session.bPartnerAccepted = false;
	Fixture.Publish();
	TestEqual(TEXT("the trade completed"), Fixture.Footer(), FString(TEXT("Trade complete.")));
	TestTrue(TEXT("and the window stays, as retail's"), Fixture.IsShown());
	Fixture.Session.PartnerItems = {Node(PartnerGemIid, TEXT("Sapphire"))};
	Fixture.Publish();
	TestEqual(TEXT("the next item clears it"), Fixture.Footer(), FString());

	// A clear by either side with only one acceptance is not a completed trade.
	Fixture.Session.bPartnerAccepted = true;
	Fixture.Publish();
	Fixture.Session.PartnerItems.Reset();
	Fixture.Session.bPartnerAccepted = false;
	Fixture.Publish();
	TestEqual(TEXT("a clear says nothing"), Fixture.Footer(), FString());

	Fixture.Session.SelfItems = {Node(static_cast<uint32>(SwordIid), TEXT("Long Sword"))};
	Fixture.Session.bAccepted = true;
	Fixture.Session.bPartnerAccepted = true;
	Fixture.Publish();
	Fixture.Session.SelfItems.Reset();
	Fixture.Session.bAccepted = false;
	Fixture.Session.bPartnerAccepted = false;
	Fixture.Session.bServerClearedOffers = true;
	Fixture.Publish();
	TestEqual(TEXT("a server clear on the retail-backed wire shadow does not report success"), Fixture.Footer(), FString());
	Fixture.Session.bServerClearedOffers = false;

	Fixture.Session.NativeCompletionCount = 0;
	Fixture.Session.SelfItems = {Node(static_cast<uint32>(SwordIid), TEXT("Long Sword"))};
	Fixture.Session.PartnerItems = {Node(PartnerGemIid, TEXT("Sapphire"))};
	Fixture.Session.bAccepted = true;
	Fixture.Session.bPartnerAccepted = true;
	Fixture.Publish();
	Fixture.Session.SelfItems.Reset();
	Fixture.Session.PartnerItems.Reset();
	Fixture.Session.bAccepted = false;
	Fixture.Session.bPartnerAccepted = false;
	Fixture.Publish();
	TestEqual(TEXT("native clearing both accepted offers does not report success"), Fixture.Footer(), FString());

	Fixture.Session.PartnerItems = {Node(PartnerGemIid, TEXT("Sapphire"))};
	Fixture.Publish();
	Fixture.Session.NativeCompletionCount = 1;
	Fixture.Publish();
	TestEqual(TEXT("the native server notice confirms completion"), Fixture.Footer(), FString(TEXT("Trade complete.")));
	Fixture.Session.PartnerItems.Reset();
	Fixture.Publish();
	TestEqual(TEXT("the server reset retains the native completion footer"), Fixture.Footer(), FString(TEXT("Trade complete.")));
	return true;
}

// Live, 12 October: as both accept, the server moves the items and the client drops their objects a moment before the
// trade resets, and the bridge lists them bare (an id, no name or icon). Each keeps the look it had in this trade.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradeMovedItemsLookTest,
	"Mattekar.UI.Trade.MovedItemsKeepTheirLook",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradeMovedItemsLookTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenTrade();
	FAcInventoryNodeState Sword = Node(static_cast<uint32>(SwordIid), TEXT("Long Sword"));
	Sword.BaseIconDid = 0x06001234u;
	Sword.StackSize = 1;
	FAcInventoryNodeState Gem = Node(PartnerGemIid, TEXT("Sapphire"));
	Gem.BaseIconDid = 0x06005678u;
	Fixture.Session.SelfItems = {Sword};
	Fixture.Session.PartnerItems = {Gem};
	Fixture.Session.bAccepted = true;
	Fixture.Session.bPartnerAccepted = true;
	Fixture.Publish();

	// The items moved: still listed, but bare.
	const auto Bare = [](uint32 Iid)
	{
		FAcInventoryNodeState Out;
		Out.Iid = Iid;
		Out.SlotKind = AC_INVENTORY_SLOT_ITEM;
		return Out;
	};
	Fixture.Session.SelfItems = {Bare(static_cast<uint32>(SwordIid))};
	Fixture.Session.PartnerItems = {Bare(PartnerGemIid)};
	Fixture.Publish();
	Fixture.Publish();
	const FAcUiTrade& Trade = Fixture.Inventory.Domain->GetModel()->GetTrade();
	if (!TestEqual(TEXT("both still listed"), Trade.SelfItems.Num() + Trade.PartnerItems.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("yours keeps its name"), Trade.SelfItems[0].Name, FString(TEXT("Long Sword")));
	TestEqual(TEXT("and its icon"), Trade.SelfItems[0].BaseIconDid, static_cast<int64>(0x06001234));
	TestEqual(TEXT("theirs too"), Trade.PartnerItems[0].BaseIconDid, static_cast<int64>(0x06005678));

	// The reset follows: the trade completed.
	Fixture.Session.SelfItems.Reset();
	Fixture.Session.PartnerItems.Reset();
	Fixture.Session.bAccepted = false;
	Fixture.Session.bPartnerAccepted = false;
	Fixture.Publish();
	TestEqual(TEXT("then the trade completes"), Fixture.Footer(), FString(TEXT("Trade complete.")));
	return true;
}

// A busy bridge holds the requests in order; one it never answers is given up with a line.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradeQueueTest,
	"Mattekar.UI.Trade.BusyBridgeQueuesInOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradeQueueTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenTrade();
	Fixture.bBridgeFree = false;
	Fixture.Window->DropOwnedItemsForTooling({SwordIid, ShieldIid});
	TestTrue(TEXT("nothing goes while the bridge is busy"), Fixture.Sent.IsEmpty());
	TestFalse(TEXT("the footer's buttons wait"), Fixture.Window->GetClearButton()->GetIsEnabled());
	Fixture.bBridgeFree = true;
	Fixture.Tick();
	TestEqual(TEXT("the first goes"), Fixture.Sent.Num(), 1);
	TestEqual(TEXT("in order"), Fixture.Sent.Last().TargetIid, static_cast<uint32>(SwordIid));
	Fixture.Answer();
	TestEqual(TEXT("then the next"), Fixture.Sent.Last().TargetIid, static_cast<uint32>(ShieldIid));
	Fixture.Tick(4.0f);
	TestEqual(TEXT("an unanswered request is given up"), Fixture.Footer(), FString(TEXT("The game didn't answer. Try again.")));
	return true;
}

// The user's call (12 October): each side's empty slots fill its view, so neither reads blank; past a full view one more
// slot follows the items and the view scrolls.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradeSlotsFillTest,
	"Mattekar.UI.Trade.SlotsFillEachSection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradeSlotsFillTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenTrade();
	// A view of 6 x 3 slots of 48 on each side.
	Fixture.Window->SetViewSizeForTesting(FVector2D(300.0, 150.0), FVector2D(300.0, 150.0));
	TestEqual(TEXT("an empty side fills its view with slots"), Fixture.Window->GetEmptySlotCount(true), 18);
	TestEqual(TEXT("theirs too"), Fixture.Window->GetEmptySlotCount(false), 18);

	Fixture.Session.SelfItems = {Node(static_cast<uint32>(SwordIid), TEXT("Long Sword"))};
	for (uint32 Index = 0; Index < 20; ++Index)
	{
		Fixture.Session.PartnerItems.Add(Node(PartnerGemIid + Index, TEXT("Sapphire")));
	}
	Fixture.Publish();
	TestEqual(TEXT("your item takes one of them"), Fixture.Window->GetEmptySlotCount(true), 17);
	TestEqual(TEXT("past a full view, one more follows their items"), Fixture.Window->GetEmptySlotCount(false), 1);
	TestNotNull(TEXT("your empty slots take a drop, named by place"), Fixture.Find<UAcUiItemSlot>(TEXT("TradeSelfSlotEmpty16")));

	Fixture.Window->SetViewSizeForTesting(FVector2D(300.0, 300.0), FVector2D(300.0, 300.0));
	TestEqual(TEXT("a taller view refills"), Fixture.Window->GetEmptySlotCount(true), 35);
	return true;
}

// The user's call (12 October): the acceptance keeps trades honest, so an accepted side's whole section is set apart.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradeAcceptedSectionTest,
	"Mattekar.UI.Trade.AcceptedSectionIsSetApart",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradeAcceptedSectionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenTrade();
	Fixture.Session.PartnerItems = {Node(PartnerGemIid, TEXT("Sapphire"))};
	Fixture.Publish();
	TestFalse(TEXT("no side set apart before either accepts"),
		Fixture.Window->IsSectionAccepted(true) || Fixture.Window->IsSectionAccepted(false));
	const auto Edge = [&Fixture](const TCHAR* Section)
	{
		const UBorder* Plate = Fixture.Find<UBorder>(Section);
		return Plate ? Plate->Background.OutlineSettings.Width : -1.0f;
	};
	TestEqual(TEXT("no edge"), Edge(TEXT("TradePartnerSection")), 0.0f);

	Fixture.Session.bPartnerAccepted = true;
	Fixture.Publish();
	TestTrue(TEXT("their section is set apart"), Fixture.Window->IsSectionAccepted(false));
	TestFalse(TEXT("yours is not"), Fixture.Window->IsSectionAccepted(true));
	TestTrue(TEXT("edged in the positive tone"), Edge(TEXT("TradePartnerSection")) > 0.0f);
	TestEqual(TEXT("yours has no edge"), Edge(TEXT("TradeSelfSection")), 0.0f);

	Fixture.Session.bAccepted = true;
	Fixture.Publish();
	TestTrue(TEXT("both set apart"), Fixture.Window->IsSectionAccepted(true) && Fixture.Window->IsSectionAccepted(false));
	// An added item takes both acceptances back (the server's echo): the plates go with them.
	Fixture.Session.bAccepted = false;
	Fixture.Session.bPartnerAccepted = false;
	Fixture.Session.SelfItems = {Node(static_cast<uint32>(SwordIid), TEXT("Long Sword"))};
	Fixture.Publish();
	TestFalse(TEXT("a change takes the plates back"),
		Fixture.Window->IsSectionAccepted(true) || Fixture.Window->IsSectionAccepted(false));
	return true;
}

// Review f1: a request is sent for the trade it was asked for; one still waiting when another trade opens never goes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradeStaleQueueTest,
	"Mattekar.UI.Trade.QueuedRequestsStayWithTheirTrade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradeStaleQueueTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenTrade();
	const uint32 FirstTrade = Fixture.Session.SessionGeneration;
	Fixture.Session.SelfItems = {Node(static_cast<uint32>(SwordIid), TEXT("Long Sword"))};
	Fixture.Publish();
	Fixture.bBridgeFree = false;
	Fixture.Click(TEXT("TradeClear"));
	TestTrue(TEXT("the Clear waits for a busy bridge"), Fixture.Sent.IsEmpty());

	// Another trade replaces it between two reads (the next generation, still open) before the bridge is free.
	Fixture.OpenTrade();
	TestNotEqual(TEXT("a new trade"), Fixture.Session.SessionGeneration, FirstTrade);
	Fixture.bBridgeFree = true;
	Fixture.Tick();
	TestTrue(TEXT("the old trade's Clear never goes to the new one"), Fixture.Sent.IsEmpty());

	// A request asked while the bridge is busy goes, later, stamped with its own trade.
	Fixture.bBridgeFree = false;
	Fixture.Window->DropOwnedItemsForTooling({ShieldIid});
	Fixture.bBridgeFree = true;
	Fixture.Tick();
	TestEqual(TEXT("it goes for the trade it was asked for"), Fixture.Sent.Last().SessionGeneration,
		Fixture.Session.SessionGeneration);
	return true;
}

// Review f2: an offer longer than the bridge publishes is never accepted from a window that cannot show it all.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradeOverflowTest,
	"Mattekar.UI.Trade.OverflowRefusesAccept",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradeOverflowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenTrade();
	Fixture.Session.PartnerItems = {Node(PartnerGemIid, TEXT("Sapphire"))};
	Fixture.Session.bPartnerOverflow = true;
	Fixture.Publish();
	TestFalse(TEXT("Accept is off"), Fixture.Window->GetAcceptButton()->GetIsEnabled());
	Fixture.Domain->Accept();
	TestTrue(TEXT("and nothing is sent"), Fixture.Sent.IsEmpty());
	TestEqual(TEXT("the footer says why"), Fixture.Footer(),
		FString(TEXT("More items are offered than this window can show. Clear the trade to go on.")));
	TestTrue(TEXT("Clear stays on"), Fixture.Window->GetClearButton()->GetIsEnabled());
	return true;
}

// Review f3: the player's own Clear after both accepted empties the lists, and is not a completed trade.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradeOwnClearTest,
	"Mattekar.UI.Trade.OwnClearIsNotCompletion",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradeOwnClearTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenTrade();
	Fixture.Session.SelfItems = {Node(static_cast<uint32>(SwordIid), TEXT("Long Sword"))};
	Fixture.Session.bAccepted = true;
	Fixture.Session.bPartnerAccepted = true;
	Fixture.Publish();
	Fixture.Click(TEXT("TradeClear"));
	Fixture.Session.SelfItems.Reset();
	Fixture.Session.bAccepted = false;
	Fixture.Session.bPartnerAccepted = false;
	Fixture.Answer();
	TestEqual(TEXT("an emptied trade after your Clear says nothing"), Fixture.Footer(), FString());

	// Both accept anew; then the items move: that one is a completed trade.
	Fixture.Session.PartnerItems = {Node(PartnerGemIid, TEXT("Sapphire"))};
	Fixture.Session.bAccepted = true;
	Fixture.Session.bPartnerAccepted = true;
	Fixture.Publish();
	Fixture.Session.PartnerItems.Reset();
	Fixture.Session.bAccepted = false;
	Fixture.Session.bPartnerAccepted = false;
	Fixture.Publish();
	TestEqual(TEXT("then a completed one says so"), Fixture.Footer(), FString(TEXT("Trade complete.")));
	return true;
}

// A partner's item is appraised as a chest's is: its appraisal is kept while it is offered and dropped after.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradeAppraisalKeptTest,
	"Mattekar.UI.Trade.PartnerAppraisalKeptWhileOffered",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradeAppraisalKeptTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	UAcUiInventoryModel& Model = *Fixture.Inventory.Domain->GetModel();
	Fixture.OpenTrade();
	Fixture.Session.PartnerItems = {Node(PartnerGemIid, TEXT("Sapphire"))};
	Fixture.Publish();
	FAcUiInventoryDetail Detail;
	Detail.Iid = PartnerGemIid;
	// An appraisal is this character's (AcInventoryWidgetTests::Publish's player epoch).
	Detail.PlayerEpoch = 1;
	Model.SetItemDetail(Detail);
	FAcUiInventoryDetail Read;
	TestTrue(TEXT("kept while offered"), Model.GetItemDetail(PartnerGemIid, Read));
	TestFalse(TEXT("its tooltip is the Inventory's"), Fixture.Inventory.Inventory->BuildTradeItemTooltip(PartnerGemIid).IsEmpty());
	Fixture.Session.PartnerItems.Reset();
	Fixture.Publish();
	TestFalse(TEXT("dropped once it leaves the trade"), Model.GetItemDetail(PartnerGemIid, Read));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConformanceTradeTest,
	"Mattekar.UI.Kit.Conformance.Trade",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConformanceTradeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	TSet<FString> Walked;
	const auto Report = [this, &Fixture, &Walked](const FString& When)
	{
		TArray<AcUiKitConformance::FFinding> Findings;
		AcUiKitConformance::Check(*Fixture.Window, Findings);
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			AddError(FString::Printf(TEXT("%s: Trade %s: %s"), *When, *Finding.Widget, *Finding.Rule.ToString()));
		}
		TestEqual(FString::Printf(TEXT("%s: the Trade window has no conformance finding"), *When), Findings.Num(), 0);
		AcUiKitChrome::ForEachNamedWidgetAndKitControl(*Fixture.Window->WidgetTree,
			[&Walked](UWidget&, const FString& Name) { Walked.Add(Name); });
	};
	Fixture.OpenTrade();
	Report(TEXT("empty"));
	Fixture.Session.SelfItems = {Node(static_cast<uint32>(SwordIid), TEXT("Long Sword"))};
	Fixture.Session.PartnerItems = {Node(PartnerGemIid, TEXT("Sapphire"))};
	Fixture.Session.bAccepted = true;
	Fixture.Publish();
	Report(TEXT("offered and accepted"));
	for (const TCHAR* Expected : {TEXT("TradeAccept"), TEXT("TradeClear"), TEXT("TradeSelfSlotEmpty0"), TEXT("WindowClose")})
	{
		TestTrue(FString::Printf(TEXT("the conformance walk reaches %s"), Expected), Walked.Contains(Expected));
	}
	return true;
}

// The Trade window's words read clean empty, offered and after a refusal: no developer text, ids, jargon or shouting.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradeTextCheckCleanTest,
	"Mattekar.UI.Trade.TextCheckClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradeTextCheckCleanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the rendered text checks are skipped"));
		return true;
	}
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	const auto Check = [this, &Fixture](const TCHAR* When)
	{
		Fixture.Paint();
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Fixture.Window->GetCachedWidget())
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
		TestTrue(FString::Printf(TEXT("%s: the check read the window (%d runs)"), When, Runs.Num()), Runs.Num() >= 3);
	};
	Fixture.OpenTrade();
	Check(TEXT("empty"));
	Fixture.Session.SelfItems = {Node(static_cast<uint32>(SwordIid), TEXT("Long Sword"))};
	Fixture.Session.PartnerItems = {Node(PartnerGemIid, TEXT("Sapphire"))};
	Fixture.Session.bPartnerAccepted = true;
	Fixture.Publish();
	Check(TEXT("offered"));
	Fixture.Window->DropOwnedItemsForTooling({StrangerIid});
	Check(TEXT("a refusal in the footer"));
	return true;
}

// The window opens at its registry size and its grip stops at the registry minimum.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradeResizableAtRegistryMinimumTest,
	"Mattekar.UI.Trade.ResizableAtRegistryMinimum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradeResizableAtRegistryMinimumTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Trade"));
	if (!TestNotNull(TEXT("the Trade window has a registry row"), Descriptor))
	{
		return false;
	}
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted resize checks are skipped"));
		return true;
	}
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenTrade();
	Fixture.Paint();
	FAcHudPanelResizeFacts Facts;
	TSharedPtr<SWidget> Target;
	if (!TestTrue(TEXT("its frame shows a grip"), Fixture.Window->FindLayoutResizePoint(Facts, Target)))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("a resize stops at the registry minimum (%s)"), *Facts.MinimumSize.ToString()),
		Facts.MinimumSize.Equals(Descriptor->MinSize, 0.5));
	return true;
}

// #7752: Trade's item slots and pooled empty slots on both sides follow Inventory's shared icon size live.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTradeIconSizeFollowsInventoryTest,
	"Mattekar.UI.Trade.IconSizeFollowsInventory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTradeIconSizeFollowsInventoryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcTradeTests;
	FTradeFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.OpenTrade();
	Fixture.Session.SelfItems = {Node(static_cast<uint32>(SwordIid), TEXT("Long Sword"))};
	Fixture.Session.PartnerItems = {Node(PartnerGemIid, TEXT("Sapphire"))};
	Fixture.Publish();
	Fixture.Window->SetViewSizeForTesting(FVector2D(320.0, 140.0), FVector2D(320.0, 140.0));

	const auto ExpectSize = [this, &Fixture](int32 Expected, const TCHAR* Label)
	{
		const UAcInventoryItemWidget* SelfItem = Cast<UAcInventoryItemWidget>(
			Fixture.Window->WidgetTree->FindWidget(TEXT("TradeSelfItem0")));
		const UAcInventoryItemWidget* PartnerItem = Cast<UAcInventoryItemWidget>(
			Fixture.Window->WidgetTree->FindWidget(TEXT("TradePartnerItem0")));
		const UAcUiItemSlot* SelfEmpty = Cast<UAcUiItemSlot>(
			Fixture.Window->WidgetTree->FindWidget(TEXT("TradeSelfSlotEmpty0")));
		const UAcUiItemSlot* PartnerEmpty = Cast<UAcUiItemSlot>(
			Fixture.Window->WidgetTree->FindWidget(TEXT("TradePartnerSlotEmpty0")));
		TestTrue(FString::Printf(TEXT("%s: self item slot is %d px"), Label, Expected),
			SelfItem != nullptr && SelfItem->GetTile() != nullptr && SelfItem->GetTile()->GetTileSize() == Expected);
		TestTrue(FString::Printf(TEXT("%s: partner item slot is %d px"), Label, Expected),
			PartnerItem != nullptr && PartnerItem->GetTile() != nullptr && PartnerItem->GetTile()->GetTileSize() == Expected);
		TestTrue(FString::Printf(TEXT("%s: self empty slot is %d px"), Label, Expected),
			SelfEmpty != nullptr && SelfEmpty->GetTileSize() == Expected);
		TestTrue(FString::Printf(TEXT("%s: partner empty slot is %d px"), Label, Expected),
			PartnerEmpty != nullptr && PartnerEmpty->GetTileSize() == Expected);
	};
	ExpectSize(48, TEXT("Medium"));
	Fixture.Inventory.Domain->SetItemIconSize(64);
	ExpectSize(64, TEXT("Large"));
	Fixture.Inventory.Domain->SetItemIconSize(32);
	ExpectSize(32, TEXT("Small"));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
