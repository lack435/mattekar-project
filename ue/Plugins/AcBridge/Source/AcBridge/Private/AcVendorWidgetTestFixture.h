#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInventoryDomain.h"
#include "AcUiEscape.h"
#include "AcUiInventoryModel.h"
#include "AcUiWindowManager.h"
#include "AcVendorWidget.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiWindowFrame.h"
#include "ac_bridge_protocol.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Image.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Widgets/SVirtualWindow.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"

/** What the Vendor tests read that the window keeps to itself. */
struct FAcVendorWidgetTestAccess
{
	static int64 CurrencyIconDid(UAcVendorWidget& Vendor, int64 Wcid) { return Vendor.CurrencyIconDid(Wcid); }
	static void ShowLineButtons(UAcVendorWidget& Vendor, bool bShow) { Vendor.ShowLineButtons(bShow); }
	/** A drag over the window, as Slate delivers it; whether the window took it. */
	static bool DragOver(UAcVendorWidget& Vendor, UDragDropOperation* Operation)
	{
		return Vendor.NativeOnDragOver(FGeometry(), FAcInventoryWidgetTestAccess::DragEventAt(FVector2D::ZeroVector), Operation);
	}
	static void DragLeave(UAcVendorWidget& Vendor, UDragDropOperation* Operation)
	{
		Vendor.NativeOnDragLeave(FAcInventoryWidgetTestAccess::DragEventAt(FVector2D::ZeroVector), Operation);
	}
	static bool Drop(UAcVendorWidget& Vendor, UDragDropOperation* Operation)
	{
		return Vendor.NativeOnDrop(FGeometry(), FAcInventoryWidgetTestAccess::DragEventAt(FVector2D::ZeroVector), Operation);
	}
	/** The verdict the trade area's mark shows (None: collapsed). */
	static EAcUiItemSlotDrop ShownVerdict(const UAcVendorWidget& Vendor)
	{
		return Vendor.DropVerdict && Vendor.DropVerdict->GetVisibility() != ESlateVisibility::Collapsed
			? Vendor.ShownDropVerdict : EAcUiItemSlotDrop::None;
	}
};

// ADR 0046 P3-18 and P3-19, the Vendor window. It is presented on a game viewport overlay the test owns
// with a domain that has no bridge: the test publishes the vendor as snapshots would, and the domain's
// requests go to a list the test answers.

namespace AcVendorWidgetTests
{
	using namespace AcInventoryWidgetTests;

	constexpr int64 VendorIid = 0x7A9B4026;
	constexpr int64 PotionIid = 0x80002001;
	constexpr int64 LockpickIid = 0x80002002;
	constexpr int64 PyrealWcid = 273;

	inline FAcUiVendorItem MakeStock(int64 Iid, int64 Wcid, const TCHAR* Name, int64 UnitPrice, int64 Quantity)
	{
		FAcUiVendorItem Item;
		Item.Iid = Iid;
		Item.Wcid = Wcid;
		Item.Flags = AC_VENDOR_ITEM_STOCK;
		Item.Quantity = Quantity;
		Item.MaximumQuantity = Quantity;
		Item.UnitPrice = UnitPrice;
		Item.UnitValue = UnitPrice;
		Item.TotalPrice = UnitPrice;
		Item.CurrencyWcid = PyrealWcid;
		Item.Name = Name;
		return Item;
	}

	/** Stock the vendor never runs out of (retail's unlimited stock: its maximum is UINT32_MAX). */
	inline FAcUiVendorItem MakeUnlimitedStock(int64 Iid, int64 Wcid, const TCHAR* Name, int64 UnitPrice)
	{
		FAcUiVendorItem Item = MakeStock(Iid, Wcid, Name, UnitPrice, 1);
		Item.Flags |= AC_VENDOR_ITEM_UNLIMITED;
		Item.MaximumQuantity = static_cast<int64>(UINT32_MAX);
		return Item;
	}

	/** One of the player's items the vendor would buy: all Quantity of it for TotalPrice. */
	inline FAcUiVendorItem MakeSellCandidate(int64 Iid, int64 Wcid, const TCHAR* Name, int64 UnitPrice,
		int64 Quantity, int64 TotalPrice)
	{
		FAcUiVendorItem Item = MakeStock(Iid, Wcid, Name, UnitPrice, Quantity);
		Item.Flags = AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE | AC_VENDOR_ITEM_ACCEPTED;
		Item.TotalPrice = TotalPrice;
		return Item;
	}

	/** The vendor's answer (session Session), or its end (bActive false). */
	inline FAcUiVendor MakeVendor(int32 Session, bool bActive, bool bAlternateCurrency, int64 AvailableCurrency)
	{
		static int64 Generation = 1000;
		FAcUiVendor View;
		View.bValid = true;
		View.bComplete = true;
		View.bActive = bActive;
		View.bAlternateCurrency = bAlternateCurrency;
		View.Generation = ++Generation;
		View.VendorIid = VendorIid;
		View.CurrencyWcid = bAlternateCurrency ? 20630 : PyrealWcid;
		View.CurrencyName = bAlternateCurrency ? TEXT("Trade Notes") : TEXT("Pyreal");
		View.AvailableCurrency = AvailableCurrency;
		View.SellPriceMultiplier = 1.0f;
		View.SessionGeneration = Session;
		View.ResponseGeneration = Session;
		View.CloseReason = bActive ? AC_VENDOR_CLOSE_NONE : AC_VENDOR_CLOSE_USER;
		View.VendorName = TEXT("Sedor Wystan the Blacksmith");
		return View;
	}

	inline TArray<FAcUiVendorItem> MakeVendorItems(TArray<FAcUiVendorItem> SellCandidates = {})
	{
		TArray<FAcUiVendorItem> Items = {MakeStock(PotionIid, 377, TEXT("Healing Potion"), 150, 20),
			MakeStock(LockpickIid, 513, TEXT("Lockpick"), 400, 5)};
		Items.Append(MoveTemp(SellCandidates));
		return Items;
	}

	inline void PublishVendor(UAcUiInventoryModel& Model, int32 Session, bool bActive = true,
		bool bAlternateCurrency = false)
	{
		Model.ReplaceVendorSnapshot(MakeVendor(Session, bActive, bAlternateCurrency, 100000),
			bActive ? MakeVendorItems() : TArray<FAcUiVendorItem>());
	}

	/** The vendor's answer with the player's SellCandidates, through the domain as the bridge's snapshot comes. */
	inline void PublishVendorSelling(UAcInventoryDomain& Domain, int32 Session, TArray<FAcUiVendorItem> SellCandidates,
		int64 AvailableCurrency, bool bAlternateCurrency = false)
	{
		FAcInventoryDomainTestAccess::ApplyVendor(Domain, MakeVendor(Session, true, bAlternateCurrency, AvailableCurrency),
			MakeVendorItems(MoveTemp(SellCandidates)));
	}

	inline FPointerEvent LeftButton(const FVector2D& Position, bool bDown, bool bMove = false)
	{
		TSet<FKey> Pressed;
		if (bDown)
		{
			Pressed.Add(EKeys::LeftMouseButton);
		}
		return FPointerEvent(0, 0, Position, Position, Pressed, bMove ? EKeys::Invalid : EKeys::LeftMouseButton,
			0.0f, FModifierKeysState());
	}

	/** Hosts the overlay in a virtual window (no OS window) so a prompt can take the keyboard; puts focus back. */
	struct FVendorFocusHost
	{
		TSharedRef<SVirtualWindow> Window;
		TWeakPtr<SWidget> PreviousFocus;

		explicit FVendorFocusHost(const FHudLayoutTestViewport& Viewport)
			: Window(SNew(SVirtualWindow).Size(FVector2D(1920.0, 1080.0)))
		{
			FSlateApplication& Slate = FSlateApplication::Get();
			PreviousFocus = Slate.GetKeyboardFocusedWidget();
			Slate.ClearKeyboardFocus(EFocusCause::SetDirectly);
			Window->SetContent(Viewport.Layer);
			Slate.RegisterVirtualWindow(Window);
			Window->SlatePrepass(1.0f);
		}

		~FVendorFocusHost()
		{
			FSlateApplication& Slate = FSlateApplication::Get();
			Slate.UnregisterVirtualWindow(Window);
			if (const TSharedPtr<SWidget> Previous = PreviousFocus.Pin())
			{
				Slate.SetKeyboardFocus(Previous, EFocusCause::SetDirectly);
			}
			else
			{
				Slate.ClearKeyboardFocus(EFocusCause::SetDirectly);
			}
		}
	};

	/** The Inventory (open) and the Vendor window on one domain whose requests go to Sent. */
	struct FVendorWindow
	{
		FHudLayoutTestViewport Viewport;
		UAcInventoryDomain* Domain = nullptr;
		UAcUiWindowManager* WindowManager = nullptr;
		UAcInventoryWidget* Inventory = nullptr;
		UAcVendorWidget* Vendor = nullptr;
		TArray<FAcInventoryOperationRequest> Sent;

		bool Open(FAutomationTestBase& Test)
		{
			Inventory = OpenInventory(Test, Viewport, Domain, WindowManager);
			Vendor = CreateWidget<UAcVendorWidget>(Viewport.World, UAcVendorWidget::StaticClass());
			if (Inventory == nullptr || !Test.TestNotNull(TEXT("the vendor window is created"), Vendor))
			{
				return false;
			}
			FAcInventoryDomainTestAccess::ConnectSink(*Domain, Sent);
			FAcInventoryDomainTestAccess::ConnectVendor(*Domain, *Vendor);
			Vendor->SetInventoryDomain(Domain);
			WindowManager->Present(Vendor);
			Publish(Model(), {MakePack(PackIid, TEXT("Pack"), 0)});
			return Test.TestFalse(TEXT("the Vendor starts closed"), Vendor->IsEffectivelyShown());
		}

		~FVendorWindow()
		{
			if (WindowManager != nullptr && Vendor != nullptr)
			{
				WindowManager->ReleaseKeyboard(Vendor);
			}
			if (Domain != nullptr)
			{
				FAcInventoryDomainTestAccess::Disconnect(*Domain);
			}
			if (Vendor != nullptr)
			{
				Vendor->RemoveFromParent();
			}
			if (Inventory != nullptr)
			{
				Inventory->RemoveFromParent();
			}
		}

		UAcUiInventoryModel& Model() const { return *Domain->GetModel(); }

		EAcVendorTransactionState State() const { return Domain->GetVendorTransactionStatus().State; }

		template <typename WidgetType>
		WidgetType* Find(const TCHAR* Name) const
		{
			return Cast<WidgetType>(Vendor->WidgetTree->FindWidget(FName(Name)));
		}

		/** The frame's footer. */
		FString Footer() const
		{
			const UAcUiWindowFrame* Frame = Vendor->GetWindowFrame();
			return Frame != nullptr ? Frame->GetStatus().ToString() : FString();
		}

		EAcUiTone FooterTone() const
		{
			const UAcUiWindowFrame* Frame = Vendor->GetWindowFrame();
			return Frame != nullptr ? Frame->GetStatusTone() : EAcUiTone::Normal;
		}

		/** Click a kit button of the window, as its Slate button does. */
		void Click(const TCHAR* Name) const
		{
			if (UButton* Button = Find<UButton>(Name))
			{
				Button->OnClicked.Broadcast();
			}
		}

		void ClickCommit() const { Click(TEXT("VendorCommit")); }

		/**
		 * Put the player's item on the sell list as the Inventory does (#2403: a double-click there), all of it:
		 * a stack's "Sell how many" (#1989) is answered with its default, the whole stack.
		 */
		bool StageSale(int64 Iid) const
		{
			const bool bTaken = Vendor->TakeDoubleClickedItem(Iid);
			if (UAcUiConfirmation* Prompt = SellPrompt())
			{
				Prompt->Confirm();
			}
			return bTaken;
		}

		/** The footer's prompt while it asks how many of a stack to sell (#1989); null otherwise. */
		UAcUiConfirmation* SellPrompt() const
		{
			UAcUiConfirmation* Prompt = Find<UAcUiConfirmation>(TEXT("VendorCommitPrompt"));
			return Prompt && Prompt->IsPending() && Prompt->IsAskingQuantity() ? Prompt : nullptr;
		}

		/** Double-click a list row (the kit's own delivery is Kit.ListRow.DoubleClick's). */
		bool DoubleClickRow(const TCHAR* Name) const
		{
			UAcUiListRow* Row = Find<UAcUiListRow>(Name);
			if (Row == nullptr || !Row->IsVisible())
			{
				return false;
			}
			Row->OnPayloadDoubleClicked().Broadcast(*Row, Row->GetPayload());
			return true;
		}

		void ClickClose() const
		{
			const UAcUiWindowFrame* Frame = Vendor->GetWindowFrame();
			if (Frame != nullptr && Frame->GetCloseButton() != nullptr)
			{
				Frame->GetCloseButton()->OnClicked.Broadcast();
			}
		}

		void Tick() const
		{
			Vendor->NativeTick(Vendor->GetCachedGeometry(), 0.0f);
		}

		/**
		 * One Escape through the window steps, as HandleEscape walks them: the label of the step that
		 * consumed it, or "SystemMenu(opened)" when it reached the end or a blocked close asked for it.
		 */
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
					return bOpenSystemMenu ? FString(TEXT("SystemMenu(opened)")) : AcUiEscape::DescribeStep(Step);
				}
			}
			return FString();
		}
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
