#pragma once

// Automation-test access shared by the Inventory and loot window tests (friends of the domain and
// the Inventory): the domain's stand-ins for the bridge, whose requests go to a list and whose
// answers the test delivers as TickOperationResults would, and the Inventory's own state.

#if WITH_DEV_AUTOMATION_TESTS

#include "AcNotificationsDomain.h"
#include "AcBridgeInputWriter.h"
#include "AcCharacterDomain.h"
#include "AcExternalContainerWidget.h"
#include "AcHousingDomain.h"
#include "AcHudLayoutTestViewport.h"
#include "AcInventoryDomain.h"
#include "AcInventoryItemWidget.h"
#include "AcInventoryRetailSurface.h"
#include "AcInventoryWidget.h"
#include "AcMagicDomain.h"
#include "AcNativeCommerceCommands.h"
#include "AcUiInventoryModel.h"
#include "AcUiWindowManager.h"
#include "AcVendorWidget.h"
#include "AcWorldObjectDragOperation.h"
#include "AcWorldTooltipDomain.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Engine/StreamableManager.h"
#include "InputCoreTypes.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiWindowFrame.h"
#include "MattekarPlayerSettings.h"
#include "Misc/AutomationTest.h"
#include "ac_bridge_protocol.h"

struct FAcInventoryDomainTestAccess
{
	static UAcUiModel& UiModel(UAcInventoryDomain& Domain) { return *Domain.UiModel; }
	/** #7127: the client's select and examine commands go to Commands as (verb, iid). */
	static void RecordObjectCommands(UAcInventoryDomain& Domain, TArray<TPair<uint32, uint32>>& Commands)
	{
		Domain.ObjectCommandSinkForTesting = [&Commands](uint32 Verb, uint32 Iid)
		{
			Commands.Add(TPair<uint32, uint32>(Verb, Iid));
		};
	}
	static void ObservePlayerLife(UAcInventoryDomain& Domain, const FAcFrameContextV2& Context)
	{
		Domain.TickPlayerDeath(Context);
	}
	static void RememberBothViewsOpen(UAcInventoryDomain& Domain)
	{
		Domain.bMattekarInventoryOpen = true;
		Domain.bRetailInventoryOpen = true;
	}
	static bool IsEitherViewRememberedOpen(const UAcInventoryDomain& Domain)
	{
		return Domain.bMattekarInventoryOpen || Domain.bRetailInventoryOpen;
	}
	static void ApplyComponentRestocks(UAcInventoryDomain& Domain) { Domain.ApplyComponentRestocks(); }
	/** #7488: whether pending inventory work has stopped holding the background appraisal queue at Now. */
	static bool HasInventoryWorkOverrun(UAcInventoryDomain& Domain, double Now) { return Domain.HasInventoryWorkOverrun(Now); }
	static void ReadInventory(UAcInventoryDomain& Domain, FAcBridgeReader& Reader)
	{
		Domain.TickInventorySnapshot(&Reader);
	}

	/** The Magic and Character domains an item's tooltip reads, in place of the subsystem's. */
	static void ConnectModels(UAcInventoryDomain& Domain, UAcMagicDomain* Magic, UAcCharacterDomain* Character)
	{
		Domain.MagicDomainForTesting = Magic;
		Domain.CharacterDomainForTesting = Character;
	}
	/** #2301: the world tooltip whose name query names a stack in the plural, in place of the subsystem's. */
	static void ConnectWorldTooltip(UAcInventoryDomain& Domain, UAcWorldTooltipDomain* WorldTooltip)
	{
		Domain.WorldTooltipForTesting = WorldTooltip;
	}
	static void ConnectHousing(UAcInventoryDomain& Domain, UAcHousingDomain& Housing)
	{
		Domain.HousingDomainForTesting = &Housing;
	}
	/** #3516: the object a world press past the orbit threshold would drag off the ground (false: the camera keeps it). */
	static bool NamedGroundObject(const UAcInventoryDomain& Domain, uint32 Iid, FAcUiInventoryItem& OutObject)
	{
		return Domain.FindNamedGroundObject(Iid, OutObject);
	}
	/** The domain's inventory model, as Initialize makes it, for a test with no window. */
	static UAcUiInventoryModel& EnsureModel(UAcInventoryDomain& Domain)
	{
		if (Domain.Model == nullptr)
		{
			Domain.Model = NewObject<UAcUiInventoryModel>(&Domain);
			Domain.Model->SetActionOwner(&Domain);
		}
		return *Domain.Model;
	}
	/**
	 * #2525: IconDid's art is on its way and not built yet (at login, the runtime icon corpus is still building
	 * it): a slot asking for it now gets nothing, so shows the missing-art mark.
	 */
	static void IconPending(UAcInventoryDomain& Domain, uint32 IconDid)
	{
		// The provider is settled, so the first resolve keeps the caches it finds.
		Domain.LastResolvedInterfaceArtRendition = Domain.GetRequestedInterfaceArtRendition();
		Domain.LastResolvedIconCatalogEpoch = 0;
		Domain.IconPaths.Add(IconDid, FSoftObjectPath(TEXT("/Temp/AcIconNotBuiltYet.AcIconNotBuiltYet")));
	}
	/** #3031: the domain loads soft-path icons, as Initialize sets it up (a domain made for a test has none). */
	static void UseIconLoader(UAcInventoryDomain& Domain) { Domain.IconStreamableManager = MakePimpl<FStreamableManager>(); }
	/** IconDid's art is the asset at Path, as ResolveItemIcon plans an authored provider's. */
	static void IconAt(UAcInventoryDomain& Domain, uint32 IconDid, const FSoftObjectPath& Path)
	{
		Domain.LastResolvedInterfaceArtRendition = Domain.GetRequestedInterfaceArtRendition();
		Domain.LastResolvedIconCatalogEpoch = 0;
		Domain.IconPaths.Add(IconDid, Path);
	}
	static bool IsIconLoading(const UAcInventoryDomain& Domain, uint32 IconDid) { return Domain.PendingIconLoads.Contains(IconDid); }
	/** IconDid's soft-path art is loaded and kept, so a slot asking for it gets it at once. */
	static bool IsIconLoaded(const UAcInventoryDomain& Domain, uint32 IconDid) { return Domain.LoadedIcons.Contains(IconDid); }
	/** IconDid's load ends, as the streamable manager calls back the frame after. */
	static void IconLoadEnded(UAcInventoryDomain& Domain, uint32 IconDid) { Domain.HandleIconLoaded(IconDid); }
	/** Every failed icon load's retry time is up. */
	static void ExpireIconRetries(UAcInventoryDomain& Domain)
	{
		for (TPair<uint32, FAcIconLoadFailures::FFailure>& Failure : Domain.FailedIconLoads.Failures)
		{
			Failure.Value.RetryAfterSeconds = 0.0;
		}
		Domain.FailedIconLoads.NextDueSeconds = 0.0;
	}
	/** The frame's icon step (TickDomain's), with nothing else in the inventory changing. */
	static void TickIcons(UAcInventoryDomain& Domain) { Domain.TickIconRefresh(); }
	/** The frame's hovered-stack step (TickDomain's): the hovered retail slot's item rechecked. */
	static void TickHoveredStack(UAcInventoryDomain& Domain) { Domain.SyncRetailHoveredStack(false); }
	/** IconDid's art lands, and the domain says so as it does when a load lands or a runtime icon build commits. */
	static void IconLanded(UAcInventoryDomain& Domain, uint32 IconDid, UTexture2D& Texture)
	{
		Domain.LoadedIcons.Add(IconDid, &Texture);
		Domain.RefreshItemIconWidgets();
	}
	/** IconDid's art is Texture now, with nothing told: a slot shows it only once it resolves its art again. */
	static void IconSwapped(UAcInventoryDomain& Domain, uint32 IconDid, UTexture2D& Texture)
	{
		Domain.LoadedIcons.Add(IconDid, &Texture);
	}
	/** #2679: the bridge's active item cooldowns, as TickItemCooldowns hands a read on (every item tile repaints). */
	static void SetItemCooldowns(UAcInventoryDomain& Domain, FAcItemCooldownsState State)
	{
		Domain.SetItemCooldowns(MoveTemp(State));
	}
	/** An explicit appraisal of Iid is on its way (0: none). */
	static void SetPendingDetail(UAcInventoryDomain& Domain, int64 Iid) { Domain.PendingDetailIid = Iid; }
	/** The domain's requests go to Sent instead of the bridge's mailbox. */
	static void ConnectSink(UAcInventoryDomain& Domain, TArray<FAcInventoryOperationRequest>& Sent)
	{
		Domain.OperationSinkForTesting = [&Sent](const FAcInventoryOperationRequest& Request)
		{
			Sent.Add(Request);
			return true;
		};
	}
	static void Connect(UAcInventoryDomain& Domain, UAcExternalContainerWidget& Container,
		TArray<FAcInventoryOperationRequest>& Sent)
	{
		Domain.ExternalContainerWidget = &Container;
		ConnectSink(Domain, Sent);
	}
	/** The Vendor window the domain presents (its Close hook says why a running trade holds the close). */
	static void ConnectVendor(UAcInventoryDomain& Domain, UAcVendorWidget& Vendor) { Domain.VendorWidget = &Vendor; }
	/** The settings model the domain reads, and where its option requests go (Sink answers them). */
	static void ConnectSettings(UAcInventoryDomain& Domain, UAcSettingsModel* Settings, TFunction<bool(FName, bool)> Sink)
	{
		Domain.SettingsModelForTesting = Settings;
		Domain.GameplayOptionSinkForTesting = MoveTemp(Sink);
	}
	/** The domain takes the native backend's vendor path: its commits go to Sent, with the stage revision each names. */
	static void ConnectNativeVendorSink(UAcInventoryDomain& Domain,
		TArray<TPair<FAcInventoryOperationRequest, uint64>>& Sent)
	{
		Domain.NativeVendorSinkForTesting = [&Sent](const FAcInventoryOperationRequest& Request, uint64 StageRevision)
		{
			Sent.Emplace(Request, StageRevision);
			return true;
		};
	}
	/** The native session's shared stage, as RefreshNativeVendorStage adopts it each frame. */
	static void AdoptNativeVendorStage(UAcInventoryDomain& Domain, const FAcNativeVendorStageView& Stage)
	{
		Domain.AdoptNativeVendorStage(Stage);
	}
	/** #9506: the player's input, for the pad in use, and whom a pad can give things to. */
	static void SetGamepad(UAcInventoryDomain& Domain, UAcBridgeInput& Input, TFunction<bool(int64)> IsGiveTarget)
	{
		Domain.InputForTesting = &Input;
		Domain.GiveTargetForTesting = MoveTemp(IsGiveTarget);
	}
	static void Disconnect(UAcInventoryDomain& Domain)
	{
		Domain.InputForTesting = nullptr;
		Domain.GiveTargetForTesting = nullptr;
		Domain.NativeVendorSinkForTesting = nullptr;
		Domain.SettingsModelForTesting = nullptr;
		Domain.HousingDomainForTesting = nullptr;
		Domain.WorldTooltipForTesting = nullptr;
		Domain.GameplayOptionSinkForTesting = nullptr;
		Domain.OperationSinkForTesting = nullptr;
		Domain.ExternalContainerWidget = nullptr;
		Domain.VendorWidget = nullptr;
	}
	/** The bridge's answer, as TickOperationResults hands it on. */
	static void Deliver(UAcInventoryDomain& Domain, const FAcUiInventoryOperationResult& Result)
	{
		Domain.GetModel()->AppendOperationResult(Result);
		Domain.HandleBulkMoveResult(Result);
		Domain.HandleLootAllResult(Result);
		Domain.GamepadLoot.HandleResult(Domain, Result);
		Domain.HandleVendorSplitResult(Result);
		Domain.HandleGroundSplitResult(Result);
		Domain.HandleVendorTransactionResult(Result);
		Domain.HandleVendorCloseResult(Result);
		if (Result.Action == AC_INVENTORY_ACTION_VENDOR_COMMIT && Domain.VendorWidget != nullptr)
		{
			Domain.VendorWidget->RefreshItemIcons();
		}
	}
	/** A vendor snapshot, as TickVendorSnapshot hands an accepted one to the model. */
	static void ApplyVendor(UAcInventoryDomain& Domain, const FAcUiVendor& View, TArray<FAcUiVendorItem> Items)
	{
		Domain.ApplyVendorView(View, MoveTemp(Items));
	}
	/** An appraisal off the UI-event ring, as the UI model hands it to the domain. */
	static void Appraise(UAcInventoryDomain& Domain, const FAcUiAppraisal& Appraisal) { Domain.HandleAppraisal(Appraisal); }
	/** The frame's work after its snapshots (TickDomain's order). */
	static void Tick(UAcInventoryDomain& Domain)
	{
		Domain.TickOperationSubmission();
		Domain.AdvanceLootAllAfterSnapshots();
		Domain.AdvanceBulkMoveAfterSnapshots();
		Domain.TickVendorFollowUp();
		Domain.GamepadLoot.Tick(Domain);
		Domain.TickDeferredExternalClose();
		Domain.TickVendorClose();
		Domain.TickVendorDrop();
	}
	/** A vendor trade is running (CommitVendorTransaction's state while its steps are out). */
	static void SetVendorTradeRunning(UAcInventoryDomain& Domain, bool bRunning)
	{
		Domain.Vendor.Status.State = bRunning ? EAcVendorTransactionState::Running : EAcVendorTransactionState::Idle;
	}
	/** The split-off stack for sale is overdue. */
	static void ExpireVendorSplitSale(UAcInventoryDomain& Domain) { Domain.Vendor.SplitSale.Deadline = 1.0; }
	/** A waiting vendor close's retry time is up. */
	static void ExpireVendorClose(UAcInventoryDomain& Domain) { Domain.VendorClose.Deadline = 1.0; }
	/** An item dropped on a vendor has waited too long to be offered. */
	static void ExpireVendorDrop(UAcInventoryDomain& Domain) { Domain.VendorDrop.Deadline = 1.0; }
	/** The confirmed Take's snapshots are overdue. */
	static void ExpireSnapshotWait(UAcInventoryDomain& Domain) { Domain.LootAll.SnapshotDeadline = 1.0; }
};

struct FAcInventoryWidgetTestAccess
{
	static void SetOriginalViewLayout(UAcInventoryWidget& Inventory, const AcCore::FUiLayoutDat* Layout,
		TSharedPtr<const IAcOriginalViewUiAppearance> Appearance)
	{
		Inventory.UpdateOriginalViewLayout(Layout, MoveTemp(Appearance));
	}
	/** The domain's per-frame step, which leaves a closed window's restyle to its opening (#6113). */
	static void StageOriginalViewLayout(UAcInventoryWidget& Inventory, const AcCore::FUiLayoutDat* Layout,
		TSharedPtr<const IAcOriginalViewUiAppearance> Appearance)
	{
		Inventory.StageOriginalViewLayout(Layout, MoveTemp(Appearance));
	}
	/** The frames pass: a closed window's staged appearance is due. */
	static void AgePendingOriginalViewLayout(UAcInventoryWidget& Inventory) { Inventory.PendingOriginalViewFrame = GFrameCounter - 1; }
	/** The retail window's surface (null until a retail appearance showed it), and what the frame holds. */
	static UAcInventoryRetailSurface* RetailSurface(const UAcInventoryWidget& Inventory) { return Inventory.RetailSurface; }
	static UWidget* FrameContent(const UAcInventoryWidget& Inventory)
	{
		return Inventory.InventoryFrame ? Inventory.InventoryFrame->GetContent() : nullptr;
	}
	static UWidget* KitFrame(const UAcInventoryWidget& Inventory) { return Inventory.WindowChrome; }
	static void ToggleRetailDollSlots(UAcInventoryWidget& Inventory) { Inventory.ToggleRetailDollSlots(); }
	static bool IsResizeOffered(const UAcInventoryWidget& Inventory) { return Inventory.IsResizeOffered(); }
	static bool IsLayoutInteractionAlwaysEnabled(const UAcInventoryWidget& Inventory)
	{
		return Inventory.IsLayoutInteractionAlwaysEnabled();
	}
	/** P3-23: the open salvage window's dim rule, as RefreshSalvageDimming takes it (unbound: none), laid on the grid. */
	static void SetSalvageDimRule(UAcInventoryWidget& Inventory, TFunction<bool(const FAcUiInventoryItem&)> Rule)
	{
		Inventory.SalvageDimRule = MoveTemp(Rule);
		Inventory.ApplyItemDimming();
	}
	/** #2301: the frame's step that rewords a pending "how many" question once its stack's plural is known. */
	static void RefreshStackQuestion(UAcInventoryWidget& Inventory) { Inventory.RefreshStackQuestion(); }
	static int32 ColumnsForWidth(const UAcInventoryWidget& Inventory, float Width) { return Inventory.ColumnsForWidth(Width); }
	static void SetGridColumns(UAcInventoryWidget& Inventory, int32 Columns)
	{
		Inventory.GridColumns = Columns;
		Inventory.RelayoutGrid();
	}
	static int32 GridColumns(const UAcInventoryWidget& Inventory) { return Inventory.GridColumns; }
	/** The grid's empty slots shown now (the first ActiveEmptyCells of the pool). */
	static TArray<UAcUiItemSlot*> EmptyCells(const UAcInventoryWidget& Inventory)
	{
		TArray<UAcUiItemSlot*> Shown;
		for (int32 Index = 0; Index < Inventory.ActiveEmptyCells && Index < Inventory.EmptyCellPool.Num(); ++Index)
		{
			Shown.Add(Inventory.EmptyCellPool[Index]);
		}
		return Shown;
	}
	/** How many whole rows of the current icon size fit in the grid's view as last painted (0 before then). */
	static int32 VisibleGridRows(const UAcInventoryWidget& Inventory)
	{
		const float Height = Inventory.ItemScroll != nullptr
			? static_cast<float>(Inventory.ItemScroll->GetCachedGeometry().GetLocalSize().Y) : 0.0f;
		return Height > 0.0f ? FMath::FloorToInt32(Height / static_cast<float>(FMath::Max(1, Inventory.CurrentIconSize))) : 0;
	}
	/** The room the grid's scroll bar keeps beside it (#2475). */
	static float GridBarRoom(const UAcInventoryWidget& Inventory) { return Inventory.GridBarRoom; }
	/** A drop on a pack's slot or an empty pack slot, as its tile hands it to the window. */
	static bool DropOnPackSlot(UAcInventoryWidget& Inventory, UAcUiItemSlot& PackSlot, UDragDropOperation* Operation)
	{
		return Inventory.HandlePackSlotDrop(PackSlot, Operation, FVector2D::ZeroVector);
	}
	static bool DropOnEmptyPackSlot(UAcInventoryWidget& Inventory, UAcUiItemSlot& PackSlot, UDragDropOperation* Operation)
	{
		return Inventory.HandleEmptyPackSlotDrop(PackSlot, Operation, FVector2D::ZeroVector);
	}
	/** What PackIid's slot in the pack column, or an empty pack slot, shows for a drag over it. */
	static EAcUiItemSlotDrop PackSlotVerdict(const UAcInventoryWidget& Inventory, const UDragDropOperation* Operation, int64 PackIid)
	{
		return Inventory.PackSlotFeedback(Operation, PackIid, true);
	}
	static EAcUiItemSlotDrop EmptyPackSlotVerdict(const UAcInventoryWidget& Inventory, const UDragDropOperation* Operation)
	{
		return Inventory.EmptyPackSlotFeedback(Operation);
	}
	/** A drag started on PackIid's slot in the pack column (the player's iid: the main pack), as the pointer starts one. */
	static UDragDropOperation* PackDrag(UAcInventoryWidget& Inventory, int64 PackIid)
	{
		for (int32 Index = 0; Index < Inventory.ActivePackCount && Index < Inventory.PackSlots.Num(); ++Index)
		{
			if (UAcUiItemSlot* PackSlot = Inventory.PackSlots[Index]; PackSlot != nullptr && PackSlot->GetPayload().Id == PackIid)
			{
				return Inventory.HandlePackSlotDrag(*PackSlot, FPointerEvent());
			}
		}
		return nullptr;
	}
	/** #3490: the drag a world press past the orbit threshold starts on Iid (null: none). */
	static UDragDropOperation* WorldDrag(UAcInventoryWidget& Inventory, int64 Iid, int64 ItemType, int64 IconDid = 0)
	{
		FAcUiInventoryItem Object;
		Object.Iid = Iid;
		Object.ItemType = ItemType;
		Object.BaseIconDid = IconDid;
		return Inventory.MakeWorldObjectDrag(Object);
	}
	static UDragDropOperation* WorldDrag(UAcInventoryWidget& Inventory, const FAcUiInventoryItem& Object)
	{
		return Inventory.MakeWorldObjectDrag(Object);
	}
	/** #3504: the front art of a world object drag's picture. */
	static const UAcUiItemSlot* WorldDragPicture(const UAcWorldObjectDragOperation& Drag) { return Drag.ArtFront.Get(); }
	/** #3490: a world object dropped on the player's own character. */
	static void DropOntoSelf(UAcInventoryWidget& Inventory, const UDragDropOperation* Operation)
	{
		if (const UAcWorldObjectDragOperation* Drag = Cast<UAcWorldObjectDragOperation>(Operation))
		{
			Inventory.PickUpWorldObjectOntoSelf(*Drag);
		}
	}
	static uint64 RebuildCount(const UAcInventoryWidget& Inventory) { return Inventory.ContentRebuildCount; }
	/** The pack column's slots shown now: the packs', then the empty pack slots'. */
	static TArray<UAcUiItemSlot*> PackSlots(const UAcInventoryWidget& Inventory)
	{
		TArray<UAcUiItemSlot*> Shown;
		for (int32 Index = 0; Index < Inventory.ActivePackCount && Index < Inventory.PackSlots.Num(); ++Index)
		{
			Shown.Add(Inventory.PackSlots[Index]);
		}
		return Shown;
	}
	static TArray<UAcUiItemSlot*> EmptyPackSlots(const UAcInventoryWidget& Inventory)
	{
		TArray<UAcUiItemSlot*> Shown;
		for (int32 Index = 0; Index < Inventory.ActiveEmptySlotCount && Index < Inventory.EmptyPackSlots.Num(); ++Index)
		{
			Shown.Add(Inventory.EmptyPackSlots[Index]);
		}
		return Shown;
	}
	static const TArray<TObjectPtr<UAcInventoryItemWidget>>& Items(const UAcInventoryWidget& Inventory) { return Inventory.ItemWidgets; }
	/** Every pooled grid item slot, shown or parked (#2416). */
	static const TArray<TObjectPtr<UAcInventoryItemWidget>>& ItemPool(const UAcInventoryWidget& Inventory) { return Inventory.GridItemPool; }
	/** The paper doll's 24 places, in AcInventoryHelpers::DollSlots() order. */
	static const TArray<TObjectPtr<UAcInventoryItemWidget>>& Doll(const UAcInventoryWidget& Inventory) { return Inventory.DollWidgets; }
	/** An empty doll place's tooltip (its name, what a sigil place takes, a Gear Knight's plating). */
	static FText DollTooltip(const UAcInventoryWidget& Inventory, int32 DollIndex) { return Inventory.DollSlotTooltip(DollIndex); }
	/** The doll place under a screen point, as a drag finds it (INDEX_NONE: none). */
	static int32 DollSlotAt(const UAcInventoryWidget& Inventory, const FVector2D& ScreenPosition)
	{
		return Inventory.FindDollSlotAt(ScreenPosition);
	}
	static bool IsSelectionMode(const UAcInventoryWidget& Inventory) { return Inventory.bSelectionMode; }
	static int32 IconSize(const UAcInventoryWidget& Inventory) { return Inventory.CurrentIconSize; }
	/** Pick an icon size from the settings menu (0 Small, 1 Medium, 2 Large). */
	static void ChooseIconSize(UAcInventoryWidget& Inventory, int32 Index) { Inventory.HandleIconSizeTab(Index); }
	static void Search(UAcInventoryWidget& Inventory, const TCHAR* Text) { Inventory.HandleSearchChanged(FText::FromString(Text)); }
	/** The settings menu's content (the popup's body) and its icon-size choice. */
	static UWidget* SettingsMenuContent(const UAcInventoryWidget& Inventory) { return Inventory.SettingsMenuContent; }
	static UAcUiContextMenu* SettingsMenu(const UAcInventoryWidget& Inventory) { return Inventory.SettingsMenu; }
	static UAcUiCheckBox* CraftChanceCheck(const UAcInventoryWidget& Inventory) { return Inventory.CraftChanceCheck; }
	static UAcUiContextMenu* ItemMenu(const UAcInventoryWidget& Inventory) { return Inventory.ItemMenu; }
	static UAcUiConfirmation* Prompt(const UAcInventoryWidget& Inventory) { return Inventory.Prompt; }
	static UScrollBox* ItemScroll(const UAcInventoryWidget& Inventory) { return Inventory.ItemScroll; }
	static void ClickSettings(UAcInventoryWidget& Inventory) { Inventory.HandleSettingsClicked(); }
	static UAcUiTabStrip* IconSizeStrip(const UAcInventoryWidget& Inventory) { return Inventory.IconSizeStrip; }
	/** A drag event at a screen point, as Slate builds one. */
	static FDragDropEvent DragEventAt(const FVector2D& ScreenPosition)
	{
		return FDragDropEvent(FPointerEvent(0, ScreenPosition, ScreenPosition, TSet<FKey>(), EKeys::LeftMouseButton, 0.0f,
			FModifierKeysState()), nullptr);
	}
	/** A drag over the window at a screen point (the window previews where it would land). */
	static void DragOverAt(UAcInventoryWidget& Inventory, UDragDropOperation* Operation, const FVector2D& ScreenPosition)
	{
		Inventory.NativeOnDragOver(FGeometry(), DragEventAt(ScreenPosition), Operation);
	}
	/** A drop on the window's ground at a screen point, as Slate delivers it once no slot took it. */
	static bool DropAt(UAcInventoryWidget& Inventory, UDragDropOperation* Operation, const FVector2D& ScreenPosition)
	{
		return Inventory.NativeOnDrop(FGeometry(), DragEventAt(ScreenPosition), Operation);
	}
};

/** The Inventory's test items and the window, open on a domain with no bridge. */
namespace AcInventoryWidgetTests
{
	constexpr uint32 PlayerIid = 0x50000001u;
	constexpr int64 PackIid = 0x80000010;
	constexpr int64 SackIid = 0x80000011;

	/** Sets Settings > Interface's Item Comparisons (off by default) for a test's scope, then puts it back. */
	struct FItemComparisons
	{
		explicit FItemComparisons(bool bShown)
		{
			if (Settings)
			{
				bWasShown = Settings->GetItemTooltipComparison();
				Settings->SetItemTooltipComparison(bShown);
			}
		}
		~FItemComparisons()
		{
			if (Settings)
			{
				Settings->SetItemTooltipComparison(bWasShown);
			}
		}
		FItemComparisons(const FItemComparisons&) = delete;
		FItemComparisons& operator=(const FItemComparisons&) = delete;

	private:
		UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
		bool bWasShown = false;
	};

	inline FAcUiInventoryItem MakeItem(int64 Iid, const TCHAR* Name, int64 ParentIid, int32 Ordinal, int32 Stack = 1)
	{
		FAcUiInventoryItem Item;
		Item.Iid = Iid;
		Item.Name = Name;
		Item.ParentIid = ParentIid;
		Item.Ordinal = Ordinal;
		Item.StackSize = Stack;
		Item.MaxStackSize = Stack > 1 ? 100 : 1;
		return Item;
	}

	inline FAcUiInventoryItem MakePack(int64 Iid, const TCHAR* Name, int32 Ordinal, int32 Capacity = 24)
	{
		FAcUiInventoryItem Pack = MakeItem(Iid, Name, PlayerIid, Ordinal);
		Pack.bContainerSlot = true;
		Pack.ItemCapacity = Capacity;
		return Pack;
	}

	/** A complete snapshot, as the bridge would publish one: Burden of Capacity, PackSlots unlocked. */
	inline void Publish(UAcUiInventoryModel& Model, TArray<FAcUiInventoryItem> Items, int32 PackSlots = 7,
		int32 Burden = 500, int32 Capacity = 10000)
	{
		static uint64 Generation = 1;
		const int32 State = Burden < Capacity ? 0 : Burden < 2 * Capacity ? 1 : 2;
		Model.ReplaceSnapshot(true, true, 0, 1, 1, PlayerIid, ++Generation, Burden, Capacity, State,
			90, 5, 102, PackSlots, Items.Num(), 0, Items.Num(), MoveTemp(Items));
	}

	/**
	 * As Publish, with the player's heritage and aetheria unlocks known (v102), as the bridge publishes them
	 * once the player description is in place; bKnown false publishes them unknown (an older bridge). A non-zero
	 * Gender (1 Male, 2 Female) or PlayerKillerStatus (an AcPlayerKillerStatus) is published known too (v199).
	 */
	inline void PublishTraits(UAcUiInventoryModel& Model, TArray<FAcUiInventoryItem> Items, uint32 Heritage, uint32 Aetheria,
		bool bKnown = true, uint32 Gender = 0u, uint32 PlayerKillerStatus = 0u)
	{
		static uint64 Generation = 1000000;
		uint32 Flags = bKnown ? AC_INVENTORY_SNAPSHOT_HERITAGE_KNOWN | AC_INVENTORY_SNAPSHOT_AETHERIA_KNOWN : 0u;
		Flags |= bKnown && Gender != 0u ? AC_INVENTORY_SNAPSHOT_GENDER_KNOWN : 0u;
		Flags |= bKnown && PlayerKillerStatus != 0u ? AC_INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN : 0u;
		Model.ReplaceSnapshot(true, true, Flags, 1, 1, PlayerIid, ++Generation, 500, 10000, 0,
			90, 5, 102, 7, Items.Num(), 0, Items.Num(), MoveTemp(Items), Heritage, Aetheria, Gender, PlayerKillerStatus);
	}

	/** The Inventory, presented and open on a domain with no bridge, and its window manager. */
	inline UAcInventoryWidget* OpenInventory(FAutomationTestBase& Test, FHudLayoutTestViewport& Viewport,
		UAcInventoryDomain*& OutDomain, UAcUiWindowManager*& OutWindowManager)
	{
		OutWindowManager = NewObject<UAcUiWindowManager>();
		OutDomain = NewObject<UAcInventoryDomain>();
		UAcInventoryWidget* Inventory = CreateWidget<UAcInventoryWidget>(Viewport.World, UAcInventoryWidget::StaticClass());
		if (!Test.TestNotNull(TEXT("the inventory window is created"), Inventory))
		{
			return nullptr;
		}
		OutDomain->ConnectForTesting(*OutWindowManager, *Inventory);
		Inventory->SetInventoryDomain(OutDomain);
		OutWindowManager->Present(Inventory);
		Inventory->SetInventoryOpen(true);
		return Inventory;
	}

	template <typename WidgetType>
	inline WidgetType* Find(const UAcInventoryWidget& Inventory, const TCHAR* Name)
	{
		return Cast<WidgetType>(Inventory.WidgetTree->FindWidget(FName(Name)));
	}

	inline FAcUiInventoryOperationResult Result(int64 RequestId, int32 Action, int32 State, int32 Error = 0,
		int32 Flags = AC_INVENTORY_RESULT_TERMINAL)
	{
		FAcUiInventoryOperationResult Out;
		Out.RequestId = RequestId;
		Out.Action = Action;
		Out.State = State;
		Out.Error = Error;
		Out.Flags = Flags;
		return Out;
	}

	inline FAcUiInventoryOperationResult Answer(const FAcInventoryOperationRequest& Request, int32 State, int32 Error = 0)
	{
		return Result(static_cast<int64>(Request.RequestId), static_cast<int32>(Request.Action), State, Error);
	}

	/** The Inventory, open on a domain whose requests go to Sent. */
	struct FSinkWindow
	{
		FHudLayoutTestViewport Viewport;
		UAcInventoryDomain* Domain = nullptr;
		UAcUiWindowManager* WindowManager = nullptr;
		UAcInventoryWidget* Inventory = nullptr;
		/** F6b: where using an item says its result (centre-screen). */
		UAcNotificationsDomain* Notifications = nullptr;
		TArray<FAcInventoryOperationRequest> Sent;

		bool Open(FAutomationTestBase& Test)
		{
			Inventory = OpenInventory(Test, Viewport, Domain, WindowManager);
			if (Inventory == nullptr)
			{
				return false;
			}
			FAcInventoryDomainTestAccess::ConnectSink(*Domain, Sent);
			Notifications = NewObject<UAcNotificationsDomain>();
			Domain->SetNotificationsForTesting(Notifications);
			return true;
		}

		/** The newest centre-screen line, or empty. */
		FString Line() const
		{
			const TArray<FAcNotificationLine>& Lines = Notifications->GetStack().GetLines();
			return Lines.IsEmpty() ? FString() : Lines[0].Text.ToString();
		}

		~FSinkWindow()
		{
			if (Domain != nullptr)
			{
				FAcInventoryDomainTestAccess::Disconnect(*Domain);
			}
			if (Inventory != nullptr)
			{
				Inventory->RemoveFromParent();
			}
		}

		UAcUiInventoryModel& Model() const { return *Domain->GetModel(); }

		UAcInventoryItemWidget* Slot(int64 Iid) const
		{
			for (const TObjectPtr<UAcInventoryItemWidget>& Widget : FAcInventoryWidgetTestAccess::Items(*Inventory))
			{
				if (Widget != nullptr && Widget->GetItemIid() == Iid)
				{
					return Widget;
				}
			}
			return nullptr;
		}

		/** A drag started on Iid's slot, as the pointer starts one. */
		UDragDropOperation* Drag(int64 Iid) const
		{
			UAcInventoryItemWidget* Widget = Slot(Iid);
			return Widget != nullptr ? Widget->CreateOwnedDragOperation() : nullptr;
		}

		FString Footer() const
		{
			const UAcUiWindowFrame* Frame = Inventory->GetWindowFrame();
			return Frame != nullptr ? Frame->GetStatus().ToString() : FString();
		}

		EAcUiTone FooterTone() const
		{
			const UAcUiWindowFrame* Frame = Inventory->GetWindowFrame();
			return Frame != nullptr ? Frame->GetStatusTone() : EAcUiTone::Normal;
		}

		/** Lay the window out as frames in play would, so every slot has its place on screen. */
		void Paint() const
		{
			// Enough passes for the grid's empty slots to settle: the paper doll's places are built on the
			// first frames, and the grid's height (so its empty slots) follows a frame after the band's.
			for (int32 Pass = 0; Pass < 5; ++Pass)
			{
				PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
			}
		}

		/** The screen point at (FX, FY) of Iid's slot, as fractions of its size. */
		FVector2D At(int64 Iid, double FX, double FY) const
		{
			const UAcInventoryItemWidget* Widget = Slot(Iid);
			if (Widget == nullptr)
			{
				return FVector2D(-1.0, -1.0);
			}
			const FGeometry& Geometry = Widget->GetCachedGeometry();
			return Geometry.LocalToAbsolute(FVector2D(Geometry.GetLocalSize().X * FX, Geometry.GetLocalSize().Y * FY));
		}

		/** A drag over the window at Point, as Slate delivers it (over a slot too). */
		void Over(UDragDropOperation* Operation, const FVector2D& Point) const
		{
			FAcInventoryWidgetTestAccess::DragOverAt(*Inventory, Operation, Point);
		}

		/** The item whose slot shows a drop preview (0: none). */
		int64 Marked() const
		{
			for (const TObjectPtr<UAcInventoryItemWidget>& Widget : FAcInventoryWidgetTestAccess::Items(*Inventory))
			{
				if (Widget != nullptr && Widget->GetDropPreview() != EAcInventoryItemDrop::None)
				{
					return Widget->GetItemIid();
				}
			}
			return 0;
		}

		/** The slot's tile shows a drag's verdict by name (InsertBefore, InsertAfter, Accept, Into, Reject). */
		static bool Shows(const UAcInventoryItemWidget& Widget, const TCHAR* Verdict)
		{
			const UAcUiItemSlot* Tile = Widget.GetTile();
			return Tile != nullptr && StaticEnum<EAcUiItemSlotDrop>()->GetNameStringByValue(
				static_cast<int64>(Tile->GetDropFeedback())) == Verdict;
		}

		/** The one-bag view's order, as My order shows it. */
		TArray<int64> ManualOrder() const
		{
			TArray<int64> Order;
			for (const FAcUiInventoryItem& Item : Model().GetViewItems(EAcInventoryView::OneBag, 0,
				EAcInventorySort::Manual, EAcInventoryFilter::All, FString()))
			{
				Order.Add(Item.Iid);
			}
			return Order;
		}
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
