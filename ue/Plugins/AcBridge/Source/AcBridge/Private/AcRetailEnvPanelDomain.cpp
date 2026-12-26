#include "AcRetailEnvPanelDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcCraftingDomain.h"
#include "AcCraftingModel.h"
#include "AcEnvPanelRetailLayout.h"
#include "AcFrameContext.h"
#include "AcHousingDomain.h"
#include "AcHousingModel.h"
#include "AcInventoryDomain.h"
#include "AcInventoryRetailLayout.h"
#include "AcLegacyViewDomain.h"
#include "AcLobbyDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcCore/AcUiDialog.h"
#include "AcExternalInventoryDragOperation.h"
#include "AcInventoryDragOperation.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryPackDragOperation.h"
#include "AcInventoryWidget.h"
#include "AcRetailDialogSurface.h"
#include "AcRetailSalvagePage.h"
#include "AcRetailSlumlordPage.h"
#include "AcRetailUiDomain.h"
#include "AcRetailTradePage.h"
#include "AcRetailVendorPage.h"
#include "AcTradeDomain.h"
#include "AcRetailWindowSurface.h"
#include "AcStagedItemDragOperation.h"
#include "AcTargetedUseDomain.h"
#include "AcUiInventoryModel.h"
#include "AcUiModel.h"
#include "Blueprint/UserWidget.h"
#include "Engine/World.h"
#include "ac_bridge_protocol.h"

// ItemList::UpdateContainerListSize: an openable container's lists have its capacity in places (-1, none: the strip
// fills its view); one that is not openable has none past its items. The bridge carries a capacity of -1 unsigned.
static int32 GetRetailListPlaces(int64 Capacity, bool bOpenable)
{
	return bOpenable ? static_cast<int32>(static_cast<uint32>(Capacity)) : 0;
}

bool UAcRetailEnvPanelDomain::ShowsPanel(FName PanelId) const
{
	if (!bShown)
	{
		return false;
	}
	switch (ShownPage)
	{
	case EPage::Loot:
		return PanelId == TEXT("ExternalContainer");
	case EPage::Vendor:
		return PanelId == TEXT("Vendor");
	case EPage::Trade:
		return PanelId == TEXT("Trade");
	case EPage::Salvage:
		return PanelId == TEXT("CraftingSalvage");
	case EPage::Slumlord:
		return PanelId == TEXT("HousingContext");
	default:
		return false;
	}
}

void UAcRetailEnvPanelDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	VendorPage = MakePimpl<FAcRetailVendorPage>();
	TradePage = MakePimpl<FAcRetailTradePage>();
	SalvagePage = MakePimpl<FAcRetailSalvagePage>();
	SlumlordPage = MakePimpl<FAcRetailSlumlordPage>();
	Subsystem = &Owner;
}

void UAcRetailEnvPanelDomain::Deinitialize()
{
	Release();
	Surface = nullptr;
	Subsystem = nullptr;
}

void UAcRetailEnvPanelDomain::OnBridgeLost()
{
	Release();
}

void UAcRetailEnvPanelDomain::Release()
{
	HidePanel();
	if (Surface)
	{
		Surface->Bind(nullptr);
	}
	Window.Reset();
	WindowAppearance.Reset();
	PopupWindow.Reset();
	if (PopupSurface)
	{
		PopupSurface->Bind(nullptr);
	}
}

void UAcRetailEnvPanelDomain::HidePanel()
{
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	if (Host && Surface && Host->IsHosted(*Surface))
	{
		Host->ReleaseWindow(*Surface);
	}
	if (Surface)
	{
		Surface->SetPopup(nullptr, FIntPoint::ZeroValue);
		Surface->OnSlotDrag = {};
	}
	if (CloseQuestion)
	{
		CloseQuestion->HideDialog();
	}
	SlotItems.Reset();
	ShownPackIid = 0;
	ShownSession = 0;
	bShown = false;
	ShownPage = EPage::None;
	// A hidden panel's slot is hovered no longer.
	HoveredSlotList = 0;
	HoveredSlotIndex = INDEX_NONE;
	RefreshHoveredStack();
	if (VendorPage)
	{
		VendorPage->Reset();
	}
	if (TradePage)
	{
		TradePage->Reset();
	}
	if (SalvagePage)
	{
		SalvagePage->Reset();
	}
	if (SlumlordPage)
	{
		SlumlordPage->Reset();
	}
}

UAcRetailEnvPanelDomain::EPage UAcRetailEnvPanelDomain::ChoosePage(bool bLootOpen, int32 LootSession, bool bVendorOpen,
	int64 VendorIid, bool bTradeOpen, uint32 TradeSession, int64 SalvageSession, int64 SlumlordMarker)
{
	// Showing a page closes the one before (RecvNotice_SetPanelVisibility): the session opened last takes the panel.
	EPage Page = ShownPage;
	if (bLootOpen && LootSession != SeenLootSession)
	{
		Page = EPage::Loot;
	}
	if (bVendorOpen && VendorIid != SeenVendor)
	{
		Page = EPage::Vendor;
	}
	if (bTradeOpen && TradeSession != SeenTradeSession)
	{
		Page = EPage::Trade;
	}
	if (SalvageSession > 0 && SalvageSession != SeenSalvageSession)
	{
		Page = EPage::Salvage;
	}
	if (SlumlordMarker > 0 && SlumlordMarker != SeenSlumlordMarker)
	{
		Page = EPage::Slumlord;
	}
	SeenLootSession = bLootOpen ? LootSession : 0;
	SeenVendor = bVendorOpen ? VendorIid : 0;
	SeenTradeSession = bTradeOpen ? TradeSession : 0;
	SeenSalvageSession = SalvageSession;
	SeenSlumlordMarker = SlumlordMarker;
	if ((Page == EPage::Loot && !bLootOpen) || (Page == EPage::Vendor && !bVendorOpen) ||
		(Page == EPage::Trade && !bTradeOpen) || (Page == EPage::Salvage && SalvageSession == 0) ||
		(Page == EPage::Slumlord && SlumlordMarker == 0))
	{
		Page = EPage::None;
	}
	if (Page == EPage::None)
	{
		Page = SlumlordMarker > 0 ? EPage::Slumlord : SalvageSession > 0 ? EPage::Salvage : bTradeOpen ? EPage::Trade :
			bVendorOpen ? EPage::Vendor : bLootOpen ? EPage::Loot : EPage::None;
	}
	return Page;
}

void UAcRetailEnvPanelDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance =
		Legacy && Host && Host->IsHosting() && Ctx.bInWorld ? Legacy->GetNativeUiPreviewAppearance() : nullptr;
	if (!Appearance)
	{
		Release();
		return;
	}
	// The panel shows while one of its pages does: the loot page while the game has a container open
	// (gmExternalContainerUI::SetGroundObject), the vendor page while a vendor is open (gmVendorUI::OpenVendor).
	const UAcInventoryDomain* Inventory = Subsystem->GetDomain<UAcInventoryDomain>();
	if (!Inventory)
	{
		HidePanel();
		return;
	}
	const UAcUiInventoryModel* Model = Inventory->GetModel();
	const FAcUiExternalContainer Container = Model ? Model->GetExternalContainer() : FAcUiExternalContainer();
	const FAcUiVendor Vendor = Model ? Model->GetVendor() : FAcUiVendor();
	const bool bLootOpen = Container.bValid && Container.bActive && Container.RootIid > 0;
	const bool bVendorOpen = Vendor.bValid && Vendor.bActive && Vendor.VendorIid > 0;
	// The trade page follows the trade window's own life (UAcTradeDomain::IsWindowShown): it shows from the trade's
	// opening until the player closes it, staying after the server ends the trade, as retail's page does.
	const FAcUiTrade& Trade = Model ? Model->GetTrade() : FAcUiTrade();
	const UAcTradeDomain* TradeDomain = Subsystem->GetDomain<UAcTradeDomain>();
	const bool bTradeShown = Model && TradeDomain && TradeDomain->IsWindowShown();
	// An ended trade's window keeps the last real session (the model clears it to 0), so it never reads as a new one.
	const uint32 TradeSession = Trade.bOpen ? Trade.SessionGeneration : SeenTradeSession;
	const UAcCraftingDomain* Crafting = Subsystem->GetDomain<UAcCraftingDomain>();
	const UAcCraftingModel* CraftingModel = Crafting ? Crafting->GetModel() : nullptr;
	const int64 SalvageSession = CraftingModel && CraftingModel->IsValid() && CraftingModel->IsSessionOpen()
		? CraftingModel->GetSessionGeneration() : 0;
	const UAcHousingDomain* Housing = Subsystem->GetDomain<UAcHousingDomain>();
	const int64 SlumlordMarker = Housing && Housing->IsContextPresented() ? Housing->GetModel()->GetMarkerIid() : 0;
	const EPage Page = ChoosePage(bLootOpen, Container.SessionGeneration, bVendorOpen, Vendor.VendorIid, bTradeShown,
		TradeSession, SalvageSession, SlumlordMarker);
	if (Page == EPage::None)
	{
		HidePanel();
		return;
	}
	if (!Window || WindowAppearance.Pin() != Appearance)
	{
		Release();
		Window = Appearance->CreateRetailWindow(AcEnvPanelRetail::LayoutId, AcEnvPanelRetail::RootKey);
		WindowAppearance = Appearance;
		if (!Window)
		{
			return;
		}
		// The panel's root is hidden in the layout, and its set-up hides every page (gmEnvPanelUI::SetupChildren).
		Window->SetVisible(AcEnvPanelRetail::RootKey, true);
		Window->RegisterTabButton(AcVendorRetail::ItemsTab);
		Window->RegisterTabButton(AcVendorRetail::BuyingTab);
		Window->RegisterTabButton(AcVendorRetail::SellingTab);
		Window->RegisterTabButton(AcSlumlordRetail::Buy.TabId);
		Window->RegisterTabButton(AcSlumlordRetail::Maintenance.TabId);
		for (const uint32 PageId : AcEnvPanelRetail::Pages)
		{
			Window->SetVisible(PageId, false);
		}
	}
	UWorld* World = Subsystem->GetWorld();
	if (!Surface && World)
	{
		Surface = CreateWidget<UAcRetailWindowSurface>(World, UAcRetailWindowSurface::StaticClass());
		const TWeakObjectPtr<UAcRetailEnvPanelDomain> Weak(this);
		Surface->OnButtonClicked = [Weak](uint32 ElementId)
		{
			if (UAcRetailEnvPanelDomain* Domain = Weak.Get())
			{
				Domain->HandleButton(ElementId);
			}
		};
		Surface->OnSlotPressed = [Weak](uint32 ListId, int32 Index)
		{
			if (UAcRetailEnvPanelDomain* Domain = Weak.Get())
			{
				Domain->HandleSlotPressed(ListId, Index);
			}
		};
		Surface->OnSlotHovered = [Weak](uint32 ListId, int32 Index)
		{
			if (UAcRetailEnvPanelDomain* Domain = Weak.Get())
			{
				Domain->HandleSlotHovered(ListId, Index);
			}
		};
		Surface->OnSlotDoubleClicked = [Weak](uint32 ListId, int32 Index)
		{
			if (UAcRetailEnvPanelDomain* Domain = Weak.Get())
			{
				Domain->HandleSlotDoubleClicked(ListId, Index);
			}
		};
		Surface->OnPressed = [Weak](const FIntPoint& Pixel)
		{
			if (UAcRetailEnvPanelDomain* Domain = Weak.Get())
			{
				Domain->HandlePressed(Pixel);
				// The Ust's passive art lets underlying inventory slots take the press.
				return Domain->ShownPage != EPage::Salvage;
			}
			return false;
		};
		Surface->OnRightPressed = [Weak](const FIntPoint& Pixel)
		{
			UAcRetailEnvPanelDomain* Domain = Weak.Get();
			return Domain && Domain->HandleRightPressed(Pixel);
		};
		Surface->OnDragOver = [Weak](UDragDropOperation& Operation, const FIntPoint& Pixel)
		{
			UAcRetailEnvPanelDomain* Domain = Weak.Get();
			return Domain && Domain->HandleDragOver(Operation, Pixel);
		};
		Surface->OnDrop = [Weak](UDragDropOperation& Operation, const FIntPoint& Pixel)
		{
			UAcRetailEnvPanelDomain* Domain = Weak.Get();
			return Domain && Domain->HandleDrop(Operation, Pixel);
		};
	}
	if (!Surface)
	{
		return;
	}
	Surface->Bind(Window);
	if (Page != ShownPage)
	{
		if (ShownPage == EPage::Vendor)
		{
			VendorPage->Reset();
		}
		if (ShownPage == EPage::Salvage)
		{
			SalvagePage->Reset();
		}
		if (ShownPage == EPage::Slumlord)
		{
			SlumlordPage->Reset();
		}
		Surface->OnSlotDrag = {};
		if (Page == EPage::Loot || Page == EPage::Vendor || Page == EPage::Salvage || Page == EPage::Slumlord)
		{
			const TWeakObjectPtr<UAcRetailEnvPanelDomain> Weak(this);
			Surface->OnSlotDrag = [Weak](uint32 ListId, int32 Index) -> UDragDropOperation*
			{
				UAcRetailEnvPanelDomain* Domain = Weak.Get();
				return Domain ? Domain->BeginSlotDrag(ListId, Index) : nullptr;
			};
		}
	}
	ShownPage = Page;
	Window->SetVisible(AcEnvPanelRetail::ExternalContainerPage, Page == EPage::Loot);
	Window->SetVisible(AcEnvPanelRetail::VendorPage, Page == EPage::Vendor);
	Window->SetVisible(AcEnvPanelRetail::SecureTradePage, Page == EPage::Trade);
	Window->SetVisible(AcEnvPanelRetail::SalvagePage, Page == EPage::Salvage);
	Window->SetVisible(AcEnvPanelRetail::SlumlordPage, Page == EPage::Slumlord);
	const UAcUiModel* UiModel = Subsystem->GetUiModel();
	const FAcUiSelection Selection = UiModel ? UiModel->GetSelection() : FAcUiSelection();
	const int64 SelectedIid = Selection.bValid && Selection.bHasTarget ? Selection.SelectedIid : 0;
	if (Page == EPage::Loot)
	{
		SyncLoot(Container);
	}
	else if (Page == EPage::Trade)
	{
		TradePage->Sync(*Window, *Model, *Inventory, SelectedIid);
	}
	else if (Page == EPage::Salvage)
	{
		SalvagePage->Sync(*Window, *Crafting, SelectedIid);
	}
	else if (Page == EPage::Slumlord)
	{
		SlumlordPage->Sync(*Window, *Housing, SelectedIid);
	}
	else
	{
		VendorPage->Sync(*Window, *Model, *Inventory, SelectedIid);
		UAcBridgeInput* Input = Subsystem->GetInputSource();
		if (const int64 First = VendorPage->TakePendingSelection(); First > 0 && Input)
		{
			Input->SendObjectCommand(AC_USE_VERB_SELECT, static_cast<uint32>(First));
		}
	}
	const bool bNeedsHost = !Host->IsHosted(*Surface);
	if (bNeedsHost)
	{
		// Attach and apply the saved placement before publishing the page's image.
		Host->HostWindow(AcRetailUiWindow::EnvPanel, *Surface, Window);
	}
	SyncMenuPopup(*Appearance);
	SyncConfirmation(*Appearance);
	Surface->Present();
	if (bNeedsHost)
	{
		Surface->ForceLayoutPrepass();
	}
	bShown = true;
	// The page's slots may hold other items now (a new page, a pack opened, an item taken) under a still pointer.
	RefreshHoveredStack();
}

int64 UAcRetailEnvPanelDomain::GetShownContainerIid(const FAcUiExternalContainer& Container) const
{
	const UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr;
	const UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	FAcUiInventoryItem Pack;
	return ShownPackIid > 0 && Model && Model->FindExternalItem(ShownPackIid, Pack) && Pack.bContainerSlot &&
		Pack.ParentIid == Container.RootIid ? ShownPackIid : Container.RootIid;
}

void UAcRetailEnvPanelDomain::SyncLoot(const FAcUiExternalContainer& Container)
{
	namespace Retail = AcEnvPanelRetail;
	const UAcInventoryDomain* Inventory = Subsystem->GetDomain<UAcInventoryDomain>();
	const UAcUiInventoryModel* Model = Inventory->GetModel();
	if (Container.SessionGeneration != ShownSession)
	{
		// SetGroundObject opens the container itself.
		ShownSession = Container.SessionGeneration;
		ShownPackIid = 0;
	}
	const UAcUiModel* UiModel = Subsystem->GetUiModel();
	const FAcUiSelection Selection = UiModel ? UiModel->GetSelection() : FAcUiSelection();
	const int64 Selected = Selection.bValid && Selection.bHasTarget ? Selection.SelectedIid : 0;
	const int64 Shown = GetShownContainerIid(Container);

	const auto Held = [Model](int64 Parent, bool bPacks)
	{
		TArray<FAcUiInventoryItem> Items = Model->GetExternalChildren(Parent).FilterByPredicate(
			[bPacks](const FAcUiInventoryItem& Item) { return Item.bContainerSlot == bPacks; });
		Items.Sort([](const FAcUiInventoryItem& Left, const FAcUiInventoryItem& Right) { return Left.Ordinal < Right.Ordinal; });
		return Items;
	};
	const auto Fill = [](int32 HeldCount, int64 Capacity)
	{
		return Capacity > 0 ? static_cast<float>(static_cast<double>(HeldCount) / static_cast<double>(Capacity)) : 0.0f;
	};
	// The lists hold the items; the core adds their empty places from each list's place count.
	const auto Publish = [this](uint32 ListId, const TArray<FAcOriginalViewItemSlot>& Slots, TArray<int64>& Iids)
	{
		Window->SetItemList(ListId, Slots);
		SlotItems.Add(ListId, MoveTemp(Iids));
	};

	// The container itself, its one fixed slot.
	TArray<FAcOriginalViewItemSlot> Top;
	TArray<int64> TopIids;
	FAcOriginalViewItemSlot& Root = Top.AddDefaulted_GetRef();
	Root.bHasItem = true;
	Root.Icon = static_cast<uint32>(Container.BaseIconDid);
	Root.Underlay = static_cast<uint32>(Container.UnderlayIconDid);
	Root.Overlay = static_cast<uint32>(Container.OverlayIconDid);
	Root.ItemType = static_cast<uint32>(Container.ItemType);
	Root.Effects = static_cast<uint32>(Container.UiEffects);
	Root.bSelected = Container.RootIid == Selected;
	Root.bOpenContainer = Shown == Container.RootIid;
	Root.CapacityFill = Fill(Held(Container.RootIid, false).Num(), Container.ItemCapacity);
	TopIids.Add(Container.RootIid);
	Publish(Retail::TopContainerList, Top, TopIids);

	// Its packs, each with how full it is.
	TArray<FAcOriginalViewItemSlot> Packs;
	TArray<int64> PackIids;
	for (const FAcUiInventoryItem& Pack : Held(Container.RootIid, true))
	{
		FAcOriginalViewItemSlot& Slot = Packs.Add_GetRef(AcInventoryRetail::MakeItemSlot(Pack, Selected,
			Inventory->FindStackPluralName(Pack.Iid), &Inventory->GetItemCooldowns()));
		Slot.bOpenContainer = Pack.Iid == Shown;
		Slot.CapacityFill = Fill(Held(Pack.Iid, false).Num(), Pack.ItemCapacity);
		PackIids.Add(Pack.Iid);
	}
	// Weenie bitfield Openable (0x1): a chest or a corpse, or a pack in one.
	constexpr int64 BitfieldOpenable = 0x1;
	const bool bRootOpenable = (Container.ClientFlags & BitfieldOpenable) != 0;
	Window->SetItemListPlaces(Retail::ContainerList, GetRetailListPlaces(Container.ContainerCapacity, bRootOpenable));
	Publish(Retail::ContainerList, Packs, PackIids);

	// The open container's items.
	TArray<FAcOriginalViewItemSlot> Items;
	TArray<int64> ItemIids;
	for (const FAcUiInventoryItem& Item : Held(Shown, false))
	{
		Items.Add(AcInventoryRetail::MakeItemSlot(Item, Selected, Inventory->FindStackPluralName(Item.Iid),
			&Inventory->GetItemCooldowns()));
		ItemIids.Add(Item.Iid);
	}
	FAcUiInventoryItem ShownPack;
	const bool bShowsPack = Shown != Container.RootIid && Model->FindExternalItem(Shown, ShownPack);
	Window->SetItemListPlaces(Retail::ItemList, bShowsPack
		? GetRetailListPlaces(ShownPack.ItemCapacity, (ShownPack.ClientFlags & BitfieldOpenable) != 0)
		: GetRetailListPlaces(Container.ItemCapacity, bRootOpenable));
	Publish(Retail::ItemList, Items, ItemIids);
}

void UAcRetailEnvPanelDomain::HandleSlotHovered(uint32 ListId, int32 Index)
{
	HoveredSlotList = ListId;
	HoveredSlotIndex = Index;
	RefreshHoveredStack();
}

void UAcRetailEnvPanelDomain::RefreshHoveredStack()
{
	const int64 Iid = bShown && HoveredSlotIndex != INDEX_NONE ? FindShownSlotIid(HoveredSlotList, HoveredSlotIndex) : 0;
	if (Iid == NotedHoveredIid)
	{
		return;
	}
	NotedHoveredIid = Iid;
	if (UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr)
	{
		Inventory->NoteRetailSlotHovered(Iid);
	}
}

int64 UAcRetailEnvPanelDomain::FindSlotIid(uint32 ListId, int32 Index) const
{
	const TArray<int64>* Iids = SlotItems.Find(ListId);
	return Iids && Iids->IsValidIndex(Index) ? (*Iids)[Index] : 0;
}

int64 UAcRetailEnvPanelDomain::FindShownSlotIid(uint32 ListId, int32 Index) const
{
	switch (ShownPage)
	{
	case EPage::Loot:
		return FindSlotIid(ListId, Index);
	case EPage::Vendor:
		return VendorPage->FindSlotIid(ListId, Index);
	case EPage::Trade:
		return TradePage->FindSlotIid(ListId, Index);
	case EPage::Salvage:
		return SalvagePage->FindSlotIid(ListId, Index);
	case EPage::Slumlord:
		return SlumlordPage->FindSlotIid(ListId, Index);
	default:
		return 0;
	}
}

bool UAcRetailEnvPanelDomain::HandleRightPressed(const FIntPoint& Pixel)
{
	const UAcTargetedUseDomain* TargetedUse = Subsystem ? Subsystem->GetDomain<UAcTargetedUseDomain>() : nullptr;
	UAcUiModel* UiModel = Subsystem ? Subsystem->GetUiModel() : nullptr;
	uint32 ListId = 0;
	int32 Index = INDEX_NONE;
	if (!bShown || !Window || !UiModel || (TargetedUse && TargetedUse->IsArmed()) ||
		!Window->FindItemSlotAt(Pixel, ListId, Index))
	{
		return false;
	}
	// The examine command also selects the item, as the Inventory's right press does (#6643).
	if (const int64 Iid = FindShownSlotIid(ListId, Index); Iid > 0)
	{
		UiModel->Examine(Iid);
	}
	return true;
}

void UAcRetailEnvPanelDomain::SyncMenuPopup(const IAcOriginalViewUiAppearance& Appearance)
{
	namespace Vendor = AcVendorRetail;
	const bool bOpen = ShownPage == EPage::Vendor && VendorPage->IsMenuOpen();
	FIntRect Menu;
	if (!bOpen || !Window->FindElementRect(Vendor::TypeMenu, Menu))
	{
		Surface->SetPopup(nullptr, FIntPoint::ZeroValue);
		return;
	}
	if (!PopupWindow)
	{
		PopupWindow = Appearance.CreateRetailWindow(Vendor::MenuLayout, Vendor::MenuPopupKey);
		if (!PopupWindow)
		{
			return;
		}
	}
	if (!PopupSurface && Subsystem->GetWorld())
	{
		PopupSurface = CreateWidget<UAcRetailWindowSurface>(Subsystem->GetWorld(), UAcRetailWindowSurface::StaticClass());
		const TWeakObjectPtr<UAcRetailEnvPanelDomain> Weak(this);
		PopupSurface->OnSlotPressed = [Weak](uint32 ListId, int32 Index)
		{
			// The list box chooses on the press; the menu shows the entry and closes.
			if (UAcRetailEnvPanelDomain* Domain = Weak.Get())
			{
				Domain->VendorPage->ChooseType(Index);
			}
		};
	}
	if (!PopupSurface)
	{
		return;
	}
	const TArray<FString>& Names = VendorPage->GetTypeNames();
	// RecalculatePopupSize: as tall as its entries (18 each), within the pop-up's maximum height.
	static constexpr int32 EntryHeight = 18;
	static constexpr int32 PopupWidth = 120;
	static constexpr int32 PopupMaxHeight = 126;
	PopupWindow->ResizeRoot(FIntPoint(PopupWidth, FMath::Clamp(EntryHeight * Names.Num(), EntryHeight, PopupMaxHeight)));
	PopupWindow->SetTextList(Vendor::MenuPopupList, Vendor::MenuLayout, Vendor::MenuPopupEntryKey, Names,
		VendorPage->GetTypeIndex());
	PopupSurface->Bind(PopupWindow);
	// Open: the pop-up's corner at the menu's left, on its last row.
	Surface->SetPopup(PopupSurface, FIntPoint(Menu.Min.X, Menu.Max.Y - 1));
}

TArray<int64> UAcRetailEnvPanelDomain::FindDraggedForSale(const UDragDropOperation& Operation) const
{
	const UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr;
	const UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	if (!Model)
	{
		return {};
	}
	// A pack with items sells its contents, the pack itself staying ("Selling contents of %s").
	if (const UAcInventoryPackDragOperation* Pack = Cast<UAcInventoryPackDragOperation>(&Operation))
	{
		return Pack->ItemsForSaleOrTrade(*Model);
	}
	if (const UAcInventoryDragOperation* Items = Cast<UAcInventoryDragOperation>(&Operation))
	{
		return Items->SourceIids;
	}
	return {};
}

bool UAcRetailEnvPanelDomain::HandleDragOver(const UDragDropOperation& Operation, const FIntPoint& Pixel)
{
	if (ShownPage == EPage::Loot)
	{
		const UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr;
		const UAcInventoryWidget* Widget = Inventory ? Inventory->GetInventoryWidget() : nullptr;
		return Widget && Widget->ExternalDropFeedback(&Operation, FindLootDropDestination(Pixel)) == EAcUiItemSlotDrop::Accept;
	}
	if (ShownPage == EPage::Salvage)
	{
		const UAcCraftingDomain* Crafting = Subsystem ? Subsystem->GetDomain<UAcCraftingDomain>() : nullptr;
		const UAcInventoryDragOperation* Items = Cast<UAcInventoryDragOperation>(&Operation);
		return Crafting && Items && Crafting->CanStageAny(Items->GetStagingSourceIids());
	}
	if (ShownPage == EPage::Slumlord && Window)
	{
		const UAcHousingDomain* Housing = Subsystem ? Subsystem->GetDomain<UAcHousingDomain>() : nullptr;
		const UAcInventoryDragOperation* Items = Cast<UAcInventoryDragOperation>(&Operation);
		return Housing && Items && SlumlordPage->IsOnEligibleList(*Window, *Housing, Pixel) &&
			Housing->CanStageAny(Items->GetStagingSourceIids());
	}
	if (ShownPage == EPage::Trade && Window)
	{
		// Only your strip takes a drop (gmSecureTradeUI::HandleDropRelease), of items you could add.
		const UAcTradeDomain* Trade = Subsystem ? Subsystem->GetDomain<UAcTradeDomain>() : nullptr;
		const TArray<int64> Iids = FindDraggedForSale(Operation);
		FText Reason;
		return Trade && TradePage->IsOnSelfList(*Window, Pixel) &&
			Iids.ContainsByPredicate([Trade, &Reason](int64 Iid) { return Trade->CanAdd(Iid, Reason); });
	}
	const UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr;
	if (ShownPage != EPage::Vendor || !Inventory)
	{
		return false;
	}
	const TArray<int64> Iids = FindDraggedForSale(Operation);
	if (Iids.IsEmpty())
	{
		return false;
	}
	// UpdateDragOver: an item dragged over the vendor opens its Selling page.
	VendorPage->ShowSellingForDrag();
	return Inventory->CanStageVendorSellSelection(Iids);
}

bool UAcRetailEnvPanelDomain::HandleDrop(UDragDropOperation& Operation, const FIntPoint& Pixel)
{
	if (ShownPage == EPage::Loot)
	{
		UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr;
		UAcInventoryWidget* Widget = Inventory ? Inventory->GetInventoryWidget() : nullptr;
		if (!Widget || !Operation.IsA<UAcInventoryDragOperation>())
		{
			return Operation.IsA<UAcExternalInventoryDragOperation>();
		}
		FText Refusal;
		if (!Widget->DropOnExternalContainer(&Operation, Refusal, FindLootDropDestination(Pixel)))
		{
			if (UAcUiModel* UiModel = Subsystem->GetUiModel(); UiModel && !Refusal.IsEmpty())
			{
				UiModel->ShowLocalNotice(Refusal.ToString());
			}
		}
		// An owned drop belongs to this page even when refused; it must not fall through to a world drop.
		return true;
	}
	if ((ShownPage == EPage::Salvage || ShownPage == EPage::Slumlord) && Surface)
	{
		if (UAcStagedItemDragOperation* Staged = Cast<UAcStagedItemDragOperation>(&Operation))
		{
			if (Staged->IsFrom(*Surface))
			{
				Staged->KeepStaged();
				return true;
			}
		}
	}
	if (ShownPage == EPage::Salvage)
	{
		UAcCraftingDomain* Crafting = Subsystem ? Subsystem->GetDomain<UAcCraftingDomain>() : nullptr;
		const UAcInventoryDragOperation* Items = Cast<UAcInventoryDragOperation>(&Operation);
		bool bStaged = false;
		if (Crafting && Items)
		{
			for (const int64 Iid : Items->GetStagingSourceIids())
			{
				FString Reason;
				bStaged |= Crafting->SetItemStaged(Iid, true, Reason);
			}
		}
		return bStaged;
	}
	if (ShownPage == EPage::Slumlord && Window)
	{
		UAcHousingDomain* Housing = Subsystem ? Subsystem->GetDomain<UAcHousingDomain>() : nullptr;
		const UAcInventoryDragOperation* Items = Cast<UAcInventoryDragOperation>(&Operation);
		bool bStaged = false;
		if (Housing && Items && SlumlordPage->IsOnEligibleList(*Window, *Housing, Pixel))
		{
			for (const int64 Iid : Items->GetStagingSourceIids())
			{
				FString Reason;
				bStaged |= Housing->SetItemStaged(Iid, true, Reason);
			}
		}
		return bStaged;
	}
	if (ShownPage == EPage::Trade && Window)
	{
		// A drop on your strip adds the items (a pack's contents, not the pack: "Trading contents of %s").
		UAcTradeDomain* Trade = Subsystem ? Subsystem->GetDomain<UAcTradeDomain>() : nullptr;
		const TArray<int64> Iids = FindDraggedForSale(Operation);
		if (!Trade || Iids.IsEmpty() || !TradePage->IsOnSelfList(*Window, Pixel))
		{
			return false;
		}
		Trade->AddDraggedItems(Iids, Operation.IsA<UAcInventoryPackDragOperation>());
		return true;
	}
	UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr;
	if (ShownPage != EPage::Vendor || !Inventory)
	{
		return false;
	}
	const TArray<int64> Iids = FindDraggedForSale(Operation);
	if (Iids.IsEmpty())
	{
		return false;
	}
	// A drop on the page puts each item the vendor takes on the sell list (HandleDropRelease, AddItemToSell).
	VendorPage->ShowSellingForDrag();
	// #6726: each dropped item the vendor refuses says why on the notice line (DragItemAcceptable, not quiet); a
	// pack's contents are checked quietly.
	const UAcUiInventoryModel* Model = Inventory->GetModel();
	UAcUiModel* UiModel = Subsystem->GetUiModel();
	const UAcInventoryPackDragOperation* Pack = Cast<UAcInventoryPackDragOperation>(&Operation);
	if (Model && UiModel)
	{
		for (const int64 Iid : Iids)
		{
			const FString Refusal = !Pack || Iid == Pack->PackIid ? Model->GetRetailSellRefusal(Iid) : FString();
			if (!Refusal.IsEmpty())
			{
				UiModel->ShowLocalNotice(Refusal);
			}
		}
	}
	// A stack dragged with the toolbar's split below its size is split on the server first and its part's new stack
	// staged when it shows (VendorSellUI_AcceptDragObject, ItemAttributesChanged). Retail lists the whole stack
	// meanwhile; nothing is listed here until the part shows, so a split that fails later never leaves the whole stack
	// to be sold. A stack already on the list has its line taken by the part (AdjustVendorStage).
	FAcUiInventoryItem Item;
	const bool bAlreadyStaged = !Pack && Iids.Num() == 1 && Model && Model->IsStagedForSale(Iids[0]);
	if (!Pack && Iids.Num() == 1 && Model && UiModel &&
		(bAlreadyStaged || Inventory->CanStageVendorSellSelection(Iids)) && Model->FindItem(Iids[0], Item) &&
		Inventory->GetDragQuantity(Item.Iid, Item.StackSize) < Item.StackSize)
	{
		const int32 Part = Inventory->GetDragQuantity(Item.Iid, Item.StackSize);
		if (bAlreadyStaged ? Inventory->AdjustVendorStage(Item.Iid, true, Part) : Inventory->StageVendorSell(Item.Iid, Part))
		{
			const FString Plural = Inventory->FindStackPluralName(Item.Iid);
			UiModel->ShowLocalNotice(FString::Printf(TEXT("Splitting the %s before selling them"),
				Plural.IsEmpty() ? *Item.Name : *Plural));
		}
		else
		{
			UiModel->ShowLocalNotice(TEXT("Cannot split the stack to sell it"));
		}
		return true;
	}
	Inventory->StageVendorSellSelection(Iids);
	return true;
}

void UAcRetailEnvPanelDomain::ShowVendorSelling()
{
	if (VendorPage)
	{
		VendorPage->OpenOnSelling();
	}
}

int64 UAcRetailEnvPanelDomain::FindLootDropDestination(const FIntPoint& Pixel) const
{
	const UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr;
	const UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	if (!Model)
	{
		return 0;
	}
	const FAcUiExternalContainer Container = Model->GetExternalContainer();
	uint32 ListId = 0;
	int32 Index = INDEX_NONE;
	if (Window && Window->FindItemSlotAt(Pixel, ListId, Index))
	{
		if (ListId == AcEnvPanelRetail::TopContainerList)
		{
			return Container.RootIid;
		}
		if (ListId == AcEnvPanelRetail::ContainerList)
		{
			const int64 PackIid = FindSlotIid(ListId, Index);
			return PackIid > 0 ? PackIid : Container.RootIid;
		}
	}
	return GetShownContainerIid(Container);
}

void UAcRetailEnvPanelDomain::SyncConfirmation(const IAcOriginalViewUiAppearance& Appearance)
{
	FString Question;
	if (ShownPage == EPage::Vendor && VendorPage->IsCloseAsked())
	{
		Question = TEXT("You have not completed all transactions. Are you sure you want to leave this vendor?");
	}
	else if (ShownPage == EPage::Salvage)
	{
		if (const UAcCraftingDomain* Crafting = Subsystem->GetDomain<UAcCraftingDomain>())
		{
			Question = SalvagePage->GetQuestion(*Crafting).ToString();
		}
	}
	else if (ShownPage == EPage::Slumlord)
	{
		if (const UAcHousingDomain* Housing = Subsystem->GetDomain<UAcHousingDomain>())
		{
			Question = SlumlordPage->GetQuestion(*Housing).ToString();
		}
	}
	if (!CloseQuestion && !Question.IsEmpty() && Subsystem->GetWorld())
	{
		CloseQuestion = CreateWidget<UAcRetailDialogSurface>(Subsystem->GetWorld(), UAcRetailDialogSurface::StaticClass());
		const TWeakObjectPtr<UAcRetailEnvPanelDomain> Weak(this);
		CloseQuestion->OnClicked = [Weak](uint32 Button)
		{
			if (UAcRetailEnvPanelDomain* Domain = Weak.Get())
			{
				Domain->AnswerConfirmation(Button);
			}
		};
	}
	if (CloseQuestion)
	{
		CloseQuestion->Sync(Subsystem->GetDomain<UAcRetailUiDomain>(), &Appearance, !Question.IsEmpty(),
			AcCore::UiConfirmationDialogRoot, Question);
	}
}

void UAcRetailEnvPanelDomain::AnswerConfirmation(uint32 Button)
{
	if (!Subsystem || (Button != AcCore::UiDialogYes && Button != AcCore::UiDialogNo))
	{
		return;
	}
	const bool bConfirmed = Button == AcCore::UiDialogYes;
	if (ShownPage == EPage::Vendor)
	{
		if (UAcInventoryDomain* Inventory = Subsystem->GetDomain<UAcInventoryDomain>())
		{
			VendorPage->AnswerClose(bConfirmed, *Inventory);
		}
	}
	else if (ShownPage == EPage::Salvage)
	{
		if (UAcCraftingDomain* Crafting = Subsystem->GetDomain<UAcCraftingDomain>())
		{
			SalvagePage->Answer(bConfirmed, *Crafting);
		}
	}
	else if (ShownPage == EPage::Slumlord)
	{
		if (UAcHousingDomain* Housing = Subsystem->GetDomain<UAcHousingDomain>())
		{
			SlumlordPage->Answer(bConfirmed, *Housing);
		}
	}
}

void UAcRetailEnvPanelDomain::HandlePressed(const FIntPoint& Pixel)
{
	if (ShownPage == EPage::Vendor && Window)
	{
		VendorPage->HandlePress(*Window, Pixel);
	}
}

void UAcRetailEnvPanelDomain::HandleButton(uint32 ElementId)
{
	if (ShownPage == EPage::Salvage)
	{
		if (UAcCraftingDomain* Crafting = Subsystem ? Subsystem->GetDomain<UAcCraftingDomain>() : nullptr)
		{
			SalvagePage->HandleButton(ElementId, *Crafting);
		}
		return;
	}
	if (ShownPage == EPage::Slumlord)
	{
		if (UAcHousingDomain* Housing = Subsystem ? Subsystem->GetDomain<UAcHousingDomain>() : nullptr)
		{
			SlumlordPage->HandleButton(ElementId, *Housing);
		}
		return;
	}
	if (ShownPage == EPage::Trade)
	{
		if (UAcTradeDomain* Trade = Subsystem ? Subsystem->GetDomain<UAcTradeDomain>() : nullptr)
		{
			TradePage->HandleButton(ElementId, *Trade);
		}
		return;
	}
	if (ShownPage == EPage::Vendor)
	{
		VendorPage->CloseMenu();
		if (UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr)
		{
			VendorPage->HandleButton(ElementId, *Inventory);
		}
		return;
	}
	// The close button hides the page, which closes the container (CloseCurrentContainer's use of it again).
	if (ElementId == AcEnvPanelRetail::CloseButton)
	{
		if (UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr)
		{
			Inventory->RequestExternalContainerClose();
		}
	}
}

void UAcRetailEnvPanelDomain::HandleSlotPressed(uint32 ListId, int32 Index)
{
	if (ShownPage == EPage::Salvage)
	{
		SalvagePage->HandleSlotPressed(ListId, Index, Subsystem ? Subsystem->GetInputSource() : nullptr);
		return;
	}
	if (ShownPage == EPage::Slumlord)
	{
		SlumlordPage->HandleSlotPressed(ListId, Index, Subsystem ? Subsystem->GetInputSource() : nullptr);
		return;
	}
	if (ShownPage == EPage::Trade)
	{
		TradePage->HandleSlotPressed(ListId, Index, Subsystem ? Subsystem->GetInputSource() : nullptr);
		return;
	}
	if (ShownPage == EPage::Vendor)
	{
		VendorPage->HandleSlotPressed(ListId, Index, Subsystem ? Subsystem->GetInputSource() : nullptr);
		return;
	}
	const int64 Iid = FindSlotIid(ListId, Index);
	if (Iid <= 0 || !Subsystem)
	{
		return;
	}
	// A press selects what is in the slot; on the container or a pack it opens it in the item list too.
	if (ListId == AcEnvPanelRetail::TopContainerList)
	{
		ShownPackIid = 0;
	}
	else if (ListId == AcEnvPanelRetail::ContainerList)
	{
		ShownPackIid = Iid;
	}
	if (UAcBridgeInput* Input = Subsystem->GetInputSource())
	{
		Input->SendObjectCommand(AC_USE_VERB_SELECT, static_cast<uint32>(Iid));
	}
}

void UAcRetailEnvPanelDomain::HandleSlotDoubleClicked(uint32 ListId, int32 Index)
{
	if (ShownPage == EPage::Salvage)
	{
		if (UAcCraftingDomain* Crafting = Subsystem ? Subsystem->GetDomain<UAcCraftingDomain>() : nullptr)
		{
			SalvagePage->HandleSlotDoubleClicked(ListId, Index, *Crafting, Subsystem->GetDomain<UAcTargetedUseDomain>());
		}
		return;
	}
	if (ShownPage == EPage::Trade || ShownPage == EPage::Slumlord)
	{
		return;
	}
	if (ShownPage == EPage::Vendor)
	{
		if (UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr)
		{
			VendorPage->HandleSlotDoubleClicked(ListId, Index, *Inventory);
		}
		return;
	}
	const int64 Iid = FindSlotIid(ListId, Index);
	UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr;
	const UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	FAcUiInventoryItem Item;
	if (ListId != AcEnvPanelRetail::ItemList || Iid <= 0 || !Model || !Model->FindExternalItem(Iid, Item))
	{
		return;
	}
	// #7274: stock leaves food selected in the standard Chest. Explicit Use and Take still withdraw it.
	constexpr int64 StandardChestWcid = 143;
	constexpr int64 FoodItemType = 0x00000020;
	const FAcUiExternalContainer Container = Model->GetExternalContainer();
	if (Container.Wcid == StandardChestWcid && (Item.ItemType & FoodItemType) != 0)
	{
		return;
	}
	Inventory->TakeItemPreferred(Iid);
}

UDragDropOperation* UAcRetailEnvPanelDomain::BeginSlotDrag(uint32 ListId, int32 Index)
{
	if (!Subsystem || !Surface)
	{
		return nullptr;
	}
	if (ShownPage == EPage::Loot)
	{
		return BeginLootDrag(ListId, Index);
	}
	if (ShownPage == EPage::Vendor && ListId == AcVendorRetail::SellList)
	{
		UAcInventoryDomain* Inventory = Subsystem->GetDomain<UAcInventoryDomain>();
		return Inventory ? VendorPage->BeginSellDrag(*Surface, Index, *Inventory) : nullptr;
	}
	if (ShownPage == EPage::Salvage)
	{
		UAcCraftingDomain* Crafting = Subsystem->GetDomain<UAcCraftingDomain>();
		return Crafting ? SalvagePage->BeginSlotDrag(*Surface, ListId, Index, *Crafting) : nullptr;
	}
	if (ShownPage == EPage::Slumlord)
	{
		UAcHousingDomain* Housing = Subsystem->GetDomain<UAcHousingDomain>();
		return Housing ? SlumlordPage->BeginSlotDrag(*Surface, ListId, Index, *Housing) : nullptr;
	}
	return nullptr;
}

UDragDropOperation* UAcRetailEnvPanelDomain::BeginLootDrag(uint32 ListId, int32 Index)
{
	// #6725: an item or a pack in the open container drags out to the player's packs, as retail's loot page
	// (gmExternalContainerUI) does; the container's own slot does not. The Inventory window and the toolbar's
	// pack button take the drop and check that the container session is still the one the drag came from.
	if (ListId != AcEnvPanelRetail::ItemList && ListId != AcEnvPanelRetail::ContainerList)
	{
		return nullptr;
	}
	UAcInventoryDomain* Inventory = Subsystem->GetDomain<UAcInventoryDomain>();
	const UAcUiInventoryModel* Model = Inventory ? Inventory->GetModel() : nullptr;
	const int64 Iid = FindSlotIid(ListId, Index);
	FAcUiInventoryItem Item;
	if (Iid <= 0 || !Model || !Model->FindExternalItem(Iid, Item))
	{
		return nullptr;
	}
	const FAcUiExternalContainer Container = Model->GetExternalContainer();
	UAcExternalInventoryDragOperation* Operation = NewObject<UAcExternalInventoryDragOperation>(Surface);
	Operation->SourceIid = Iid;
	Operation->SourceRootIid = Container.RootIid;
	Operation->SourceSessionGeneration = Container.SessionGeneration;
	const UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>();
	if (UAcUiModel* UiModel = Subsystem->GetUiModel(); UiModel && Lobby && Lobby->IsNativeBackend())
	{
		Operation->ArmWorldRelease(*Inventory, *UiModel);
	}
	UWorld* World = Surface->GetWorld();
	AcInventoryHelpers::LeaseDragCursor(World, *Operation, TEXT("external_inventory_drag"));
	// Retail's picture up-left of the pointer, at the loot slot's size.
	constexpr int32 LootSlotSize = 32;
	AcInventoryHelpers::AttachDragPicture(*Operation, AcInventoryHelpers::MakeDragPicture(*Operation,
		MakeArrayView(&Item, 1), 1, [Inventory](int64 Did, bool bRequired)
		{
			return Did > 0 && Did <= 0xFFFFFFFFll ? Inventory->ResolveItemIcon(static_cast<uint32>(Did), bRequired) : nullptr;
		}, LootSlotSize));
	Inventory->PrewarmDropVerdictArt();
	AcInventoryHelpers::PlayPickupCue(World);
	return Operation;
}
