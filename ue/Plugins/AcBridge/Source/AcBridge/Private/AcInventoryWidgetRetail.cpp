#include "AcInventoryWidget.h"
#include "AcInventoryDomain.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryRetailLayout.h"
#include "AcInventoryRetailSurface.h"
#include "AcItemCooldowns.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "AcServerFeatures.h"
#include "AcUiModel.h"
#include "Blueprint/WidgetTree.h"
#include "Components/SizeBox.h"
#include "Kit/AcUiWindowFrame.h"

namespace AcInventoryRetail
{
	TConstArrayView<FDollList> DollLists()
	{
		// gmPaperDollUI's slot lists (layout 0x21000024) by the place each shows.
		static const FDollList Lists[] = {
			{0x100005ABu, TEXT("Head"), TEXT("head items"), EDollDropAction::Wear, true},
			{0x100001DAu, TEXT("Neck"), TEXT("necklaces")},
			{0x100001E2u, TEXT("Shirt"), TEXT("clothing items")},
			{0x100005ACu, TEXT("Chest"), TEXT("chest items"), EDollDropAction::Wear, true},
			{0x100005ADu, TEXT("Abdomen"), TEXT("abdomen items"), EDollDropAction::Wear, true},
			{0x100005AEu, TEXT("UpperArms"), TEXT("upper arm items"), EDollDropAction::Wear, true},
			{0x100005AFu, TEXT("LowerArms"), TEXT("lower arm items"), EDollDropAction::Wear, true},
			{0x100005B0u, TEXT("Hands"), TEXT("glove items"), EDollDropAction::Wear, true},
			{0x100005E9u, TEXT("Cloak"), TEXT("cloaks"), EDollDropAction::Activate},
			{0x100001E3u, TEXT("Pants"), TEXT("clothing items")},
			{0x100005B1u, TEXT("UpperLegs"), TEXT("upper leg items"), EDollDropAction::Wear, true},
			{0x100005B2u, TEXT("LowerLegs"), TEXT("lower leg items"), EDollDropAction::Wear, true},
			{0x100005B3u, TEXT("Feet"), TEXT("foot coverings"), EDollDropAction::Wear, true},
			{0x100001DFu, TEXT("Weapon"), TEXT("weapons"), EDollDropAction::Wield},
			{0x100001E1u, TEXT("Shield"), TEXT("shields"), EDollDropAction::Wield},
			{0x100001E0u, TEXT("Ammunition"), TEXT("missile ammunition"), EDollDropAction::Wield, false, true},
			{0x100001DBu, TEXT("LeftWrist"), TEXT("bracelets")},
			{0x100001DDu, TEXT("RightWrist"), TEXT("bracelets")},
			{0x100001DCu, TEXT("LeftRing"), TEXT("rings")},
			{0x100001DEu, TEXT("RightRing"), TEXT("rings")},
			{0x1000058Eu, TEXT("Trinket"), TEXT("trinkets"), EDollDropAction::Activate},
			{0x10000595u, TEXT("BlueAetheria"), TEXT("a Blue Aetheria sigil"), EDollDropAction::Activate, false, true},
			{0x10000596u, TEXT("YellowAetheria"), TEXT("a Yellow Aetheria sigil"), EDollDropAction::Activate, false, true},
			{0x10000597u, TEXT("RedAetheria"), TEXT("a Red Aetheria sigil"), EDollDropAction::Activate, false, true},
		};
		return Lists;
	}

	int32 FindDollIndex(uint32 ListId)
	{
		for (const FDollList& List : DollLists())
		{
			if (List.ListId == ListId)
			{
				const TArray<AcInventoryHelpers::FDollSlot>& Places = AcInventoryHelpers::DollSlots();
				return Places.IndexOfByPredicate([&List](const AcInventoryHelpers::FDollSlot& Place)
				{
					return FCString::Strcmp(Place.Name, List.Place) == 0;
				});
			}
		}
		return INDEX_NONE;
	}

	FString MakeDollTooltip(const FDollList& List, const FAcUiInventoryItem* Item)
	{
		if (Item)
		{
			return Item->Name + (List.DropAction == EDollDropAction::Wear
				? TEXT(" (worn)\nDouble-click to take off") : TEXT(" (wielded)\nDouble-click to unwield"));
		}
		const TCHAR* Action = TEXT("wear");
		if (List.DropAction == EDollDropAction::Wield)
		{
			Action = TEXT("wield");
		}
		else if (List.DropAction == EDollDropAction::Activate)
		{
			Action = TEXT("activate");
		}
		return FString::Printf(TEXT("Drag %s here to %s %s"), List.DropItems, Action,
			List.bSingleDrop ? TEXT("it") : TEXT("them"));
	}
}

namespace
{
	struct FRetailList
	{
		TArray<FAcOriginalViewItemSlot> Slots;
		TArray<int64> Iids;
	};
}

FString AcInventoryRetail::MakeItemTooltip(const FString& Name, int64 StackSize, const FString& PluralName)
{
	if (StackSize > 1)
	{
		return FString::Printf(TEXT("%lld %s"), StackSize, PluralName.IsEmpty() ? *Name : *PluralName);
	}
	return Name;
}

int32 AcInventoryRetail::GetCooldownStage(const FAcItemCooldownsState& Cooldowns, int64 CooldownId)
{
	float RemainingSeconds = 0.0f;
	const float Ratio = AcItemCooldownTiles::RatioLeft(Cooldowns, CooldownId, RemainingSeconds);
	return Ratio > 0.0f ? static_cast<int32>(Ratio * 10.0f + 1.0f) : 0;
}

FAcOriginalViewItemSlot AcInventoryRetail::MakeItemSlot(const FAcUiInventoryItem& Item, int64 SelectedIid,
	const FString& PluralName, const FAcItemCooldownsState* Cooldowns)
{
	FAcOriginalViewItemSlot Slot;
	Slot.bHasItem = true;
	Slot.Icon = static_cast<uint32>(Item.BaseIconDid);
	Slot.Underlay = static_cast<uint32>(Item.UnderlayIconDid);
	Slot.Overlay = static_cast<uint32>(Item.OverlayIconDid);
	Slot.ItemType = static_cast<uint32>(Item.ItemType);
	Slot.Effects = static_cast<uint32>(Item.UiEffects);
	Slot.bSelected = Item.Iid == SelectedIid;
	if (Item.MaxStructure > 0)
	{
		Slot.StructureFill = static_cast<float>(static_cast<double>(Item.Structure) / static_cast<double>(Item.MaxStructure));
	}
	Slot.Tooltip = MakeItemTooltip(Item.Name, Item.StackSize, PluralName);
	Slot.CooldownStage = Cooldowns ? GetCooldownStage(*Cooldowns, Item.CooldownId) : 0;
	return Slot;
}

static void AddRetailItem(FRetailList& List, const FAcOriginalViewItemSlot& Slot, int64 Iid)
{
	List.Slots.Add(Slot);
	List.Iids.Add(Iid);
}

static void PadRetailList(FRetailList& List, int32 Count)
{
	// A capacity past any real container's (retail's largest pack holds 102) is not taken at its word.
	static constexpr int32 MaximumPlaces = 1024;
	while (List.Slots.Num() < FMath::Min(Count, MaximumPlaces))
	{
		AddRetailItem(List, FAcOriginalViewItemSlot(), 0);
	}
}

void UAcInventoryWidget::ShowRetailWindow(TSharedPtr<IAcOriginalViewRetailWindow> Window)
{
	if (!InventoryFrame || !WindowChrome)
	{
		return;
	}
	RetailWindow = MoveTemp(Window);
	if (RetailWindow)
	{
		if (!RetailSurface)
		{
			RetailSurface = WidgetTree->ConstructWidget<UAcInventoryRetailSurface>(UAcInventoryRetailSurface::StaticClass(),
				TEXT("InventoryRetailWindow"));
		}
		RetailSurface->Bind(*this, RetailWindow);
		if (RetailUiHost && RetailUiHost->IsHosting())
		{
			// Retail's Inventory on Original View's retail UI host, in the panel frame's box (#5387); the panel keeps its
			// own frame and drag handle.
			CloseMenus();
			RetailHostedOn = RetailUiHost;
			ApplyRetailInventory();
			SyncHostedRetailWindow();
			return;
		}
		if (InventoryFrame->GetContent() == WindowChrome)
		{
			NativeFrameSize = FVector2D(InventoryFrame->GetWidthOverride(), InventoryFrame->GetHeightOverride());
		}
		CloseMenus();
		// Retail's window carries its own title bar and close control; the kit frame leaves the tree.
		InventoryFrame->SetContent(RetailSurface);
		RefreshWindowFrame();
		SetHudDragHandle(RetailSurface->GetTitleHandle());
		ApplyRetailInventory();
	}
	else if (RetailHostedOn)
	{
		if (RetailSurface)
		{
			RetailHostedOn->ReleaseWindow(*RetailSurface);
			RetailSurface->SetVisibility(ESlateVisibility::Visible);
			RetailSurface->Bind(*this, nullptr);
		}
		RetailHostedOn = nullptr;
	}
	else if (InventoryFrame->GetContent() != WindowChrome)
	{
		InventoryFrame->SetContent(WindowChrome);
		if (NativeFrameSize.X > 0.0 && NativeFrameSize.Y > 0.0)
		{
			InventoryFrame->SetWidthOverride(static_cast<float>(NativeFrameSize.X));
			InventoryFrame->SetHeightOverride(static_cast<float>(NativeFrameSize.Y));
		}
		SetHudDragHandle(nullptr);
		RefreshWindowFrame();
	}
}

void UAcInventoryWidget::ToggleRetailDollSlots()
{
	const bool bShown = !AreDollSlotsShown();
	ToolingDollSlots.Reset();
	if (Domain != nullptr)
	{
		Domain->SetDollSlotsShown(bShown);
	}
	ApplyDollMode();
	ApplyRetailInventory();
}

bool UAcInventoryWidget::FindRetailDollViewport(FIntRect& OutViewport) const
{
	return RetailWindow && RetailSurface && RetailWindow->FindElementRect(AcInventoryRetail::DollViewport, OutViewport);
}

void UAcInventoryWidget::SetRetailDollFigure(UTextureRenderTarget2D* Figure, const FIntRect& Viewport,
	UAcPaperDollPortraitDomain* Source)
{
	if (RetailSurface)
	{
		RetailSurface->SetDollFigure(Figure, Viewport, Source);
	}
}

bool UAcInventoryWidget::IsResizeOffered() const
{
	// Retail's Inventory has one size.
	return !RetailWindow.IsValid();
}

bool UAcInventoryWidget::IsLayoutInteractionAlwaysEnabled() const
{
	return RetailWindow.IsValid() || Super::IsLayoutInteractionAlwaysEnabled();
}

void UAcInventoryWidget::ApplyRetailInventory()
{
	if (!RetailWindow || !RetailSurface || !BoundModel)
	{
		return;
	}
	namespace Retail = AcInventoryRetail;
	const int64 Player = BoundModel->GetPlayerIid();
	FAcUiInventoryItem ShownPack;
	const bool bShowsPack = SelectedContainerIid != 0 && SelectedContainerIid != Player
		&& BoundModel->FindItem(SelectedContainerIid, ShownPack);
	const int64 Shown = bShowsPack ? SelectedContainerIid : Player;
	// A slot frames the client's selected object (UIElement_ItemList::RecvNotice_SetSelectedItem). A pick here frames at
	// once, before the client's selection follows it; when the client selects something else (a creature, the player,
	// an item by another path), the window's pick follows it, so no other frame stays behind (#6643).
	const UAcUiModel* Model = GetUiModel();
	const int64 ClientSelected = Model ? Model->GetSelection().SelectedIid : 0;
	if (ClientSelected != RetailClientSelectionIid)
	{
		RetailClientSelectionIid = ClientSelected;
		FAcUiInventoryItem Picked;
		if (ClientSelected != SelectedItemIid)
		{
			SelectedItemIid = BoundModel->FindItem(ClientSelected, Picked) ? ClientSelected : 0;
		}
	}
	const auto ByOrdinal = [](const FAcUiInventoryItem& Left, const FAcUiInventoryItem& Right)
	{
		return Left.Ordinal < Right.Ordinal;
	};

	// What a container holds in its item places, and in its pack places, in placement order (worn items aside).
	const auto Held = [this, &ByOrdinal](int64 Container, bool bPacks)
	{
		TArray<FAcUiInventoryItem> Items = BoundModel->GetChildren(Container).FilterByPredicate(
			[bPacks](const FAcUiInventoryItem& Item) { return !Item.bWielded && Item.bContainerSlot == bPacks; });
		Items.Sort(ByOrdinal);
		return Items;
	};

	// A stack's plural name, once the client has named it (the name query).
	const auto PluralOf = [this](int64 Iid) { return Domain ? Domain->FindStackPluralName(Iid) : FString(); };
	// Each item's cooldown overlay (UIElement_UIItem::UpdateCooldownDisplay), from the running item cooldowns.
	const FAcItemCooldownsState* Cooldowns = Domain ? &Domain->GetItemCooldowns() : nullptr;

	// The item grid: the shown container's items, then its empty places up to its capacity.
	FRetailList Grid;
	for (const FAcUiInventoryItem& Item : Held(Shown, false))
	{
		AddRetailItem(Grid, AcInventoryRetail::MakeItemSlot(Item, SelectedItemIid, PluralOf(Item.Iid), Cooldowns), Item.Iid);
	}
	PadRetailList(Grid, bShowsPack ? ShownPack.ItemCapacity : BoundModel->GetItemCapacity());

	// The main pack (the player) and the side packs, each with how full it is.
	const TArray<FAcUiInventoryItem> Packs = Held(Player, true);
	const int32 MainCapacity = BoundModel->GetItemCapacity();
	const int32 MainHeld = Held(Player, false).Num();
	FRetailList Main;
	FAcOriginalViewItemSlot PlayerSlot;
	PlayerSlot.bHasItem = true;
	PlayerSlot.bIsPlayer = true;
	PlayerSlot.bOpenContainer = Shown == Player;
	// The main pack's object is the player (#6643). With an item picked here, that item's frame shows instead.
	PlayerSlot.bSelected = SelectedItemIid == 0 && ClientSelected == Player;
	PlayerSlot.Tooltip = OriginalViewPlayerName;
	if (MainCapacity > 0)
	{
		PlayerSlot.CapacityFill = static_cast<float>(static_cast<double>(MainHeld) / static_cast<double>(MainCapacity));
	}
	AddRetailItem(Main, PlayerSlot, Player);
	FRetailList Side;
	for (const FAcUiInventoryItem& Pack : Packs)
	{
		FAcOriginalViewItemSlot PackSlot = AcInventoryRetail::MakeItemSlot(Pack, SelectedItemIid, PluralOf(Pack.Iid), Cooldowns);
		PackSlot.bOpenContainer = Pack.Iid == Shown;
		if (Pack.ItemCapacity > 0)
		{
			PackSlot.CapacityFill = static_cast<float>(
				static_cast<double>(Held(Pack.Iid, false).Num()) / static_cast<double>(Pack.ItemCapacity));
		}
		AddRetailItem(Side, PackSlot, Pack.Iid);
	}
	PadRetailList(Side, BoundModel->GetContainerCapacity());

	const auto Publish = [this](uint32 ListId, const FRetailList& List)
	{
		RetailWindow->SetItemList(ListId, List.Slots);
		RetailSurface->SetSlotItems(ListId, List.Iids);
	};
	Publish(Retail::GridList, Grid);
	Publish(Retail::MainPackList, Main);
	Publish(Retail::SidePackList, Side);

	// The paper doll: each place shows the first worn item covering it; a sigil place shows once unlocked, and
	// the armour places while the Slots toggle (the native window's same option) is on.
	const TArray<FAcUiInventoryItem> Worn = BoundModel->GetEquippedItems();
	const TArray<AcInventoryHelpers::FDollSlot>& Places = AcInventoryHelpers::DollSlots();
	const bool bArmourShown = AreDollSlotsShown();
	RetailWindow->SetHighlighted(Retail::SlotsButton, bArmourShown);
	// The toggle shows the figure and its button, or the armour places (gmPaperDollUI's Slots message).
	RetailWindow->SetVisible(Retail::DollViewport, !bArmourShown);
	RetailWindow->SetVisible(Retail::DollButton, !bArmourShown);
	for (const Retail::FDollList& DollList : Retail::DollLists())
	{
		const int32 PlaceIndex = Retail::FindDollIndex(DollList.ListId);
		if (!Places.IsValidIndex(PlaceIndex))
		{
			continue;
		}
		const AcInventoryHelpers::FDollSlot& Place = Places[PlaceIndex];
		const bool bOpen = (!DollList.bArmour || bArmourShown) &&
			AcServerFeatures::IsEquipLocationSupported(*this, Place.Location) && (Place.AetheriaBit == 0u
			|| (BoundModel->IsAetheriaKnown() && (static_cast<uint32>(BoundModel->GetAetheriaBitfield()) & Place.AetheriaBit) != 0u));
		RetailWindow->SetVisible(DollList.ListId, bOpen);
		FRetailList Doll;
		const FAcUiInventoryItem* Covering = Worn.FindByPredicate([&Place](const FAcUiInventoryItem& Item)
		{
			return (static_cast<uint32>(Item.CurrentWieldLocation) & Place.Shows) != 0u;
		});
		const FAcUiInventoryItem* ShownItem = bOpen ? Covering : nullptr;
		FAcOriginalViewItemSlot DollSlot = ShownItem
			? Retail::MakeItemSlot(*ShownItem, SelectedItemIid, FString(), Cooldowns) : FAcOriginalViewItemSlot();
		DollSlot.Tooltip = Retail::MakeDollTooltip(DollList, ShownItem);
		AddRetailItem(Doll, DollSlot, ShownItem ? ShownItem->Iid : 0);
		Publish(DollList.ListId, Doll);
	}

	// The labels and the burden (gmInventoryUI, gmBackpackUI::SetLoadLevel; re/wire/ui-items.md).
	if (!OriginalViewPlayerName.IsEmpty())
	{
		RetailWindow->SetText(Retail::TitleText, FString::Printf(TEXT("Inventory of %s"), *OriginalViewPlayerName));
	}
	RetailWindow->SetText(Retail::ContentsText, bShowsPack
		? FString::Printf(TEXT("Contents of %s"), *ShownPack.Name) : FString(TEXT("Contents of Backpack")));
	const int64 Capacity = BoundModel->GetMaximumBurden();
	const int64 Burden = BoundModel->GetCurrentBurden();
	const float Load = Capacity <= 0 ? 3.0f
		: Burden < 0 ? 0.0f : static_cast<float>(static_cast<double>(Burden) / static_cast<double>(Capacity));
	const double Level = FMath::Clamp(static_cast<double>(Load) * (1.0 / 3.0), 0.0, 1.0);
	RetailWindow->SetMeterValue(Retail::BurdenMeter, static_cast<float>(Level));
	RetailWindow->SetText(Retail::BurdenText, FString::Printf(TEXT("%d%%"), static_cast<int32>(FMath::FloorToDouble(Level * 300.0))));

	RetailSurface->Present();
	if (RetailHostedOn)
	{
		return;
	}
	const FVector2D WindowSize = RetailSurface->GetPresentedSize();
	if (WindowSize.X > 0.0 && WindowSize.Y > 0.0)
	{
		InventoryFrame->SetWidthOverride(static_cast<float>(WindowSize.X));
		InventoryFrame->SetHeightOverride(static_cast<float>(WindowSize.Y));
	}
}

bool UAcInventoryWidget::IsRetailPageHosted() const
{
	return RetailHostedOn && RetailSurface && RetailHostedOn->IsHosted(*RetailSurface);
}

void UAcInventoryWidget::SyncHostedRetailWindow()
{
	if (!RetailHostedOn || !RetailSurface)
	{
		return;
	}
	// The Inventory is a page of retail's panels window, which shows while one of its pages is open; another page
	// opened over it closes it.
	if (IsInventoryOpen())
	{
		RetailSurface->SetVisibility(ESlateVisibility::Visible);
		const TWeakObjectPtr<UAcInventoryWidget> Weak(this);
		FAcRetailPanelPageActions Actions;
		Actions.Close = [Weak]()
		{
			if (UAcInventoryWidget* Inventory = Weak.Get())
			{
				Inventory->SetInventoryOpen(false);
			}
		};
		Actions.Reopen = [Weak]()
		{
			if (UAcInventoryWidget* Inventory = Weak.Get())
			{
				Inventory->SetInventoryOpen(true);
			}
		};
		RetailHostedOn->HostPanelPage(*RetailSurface, RetailWindow, MoveTemp(Actions));
	}
	else
	{
		RetailHostedOn->ReleasePanelPage(*RetailSurface);
	}
}
