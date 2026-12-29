#include "AcHousingContextWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcExternalInventoryDragOperation.h"
#include "AcGamepadWindow.h"
#include "AcHousingDomain.h"
#include "AcInventoryDragOperation.h"
#include "AcInventoryItemWidget.h"
#include "AcInventoryPackDragOperation.h"
#include "AcStagedItemDragOperation.h"
#include "AcUiDockingTestFixture.h"
#include "AcUiEscape.h"
#include "AcUiKitConformance.h"
#include "AcUiPanelRegistry.h"
#include "AcUiTextCheck.h"
#include "AcWorldTooltipDomain.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Misc/App.h"
#include "HAL/PlatformMisc.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"
#include "AcUiModelTestAccess.h"
#include "AcUiSettleTestHelpers.h"

/** What the Housing tests read that the window keeps to itself. */
struct FAcHousingContextWidgetTestAccess
{
	static EAcUiItemSlotDrop Verdict(const UAcHousingContextWidget& Window, const UDragDropOperation* Operation)
	{
		return Window.DropVerdictFor(Operation);
	}
	static UAcUiItemSlot* EmptySlot(const UAcHousingContextWidget& Window, int32 Index)
	{
		return Index < Window.ActiveEmptySlots && Window.EmptySlotPool.IsValidIndex(Index) ? Window.EmptySlotPool[Index].Get() : nullptr;
	}
	static TArray<UAcInventoryItemWidget*> Staged(const UAcHousingContextWidget& Window)
	{
		TArray<UAcInventoryItemWidget*> Widgets;
		for (UAcInventoryItemWidget* Widget : Window.StagedWidgets)
		{
			Widgets.Add(Widget);
		}
		return Widgets;
	}
	/** A drop on an empty slot, as the slot hands it to the window. */
	static bool DropOnEmptySlot(UAcHousingContextWidget& Window, int32 Index, UDragDropOperation* Operation)
	{
		UAcUiItemSlot* Slot = EmptySlot(Window, Index);
		return Slot && Window.HandleEmptySlotDrop(*Slot, Operation, FVector2D::ZeroVector);
	}
	static void DragOverAt(UAcHousingContextWidget& Window, UDragDropOperation* Operation, const FVector2D& ScreenPosition)
	{
		Window.NativeOnDragOver(FGeometry(), FAcInventoryWidgetTestAccess::DragEventAt(ScreenPosition), Operation);
	}
	/** #2009: a drag detected on payment tile Index, as the tile's drag provider starts it (null: none). */
	static UAcStagedItemDragOperation* DragStaged(UAcHousingContextWidget& Window, int32 Index)
	{
		UAcUiItemSlot* Tile = Window.StagedWidgets.IsValidIndex(Index) && Window.StagedWidgets[Index]
			? Window.StagedWidgets[Index]->GetTile() : nullptr;
		return Tile ? Cast<UAcStagedItemDragOperation>(Window.HandleStagedDrag(*Tile, FPointerEvent())) : nullptr;
	}
	/** A drop on the window's ground, as Slate delivers one no slot took. */
	static bool DropOnWindow(UAcHousingContextWidget& Window, UDragDropOperation* Operation)
	{
		return Window.NativeOnDrop(FGeometry(), FAcInventoryWidgetTestAccess::DragEventAt(FVector2D::ZeroVector), Operation);
	}
	static UAcUiConfirmation* Prompt(const UAcHousingContextWidget& Window) { return Window.Prompt; }
};

// ADR 0046 P3-24: a housing marker's window on the kit. It is presented on a game viewport overlay the test
// owns, over an Inventory domain with no bridge; the Housing domain stages from that Inventory's model and its
// window hooks are the real ones. The test publishes the marker's profile as the bridge would.
namespace AcHousingContextWidgetTests
{
	using namespace AcInventoryWidgetTests;

	constexpr int32 ShardWcid = 5000;
	constexpr int64 PyrealsIid = 0x80002001;
	constexpr int64 MorePyrealsIid = 0x80002002;
	constexpr int64 SwordIid = 0x80002003;
	constexpr int64 WornShardIid = 0x80002004;
	constexpr int64 LargeNoteIid = 0x80002005;
	constexpr int64 SmallNoteIid = 0x80002006;
	constexpr int64 PackPyreralsIid = 0x80002007;
	constexpr int64 PackSwordIid = 0x80002008;
	constexpr int64 ShardIid = 0x80002009;

	inline FAcUiInventoryItem MakePayment(int64 Iid, const TCHAR* Name, int64 Parent, int32 Ordinal, int32 Wcid, int32 Stack = 1,
		int32 Value = 0)
	{
		FAcUiInventoryItem Item = MakeItem(Iid, Name, Parent, Ordinal, Stack);
		Item.Wcid = Wcid;
		Item.BaseValue = Value;
		return Item;
	}

	inline TArray<FAcUiInventoryItem> MakePackItems()
	{
		FAcUiInventoryItem Worn = MakePayment(WornShardIid, TEXT("Worn Shard"), PlayerIid, 4, ShardWcid);
		Worn.bWielded = true;
		return {MakePack(PackIid, TEXT("Pack"), 0),
			MakePayment(PyrealsIid, TEXT("Pyreal"), PlayerIid, 1, 273, 100),
			MakePayment(MorePyrealsIid, TEXT("Pyreal"), PlayerIid, 2, 273, 100),
			MakePayment(SwordIid, TEXT("Sword"), PlayerIid, 3, 100),
			Worn,
			MakePayment(LargeNoteIid, TEXT("Trade Note (250,000)"), PlayerIid, 5, 20630, 1, 250000),
			MakePayment(SmallNoteIid, TEXT("Trade Note (100)"), PlayerIid, 6, 2621, 1, 100),
			MakePayment(ShardIid, TEXT("Shard"), PlayerIid, 7, ShardWcid),
			MakePayment(PackPyreralsIid, TEXT("Pyreal"), PackIid, 0, 273, 60),
			MakePayment(PackSwordIid, TEXT("Sword"), PackIid, 1, 100)};
	}

	inline FAcHousingPaymentValue Requirement(int32 Wcid, int64 Required, int64 Paid, const TCHAR* Singular, const TCHAR* Plural)
	{
		FAcHousingPaymentValue Payment;
		Payment.Wcid = Wcid;
		Payment.Required = Required;
		Payment.Paid = Paid;
		Payment.SingularName = Singular;
		Payment.PluralName = Plural;
		return Payment;
	}

	/** A cottage's price: 150 pyreals and a shard. */
	inline TArray<FAcHousingPaymentValue> Purchase()
	{
		return {Requirement(273, 150, 0, TEXT("Pyreal"), TEXT("Pyreals")), Requirement(ShardWcid, 1, 0, TEXT("Shard"), TEXT("Shards"))};
	}

	/** Maintenance of 150 pyreals, Paid of it paid. */
	inline TArray<FAcHousingPaymentValue> Maintenance(int64 Paid = 0)
	{
		return {Requirement(273, 150, Paid, TEXT("Pyreal"), TEXT("Pyreals"))};
	}

	/** Give Domain's window, the Inventory's and a test's window manager a place to show and one another. */
	inline void Attach(UAcHousingDomain& Domain, UAcInventoryDomain& Inventory, UAcUiWindowManager& WindowManager,
		UAcHousingContextWidget& Window)
	{
		FAcUiModelTestAccess::SetHousingInventory(Domain, Inventory);
		Domain.RegisterWindowHooks(WindowManager);
		Window.SetHousingDomain(&Domain);
		WindowManager.Present(&Window);
	}

	/** The Inventory (closed) and the Housing window on one window manager, the Housing domain's hooks registered. */
	struct FHousingWindow
	{
		FHudLayoutTestViewport Viewport;
		UAcInventoryDomain* InventoryDomain = nullptr;
		UAcUiWindowManager* WindowManager = nullptr;
		UAcInventoryWidget* Inventory = nullptr;
		UAcHousingDomain* Domain = nullptr;
		UAcHousingContextWidget* Window = nullptr;
		TArray<FAcInventoryOperationRequest> Sent;
		uint64 Generation = 4;

		bool Open(FAutomationTestBase& Test)
		{
			Inventory = OpenInventory(Test, Viewport, InventoryDomain, WindowManager);
			Window = CreateWidget<UAcHousingContextWidget>(Viewport.World, UAcHousingContextWidget::StaticClass());
			if (!Inventory || !Test.TestNotNull(TEXT("the Housing window is created"), Window))
			{
				return false;
			}
			Inventory->SetInventoryOpen(false);
			FAcInventoryDomainTestAccess::ConnectSink(*InventoryDomain, Sent);
			Publish(*InventoryDomain->GetModel(), MakePackItems());
			Domain = FAcUiModelTestAccess::MakeHousingDomain();
			Attach(*Domain, *InventoryDomain, *WindowManager, *Window);
			return Test.TestFalse(TEXT("the window starts closed"), Window->IsEffectivelyShown());
		}

		~FHousingWindow()
		{
			if (WindowManager && Window)
			{
				WindowManager->ReleaseKeyboard(Window);
			}
			if (Window)
			{
				Window->RemoveFromParent();
			}
			if (InventoryDomain)
			{
				FAcInventoryDomainTestAccess::Disconnect(*InventoryDomain);
			}
			if (Inventory)
			{
				Inventory->RemoveFromParent();
			}
		}

		/** The marker used: its profile's next generation (a cottage for sale unless told otherwise). */
		void UseMarker(uint32 OwnerIid = 0u, uint32 HouseType = 1u, uint32 BridgeEpoch = 1u, int64 MaintenancePaid = 0,
			const TCHAR* OwnerName = TEXT(""))
		{
			FAcUiModelTestAccess::SetHousingProfile(*Domain->GetModel(), BridgeEpoch, ++Generation, true, OwnerIid, HouseType,
				Purchase(), Maintenance(MaintenancePaid), 20u, OwnerName);
		}

		/** The same profile again (the bridge re-publishing what it had). */
		void Republish() const
		{
			FAcUiModelTestAccess::SetHousingProfile(*Domain->GetModel(), 1u, Generation, true, 0u, 1u, Purchase(), Maintenance());
		}

		TArray<int64> Staged() const { return Domain->GetStagedIids(); }

		bool Stage(int64 Iid) const
		{
			FString Reason;
			return Domain->SetItemStaged(Iid, true, Reason);
		}

		template <typename WidgetType>
		WidgetType* Find(const TCHAR* Name) const
		{
			return Cast<WidgetType>(Window->WidgetTree->FindWidget(FName(Name)));
		}

		FString Footer() const { return Window->GetFooterText().ToString(); }

		void Click(const TCHAR* Name) const
		{
			if (UButton* Button = Find<UButton>(Name))
			{
				Button->OnClicked.Broadcast();
			}
		}

		void ClickClose() const
		{
			const UAcUiWindowFrame* Frame = Window->GetWindowFrame();
			if (Frame && Frame->GetCloseButton())
			{
				Frame->GetCloseButton()->OnClicked.Broadcast();
			}
		}

		UAcInventoryDragOperation* Drag(TArray<int64> Iids) const
		{
			UAcInventoryDragOperation* Operation = NewObject<UAcInventoryDragOperation>(Window);
			Operation->PrimaryIid = Iids[0];
			Operation->SourceIids = MoveTemp(Iids);
			return Operation;
		}

		UAcInventoryPackDragOperation* PackDrag(int64 DraggedPackIid) const
		{
			UAcInventoryPackDragOperation* Operation = NewObject<UAcInventoryPackDragOperation>(Window);
			Operation->PackIid = DraggedPackIid;
			return Operation;
		}

		void Paint()
		{
			for (int32 Frame = 0; Frame < 3; ++Frame)
			{
				PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
			}
		}

		/** One Escape through the window steps, as HandleEscape walks them: the label of the step that consumed it. */
		FString PressEscape() const
		{
			FAcUiEscapeInputs Inputs;
			WindowManager->DescribeEscapeWindows(Inputs.WindowsBottomFirst);
			WindowManager->DescribeEscapeFocus(Inputs);
			TArray<FAcUiEscapeStep> Steps;
			AcUiEscape::BuildEscapePlan(Inputs, Steps);
			for (const FAcUiEscapeStep& Step : Steps)
			{
				if (Step.Kind == EAcUiEscapeStepKind::OpenSystemMenu)
				{
					return AcUiEscape::DescribeStep(Step);
				}
				UObject* Consumer = nullptr;
				bool bOpenSystemMenu = false;
				if (WindowManager->RunEscapeWindowStep(Step, Consumer, &bOpenSystemMenu))
				{
					return AcUiEscape::DescribeStep(Step);
				}
			}
			return FString();
		}
	};
}

// One close, however it is asked for: the frame's close control, Escape and the window hook (ac_ui, the window
// manager) each close the window through UAcHousingDomain::CloseForPlayer and let the staged payment go. It stays
// closed while the bridge re-publishes the same profile and reopens, empty, on the marker's next one (the marker
// used again) or a new bridge epoch. With nothing shown the hook declines; a payment in flight never holds it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHousingCloseAgreesTest,
	"Mattekar.UI.Housing.CloseAgreesAcrossFrameEscapeAndTool",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHousingCloseAgreesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcHousingContextWidgetTests;
	FHousingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FAcUiControlOutcome Outcome;
	TestFalse(TEXT("with no marker's window the close hook declines"), Window.WindowManager->RunWindowHook(
		TEXT("HousingContext"), EAcUiControlDecision::CallClose, INDEX_NONE, Outcome));

	Window.UseMarker();
	const UAcUiWindowFrame* Frame = Window.Window->GetWindowFrame();
	TestTrue(TEXT("a marker's profile opens the window on the kit's frame, titled Housing"), Window.Window->IsEffectivelyShown() &&
		Frame && Frame->GetTitle().ToString() == TEXT("Housing"));
	Window.Stage(PyrealsIid);
	Window.ClickClose();
	TestTrue(TEXT("the frame's close closes it and lets the payment go"), !Window.Window->IsEffectivelyShown() &&
		Window.Staged().IsEmpty() && !Window.Domain->IsContextPresented());
	Window.Republish();
	TestFalse(TEXT("the same profile again keeps it closed"), Window.Window->IsEffectivelyShown());

	Window.UseMarker();
	TestTrue(TEXT("the marker used again reopens it, with nothing staged"), Window.Window->IsEffectivelyShown() &&
		Window.Staged().IsEmpty());
	Window.Stage(PyrealsIid);
	TestEqual(TEXT("Escape closes it"), Window.PressEscape(), FString(TEXT("HousingContext (close)")));
	TestTrue(TEXT("the same way"), !Window.Window->IsEffectivelyShown() && Window.Staged().IsEmpty());

	Window.UseMarker();
	TestTrue(TEXT("the window hook closes it"), Window.WindowManager->RunWindowHook(TEXT("HousingContext"),
		EAcUiControlDecision::CallClose, INDEX_NONE, Outcome));
	TestEqual(TEXT("through the domain's close"), Outcome.Via, FString(TEXT("UAcHousingDomain::CloseForPlayer")));
	TestFalse(TEXT("closed"), Window.Window->IsEffectivelyShown());
	FAcUiModelTestAccess::SetHousingProfile(*Window.Domain->GetModel(), 2u, Window.Generation, true, 0u, 1u,
		Purchase(), Maintenance());
	TestTrue(TEXT("the same generation from a new bridge epoch shows it"), Window.Window->IsEffectivelyShown());

	Window.UseMarker();
	Window.Stage(PyrealsIid);
	FAcUiModelTestAccess::SetHousingPending(*Window.Domain);
	TestTrue(TEXT("a payment in flight shows on its tile"), FAcHousingContextWidgetTestAccess::Staged(*Window.Window).Num() == 1 &&
		FAcHousingContextWidgetTestAccess::Staged(*Window.Window)[0]->GetTile()->IsPending());
	Window.ClickClose();
	TestTrue(TEXT("a payment in flight never holds the close"), !Window.Window->IsEffectivelyShown());
	TestTrue(TEXT("and stays tracked for its result"), Window.Domain->IsActionPending());
	FAcUiModelTestAccess::SetHousingProfile(*Window.Domain->GetModel(), 1u, Window.Generation, false, 0u, 1u, {}, {});
	TestFalse(TEXT("leaving the marker's range ends it"), Window.Domain->IsContextPresented());
	TestFalse(TEXT("and the hook declines again"), Window.WindowManager->RunWindowHook(TEXT("HousingContext"),
		EAcUiControlDecision::CallClose, INDEX_NONE, Outcome));
	return true;
}

// A payment in flight shows what it sent, pending, until its result settles it: a new profile of the marker
// (the bridge publishes one when a payment moves) and the game taking the items from the pack both leave the
// tiles. An unconfirmed result's "use the marker again" line goes once the marker's next profile arrives.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHousingPaymentInFlightTest,
	"Mattekar.UI.Housing.PaymentInFlightAndRetryBoundary",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHousingPaymentInFlightTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcHousingContextWidgetTests;
	FHousingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	const auto Tiles = [&Window]()
	{
		int32 Pending = 0;
		for (const UAcInventoryItemWidget* Widget : FAcHousingContextWidgetTestAccess::Staged(*Window.Window))
		{
			Pending += Widget->GetTile() && Widget->GetTile()->IsPending() ? 1 : 0;
		}
		return Pending;
	};
	Window.UseMarker();
	Window.Stage(PyrealsIid);
	Window.Stage(MorePyrealsIid);
	Window.Stage(ShardIid);
	FAcUiModelTestAccess::SetHousingPending(*Window.Domain);
	TestEqual(TEXT("the payment in flight shows pending"), Tiles(), 3);
	Window.UseMarker();
	TestTrue(TEXT("a new profile while it is in flight keeps it"), Window.Staged().Num() == 3 && Tiles() == 3);
	TArray<FAcUiInventoryItem> Taken = MakePackItems();
	Taken.RemoveAll([](const FAcUiInventoryItem& Item) { return Item.Iid == PyrealsIid || Item.Iid == ShardIid; });
	Publish(*Window.InventoryDomain->GetModel(), Taken);
	TestEqual(TEXT("the game taking the items from the pack keeps them shown"), Tiles(), 3);
	TestFalse(TEXT("and the drop slots wait"), FAcHousingContextWidgetTestAccess::EmptySlot(*Window.Window, 0) != nullptr);
	UAcWorldTooltipDomain* WorldTooltip = NewObject<UAcWorldTooltipDomain>();
	FAcInventoryDomainTestAccess::ConnectWorldTooltip(*Window.InventoryDomain, WorldTooltip);
	FAcInventoryDomainTestAccess::ConnectHousing(*Window.InventoryDomain, *Window.Domain);
	WorldTooltip->TickNameQuery(7u, 10u, nullptr, nullptr, 0u, 1.0);
	Window.InventoryDomain->NoteRetailSlotHovered(ShardIid);
	TestEqual(TEXT("a submitted single item needs no plural query"), WorldTooltip->FindBackgroundNameIid(1.0), 0u);
	Window.InventoryDomain->NoteRetailSlotHovered(PyrealsIid);
	TestEqual(TEXT("a submitted stack still qualifies after it leaves the pack"), WorldTooltip->FindBackgroundNameIid(1.0),
		static_cast<uint32>(PyrealsIid));
	FAcUiModelTestAccess::SettleHousingAction(*Window.Domain, AC_HOUSING_ACTION_STATE_FAILED);
	FAcInventoryDomainTestAccess::TickHoveredStack(*Window.InventoryDomain);
	TestEqual(TEXT("the settled payment no longer holds the stack query"), WorldTooltip->FindBackgroundNameIid(1.0), 0u);

	FHousingWindow Retry;
	if (!Retry.Open(*this))
	{
		return false;
	}
	Retry.UseMarker();
	const FString Unconfirmed = TEXT("The game didn't confirm the purchase. Use the marker again before trying again.");
	FAcUiModelTestAccess::SetHousingRetryBlocked(*Retry.Domain, FText::FromString(Unconfirmed));
	TestEqual(TEXT("an unconfirmed result says so in the footer"), Retry.Footer(), Unconfirmed);
	FAcUiModelTestAccess::ApplyNextHousingProfile(*Retry.Domain);
	TestTrue(TEXT("the marker used again answers it"), Retry.Footer().IsEmpty() && Retry.Window->IsEffectivelyShown());
	return true;
}

// Buy on a landscape house asks retail's question in place of Clear and Buy (a Confirmation claim); the first
// Escape answers it no: the payment stays staged and nothing is sent. The next Escape closes. Confirmed with no
// game connected, the footer says so; an apartment (type 4) buys without the question.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHousingPurchaseConfirmEscapeFirstTest,
	"Mattekar.UI.Housing.PurchaseConfirmEscapeFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHousingPurchaseConfirmEscapeFirstTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcHousingContextWidgetTests;
	FHousingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.UseMarker();
	const UAcUiButton* Buy = Window.Find<UAcUiButton>(TEXT("HousingBuy"));
	TestTrue(TEXT("Buy waits for the price"), Buy && !Buy->GetIsEnabled());
	Window.Stage(PyrealsIid);
	TestTrue(TEXT("still short: Buy waits"), Buy && !Buy->GetIsEnabled());
	const auto Describe = [&Window]()
	{
		FAcGamepadWindow Offer;
		Window.Window->DescribeForGamepad(Offer);
		return Offer;
	};
	TestFalse(TEXT("a gamepad's Y too"), static_cast<bool>(Describe().Main));
	Window.Stage(MorePyrealsIid);
	Window.Stage(ShardIid);
	TestTrue(TEXT("paid in full: Buy can be pressed"), Buy && Buy->GetIsEnabled());
	TestTrue(TEXT("Y buys at a press, for it asks first"), Describe().Main && !Describe().bMainHeld);
	Window.Click(TEXT("HousingBuy"));
	UAcUiConfirmation* Prompt = FAcHousingContextWidgetTestAccess::Prompt(*Window.Window);
	if (!TestTrue(TEXT("Buy asks first"), Prompt && Prompt->IsPending()))
	{
		return false;
	}
	TestEqual(TEXT("in retail's words"), Prompt->GetQuestion().ToString(), FString(TEXT(
		"When you buy a landscape house like this one, you are restricted from buying another for 30 days. "
		"Are you sure you want to buy this house?")));
	TestEqual(TEXT("with a Confirmation claim"), Prompt->GetClaim(), EAcUiClaim::Confirmation);
	TestTrue(TEXT("the question has the footer to itself"), Window.Footer().IsEmpty());

	const FString First = Window.PressEscape();
	TestTrue(FString::Printf(TEXT("the first Escape answers the question (%s)"), *First), !Prompt->IsPending() &&
		Window.Window->IsEffectivelyShown());
	TestTrue(TEXT("the payment stays staged and nothing was sent"), Window.Staged().Num() == 3 &&
		!Window.Domain->IsActionPending());
	TestEqual(TEXT("the next Escape closes the window"), Window.PressEscape(), FString(TEXT("HousingContext (close)")));

	Window.UseMarker();
	Window.Stage(MorePyrealsIid);
	Window.Stage(PyrealsIid);
	Window.Stage(ShardIid);
	Window.Click(TEXT("HousingBuy"));
	TestTrue(TEXT("asked again"), Prompt->IsPending());
	Prompt->Confirm();
	TestEqual(TEXT("confirmed with no game: the footer says so"), Window.Footer(), FString(TEXT("The game isn't connected.")));
	TestFalse(TEXT("and nothing is pending"), Window.Domain->IsActionPending());

	// A question about a payment no longer staged goes without an answer.
	Window.Click(TEXT("HousingBuy"));
	TestTrue(TEXT("asked"), Prompt->IsPending());
	FString Reason;
	Window.Domain->SetItemStaged(ShardIid, false, Reason);
	TestFalse(TEXT("the staging moved on: the question goes"), Prompt->IsPending());

	Window.UseMarker(0u, 4u);
	Window.Stage(PyrealsIid);
	Window.Stage(MorePyrealsIid);
	Window.Stage(ShardIid);
	Window.Click(TEXT("HousingBuy"));
	TestFalse(TEXT("an apartment buys without the question"), Prompt->IsPending());
	TestEqual(TEXT("(no game connected)"), Window.Footer(), FString(TEXT("The game isn't connected.")));
	return true;
}

// Retail's slumlord accept rule (gmSlumlordUI::DragItemAcceptable, HousePaymentList_NeedsMore): a drop stages what
// a requirement still needs, in the order dragged, and the footer names what could not go; a worn item, a loot item
// and a Trade Note worth more than is still owed are refused; a pack stages its payment items until everything is
// covered (retail's AddContainer). A drag shows the same verdict on the slot under the pointer; a double-click takes
// a staged item back out.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHousingDropStagesRetailRuleTest,
	"Mattekar.UI.Housing.DropStagesRetailRule",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHousingDropStagesRetailRuleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcHousingContextWidgetTests;
	FHousingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.UseMarker();
	UAcHousingContextWidget& Housing = *Window.Window;
	const auto Verdict = [&Window, &Housing](TArray<int64> Iids)
	{
		return FAcHousingContextWidgetTestAccess::Verdict(Housing, Window.Drag(MoveTemp(Iids)));
	};
	TestTrue(TEXT("an empty payment shows an empty slot to drop on"), FAcHousingContextWidgetTestAccess::EmptySlot(Housing, 0) != nullptr);
	TestEqual(TEXT("pyreals the house needs: Accept"), Verdict({PyrealsIid}), EAcUiItemSlotDrop::Accept);
	TestEqual(TEXT("an item it doesn't ask for: Reject"), Verdict({SwordIid}), EAcUiItemSlotDrop::Reject);
	TestEqual(TEXT("a worn item: Reject"), Verdict({WornShardIid}), EAcUiItemSlotDrop::Reject);
	TestEqual(TEXT("a Trade Note worth more than the price: Reject"), Verdict({LargeNoteIid}), EAcUiItemSlotDrop::Reject);
	TestEqual(TEXT("a Trade Note within it: Accept"), Verdict({SmallNoteIid}), EAcUiItemSlotDrop::Accept);
	UAcExternalInventoryDragOperation* Loot = NewObject<UAcExternalInventoryDragOperation>(&Housing);
	Loot->SourceIid = 0x80003001;
	TestEqual(TEXT("a loot item: Reject (only what you carry)"), FAcHousingContextWidgetTestAccess::Verdict(Housing, Loot),
		EAcUiItemSlotDrop::Reject);

	TestTrue(TEXT("a drop on the empty slot is the window's"),
		FAcHousingContextWidgetTestAccess::DropOnEmptySlot(Housing, 0, Window.Drag({PyrealsIid, SwordIid})));
	TestTrue(TEXT("it stages what the house needs"), Window.Staged() == TArray<int64>({PyrealsIid}));
	TestEqual(TEXT("and the footer names what could not go"), Window.Footer(),
		FString(TEXT("Added 1 item. Sword can't pay for this house.")));
	const TArray<UAcInventoryItemWidget*> Staged = FAcHousingContextWidgetTestAccess::Staged(Housing);
	TestTrue(TEXT("the staged item shows on a slot named by place"), Staged.Num() == 1 && Staged[0]->GetItemIid() == PyrealsIid &&
		Staged[0]->GetFName() == FName(TEXT("HousingPayment0")));
	TestEqual(TEXT("already staged: Reject"), Verdict({PyrealsIid}), EAcUiItemSlotDrop::Reject);
	TestEqual(TEXT("50 still owed: the 100 note is worth more"), Verdict({SmallNoteIid}), EAcUiItemSlotDrop::Reject);
	FAcHousingContextWidgetTestAccess::DropOnEmptySlot(Housing, 0, Window.Drag({SmallNoteIid}));
	TestEqual(TEXT("and a drop of it says so"), Window.Footer(), FString(TEXT("That Trade Note is worth more than is still owed.")));
	FAcHousingContextWidgetTestAccess::DropOnEmptySlot(Housing, 0, Window.Drag({WornShardIid}));
	TestEqual(TEXT("a worn item's refusal"), Window.Footer(), FString(TEXT("Take that off before paying with it.")));
	FAcHousingContextWidgetTestAccess::DropOnEmptySlot(Housing, 0, Loot);
	TestEqual(TEXT("and a loot item's, in retail's words"), Window.Footer(), FString(TEXT("You can only trade items you are carrying.")));

	TestEqual(TEXT("a pack with pyreals in it: Accept"),
		FAcHousingContextWidgetTestAccess::Verdict(Housing, Window.PackDrag(PackIid)), EAcUiItemSlotDrop::Accept);
	FAcHousingContextWidgetTestAccess::DropOnEmptySlot(Housing, 0, Window.PackDrag(PackIid));
	TestTrue(TEXT("a pack stages its pyreals (its sword is no payment)"), Window.Staged() == TArray<int64>({PyrealsIid, PackPyreralsIid}));
	TestEqual(TEXT("the pyreals are covered: more are refused"), Verdict({MorePyrealsIid}), EAcUiItemSlotDrop::Reject);
	FAcHousingContextWidgetTestAccess::DropOnEmptySlot(Housing, 0, Window.Drag({MorePyrealsIid}));
	TestEqual(TEXT("saying none are needed"), Window.Footer(), FString(TEXT("No more Pyreals are needed.")));
	FAcHousingContextWidgetTestAccess::DropOnEmptySlot(Housing, 0, Window.Drag({ShardIid}));
	TestTrue(TEXT("the shard goes too, and the price is paid"), Window.Staged().Num() == 3 &&
		Window.Find<UAcUiButton>(TEXT("HousingBuy"))->GetIsEnabled());

	UAcUiItemSlot* PyrealTile = FAcHousingContextWidgetTestAccess::Staged(Housing)[0]->GetTile();
	if (TestNotNull(TEXT("the staged pyreals' tile"), PyrealTile))
	{
		FAcUiPayload Payload;
		Payload.Id = PyrealsIid;
		PyrealTile->OnSlotDoubleClicked().Broadcast(*PyrealTile, Payload);
		TestTrue(TEXT("a double-click takes it back out"), !Window.Staged().Contains(PyrealsIid));
	}
	Window.Click(TEXT("HousingClear"));
	TestTrue(TEXT("Clear empties the payment"), Window.Staged().IsEmpty());
	FAcHousingContextWidgetTestAccess::DropOnEmptySlot(Housing, 0, Window.PackDrag(PlayerIid));
	TestTrue(TEXT("the main pack stages until everything is covered"), Window.Find<UAcUiButton>(TEXT("HousingBuy"))->GetIsEnabled() &&
		Window.Staged().Contains(ShardIid) && !Window.Staged().Contains(SwordIid));

	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted verdict checks are skipped"));
		return true;
	}
	Window.Click(TEXT("HousingClear"));
	Window.Paint();
	UAcUiItemSlot* First = FAcHousingContextWidgetTestAccess::EmptySlot(Housing, 0);
	UAcUiItemSlot* Second = FAcHousingContextWidgetTestAccess::EmptySlot(Housing, 1);
	if (!TestTrue(TEXT("a painted payment fills its view with empty slots"), First && Second))
	{
		return false;
	}
	const FVector2D OverFirst = First->GetCachedGeometry().GetAbsolutePositionAtCoordinates(FVector2D(0.5, 0.5));
	FAcHousingContextWidgetTestAccess::DragOverAt(Housing, Window.Drag({PyrealsIid}), OverFirst);
	TestTrue(TEXT("the slot under the pointer holds the verdict, the others none"),
		First->GetDropFeedback() == EAcUiItemSlotDrop::Accept && Second->GetDropFeedback() == EAcUiItemSlotDrop::None);
	FAcHousingContextWidgetTestAccess::DragOverAt(Housing, Window.Drag({SwordIid}), OverFirst);
	TestEqual(TEXT("a refused item's verdict"), First->GetDropFeedback(), EAcUiItemSlotDrop::Reject);
	Housing.ClearDropPreview();
	TestEqual(TEXT("leaving puts it away"), First->GetDropFeedback(), EAcUiItemSlotDrop::None);
	TestTrue(TEXT("a dropped selection is the window's over its frame"), Housing.TakesDroppedSelectionAt(OverFirst));
	return true;
}

// Maintenance: the owner pays it (Pay, no question); a house whose maintenance is paid shows "Nothing to pay".
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHousingMaintenanceStatesTest,
	"Mattekar.UI.Housing.MaintenanceStates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHousingMaintenanceStatesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcHousingContextWidgetTests;
	FHousingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	const UAcUiStateBlock* State = Window.Find<UAcUiStateBlock>(TEXT("HousingState"));
	const UAcUiButton* Pay = Window.Find<UAcUiButton>(TEXT("HousingBuy"));
	Window.UseMarker(PlayerIid);
	TestTrue(TEXT("the owner's house: Pay, and the payment shows"), Pay && Pay->GetLabel().ToString() == TEXT("Pay") &&
		State && !State->IsVisible());
	const auto DescribePress = [&Window]()
	{
		FAcGamepadWindow Offer;
		Window.Inventory->DescribeForGamepad(Offer);
		UAcUiItemSlot* Sword = NewObject<UAcUiItemSlot>(Window.Inventory);
		FAcUiPayload Payload;
		Payload.Id = SwordIid;
		Sword->SetPayload(Payload);
		return Offer.ItemPress ? Offer.ItemPress(*Sword) : FAcGamepadWindow::FItemPress();
	};
	TestEqual(TEXT("a gamepad's A on an item in the Inventory pays with it"), DescribePress().Label.ToString(),
		FString(TEXT("Add to Payment")));
	TestTrue(TEXT("one item may pay part of it"), Window.Stage(PyrealsIid) && Pay->GetIsEnabled());
	Window.Click(TEXT("HousingBuy"));
	TestFalse(TEXT("Pay asks nothing"), FAcHousingContextWidgetTestAccess::Prompt(*Window.Window)->IsPending());
	TestEqual(TEXT("(no game connected)"), Window.Footer(), FString(TEXT("The game isn't connected.")));

	Window.UseMarker(PlayerIid, 1u, 1u, 150);
	TestTrue(TEXT("paid up: nothing to pay"), State->IsVisible() && State->GetKind() == EAcUiStateKind::Empty &&
		State->GetTitle().ToString() == TEXT("Nothing to pay"));
	const FAcGamepadWindow::FItemPress NoPress = DescribePress();
	TestTrue(TEXT("a gamepad's A offers no payment then"), NoPress.Label.IsEmpty());
	TestTrue(TEXT("nor uses the item instead"), static_cast<bool>(NoPress.Act));
	return true;
}

// #2083: another player's house takes maintenance from anyone, as retail's does (gmSlumlordUI_IsPaymentAllowed), after
// retail's question asked in place. The domain refuses it unasked; Escape answers no and nothing is sent; Pay confirms.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHousingProxyMaintenanceAsksFirstTest,
	"Mattekar.UI.Housing.ProxyMaintenanceAsksFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHousingProxyMaintenanceAsksFirstTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcHousingContextWidgetTests;
	FHousingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	const UAcUiStateBlock* State = Window.Find<UAcUiStateBlock>(TEXT("HousingState"));
	const UAcUiButton* Pay = Window.Find<UAcUiButton>(TEXT("HousingBuy"));
	const UTextBlock* Header = Window.Find<UTextBlock>(TEXT("HousingHeader"));
	Window.UseMarker(0x50000099u);
	TestTrue(TEXT("another player's house shows the payment"), Window.Domain->IsPayingForAnother() && State &&
		!State->IsVisible() && Pay && Pay->GetLabel().ToString() == TEXT("Pay"));
	TestTrue(TEXT("and whose it is"), Header &&
		Header->GetText().ToString().Equals(TEXT("Cottage Owned by Another Player"), ESearchCase::CaseSensitive));
	Window.UseMarker(0x50000099u, 1u, 1u, 0, TEXT("Aerlinthe the bold"));
	TestTrue(TEXT("by name when the game gives one (#2086)"), Header &&
		Header->GetText().ToString().Equals(TEXT("Cottage Owned by Aerlinthe the bold"), ESearchCase::CaseSensitive));
	TestTrue(TEXT("it stages the player's pyreals"), Window.Stage(PyrealsIid) && Pay->GetIsEnabled());
	FString Reason;
	TestFalse(TEXT("unasked, the domain sends nothing"), Window.Domain->CanSubmitStaged(false, Reason));
	TestEqual(TEXT("saying why"), Reason, FString(TEXT("Confirm paying for someone else's house first.")));

	Window.Click(TEXT("HousingBuy"));
	UAcUiConfirmation* Prompt = FAcHousingContextWidgetTestAccess::Prompt(*Window.Window);
	if (!TestTrue(TEXT("Pay asks first"), Prompt && Prompt->IsPending()))
	{
		return false;
	}
	TestEqual(TEXT("in retail's words"), Prompt->GetQuestion().ToString(), FString(TEXT(
		"You are paying maintenance on someone else's house. Are you sure you wish to continue?")));
	TestEqual(TEXT("with a Confirmation claim"), Prompt->GetClaim(), EAcUiClaim::Confirmation);
	Window.PressEscape();
	TestTrue(TEXT("Escape answers no: still staged, nothing sent"), !Prompt->IsPending() &&
		Window.Staged().Num() == 1 && !Window.Domain->IsActionPending());

	Window.Click(TEXT("HousingBuy"));
	TestTrue(TEXT("asked again"), Prompt->IsPending());
	Prompt->Confirm();
	TestEqual(TEXT("confirmed with no game: the footer says so"), Window.Footer(), FString(TEXT("The game isn't connected.")));

	Window.UseMarker(0x50000099u, 1u, 1u, 150);
	TestTrue(TEXT("paid up by its owner: nothing to pay"), State->IsVisible() &&
		State->GetTitle().ToString() == TEXT("Nothing to pay"));
	return true;
}

// Review S1, a Mattekar extension (retail's double-click is always Use): while the Housing window is shown, an
// item double-clicked in the Inventory stages as a drop of it would, and nothing is sent; an item it refuses is
// claimed too (its footer says why) and never used. A worn item keeps Use; with the window closed a double-click
// is the client's Use again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHousingInventoryDoubleClickTest,
	"Mattekar.UI.Housing.InventoryDoubleClickGoesToHousing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHousingInventoryDoubleClickTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcHousingContextWidgetTests;
	FHousingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcInventoryWidget& Inventory = *Window.Inventory;
	Window.UseMarker();
	Inventory.UseItemFromDoubleClick(PyrealsIid);
	TestTrue(TEXT("Housing shown: the double-clicked pyreals are staged"), Window.Staged() == TArray<int64>({PyrealsIid}));
	TestTrue(TEXT("and nothing is sent"), Window.Sent.IsEmpty());
	Inventory.UseItemFromDoubleClick(SwordIid);
	TestTrue(TEXT("an item Housing refuses stays out and is not used either"),
		Window.Staged() == TArray<int64>({PyrealsIid}) && Window.Sent.IsEmpty());
	TestEqual(TEXT("Housing's footer says why"), Window.Footer(), FString(TEXT("Sword can't pay for this house.")));
	Inventory.UseItemFromDoubleClick(WornShardIid);
	TestTrue(TEXT("a worn item keeps Use: one request"), Window.Sent.Num() == 1 &&
		Window.Sent[0].Action == AC_INVENTORY_ACTION_USE && Window.Sent[0].SourceIid == static_cast<uint32>(WornShardIid));
	if (Window.Sent.Num() == 1)
	{
		FAcInventoryDomainTestAccess::Deliver(*Window.InventoryDomain, Answer(Window.Sent[0], AC_INVENTORY_OPERATION_SUCCEEDED));
	}
	Window.Sent.Reset();
	Window.ClickClose();
	Inventory.UseItemFromDoubleClick(SwordIid);
	TestTrue(TEXT("closed: the client's Use of the sword"), Window.Sent.Num() == 1 &&
		Window.Sent[0].Action == AC_INVENTORY_ACTION_USE && Window.Sent[0].SourceIid == static_cast<uint32>(SwordIid));
	return true;
}

// Housing's size comes from the panel registry and it resizes by its frame's grip down to the registry's minimum.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHousingResizableAtRegistryMinimumTest,
	"Mattekar.UI.Housing.ResizableAtRegistryMinimum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHousingResizableAtRegistryMinimumTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcHousingContextWidgetTests;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("HousingContext"));
	if (!TestNotNull(TEXT("Housing has a registry row"), Descriptor))
	{
		return false;
	}
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted resize checks are skipped"));
		return true;
	}
	FHousingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.UseMarker();
	Window.Paint();
	FVector2D Size = FVector2D::ZeroVector;
	TestTrue(FString::Printf(TEXT("at its registry size (%s)"), *Size.ToString()),
		Window.Window->GetResizableSize(Size) && Size.Equals(Descriptor->DefaultSize, 0.5));
	FAcHudPanelResizeFacts Facts;
	TSharedPtr<SWidget> Target;
	if (!TestTrue(TEXT("its frame shows a grip"), Window.Window->FindLayoutResizePoint(Facts, Target)))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("a resize stops at the registry minimum (%s)"), *Facts.MinimumSize.ToString()),
		Facts.MinimumSize.Equals(Descriptor->MinSize, 0.5));
	return true;
}

// Housing conforms for sale, with a payment staged and while Buy asks; the walk reaches its requirement rows, its
// slots, the footer's actions, the prompt and the frame's close.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConformanceHousingTest,
	"Mattekar.UI.Kit.Conformance.HousingContext",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConformanceHousingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcHousingContextWidgetTests;
	FHousingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	TSet<FString> Walked;
	const auto Report = [this, &Window, &Walked](const FString& When)
	{
		TArray<AcUiKitConformance::FFinding> Findings;
		AcUiKitConformance::Check(*Window.Window, Findings);
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			AddError(FString::Printf(TEXT("%s: Housing %s: %s"), *When, *Finding.Widget, *Finding.Rule.ToString()));
		}
		TestEqual(FString::Printf(TEXT("%s: Housing has no conformance finding"), *When), Findings.Num(), 0);
		AcUiKitChrome::ForEachNamedWidgetAndKitControl(*Window.Window->WidgetTree,
			[&Walked](UWidget&, const FString& Name) { Walked.Add(Name); });
	};
	Window.UseMarker();
	Report(TEXT("for sale"));
	Window.Stage(PyrealsIid);
	Window.Stage(MorePyrealsIid);
	Window.Stage(ShardIid);
	Report(TEXT("paid in full"));
	Window.Click(TEXT("HousingBuy"));
	Report(TEXT("Buy asking"));
	for (const TCHAR* Expected : {TEXT("HousingRequirementRow0"), TEXT("HousingPaymentEmpty0"), TEXT("HousingBuy"),
		TEXT("HousingClear"), TEXT("HousingPrompt/Confirm"), TEXT("WindowClose")})
	{
		TestTrue(FString::Printf(TEXT("the conformance walk reaches %s"), Expected), Walked.Contains(Expected));
	}
	return true;
}

// Housing's words read clean for sale, owned, another player's and asking: no developer text, ids, jargon or
// shouted capitals.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHousingTextCheckCleanTest,
	"Mattekar.UI.Housing.TextCheckClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHousingTextCheckCleanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcHousingContextWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the rendered text checks are skipped"));
		return true;
	}
	FHousingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	const auto Check = [this, &Window](const TCHAR* When)
	{
		Window.Paint();
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Window.Window->GetCachedWidget())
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
	Window.UseMarker();
	Check(TEXT("for sale"));
	Window.Stage(PyrealsIid);
	FAcHousingContextWidgetTestAccess::DropOnEmptySlot(*Window.Window, 0, Window.Drag({SwordIid}));
	Check(TEXT("staged, a refusal in the footer"));
	Window.Stage(MorePyrealsIid);
	Window.Stage(ShardIid);
	Window.Click(TEXT("HousingBuy"));
	Check(TEXT("Buy asking"));
	Window.UseMarker(PlayerIid);
	Check(TEXT("maintenance"));
	Window.UseMarker(0x50000099u);
	Window.Stage(PyrealsIid);
	Check(TEXT("another player's house"));
	Window.Click(TEXT("HousingBuy"));
	Check(TEXT("paying another player's maintenance, asking"));
	return true;
}

// Housing docks on the Inventory's left, flush and tops aligned, and opens a closed Inventory for it; one Escape
// closes Housing and the Inventory docking opened goes with it; the marker used again brings both back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiDockingHousingBesideInventoryTest,
	"Mattekar.UI.WindowManager.Docking.HousingBesideInventory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiDockingHousingBesideInventoryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	using namespace AcHousingContextWidgetTests;
	const FName GHousing(TEXT("HousingContext"));
	FDockFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	UAcHousingContextWidget* Housing = CreateWidget<UAcHousingContextWidget>(Fixture.Viewport.World,
		UAcHousingContextWidget::StaticClass());
	if (!TestNotNull(TEXT("the Housing window is created"), Housing))
	{
		return false;
	}
	ON_SCOPE_EXIT { Housing->RemoveFromParent(); };
	UAcHousingDomain* Domain = FAcUiModelTestAccess::MakeHousingDomain();
	Attach(*Domain, *Fixture.Domain, *Fixture.WindowManager, *Housing);
	FAcUiModelTestAccess::SetHousingProfile(*Domain->GetModel(), 1u, 5u, true, 0u, 1u, Purchase(), Maintenance());
	Fixture.Settle();
	TestTrue(TEXT("the marker opens Housing and the Inventory"), Housing->IsVisible() && Fixture.Inventory->IsVisible());
	TestEqual(TEXT("docking opened the Inventory"), Fixture.HostOpens, 1);
	const FAcUiDockReport Report = Fixture.Dock(GHousing);
	TestTrue(TEXT("docked on the Inventory's left"), Report.bDocked && Report.Edge == EAcUiDockEdge::Left &&
		Report.Host == GInventory);
	const FBox2D Host = Fixture.InventoryRect();
	const FBox2D Frame = FrameRect(*Housing, TEXT("HousingFrame"));
	TestTrue(FString::Printf(TEXT("flush against its left edge, tops aligned: %s beside %s"), *Describe(Frame), *Describe(Host)),
		FMath::IsNearlyEqual(Frame.Max.X, Host.Min.X, 0.01) && FMath::IsNearlyEqual(Frame.Min.Y, Host.Min.Y, 0.01));
	const UAcUiWindowFrame* HousingFrame = Housing->GetWindowFrame();
	TestTrue(TEXT("the frames share the seam"), HousingFrame && HousingFrame->GetDockedEdges().Num() == 1 &&
		HousingFrame->GetDockedEdges()[0].Side == EAcUiFrameSide::Right);

	TestEqual(TEXT("one Escape closes Housing"), Fixture.PressEscape(), FString(TEXT("HousingContext (close)")));
	TestFalse(TEXT("closed"), Housing->IsVisible());
	Fixture.Settle();
	TestFalse(TEXT("and the Inventory docking opened goes with it"), Fixture.Inventory->IsVisible());
	FAcUiModelTestAccess::SetHousingProfile(*Domain->GetModel(), 1u, 6u, true, 0u, 1u, Purchase(), Maintenance());
	Fixture.Settle();
	TestTrue(TEXT("the marker used again brings both back"), Housing->IsVisible() && Fixture.Inventory->IsVisible() &&
		Fixture.Dock(GHousing).bDocked);
	return true;
}

// #8785: where docking does not place Housing (here Original View, which leaves the Inventory the player's), it opens at
// its authored slot, kept on the viewport: on 1024x768 at UI Scale 1.5 that slot (58% across, 500 wide) hung 96.5 units
// off the right edge. On a viewport it fits, it is the authored slot unmoved.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiHousingUndockedStaysOnViewportTest,
	"Mattekar.UI.WindowManager.Docking.HousingUndockedStaysOnViewport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiHousingUndockedStaysOnViewportTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiDockingRuntimeTests;
	using namespace AcHousingContextWidgetTests;
	const FName GHousing(TEXT("HousingContext"));
	FDockFixture Fixture;
	if (!Fixture.Open(*this))
	{
		return false;
	}
	Fixture.WindowManager->SetOriginalViewPresentedForTesting(true);
	UAcHousingContextWidget* Housing = CreateWidget<UAcHousingContextWidget>(Fixture.Viewport.World,
		UAcHousingContextWidget::StaticClass());
	if (!TestNotNull(TEXT("the Housing window is created"), Housing))
	{
		return false;
	}
	ON_SCOPE_EXIT { Housing->RemoveFromParent(); };
	UAcHousingDomain* Domain = FAcUiModelTestAccess::MakeHousingDomain();
	Attach(*Domain, *Fixture.Domain, *Fixture.WindowManager, *Housing);
	// Layout units: 1024x768 at UI Scale 1.5, 1280x720 and 1920x1080 at 1.0.
	const FVector2D Small(960.8, 720.6);
	FAcUiModelTestAccess::SetHousingProfile(*Domain->GetModel(), 1u, 5u, true, 0u, 1u, Purchase(), Maintenance());
	Fixture.Settle(Small);
	TestTrue(TEXT("Housing opens, the Inventory left closed"), Housing->IsVisible() && !Fixture.Inventory->IsVisible());
	TestFalse(TEXT("undocked"), Fixture.Dock(GHousing).bDocked);
	for (const FVector2D& View : {Small, FVector2D(1280.0, 720.0), FVector2D(1920.0, 1080.0)})
	{
		Fixture.Settle(View);
		const FBox2D Frame = FrameRect(*Housing, TEXT("HousingFrame"), View);
		TestTrue(FString::Printf(TEXT("%.0fx%.0f: the whole frame on the viewport, %s"), View.X, View.Y, *Describe(Frame)),
			Frame.GetSize().X > 1.0 && Frame.Min.X >= -0.01 && Frame.Min.Y >= -0.01 &&
			Frame.Max.X <= View.X + 0.01 && Frame.Max.Y <= View.Y + 0.01);
	}
	const FBox2D Wide = FrameRect(*Housing, TEXT("HousingFrame"));
	TestTrue(FString::Printf(TEXT("1920x1080: its authored slot, %s"), *Describe(Wide)),
		Wide.Min.Equals(FVector2D(0.58 * 1920.0, 0.12 * 1080.0), 0.05));
	return true;
}

// #2009: retail's payment list gives an item back when it is dragged out (gmSlumlordUI's ItemListBeginDrag), as
// Salvage's does. A payment tile's drag is Housing's own: released over the Inventory or the world it takes the item
// back out and sends nothing; dropped back on the window it stays; Escape keeps it; while a payment is in flight
// the tiles show it pending and start no drag.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHousingDragOutUnstagesTest,
	"Mattekar.UI.Housing.DragOutUnstages",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHousingDragOutUnstagesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcHousingContextWidgetTests;
	FHousingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.Inventory->SetInventoryOpen(true);
	Window.UseMarker();
	Window.Stage(PyrealsIid);
	Window.Stage(ShardIid);
	UAcHousingContextWidget& Housing = *Window.Window;
	const FDragDropEvent Release = FAcInventoryWidgetTestAccess::DragEventAt(FVector2D(4.0, 4.0));

	UAcStagedItemDragOperation* Out = FAcHousingContextWidgetTestAccess::DragStaged(Housing, 0);
	if (!TestNotNull(TEXT("a payment tile starts a drag of its own"), Out))
	{
		return false;
	}
	TestEqual(TEXT("of the pyreals"), Out->GetIid(), PyrealsIid);
	TestTrue(TEXT("with retail's picture"), Out->DefaultDragVisual != nullptr);
	if (FAcInventoryWidgetTestAccess::DropAt(*Window.Inventory, Out, FVector2D(4.0, 4.0)))
	{
		Out->Drop(Release);
	}
	else
	{
		Out->DragCancelled(Release);
	}
	TestTrue(TEXT("released over the Inventory, it comes back out of the payment"), Window.Staged() == TArray<int64>({ShardIid}));
	TestTrue(TEXT("and nothing is sent: nothing moves in the pack"), Window.Sent.IsEmpty());

	UAcStagedItemDragOperation* Back = FAcHousingContextWidgetTestAccess::DragStaged(Housing, 0);
	if (TestNotNull(TEXT("the shard's drag"), Back))
	{
		TestTrue(TEXT("dropped back on the window, the window takes it"), FAcHousingContextWidgetTestAccess::DropOnWindow(Housing, Back));
		Back->Drop(Release);
		TestTrue(TEXT("and it stays staged"), Window.Staged() == TArray<int64>({ShardIid}));
	}
	UAcStagedItemDragOperation* Cancelled = FAcHousingContextWidgetTestAccess::DragStaged(Housing, 0);
	if (TestNotNull(TEXT("another drag"), Cancelled))
	{
		Cancelled->DragCancelled(FPointerEvent());
		TestTrue(TEXT("a cancelled drag (Escape) keeps it"), Window.Staged() == TArray<int64>({ShardIid}));
	}
	UAcStagedItemDragOperation* World = FAcHousingContextWidgetTestAccess::DragStaged(Housing, 0);
	if (TestNotNull(TEXT("a drag out over the world"), World))
	{
		World->DragCancelled(Release);
		TestTrue(TEXT("a release nothing takes takes it back out"), Window.Staged().IsEmpty() && Window.Sent.IsEmpty());
		TestEqual(TEXT("it shows the accept verdict away from its window"), World->VerdictAt(FVector2D(-50.0, -50.0)),
			EAcUiItemSlotDrop::Accept);
	}

	Window.Stage(PyrealsIid);
	FAcUiModelTestAccess::SetHousingPending(*Window.Domain);
	const TArray<UAcInventoryItemWidget*> Pending = FAcHousingContextWidgetTestAccess::Staged(Housing);
	TestTrue(TEXT("a payment in flight shows pending"), Pending.Num() == 1 && Pending[0]->GetTile() &&
		Pending[0]->GetTile()->IsPending());
	TestNull(TEXT("and starts no drag"), FAcHousingContextWidgetTestAccess::DragStaged(Housing, 0));
	return true;
}

// The game refuses both allegiance settings, grant and revoke, to a player in no allegiance: with the Social
// model saying so, the Property tab's buttons are off with the reason. While the allegiance is unknown they
// stay on (the bridge ends a refused change as soon as the game answers); in an allegiance they are on.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHousingAllegianceAccessNeedsAllegianceTest,
	"Mattekar.UI.Housing.AllegianceAccessNeedsAllegiance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHousingAllegianceAccessNeedsAllegianceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcHousingDomain* Domain = FAcUiModelTestAccess::MakeHousingDomain();
	UAcHousingModel& Model = *Domain->GetModel();
	FAcUiModelTestAccess::SetHousing(Model, true, 1, 0xA9B40105u, AC_HOUSING_HOOK_VISIBILITY_VISIBLE, {}, {});
	// Allegiance guests allowed, allegiance storage not: a revoke and a grant.
	FAcUiModelTestAccess::SetHousingAccess(Model, false, true, false, {});
	const auto Can = [Domain](uint32 Action, bool bValue, FString& OutReason)
	{
		return Domain->CanSubmitManagement(Action, bValue, FString(), OutReason);
	};
	FString Reason;
	TestTrue(TEXT("no Social model: the revoke is allowed"), Can(AC_HOUSING_ACTION_SET_ALLEGIANCE_GUEST, false, Reason));
	TestTrue(TEXT("and so is the grant"), Can(AC_HOUSING_ACTION_SET_ALLEGIANCE_STORAGE, true, Reason));

	UAcSocialModel& Social = *FAcUiModelTestAccess::MakeSocialDomain()->GetModel();
	FAcUiModelTestAccess::SetHousingSocial(*Domain, Social);
	TestTrue(TEXT("the allegiance not known yet: still allowed"), Can(AC_HOUSING_ACTION_SET_ALLEGIANCE_GUEST, false, Reason));
	TestFalse(TEXT("not known: the domain doesn't say outside"), Domain->IsKnownOutsideAllegiance());

	FAcUiModelTestAccess::SetSocialAllegiance(Social, 0x50000001u, FString(), FAcAllegianceMemberValue(),
		FAcAllegianceMemberValue(), {});
	TestTrue(TEXT("in no allegiance: the domain says so"), Domain->IsKnownOutsideAllegiance());
	TestFalse(TEXT("in no allegiance: the revoke is refused"), Can(AC_HOUSING_ACTION_SET_ALLEGIANCE_GUEST, false, Reason));
	TestEqual(TEXT("with the reason"), Reason, FString(TEXT("You aren't in an allegiance.")));
	TestFalse(TEXT("and the grant is refused"), Can(AC_HOUSING_ACTION_SET_ALLEGIANCE_STORAGE, true, Reason));
	TestEqual(TEXT("with the same reason"), Reason, FString(TEXT("You aren't in an allegiance.")));
	TestTrue(TEXT("public access doesn't need an allegiance"), Can(AC_HOUSING_ACTION_SET_OPEN, true, Reason));

	FAcAllegianceMemberValue Monarch;
	Monarch.ObjectId = 0x50000009;
	Monarch.Name = TEXT("Monarch");
	FAcUiModelTestAccess::SetSocialAllegiance(Social, 0x50000001u, TEXT("Test Allegiance"), Monarch, Monarch, {});
	TestTrue(TEXT("in an allegiance: the revoke is allowed"), Can(AC_HOUSING_ACTION_SET_ALLEGIANCE_GUEST, false, Reason));
	TestTrue(TEXT("and so is the grant"), Can(AC_HOUSING_ACTION_SET_ALLEGIANCE_STORAGE, true, Reason));
	return true;
}

// A refused access change (the bridge's FAILED with the game's refusal) ends at once, and the Property tab's line
// says what didn't happen and names the player; the chat carries the game's reason. The buttons come back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHousingRefusedAccessChangeLineTest,
	"Mattekar.UI.Housing.RefusedAccessChangeLine",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHousingRefusedAccessChangeLineTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcHousingDomain* Domain = FAcUiModelTestAccess::MakeHousingDomain();
	UAcHousingModel& Model = *Domain->GetModel();
	FAcUiModelTestAccess::SetHousing(Model, true, 1, 0xA9B40105u, AC_HOUSING_HOOK_VISIBILITY_VISIBLE, {}, {});
	FAcUiModelTestAccess::SetHousingAccess(Model, false, false, false, {});
	FString Reason;

	FAcUiModelTestAccess::SetHousingManagementPending(*Domain, AC_HOUSING_ACTION_ADD_GUEST, TEXT("Nosuchname"));
	TestFalse(TEXT("while the add is in flight the buttons wait"),
		Domain->CanSubmitManagement(AC_HOUSING_ACTION_ADD_GUEST, false, TEXT("Other"), Reason));
	FAcUiModelTestAccess::CompleteHousingManagement(*Domain, AC_HOUSING_ACTION_STATE_FAILED,
		AC_HOUSING_ACTION_ERROR_NATIVE_FAILED);
	TestEqual(TEXT("a refused add names the player"), Model.GetOperationMessage(),
		FString(TEXT("The game didn't add Nosuchname. Check the name; the chat says why.")));
	TestFalse(TEXT("and is over"), Model.IsOperationPending());
	TestTrue(TEXT("the buttons come back"),
		Domain->CanSubmitManagement(AC_HOUSING_ACTION_ADD_GUEST, false, TEXT("Other"), Reason));

	FAcUiModelTestAccess::SetHousingManagementPending(*Domain, AC_HOUSING_ACTION_SET_ALLEGIANCE_GUEST, FString());
	FAcUiModelTestAccess::CompleteHousingManagement(*Domain, AC_HOUSING_ACTION_STATE_FAILED,
		AC_HOUSING_ACTION_ERROR_NATIVE_FAILED);
	TestEqual(TEXT("a refused allegiance change says so"), Model.GetOperationMessage(),
		FString(TEXT("The game didn't change allegiance access; the chat says why.")));

	FAcUiModelTestAccess::SetHousingManagementPending(*Domain, AC_HOUSING_ACTION_ADD_GUEST, TEXT("Cara"));
	FAcUiModelTestAccess::CompleteHousingManagement(*Domain, AC_HOUSING_ACTION_STATE_FAILED,
		AC_HOUSING_ACTION_ERROR_STALE_PROFILE);
	TestEqual(TEXT("a failure before the game was asked keeps the plain line"), Model.GetOperationMessage(),
		FString(TEXT("The game refused that.")));

	FAcUiModelTestAccess::SetHousingManagementPending(*Domain, AC_HOUSING_ACTION_ADD_GUEST, TEXT("Cara"));
	FAcUiModelTestAccess::CompleteHousingManagement(*Domain, AC_HOUSING_ACTION_STATE_INDETERMINATE,
		AC_HOUSING_ACTION_ERROR_TIMEOUT);
	TestEqual(TEXT("silence until the deadline is still unconfirmed"), Model.GetOperationMessage(),
		FString(TEXT("The game didn't confirm the change.")));
	return true;
}

// Retail's /house boot (#2115): a boot needs only the house, not the access list (an open house's visitors are on
// no list, and booting yourself is allowed); Boot player takes a name and Boot everyone none. It finishes on the
// game's acceptance and its line says it was asked, the chat carrying how it went; a client that would not send it
// says so with the name.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHousingBootRulesTest,
	"Mattekar.UI.Housing.BootRules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHousingBootRulesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcHousingDomain* Domain = FAcUiModelTestAccess::MakeHousingDomain();
	UAcHousingModel& Model = *Domain->GetModel();
	FString Reason;
	FAcUiModelTestAccess::SetHousing(Model, false, 1, 0u, AC_HOUSING_HOOK_VISIBILITY_UNKNOWN, {}, {});
	TestFalse(TEXT("no house: no boot"), Domain->CanSubmitManagement(AC_HOUSING_ACTION_BOOT_ALL, false, FString(), Reason));
	TestEqual(TEXT("and why"), Reason, FString(TEXT("You don't own a property.")));

	FAcUiModelTestAccess::SetHousing(Model, true, 1, 0xA9B40105u, AC_HOUSING_HOOK_VISIBILITY_VISIBLE, {}, {});
	TestFalse(TEXT("the access list hasn't arrived"), Model.IsAccessValid());
	TestTrue(TEXT("a boot doesn't wait for it"),
		Domain->CanSubmitManagement(AC_HOUSING_ACTION_BOOT_ALL, false, FString(), Reason));
	TestTrue(TEXT("nor does the recall to the house"),
		Domain->CanSubmitManagement(AC_HOUSING_ACTION_RECALL_HOUSE, false, FString(), Reason));
	TestFalse(TEXT("opening it to the public does"),
		Domain->CanSubmitManagement(AC_HOUSING_ACTION_SET_OPEN, true, FString(), Reason));
	TestTrue(TEXT("anyone can be named, guest or not"),
		Domain->CanSubmitManagement(AC_HOUSING_ACTION_BOOT_PLAYER, false, TEXT(" Visitor "), Reason));
	TestFalse(TEXT("Boot player needs a name"),
		Domain->CanSubmitManagement(AC_HOUSING_ACTION_BOOT_PLAYER, false, TEXT("  "), Reason));
	TestEqual(TEXT("and asks for one"), Reason, FString(TEXT("Enter a player's name.")));
	TestFalse(TEXT("Boot everyone takes none"),
		Domain->CanSubmitManagement(AC_HOUSING_ACTION_BOOT_ALL, false, TEXT("Visitor"), Reason));
	TestFalse(TEXT("an action past the last is refused"),
		Domain->CanSubmitManagement(AC_HOUSING_ACTION_BOOT_ALL + 1u, false, FString(), Reason));

	FAcUiModelTestAccess::SetHousingManagementPending(*Domain, AC_HOUSING_ACTION_BOOT_PLAYER, TEXT("Rethree"));
	TestFalse(TEXT("while a boot is in flight the buttons wait"),
		Domain->CanSubmitManagement(AC_HOUSING_ACTION_BOOT_ALL, false, FString(), Reason));
	FAcUiModelTestAccess::CompleteHousingManagement(*Domain, AC_HOUSING_ACTION_STATE_SUCCEEDED,
		AC_HOUSING_ACTION_ERROR_NONE);
	TestEqual(TEXT("a boot the game took says it was asked (review 19: no chat-line note)"), Model.GetOperationMessage(),
		FString(TEXT("Asked to boot Rethree.")));
	TestFalse(TEXT("and is over"), Model.IsOperationPending());

	FAcUiModelTestAccess::SetHousingManagementPending(*Domain, AC_HOUSING_ACTION_BOOT_ALL, FString());
	FAcUiModelTestAccess::CompleteHousingManagement(*Domain, AC_HOUSING_ACTION_STATE_SUCCEEDED,
		AC_HOUSING_ACTION_ERROR_NONE);
	TestEqual(TEXT("so does Boot everyone"), Model.GetOperationMessage(),
		FString(TEXT("Asked to boot everyone.")));

	FAcUiModelTestAccess::SetHousingManagementPending(*Domain, AC_HOUSING_ACTION_BOOT_PLAYER, TEXT("Cara"));
	FAcUiModelTestAccess::CompleteHousingManagement(*Domain, AC_HOUSING_ACTION_STATE_FAILED,
		AC_HOUSING_ACTION_ERROR_NATIVE_REJECTED);
	TestEqual(TEXT("a boot the client wouldn't send names the player"), Model.GetOperationMessage(),
		FString(TEXT("The game couldn't ask to boot Cara. Try again.")));
	FAcUiModelTestAccess::SetHousingManagementPending(*Domain, AC_HOUSING_ACTION_BOOT_ALL, FString());
	FAcUiModelTestAccess::CompleteHousingManagement(*Domain, AC_HOUSING_ACTION_STATE_FAILED,
		AC_HOUSING_ACTION_ERROR_STALE_EPOCH);
	TestEqual(TEXT("a failure before the game was asked keeps the plain line"), Model.GetOperationMessage(),
		FString(TEXT("The game refused that.")));
	return true;
}

// A payment's result settles it through the domain's own settle: a failure says so in the footer and on the
// Property tab's line, and the payment empties (retail empties its lists on a payment); an unconfirmed one asks
// for the marker again before another payment; a success says nothing (the game's own line does).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHousingPaymentSettlesTest,
	"Mattekar.UI.Housing.PaymentSettles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHousingPaymentSettlesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcHousingContextWidgetTests;
	FHousingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	const auto StageAll = [&Window]()
	{
		Window.Stage(PyrealsIid);
		Window.Stage(MorePyrealsIid);
		Window.Stage(ShardIid);
	};
	const UAcHousingModel& Model = *Window.Domain->GetModel();
	Window.UseMarker();
	StageAll();
	FAcUiModelTestAccess::SetHousingPending(*Window.Domain);
	TestEqual(TEXT("a purchase in flight says so"), Window.Footer(), FString(TEXT("Buying...")));

	FAcUiModelTestAccess::SettleHousingAction(*Window.Domain, AC_HOUSING_ACTION_STATE_FAILED);
	const FString Failed = TEXT("The purchase didn't go through.");
	TestEqual(TEXT("a failure says so in the footer"), Window.Footer(), Failed);
	TestEqual(TEXT("and on the Property tab's line"), Model.GetOperationMessage(), Failed);
	TestTrue(TEXT("it is over, and the payment empties"), !Window.Domain->IsActionPending() && Window.Staged().IsEmpty() &&
		Window.Domain->GetSubmittedItems().IsEmpty() && !Model.IsOperationPending());

	StageAll();
	FAcUiModelTestAccess::SetHousingPending(*Window.Domain);
	FAcUiModelTestAccess::SettleHousingAction(*Window.Domain, AC_HOUSING_ACTION_STATE_INDETERMINATE);
	TestEqual(TEXT("an unconfirmed result says to use the marker again"), Window.Footer(),
		FString(TEXT("The game didn't confirm the purchase. Use the marker again before trying again.")));
	StageAll();
	FString Reason;
	TestFalse(TEXT("and another payment waits for it"), Window.Domain->CanSubmitStaged(true, Reason));
	TestEqual(TEXT("saying why"), Reason, FString(TEXT("Use the marker again before trying again.")));

	Window.UseMarker();
	StageAll();
	FAcUiModelTestAccess::SetHousingPending(*Window.Domain);
	FAcUiModelTestAccess::SettleHousingAction(*Window.Domain, AC_HOUSING_ACTION_STATE_SUCCEEDED);
	TestTrue(TEXT("a success says nothing, here or on the Property tab"), Window.Footer().IsEmpty() &&
		Model.GetOperationMessage().IsEmpty() && !Model.IsOperationPending());
	TestTrue(TEXT("and the payment empties"), !Window.Domain->IsActionPending() && Window.Staged().IsEmpty());
	return true;
}

// #2085: the UI gallery's fixture payment is refused unless AC_BRIDGE_TEST_SECTION names a Harness section (whose
// input writer sends nothing, #2110); with one, the staged payment goes in flight unsent, as a confirmed Buy leaves
// it, and the fixture result settles it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHousingFixturePaymentGateTest,
	"Mattekar.UI.Housing.FixturePaymentNeedsHarnessSection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHousingFixturePaymentGateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcHousingContextWidgetTests;
	const TCHAR* const OverrideVariable = TEXT("AC_BRIDGE_TEST_SECTION");
	const FString PriorOverride = FPlatformMisc::GetEnvironmentVariable(OverrideVariable);
	ON_SCOPE_EXIT
	{
		FPlatformMisc::SetEnvironmentVar(OverrideVariable, *PriorOverride);
	};
	FHousingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.UseMarker();
	Window.Stage(PyrealsIid);
	Window.Stage(MorePyrealsIid);
	Window.Stage(ShardIid);
	FString Reason;
	FPlatformMisc::SetEnvironmentVar(OverrideVariable, TEXT(""));
	TestFalse(TEXT("without a Harness section the fixture is refused"), Window.Domain->BeginFixtureAction(Reason));
	TestFalse(TEXT("and nothing is in flight"), Window.Domain->IsActionPending());
	TestFalse(TEXT("nor can a result be made up"),
		Window.Domain->SettleFixtureAction(AC_HOUSING_ACTION_STATE_FAILED, Reason));

	FPlatformMisc::SetEnvironmentVar(OverrideVariable, TEXT("Local\\AC1Bridge.Harness.HousingFixtureTest"));
	TestTrue(TEXT("with one the payment goes in flight"), Window.Domain->BeginFixtureAction(Reason));
	TestTrue(TEXT("with what it sent, shown pending"), Window.Domain->IsActionPending() &&
		Window.Domain->GetSubmittedItems().Num() == 3 && Window.Footer() == TEXT("Buying..."));
	TestTrue(TEXT("its result settles it"),
		Window.Domain->SettleFixtureAction(AC_HOUSING_ACTION_STATE_FAILED, Reason));
	TestTrue(TEXT("as the game's would"), !Window.Domain->IsActionPending() &&
		Window.Footer() == TEXT("The purchase didn't go through."));
	TestFalse(TEXT("with nothing in flight there is nothing to settle"),
		Window.Domain->SettleFixtureAction(AC_HOUSING_ACTION_STATE_FAILED, Reason));
	return true;
}

// #2475: the Housing window lays out on its first paint, opened on a house for sale and as a payment stages, on an
// owner's house with maintenance due and paid up, and on another player's house.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSettleHousingTest,
	"Mattekar.UI.Settle.Housing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSettleHousingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted settle checks are skipped"));
		return true;
	}
	using namespace AcHousingContextWidgetTests;
	FHousingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	// Opened with no paint between: the first step's paint is the window's first.
	Window.UseMarker();
	if (!TestTrue(TEXT("the marker opens the window"), Window.Window->IsEffectivelyShown()))
	{
		return false;
	}
	TArray<AcUiSettleTests::FStep> Steps;
	Steps.Add({TEXT("open on a house for sale"), []() {}});
	Steps.Add({TEXT("stage a payment item"), [&]()
	{
		TestTrue(TEXT("the pyreals stage"), Window.Stage(PyrealsIid));
	}});
	Steps.Add({TEXT("stage the rest of the price"), [&]()
	{
		TestTrue(TEXT("the shard stages"), Window.Stage(ShardIid));
	}});
	Steps.Add({TEXT("the owner's house, maintenance due"), [&]() { Window.UseMarker(PlayerIid); }});
	Steps.Add({TEXT("the owner's house, maintenance paid up"), [&]() { Window.UseMarker(PlayerIid, 1u, 1u, 150); }});
	Steps.Add({TEXT("another player's house"), [&]() { Window.UseMarker(0x50000099u, 1u, 1u, 0, TEXT("Aerlinthe")); }});
	AcUiSettleTests::CheckSteps(*this, *Window.Window, [&]()
	{
		PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
	}, Steps);
	return true;
}

// #7752: HousingContext's payment item slots and pooled empty slots follow Inventory's shared icon size live.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHousingContextIconSizeFollowsInventoryTest,
	"Mattekar.UI.Housing.IconSizeFollowsInventory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHousingContextIconSizeFollowsInventoryTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcHousingContextWidgetTests;
	FHousingWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.UseMarker();
	TestTrue(TEXT("stage pyreals"), Window.Stage(PyrealsIid));
	if (FApp::CanEverRender())
	{
		PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
	}
	const auto ExpectSize = [this, &Window](int32 Expected, const TCHAR* Label)
	{
		const TArray<UAcInventoryItemWidget*> Staged = FAcHousingContextWidgetTestAccess::Staged(*Window.Window);
		TestTrue(FString::Printf(TEXT("%s: staged slot is %d px"), Label, Expected),
			Staged.Num() == 1 && Staged[0] != nullptr && Staged[0]->GetTile() != nullptr &&
			Staged[0]->GetTile()->GetTileSize() == Expected);
		const UAcUiItemSlot* Empty = FAcHousingContextWidgetTestAccess::EmptySlot(*Window.Window, 0);
		TestTrue(FString::Printf(TEXT("%s: pooled empty slot is %d px"), Label, Expected),
			Empty != nullptr && Empty->GetTileSize() == Expected);
	};
	ExpectSize(48, TEXT("Medium"));
	Window.InventoryDomain->SetItemIconSize(64);
	ExpectSize(64, TEXT("Large"));
	Window.InventoryDomain->SetItemIconSize(32);
	ExpectSize(32, TEXT("Small"));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
