#pragma once

// Automation-test fixture shared by the docking runtime and preview tests (ADR 0046 P3-17a): the
// Inventory, the loot window, the Vendor, Crafting and Magic on one window manager and a game viewport
// overlay the test owns, with a domain that has no bridge; the test stands in for the server.

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiWindowManager.h"
#include "AcCraftingWidget.h"
#include "AcExternalContainerWidget.h"
#include "AcInventoryDomain.h"
#include "AcInventoryWidget.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcMagicWidget.h"
#include "AcUiEscape.h"
#include "AcUiInventoryModel.h"
#include "AcUiLayoutCheck.h"
#include "AcUiPanelRegistry.h"
#include "AcVendorWidget.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiWindowFrame.h"
#include "ac_bridge_protocol.h"

#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/SizeBox.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"

namespace AcUiDockingRuntimeTests
{
	inline const FName GInventory(TEXT("Inventory"));
	inline const FName GTray(TEXT("ExternalContainer"));
	inline const FName GCrafting(TEXT("CraftingSalvage"));
	inline const FName GVendor(TEXT("Vendor"));
	inline const FVector2D GView(1920.0, 1080.0);
	constexpr int64 GChestIid = 0x80001000;
	constexpr int64 GVendorIid = 0x7A9B4026;

	/** The open chest (session 7) at Generation, as the bridge publishes it, holding Items items. */
	inline void PublishChest(UAcUiInventoryModel& Model, int64 Generation, int32 Items = 1)
	{
		FAcUiExternalContainer Container;
		Container.bValid = true;
		Container.bActive = true;
		Container.bComplete = true;
		Container.Generation = Generation;
		Container.RootIid = GChestIid;
		Container.SessionGeneration = 7;
		Container.ItemCapacity = 120;
		Container.Name = TEXT("Chest");
		TArray<FAcUiInventoryItem> Contents;
		for (int32 Index = 0; Index < Items; ++Index)
		{
			Contents.Add(AcInventoryWidgetTests::MakeItem(0x80000100 + Index, Index == 0 ? TEXT("Gold Coin") : TEXT("Silver Coin"),
				GChestIid, Index));
		}
		Model.ReplaceExternalSnapshot(Container, MoveTemp(Contents));
	}

	/** The game closed the chest. */
	inline void PublishChestClosed(UAcUiInventoryModel& Model, int64 Generation)
	{
		FAcUiExternalContainer Container;
		Container.bValid = true;
		Container.Generation = Generation;
		Container.SessionGeneration = 7;
		Model.ReplaceExternalSnapshot(Container, {});
	}

	/** The vendor's session Session at Generation, as the bridge publishes it: open, or ended (bActive false). */
	inline void PublishVendorSession(UAcUiInventoryModel& Model, int64 Generation, int32 Session, bool bActive)
	{
		FAcUiVendor View;
		View.bValid = true;
		View.bComplete = true;
		View.bActive = bActive;
		View.Generation = Generation;
		View.VendorIid = GVendorIid;
		View.CurrencyWcid = 273;
		View.SessionGeneration = Session;
		View.ResponseGeneration = Session;
		View.CloseReason = bActive ? AC_VENDOR_CLOSE_NONE : AC_VENDOR_CLOSE_USER;
		View.VendorName = TEXT("Sedor Wystan the Blacksmith");
		Model.ReplaceVendorSnapshot(View, {});
	}

	/** Where the canvas arranges Panel's frame (the size box named Frame) on a viewport of View: its slot's arithmetic. */
	inline FBox2D FrameRect(const UAcHudPanel& Panel, const TCHAR* Frame, const FVector2D& View = GView)
	{
		const USizeBox* Box = Cast<USizeBox>(Panel.WidgetTree->FindWidget(FName(Frame)));
		const UCanvasPanelSlot* Slot = Box != nullptr ? Cast<UCanvasPanelSlot>(Box->Slot) : nullptr;
		if (Slot == nullptr)
		{
			return FBox2D(ForceInit);
		}
		// A saved place is put on the slot by the canvas re-anchor, which needs painted geometry this
		// test does not have; its arithmetic is the layout check's (UAcHudPanel::ApplyViewportRelativeLayout).
		FVector2D Anchor;
		if (!Panel.IsDockPlaced() && Panel.GetSavedLayoutAnchor(Anchor))
		{
			return AcUiLayoutCheck::ArrangeSavedAnchor(Anchor, FVector2D(Box->GetWidthOverride(), Box->GetHeightOverride()), View);
		}
		return AcUiLayoutCheck::ArrangeCanvasSlot(Slot->GetAnchors(), Slot->GetOffsets(), Slot->GetAlignment(),
			Slot->GetAutoSize(), FVector2D(Box->GetWidthOverride(), Box->GetHeightOverride()), View);
	}

	inline bool RectEquals(const FBox2D& A, const FBox2D& B, double Tolerance = 0.01)
	{
		return A.Min.Equals(B.Min, Tolerance) && A.Max.Equals(B.Max, Tolerance);
	}

	inline FString Describe(const FBox2D& Rect)
	{
		return FString::Printf(TEXT("(%.2f,%.2f)-(%.2f,%.2f)"), Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y);
	}

	/** The Inventory (closed, with an inventory), the loot window and Crafting on one window manager. */
	struct FDockFixture
	{
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		UAcInventoryDomain* Domain = NewObject<UAcInventoryDomain>();
		UAcInventoryWidget* Inventory = nullptr;
		UAcExternalContainerWidget* Tray = nullptr;
		UAcVendorWidget* Vendor = nullptr;
		UAcCraftingWidget* Crafting = nullptr;
		UAcMagicWidget* Magic = nullptr;
		TArray<FAcInventoryOperationRequest> Sent;
		int32 HostOpens = 0;
		int32 HostCloses = 0;
		int64 Generation = 100;
		FString ProfileRoot;

		bool Open(FAutomationTestBase& Test, bool bWithProfile = false)
		{
			// Docking's own tests run with Window Docking on (the player's setting is off by default); the
			// option's tests turn it off.
			WindowManager->SetDockingEnabledForTesting(true);
			Inventory = CreateWidget<UAcInventoryWidget>(Viewport.World, UAcInventoryWidget::StaticClass());
			Tray = CreateWidget<UAcExternalContainerWidget>(Viewport.World, UAcExternalContainerWidget::StaticClass());
			Vendor = CreateWidget<UAcVendorWidget>(Viewport.World, UAcVendorWidget::StaticClass());
			Crafting = CreateWidget<UAcCraftingWidget>(Viewport.World, UAcCraftingWidget::StaticClass());
			Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
			if (!Test.TestTrue(TEXT("the windows are created"), Inventory && Tray && Vendor && Crafting && Magic))
			{
				return false;
			}
			if (bWithProfile)
			{
				ProfileRoot = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("DockingRuntime"),
					FGuid::NewGuid().ToString(EGuidFormats::Digits));
				FAcLayoutProfileStore& Profiles = WindowManager->GetLayoutProfiles();
				Profiles.SetRoot(ProfileRoot);
				FAcLocalAccountScope Scope;
				Scope.Token = TEXT("v1-00000000000000cc");
				Scope.bWritable = true;
				WindowManager->ActivateLayoutProfile(Scope, 0x50000001u);
			}
			Domain->ConnectForTesting(*WindowManager, *Inventory);
			FAcInventoryDomainTestAccess::Connect(*Domain, *Tray, Sent);
			FAcInventoryDomainTestAccess::ConnectVendor(*Domain, *Vendor);
			Inventory->SetInventoryDomain(Domain);
			Tray->SetInventoryDomain(Domain);
			Vendor->SetInventoryDomain(Domain);
			// Count the Inventory's hooks, which docking runs.
			FAcUiWindowHooks Hooks = *WindowManager->FindWindowHooks(GInventory);
			const TFunction<bool(int32, FAcUiControlOutcome&)> OpenHook = Hooks.Open;
			const TFunction<bool(FAcUiControlOutcome&)> CloseHook = Hooks.Close;
			Hooks.Open = [this, OpenHook](int32 Tab, FAcUiControlOutcome& Outcome) { ++HostOpens; return OpenHook(Tab, Outcome); };
			Hooks.Close = [this, CloseHook](FAcUiControlOutcome& Outcome) { ++HostCloses; return CloseHook(Outcome); };
			WindowManager->RegisterWindowHooks(GInventory, MoveTemp(Hooks));
			// Crafting closes as the server would have it (the test stands in).
			FAcUiWindowHooks CraftingHooks;
			CraftingHooks.Close = [this](FAcUiControlOutcome& Outcome)
			{
				Crafting->SetVisibility(ESlateVisibility::Collapsed);
				Outcome.Via = TEXT("test");
				return true;
			};
			WindowManager->RegisterWindowHooks(GCrafting, MoveTemp(CraftingHooks));
			for (UAcHudPanel* Panel : Panels())
			{
				WindowManager->Present(Panel);
			}
			Inventory->SetInventoryOpen(false);
			Crafting->SetVisibility(ESlateVisibility::Collapsed);
			AcInventoryWidgetTests::Publish(*Domain->GetModel(), {AcInventoryWidgetTests::MakeItem(0x80000200, TEXT("Axe"),
				AcInventoryWidgetTests::PlayerIid, 0)});
			return Test.TestFalse(TEXT("the Inventory starts closed"), Inventory->IsVisible());
		}

		TArray<UAcHudPanel*> Panels() const { return {Inventory, Tray, Vendor, Crafting, Magic}; }

		~FDockFixture()
		{
			WindowManager->GetLayoutProfiles().Deactivate();
			FAcInventoryDomainTestAccess::Disconnect(*Domain);
			for (UAcHudPanel* Panel : Panels())
			{
				if (Panel != nullptr)
				{
					Panel->RemoveFromParent();
				}
			}
			if (!ProfileRoot.IsEmpty())
			{
				IFileManager::Get().DeleteDirectory(*ProfileRoot, false, true);
			}
		}

		void OpenChest(int32 Items = 1) { PublishChest(*Domain->GetModel(), ++Generation, Items); }
		void CloseChest() { PublishChestClosed(*Domain->GetModel(), ++Generation); }
		/** The vendor answers a talk (session Session), and its session ends. */
		void OpenVendor(int32 Session = 3) { PublishVendorSession(*Domain->GetModel(), ++Generation, Session, true); }
		void EndVendorSession(int32 Session = 3) { PublishVendorSession(*Domain->GetModel(), ++Generation, Session, false); }

		/** A frame's work: the pre-tick (docking, then the restack), then each shown window's tick. */
		void Settle(const FVector2D& View = GView)
		{
			WindowManager->ApplyDocking();
			WindowManager->ApplyStack();
			for (int32 Pass = 0; Pass < 2; ++Pass)
			{
				for (UAcHudPanel* Panel : WindowManager->GetStack())
				{
					Panel->NativeTick(FGeometry::MakeRoot(View, FSlateLayoutTransform()), 0.0f);
				}
			}
		}

		FBox2D InventoryRect(const FVector2D& View = GView) const { return FrameRect(*Inventory, TEXT("InventoryFrame"), View); }
		FBox2D TrayRect(const FVector2D& View = GView) const { return FrameRect(*Tray, TEXT("ContainerFrame"), View); }
		FBox2D CraftingRect(const FVector2D& View = GView) const { return FrameRect(*Crafting, TEXT("CraftingFrame"), View); }
		FBox2D VendorRect(const FVector2D& View = GView) const { return FrameRect(*Vendor, TEXT("VendorFrame"), View); }

		/** Lay the windows out as a 1920x1080 paint does: the geometry a drag reads. */
		void Paint() const { PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080)); }

		/** A left-button event at Position (screen space): a press (bDown), a release, or a move with it held (bMove). */
		static FPointerEvent PointerAt(const FVector2D& Position, bool bDown, bool bMove)
		{
			TSet<FKey> Pressed;
			if (bDown)
			{
				Pressed.Add(EKeys::LeftMouseButton);
			}
			return FPointerEvent(0, 0, Position, Position, Pressed, bMove ? EKeys::Invalid : EKeys::LeftMouseButton,
				0.0f, FModifierKeysState());
		}
		static void Press(UAcHudPanel& Panel, const FVector2D& At)
		{
			Panel.NativeOnPreviewMouseButtonDown(Panel.GetCachedGeometry(), PointerAt(At, true, false));
		}
		static void MoveTo(UAcHudPanel& Panel, const FVector2D& At)
		{
			Panel.NativeOnMouseMove(Panel.GetCachedGeometry(), PointerAt(At, true, true));
		}
		static void Release(UAcHudPanel& Panel, const FVector2D& At)
		{
			Panel.NativeOnMouseButtonUp(Panel.GetCachedGeometry(), PointerAt(At, false, false));
		}
		/** Drag from At by Delta: a press, a move halfway, a move there, and the release there. */
		static void Drag(UAcHudPanel& Panel, const FVector2D& At, const FVector2D& Delta)
		{
			Press(Panel, At);
			MoveTo(Panel, At + Delta * 0.5);
			MoveTo(Panel, At + Delta);
			Release(Panel, At + Delta);
		}

		/** Every profile file the store wrote under the fixture's root, in path order, as one string. */
		FString ReadProfileFiles() const
		{
			TArray<FString> Files;
			if (!ProfileRoot.IsEmpty())
			{
				IFileManager::Get().FindFilesRecursive(Files, *ProfileRoot, TEXT("*.json"), true, false);
			}
			Files.Sort();
			FString All;
			for (const FString& File : Files)
			{
				FString Text;
				FFileHelper::LoadFileToString(Text, *File);
				All += File + TEXT("\n") + Text + TEXT("\n");
			}
			return All;
		}

		FAcUiDockReport Dock(FName Id) const
		{
			FAcUiDockReport Report;
			WindowManager->DescribeDock(Id, Report);
			return Report;
		}

		TArray<FName> StackIds() const
		{
			TArray<FName> Ids;
			for (const UAcHudPanel* Panel : WindowManager->GetStack())
			{
				Ids.Add(Panel->GetHudPanelId());
			}
			return Ids;
		}

		FString PressEscape() const
		{
			FAcUiEscapeInputs Inputs;
			WindowManager->DescribeEscapeWindows(Inputs.WindowsBottomFirst);
			WindowManager->DescribeEscapeFocus(Inputs);
			TArray<FAcUiEscapeStep> Steps;
			AcUiEscape::BuildEscapePlan(Inputs, Steps);
			for (const FAcUiEscapeStep& Step : Steps)
			{
				UObject* Consumer = nullptr;
				if (Step.Kind == EAcUiEscapeStepKind::OpenSystemMenu || WindowManager->RunEscapeWindowStep(Step, Consumer))
				{
					return AcUiEscape::DescribeStep(Step);
				}
			}
			return FString();
		}
	};

	/**
	 * The pair's expected rects at 1920x1080 with the Inventory unsaved (its first cascade step): the window
	 * zone ends above the stacked combat cluster at 808 (ADR 0046 P4-1, P4-4), so the Inventory shrinks to 634, and
	 * runs 312.8..1552 across, left of the native target frame (#2211), so the pair is centred on 932.4.
	 */
	inline const FBox2D GHostDocked(FVector2D(828.4, 24.0), FVector2D(1312.4, 658.0));
	inline const FBox2D GTrayDocked(FVector2D(552.4, 658.0), FVector2D(1312.4, 808.0));
	/** Where the Inventory stays once the tray leaves it: its top-left kept, at its own 484x680. */
	inline const FBox2D GHostLeft(GHostDocked.Min, GHostDocked.Min + FVector2D(484.0, 680.0));
}

#endif // WITH_DEV_AUTOMATION_TESTS
