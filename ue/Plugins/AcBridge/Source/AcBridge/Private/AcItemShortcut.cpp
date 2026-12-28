#include "AcItemShortcut.h"
#include "AcItemCooldowns.h"
#include "AcUiHudZones.h"
#include "AcTooltipWidget.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcTextStyle.h"

#include "AcExternalInventoryDragOperation.h"
#include "AcHoverCardBuilder.h"
#include "AcInventoryDomain.h"
#include "AcInventoryDragOperation.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryPackDragOperation.h"
#include "AcItemExamineLines.h"
#include "AcItemShortcutDomain.h"
#include "AcShellGamepad.h"
#include "AcTargetedUse.h"
#include "AcUiSlotGrid.h"
#include "AcUiTheme.h"
#include "Blueprint/DragDropOperation.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/SizeBox.h"
#include "Components/UniformGridPanel.h"
#include "Components/UniformGridSlot.h"
#include "Engine/GameInstance.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "MattekarCursorSubsystem.h"
#include "UObject/UObjectIterator.h"

#define LOCTEXT_NAMESPACE "MattekarItemShortcuts"

namespace
{
	constexpr float ItemSlotSize = 54.0f;
	/** The item's art in the tile: 48 units, the Medium icon size. */
	constexpr int32 ItemArtInset = 3;
	/** #2528: a grid cell, the slot and its 2-unit margin all round. */
	constexpr double ItemSlotPitch = ItemSlotSize + 4.0;
	/** The bar's default shape: six slots in a row, its frame 362x66 (14x8 of padding). */
	const FIntPoint DefaultItemShortcutShape(6, 1);

	FAutoConsoleCommandWithWorldAndArgs GCursorCertShortcutFixtureCmd(
		TEXT("ac.CursorCert.DumpItemShortcutDragFixture"),
		TEXT("Log a nonce-tagged visible item-shortcut drag source center."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				const FString Nonce = Args.Num() > 0 ? Args[0] : TEXT("0");
				if (GEngine != nullptr)
				{
					for (const FWorldContext& Context : GEngine->GetWorldContexts())
					{
						if (Context.WorldType == EWorldType::PIE && Context.World() != nullptr)
						{
							World = Context.World();
							break;
						}
					}
				}
				for (TObjectIterator<UAcItemShortcutSlotWidget> It; It; ++It)
				{
					UAcItemShortcutSlotWidget* Slot = *It;
					if (Slot == nullptr || Slot->IsTemplate())
					{
						continue;
					}
					FVector2D Position;
					int32 SlotIndex = INDEX_NONE;
					uint32 ObjectIid = 0u;
					if (Slot->GetWorld() == World &&
						Slot->GetCursorCertDragFixture(Position, SlotIndex, ObjectIid))
					{
						UE_LOG(LogAcInventory, Display,
							TEXT("AC_CURSOR_CERT_SHORTCUT_FIXTURE nonce=%s ok=1 x=%.0f y=%.0f slot=%d iid=%u"),
							*Nonce, Position.X, Position.Y, SlotIndex, ObjectIid);
						return;
					}
				}
				UE_LOG(LogAcInventory, Warning,
					TEXT("AC_CURSOR_CERT_SHORTCUT_FIXTURE nonce=%s ok=0"), *Nonce);
			}));

	FAutoConsoleCommandWithWorldAndArgs GCursorCertShortcutActionCmd(
		TEXT("ac.CursorCert.ItemShortcutFixtureAction"),
		TEXT("Restore one bounded item-shortcut fixture through the production mailbox."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				const FString Nonce = Args.Num() > 0 ? Args[0] : TEXT("0");
				if (GEngine != nullptr)
				{
					for (const FWorldContext& Context : GEngine->GetWorldContexts())
					{
						if (Context.WorldType == EWorldType::PIE && Context.World() != nullptr)
						{
							World = Context.World();
							break;
						}
					}
				}
				const FString Action = Args.Num() > 1 ? Args[1] : TEXT("missing");
				const int32 SlotIndex = Args.Num() >= 3 ? FCString::Atoi(*Args[2]) : INDEX_NONE;
				const uint64 ParsedIid = Args.Num() == 4
					? FCString::Strtoui64(*Args[3], nullptr, 10) : 0;
				bool bAccepted = false;
				for (TObjectIterator<UAcItemShortcutSlotWidget> It; It; ++It)
				{
					UAcItemShortcutSlotWidget* Slot = *It;
					if (Slot == nullptr || Slot->IsTemplate() || Slot->GetWorld() != World)
					{
						continue;
					}
					if (Action.Equals(TEXT("assign"), ESearchCase::IgnoreCase) &&
						ParsedIid > 0 && ParsedIid <= MAX_uint32 &&
						Slot->RestoreCursorCertItem(SlotIndex, static_cast<uint32>(ParsedIid)))
					{
						bAccepted = true;
						break;
					}
					if (Action.Equals(TEXT("clear"), ESearchCase::IgnoreCase) &&
						Slot->ClearCursorCertSlot(SlotIndex))
					{
						bAccepted = true;
						break;
					}
				}
				UE_LOG(LogAcInventory, Display,
					TEXT("AC_CURSOR_CERT_SHORTCUT_ACTION nonce=%s action=%s slot=%d iid=%llu accepted=%d"),
					*Nonce, *Action, SlotIndex, ParsedIid, bAccepted ? 1 : 0);
			}));
}

void UAcItemShortcutSlotWidget::InitializeSlot(
	UAcItemShortcutDomain* InDomain, int32 InSlotIndex)
{
	Domain = InDomain;
	SlotIndex = InSlotIndex;
	ShortcutState.Index = static_cast<uint32>(FMath::Max(0, InSlotIndex));
	ApplyPresentation();
}

void UAcItemShortcutSlotWidget::ApplySlot(
	const FAcItemShortcutSlotState& InSlot, const FAcUiInventoryItem* InItem)
{
	ShortcutState = InSlot;
	bHaveItem = InItem != nullptr;
	Item = bHaveItem ? *InItem : FAcUiInventoryItem();
	ApplyPresentation();
}

void UAcItemShortcutSlotWidget::SetHotkeyLabel(const FText& Label)
{
	HotkeyLabel = Label;
	if (Tile)
	{
		// No key names with a pad, as on the menu bar.
		Tile->SetKeyLabel(AcShellGamepad::ForDevice(HotkeyLabel, FText::GetEmpty()));
	}
}

void UAcItemShortcutSlotWidget::PreviewForTooling(EAcUiItemSlotDrop Verdict, bool bPending)
{
	bPreviewPending = bPending;
	ShowDropVerdict(Verdict);
	ApplyPresentation();
}

void UAcItemShortcutSlotWidget::NativeConstruct()
{
	Super::NativeConstruct();
	AcShellGamepad::FollowDevice(*this, [this]() { SetHotkeyLabel(HotkeyLabel); });
	if (Tile)
	{
		Tile->OnSlotClicked().RemoveAll(this);
		Tile->OnSlotClicked().AddUObject(this, &UAcItemShortcutSlotWidget::HandleTileClicked);
		// The tile is built in this widget's tree, so a drag from it is this widget's: its cancellation
		// (a shortcut dragged away and released over nothing) reaches NativeOnDragCancelled.
		Tile->SetDragProvider(FAcUiItemSlotDragProvider::CreateUObject(this, &UAcItemShortcutSlotWidget::HandleTileDrag));
	}
	ApplyPresentation();
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { ApplyPresentation(); });
}

void UAcItemShortcutSlotWidget::NativeDestruct()
{
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	if (Tile)
	{
		Tile->OnSlotClicked().RemoveAll(this);
		Tile->SetDragProvider(FAcUiItemSlotDragProvider());
	}
	Domain = nullptr;
	Super::NativeDestruct();
}

TSharedRef<SWidget> UAcItemShortcutSlotWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		USizeBox* Root = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("SlotSize"));
		Root->SetWidthOverride(ItemSlotSize);
		Root->SetHeightOverride(ItemSlotSize);
		WidgetTree->RootWidget = Root;
		// The kit's item slot, built in this widget's own tree (its drag's source is this widget).
		Tile = WidgetTree->ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(), TEXT("Slot"));
		Tile->SetTileSize(static_cast<int32>(ItemSlotSize));
		Tile->SetArtInset(ItemArtInset);
		Root->AddChild(Tile);
	}
	return Super::RebuildWidget();
}

FReply UAcItemShortcutSlotWidget::NativeOnPreviewMouseButtonDown(
	const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	// A right-button press takes the shortcut off (an empty or spell slot refuses in the domain).
	if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton &&
		Domain != nullptr && Domain->RemoveSlot(SlotIndex))
	{
		return FReply::Handled();
	}
	return Super::NativeOnPreviewMouseButtonDown(InGeometry, InMouseEvent);
}

bool UAcItemShortcutSlotWidget::HasShownItem() const
{
	return Domain != nullptr && SlotIndex >= 0 && ShortcutState.Kind == AC_ITEM_SHORTCUT_ITEM && bHaveItem;
}

UDragDropOperation* UAcItemShortcutSlotWidget::HandleTileDrag(UAcUiItemSlot& DraggedTile, const FPointerEvent& Event)
{
	(void)Event;
	if (!HasShownItem())
	{
		return nullptr;
	}
	UAcItemShortcutDragOperation* Operation =
		NewObject<UAcItemShortcutDragOperation>(this);
	Operation->SourceSlotIndex = SlotIndex;
	Operation->ObjectIid = ShortcutState.ObjectIid;
	if (UGameInstance* GameInstance = GetWorld() ? GetWorld()->GetGameInstance() : nullptr)
	{
		if (UMattekarCursorSubsystem* CursorSubsystem =
			GameInstance->GetSubsystem<UMattekarCursorSubsystem>())
		{
			Operation->BeginCursorLease(*CursorSubsystem, TEXT("item_shortcut_drag"));
		}
	}
	// Retail's picture, up-left of the pointer as every item drag's is, at the size of the tile's art.
	UAcInventoryDomain* Inventory = Domain->GetInventoryDomain();
	if (Inventory)
	{
		// The slots it crosses show their verdict's art from the first frame.
		Inventory->PrewarmDropVerdictArt();
	}
	AcInventoryHelpers::AttachDragPicture(*Operation, AcInventoryHelpers::MakeDragPicture(*Operation,
		MakeArrayView(&Item, 1), 1, [Inventory](int64 Did, bool bRequired)
		{
			return Inventory != nullptr && Did > 0 && Did <= 0xFFFFFFFFll
				? Inventory->ResolveItemIcon(static_cast<uint32>(Did), bRequired) : nullptr;
		}, DraggedTile.GetTileSize() - 2 * DraggedTile.GetArtInset()));
	return Operation;
}

bool UAcItemShortcutSlotWidget::GetCursorCertDragFixture(
	FVector2D& OutScreenPosition, int32& OutSlotIndex, uint32& OutObjectIid) const
{
	if (!HasShownItem() || !Tile)
	{
		return false;
	}
	const TSharedPtr<SWidget> Widget = Tile->GetCachedWidget();
	if (!Widget.IsValid() || !Widget->GetVisibility().IsHitTestVisible())
	{
		return false;
	}
	const FGeometry Geometry = Tile->GetCachedGeometry();
	const FVector2D Size = Geometry.GetLocalSize();
	if (Size.X < 4.0f || Size.Y < 4.0f)
	{
		return false;
	}
	OutScreenPosition = Geometry.LocalToAbsolute(Size * 0.5f);
	OutSlotIndex = SlotIndex;
	OutObjectIid = ShortcutState.ObjectIid;
	return true;
}

bool UAcItemShortcutSlotWidget::RestoreCursorCertItem(
	int32 ExpectedSlotIndex, uint32 ObjectIid)
{
	return Domain != nullptr && SlotIndex == ExpectedSlotIndex && ObjectIid != 0u &&
		Domain->AssignItem(SlotIndex, ObjectIid);
}

bool UAcItemShortcutSlotWidget::ClearCursorCertSlot(int32 ExpectedSlotIndex)
{
	return Domain != nullptr && SlotIndex == ExpectedSlotIndex &&
		Domain->RemoveSlot(SlotIndex);
}

void UAcItemShortcutSlotWidget::NativeOnDragCancelled(
	const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	const UAcItemShortcutDragOperation* Drag =
		Cast<UAcItemShortcutDragOperation>(InOperation);
	// A left-button release over nothing takes the shortcut off the bar. A true cancellation (Escape, the
	// world ending mid-drag, #3514) carries no effecting button and keeps it.
	if (Domain != nullptr && Drag != nullptr &&
		InDragDropEvent.GetEffectingButton() == EKeys::LeftMouseButton &&
		!Drag->bDropHandled &&
		Drag->SourceSlotIndex == SlotIndex &&
		Drag->ObjectIid == ShortcutState.ObjectIid)
	{
		Domain->RemoveSlot(SlotIndex);
	}
	Super::NativeOnDragCancelled(InDragDropEvent, InOperation);
}

bool UAcItemShortcutSlotWidget::NativeOnDrop(
	const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
	UDragDropOperation* InOperation)
{
	(void)InGeometry;
	(void)InDragDropEvent;
	ShowDropVerdict(EAcUiItemSlotDrop::None);
	if (UAcItemShortcutDragOperation* ShortcutDrag =
		Cast<UAcItemShortcutDragOperation>(InOperation))
	{
		ShortcutDrag->bDropHandled = true;
		// A retail spell shortcut refuses in the domain, which says so centre-screen (P4-4).
		if (Domain == nullptr || SlotIndex < 0)
		{
			return true;
		}
		Domain->MoveOrSwapSlot(
			ShortcutDrag->SourceSlotIndex, SlotIndex);
		return true;
	}
	const uint32 ObjectId = AcInventoryHelpers::ShortcutDropObject(InOperation);
	return Domain && SlotIndex >= 0 && ObjectId && Domain->AssignItem(SlotIndex, ObjectId);
}

uint32 AcInventoryHelpers::ShortcutDropObject(const UDragDropOperation* Operation)
{
	int64 ObjectId = 0;
	if (const UAcInventoryPackDragOperation* Pack = Cast<UAcInventoryPackDragOperation>(Operation); Pack && !Pack->IsSidePack())
	{
		ObjectId = Pack->PackIid;
	}
	else if (const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation);
		Drag && Drag->SourceIids.Num() == 1 && Drag->SourceIids[0] == Drag->PrimaryIid)
	{
		ObjectId = Drag->PrimaryIid;
	}
	return ObjectId > 0 && ObjectId <= MAX_uint32 ? static_cast<uint32>(ObjectId) : 0u;
}

EAcUiItemSlotDrop AcItemShortcutDropVerdict(const FAcItemShortcutSlotState& Target, int32 SlotIndex,
	const UDragDropOperation* Operation, bool bEditPending, TFunctionRef<bool(uint32 Iid)> HasItem)
{
	if (SlotIndex < 0)
	{
		return EAcUiItemSlotDrop::None;
	}
	const bool bSpellSlot = Target.Kind == AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL;
	const bool bHoldsItem = Target.Kind == AC_ITEM_SHORTCUT_ITEM;
	if (const UAcItemShortcutDragOperation* ShortcutDrag = Cast<UAcItemShortcutDragOperation>(Operation))
	{
		if (ShortcutDrag->SourceSlotIndex == SlotIndex)
		{
			return EAcUiItemSlotDrop::None;
		}
		// MoveOrSwapSlot's order: an edit under way or a spell slot refuses; the same object is a no-op;
		// then both items must still be the player's.
		if (bEditPending || bSpellSlot)
		{
			return EAcUiItemSlotDrop::Reject;
		}
		if (bHoldsItem && Target.ObjectIid == ShortcutDrag->ObjectIid)
		{
			return EAcUiItemSlotDrop::None;
		}
		const bool bItemsHere = HasItem(ShortcutDrag->ObjectIid) && (!bHoldsItem || HasItem(Target.ObjectIid));
		return bItemsHere ? EAcUiItemSlotDrop::Accept : EAcUiItemSlotDrop::Reject;
	}
	if (const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation))
	{
		const uint32 ObjectId = AcInventoryHelpers::ShortcutDropObject(Drag);
		if ((Drag->PrimaryIid <= 0 || Drag->PrimaryIid > MAX_uint32) && !Cast<UAcInventoryPackDragOperation>(Drag))
		{
			return EAcUiItemSlotDrop::None;
		}
		return ObjectId && !bSpellSlot && !bEditPending && HasItem(ObjectId)
			? EAcUiItemSlotDrop::Accept : EAcUiItemSlotDrop::Reject;
	}
	// A loot item is not the player's yet: its drop does nothing here.
	return Cast<UAcExternalInventoryDragOperation>(Operation)
		? EAcUiItemSlotDrop::Reject : EAcUiItemSlotDrop::None;
}

bool UAcItemShortcutSlotWidget::NativeOnDragOver(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
	UDragDropOperation* InOperation)
{
	EAcUiItemSlotDrop Verdict = EAcUiItemSlotDrop::None;
	if (Domain)
	{
		const UAcItemShortcutDomain& Shortcuts = *Domain;
		// A move waits for nothing under way; one item's assignment can wait behind a single edit (#2230).
		const bool bRefusedWhileBusy = Cast<UAcItemShortcutDragOperation>(InOperation)
			? Shortcuts.IsEditPending() : !Shortcuts.AcceptsSingleEdit();
		Verdict = AcItemShortcutDropVerdict(ShortcutState, SlotIndex, InOperation, bRefusedWhileBusy,
			[&Shortcuts](uint32 Iid)
			{
				FAcUiInventoryItem Owned;
				return Shortcuts.FindItem(Iid, Owned);
			});
	}
	ShowDropVerdict(Verdict);
	return ShownDropVerdict != EAcUiItemSlotDrop::None ||
		Super::NativeOnDragOver(InGeometry, InDragDropEvent, InOperation);
}

void UAcItemShortcutSlotWidget::NativeOnDragLeave(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	ShowDropVerdict(EAcUiItemSlotDrop::None);
	Super::NativeOnDragLeave(InDragDropEvent, InOperation);
}

void UAcItemShortcutSlotWidget::ShowDropVerdict(EAcUiItemSlotDrop Verdict)
{
	UAcInventoryDomain* Inventory = Domain ? Domain->GetInventoryDomain() : nullptr;
	// Retail's shortcut slot shows the green plus for Accept; the reject slash is the item slots' own.
	UTexture2D* const Art = Inventory && Verdict != EAcUiItemSlotDrop::None
		? Inventory->ResolveDropVerdictArt(Verdict, true) : nullptr;
	ShownDropVerdict = Verdict;
	ShownDropArt = Art;
	if (Tile)
	{
		Tile->SetDropFeedback(Verdict, Art);
	}
}

void UAcItemShortcutSlotWidget::HandleTileClicked(UAcUiItemSlot& ClickedTile, const FAcUiPayload& Payload)
{
	(void)ClickedTile;
	(void)Payload;
	if (Domain != nullptr)
	{
		Domain->UseSlot(SlotIndex);
	}
}

void UAcItemShortcutSlotWidget::ApplyPresentation()
{
	if (!Tile)
	{
		return;
	}
	Tile->SetKeyLabel(AcShellGamepad::ForDevice(HotkeyLabel, FText::GetEmpty()));
	FAcUiPayload Payload;
	Payload.Key = TEXT("ItemShortcut");
	Payload.Id = ShortcutState.ObjectIid;
	Payload.Aux = SlotIndex;
	Tile->SetPayload(Payload);
	Tile->SetDropFeedback(ShownDropVerdict, ShownDropArt);
	const bool bAvailable = (ShortcutState.Flags & AC_ITEM_SHORTCUT_FLAG_AVAILABLE) != 0u;
	const bool bSpell = ShortcutState.Kind == AC_ITEM_SHORTCUT_UNSUPPORTED_SPELL;
	// A retail spell shortcut is not this bar's to use or edit: a locked place.
	Tile->SetLocked(bSpell);
	UAcInventoryDomain* Inventory = Domain != nullptr ? Domain->GetInventoryDomain() : nullptr;
	// Pending: an edit of this slot is out, or (#2687) a request on its item is, the bar's own Use included, read
	// from the one answer the item's other tiles read.
	const UAcUiInventoryModel* InventoryModel = Inventory != nullptr ? Inventory->GetModel() : nullptr;
	const bool bItemRequestPending = ShortcutState.Kind == AC_ITEM_SHORTCUT_ITEM && InventoryModel != nullptr &&
		InventoryModel->IsItemRequestPending(static_cast<int64>(ShortcutState.ObjectIid));
	Tile->SetPending(bPreviewPending || bItemRequestPending || (Domain != nullptr && Domain->IsSlotEditPending(SlotIndex)));
	FText Tooltip = LOCTEXT("ShortcutEmpty", "Empty shortcut. Drop an item from your pack here.");
	if (bSpell)
	{
		Tooltip = LOCTEXT("ShortcutSpell", "A spell shortcut. This bar holds items; spells go on the spell bar.");
	}
	else if (ShortcutState.Kind == AC_ITEM_SHORTCUT_ITEM && !bHaveItem)
	{
		Tooltip = LOCTEXT("ShortcutMissing", "This item isn't in your pack.");
	}
	if (HasShownItem() && Inventory != nullptr)
	{
		FAcUiItemArt Art = AcInventoryHelpers::ItemArt(Item, [Inventory](int64 Did, bool bRequired)
		{
			return Did > 0 && Did <= 0xFFFFFFFFll ? Inventory->ResolveItemIcon(static_cast<uint32>(Did), bRequired) : nullptr;
		}, Inventory);
		AcInventoryHelpers::ApplyEffectRim(Art, *this, EffectRim);
		Tile->SetArt(Art);
		Tile->SetCount(Item.MaxStackSize > 1 ? Item.StackSize : -1);
		// The item's own marks and units meter, as the pack shows them (a reused slot keeps none of its last item's).
		Tile->SetMarks(Item.bFavorite, Item.bProtected);
		Tile->SetFullness(AcInventoryHelpers::StructureRatio(Item),
			AcTargetedUse::IsIncompleteSalvage(Item) ? EAcUiTone::Warning : EAcUiTone::Positive);
		// Unavailable now (retail greys the shortcut): its art faded, still draggable and removable.
		Tile->SetDimmed(!bAvailable);
		Tile->SetLootTier(Inventory->GetLootTier(Item));
		Tooltip = FText::FromString(Item.Name);
	}
	else
	{
		Tile->ClearArt();
		Tile->SetDimmed(false);
	}
	// #2679: the item's group's cooldown from the one source every item tile reads (the Inventory's grid and
	// paper doll too), not this slot's own copy, so the bar and the pack show the same and end together. The group
	// is the item's own, as the pack's tile reads it: native publishes no group on a shortcut slot (#7100).
	if (Inventory != nullptr && ShortcutState.Kind == AC_ITEM_SHORTCUT_ITEM)
	{
		const int64 CooldownGroup = bHaveItem && Item.CooldownId != 0 ? Item.CooldownId : ShortcutState.CooldownId;
		AcItemCooldownTiles::ApplyToSlot(*Tile, Inventory->GetItemCooldowns(), CooldownGroup);
	}
	else
	{
		Tile->SetCooldown(0.0f, 0.0f);
	}
	if (HasShownItem() && Inventory != nullptr && AcUiTheme::UsesHoverCardLayout())
	{
		const int64 BoundIid = Item.Iid;
		const TWeakObjectPtr<UAcInventoryDomain> WeakInventory(Inventory);
		const TWeakObjectPtr<UAcItemShortcutSlotWidget> WeakSelf(this);
		UAcTooltipWidget::ApplyRich(Tile, FAcUiRichTooltipProvider::CreateLambda([WeakInventory, WeakSelf, BoundIid]()
		{
			UAcInventoryDomain* LiveInv = WeakInventory.Get();
			const UAcUiInventoryModel* LiveModel = LiveInv != nullptr ? LiveInv->GetModel() : nullptr;
			FAcUiInventoryItem LiveItem;
			if (LiveModel == nullptr || !LiveModel->FindItem(BoundIid, LiveItem))
			{
				return FAcUiRichTooltipContent();
			}
			FAcUiInventoryDetail Detail;
			const bool bHaveDetail = LiveModel->GetItemDetail(BoundIid, Detail);
			AcItemExamineLines::FContext Context{LiveItem, bHaveDetail ? &Detail : nullptr, nullptr,
				LiveInv->GetMagicModel(), LiveInv->GetCharacterModel(), LiveInv, false};
			const auto ResolveIcon = [LiveInv](int64 Did, bool bRequired) -> UTexture2D*
			{
				return Did > 0 && Did <= 0xFFFFFFFFll
					? LiveInv->ResolveItemIcon(static_cast<uint32>(Did), bRequired) : nullptr;
			};
			const FAcUiItemArt HeadIcon = AcInventoryHelpers::ItemArt(LiveItem, ResolveIcon, LiveInv);
			AcHoverCardBuilder::FItemStatus Status;
			Status.bRequestPending = LiveInv->IsDetailRequestPending(BoundIid);
			if (const UAcItemShortcutSlotWidget* LiveSelf = WeakSelf.Get())
			{
				Status.AvailableRoom = UAcTooltipWidget::GetRichTooltipRoom(*LiveSelf);
			}
			return AcHoverCardBuilder::BuildItemCard(Context, HeadIcon, FAcUiRichTooltipContent(), Status, ResolveIcon);
		}));
		return;
	}
	UAcTooltipWidget::Apply(Tile, Tooltip);
}

UAcItemShortcutWidget::UAcItemShortcutWidget(
	const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("ItemShortcuts");
}

void UAcItemShortcutWidget::SetDomain(UAcItemShortcutDomain* InDomain)
{
	Domain = InDomain;
	Refresh();
}

void UAcItemShortcutWidget::Refresh()
{
	if (Domain == nullptr || SlotGrid == nullptr)
	{
		return;
	}
	const FAcItemShortcutState& State = Domain->GetState();
	while (SlotWidgets.Num() < GetMaxItemShortcuts())
	{
		// #2585: visual cell N is retail slot N, slot 0 (key 1) first; the widget is named by its key number.
		const int32 SlotIndex = SlotWidgets.Num();
		UAcItemShortcutSlotWidget* SlotWidget =
			WidgetTree->ConstructWidget<UAcItemShortcutSlotWidget>(
				UAcItemShortcutSlotWidget::StaticClass(),
				*FString::Printf(TEXT("ItemShortcut%d"), SlotIndex + 1));
		SlotWidget->InitializeSlot(Domain, SlotIndex);
		SlotWidgets.Add(SlotWidget);
		if (UUniformGridSlot* GridSlot = SlotGrid->AddChildToUniformGrid(SlotWidget))
		{
			GridSlot->SetHorizontalAlignment(HAlign_Center);
			GridSlot->SetVerticalAlignment(VAlign_Center);
		}
	}
	for (int32 VisualIndex = 0;
		VisualIndex < SlotWidgets.Num(); ++VisualIndex)
	{
		const int32 SlotIndex = VisualIndex;
		FAcItemShortcutSlotState SlotState;
		SlotState.Index = static_cast<uint32>(SlotIndex);
		if (State.Slots.IsValidIndex(SlotIndex))
		{
			SlotState = State.Slots[SlotIndex];
		}
		FAcUiInventoryItem Item;
		const bool bHaveItem =
			SlotState.Kind == AC_ITEM_SHORTCUT_ITEM &&
			Domain->FindItem(SlotState.ObjectIid, Item);
		SlotWidgets[VisualIndex]->InitializeSlot(Domain, SlotIndex);
		SlotWidgets[VisualIndex]->ApplySlot(
			SlotState, bHaveItem ? &Item : nullptr);
		SlotWidgets[VisualIndex]->SetHotkeyLabel(HotkeyLabelFor(SlotIndex));
	}
	AppliedGridShape = FIntPoint::ZeroValue;
	ApplyGridShape();
	SetVisibility(State.bValid && State.bComplete
		? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
}

int32 UAcItemShortcutWidget::GetMaxItemShortcuts()
{
	return static_cast<int32>(AC_ITEM_SHORTCUT_SLOT_COUNT);
}

FIntPoint UAcItemShortcutWidget::GetGridShape() const
{
	FVector2D Size = AcUiSlotGrid::SizeOfShape(DefaultItemShortcutShape, ItemSlotPitch);
	if (SlotArea && SlotArea->GetWidthOverride() > 0.0f && SlotArea->GetHeightOverride() > 0.0f)
	{
		Size = FVector2D(SlotArea->GetWidthOverride(), SlotArea->GetHeightOverride());
	}
	return AcUiSlotGrid::ClampShape(AcUiSlotGrid::ShapeFromSize(Size, ItemSlotPitch), GetMaxItemShortcuts());
}

bool UAcItemShortcutWidget::ApplyGridShape()
{
	// #2528: the slot area's size is the bar's shape: columns x rows, filled across each row; the slots past what it
	// shows stay built (they keep their retail assignments and keys) but collapsed.
	const FIntPoint Shape = GetGridShape();
	if (Shape == AppliedGridShape)
	{
		return false;
	}
	AppliedGridShape = Shape;
	const int32 Visible = AcUiSlotGrid::GetVisibleCount(Shape, GetMaxItemShortcuts());
	for (int32 VisualIndex = 0; VisualIndex < SlotWidgets.Num(); ++VisualIndex)
	{
		const FIntPoint Cell = AcUiSlotGrid::CellOfIndex(VisualIndex, Shape, EAcUiSlotFill::RowMajor);
		if (UUniformGridSlot* GridSlot = Cast<UUniformGridSlot>(SlotWidgets[VisualIndex]->Slot))
		{
			GridSlot->SetRow(Cell.Y);
			GridSlot->SetColumn(Cell.X);
		}
		SlotWidgets[VisualIndex]->SetVisibility(VisualIndex < Visible ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	return true;
}

FVector2D UAcItemShortcutWidget::SnapResizeSize(const FVector2D& Desired, const FVector2D& Maximum) const
{
	return AcUiSlotGrid::SnapSize(Desired, ItemSlotPitch, GetMaxItemShortcuts(), Maximum);
}

bool UAcItemShortcutWidget::NativeSettleMeasure()
{
	// A resize, a profile's size or Reset changed the slot area: the grid follows in the paint that shows it.
	return ApplyGridShape();
}

void UAcItemShortcutWidget::PreviewGridShapeForTooling(const FIntPoint& Shape)
{
	if (!SlotArea)
	{
		return;
	}
	if (!bHasPreviewRestoreSize)
	{
		PreviewRestoreSize = FVector2D(SlotArea->GetWidthOverride(), SlotArea->GetHeightOverride());
		bHasPreviewRestoreSize = true;
	}
	const FVector2D Size = AcUiSlotGrid::SnapSize(AcUiSlotGrid::SizeOfShape(Shape, ItemSlotPitch), ItemSlotPitch,
		GetMaxItemShortcuts());
	SlotArea->SetWidthOverride(Size.X);
	SlotArea->SetHeightOverride(Size.Y);
	ApplyGridShape();
}

void UAcItemShortcutWidget::ClearGridShapePreview()
{
	if (!SlotArea || !bHasPreviewRestoreSize)
	{
		return;
	}
	SlotArea->SetWidthOverride(PreviewRestoreSize.X);
	SlotArea->SetHeightOverride(PreviewRestoreSize.Y);
	bHasPreviewRestoreSize = false;
	ApplyGridShape();
}

FText UAcItemShortcutWidget::HotkeyLabelFor(int32 SlotIndex) const
{
	return HotkeyLabels.IsValidIndex(SlotIndex) ? HotkeyLabels[SlotIndex] : FText::GetEmpty();
}

void UAcItemShortcutWidget::SetHotkeyLabels(const TArray<FText>& Labels)
{
	HotkeyLabels = Labels;
	for (UAcItemShortcutSlotWidget* SlotWidget : SlotWidgets)
	{
		if (SlotWidget)
		{
			SlotWidget->SetHotkeyLabel(HotkeyLabelFor(SlotWidget->GetSlotIndex()));
		}
	}
}

void UAcItemShortcutWidget::PreviewSlotForTooling(int32 SlotIndex, EAcUiItemSlotDrop Verdict, bool bPending)
{
	for (UAcItemShortcutSlotWidget* SlotWidget : SlotWidgets)
	{
		if (SlotWidget)
		{
			const bool bPosed = SlotWidget->GetSlotIndex() == SlotIndex;
			SlotWidget->PreviewForTooling(bPosed ? Verdict : EAcUiItemSlotDrop::None, bPosed && bPending);
		}
	}
}

void UAcItemShortcutWidget::NativeConstruct()
{
	Super::NativeConstruct();
	if (SlotGrid != nullptr)
	{
		RegisterHudPointerBlocker(SlotGrid);
	}
	Refresh();
	// Slot backgrounds (availability tint) are set through direct setters; repaint on a
	// live high-contrast toggle.
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { Refresh(); });
}

void UAcItemShortcutWidget::NativeDestruct()
{
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	if (SlotGrid != nullptr)
	{
		UnregisterHudPointerBlocker(SlotGrid);
	}
	SlotWidgets.Reset();
	Domain = nullptr;
	Super::NativeDestruct();
}

TSharedRef<SWidget> UAcItemShortcutWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(
			UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;

		// The frame sizes to its slot area (#2528: the resizable root) and padding: 362x66 at the default 6x1.
		Frame = WidgetTree->ConstructWidget<USizeBox>(
			USizeBox::StaticClass(), TEXT("ItemShortcutFrame"));
		Frame->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		SetHudLayoutRoot(Frame);
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			// Bottom-right, over the menu bar (ADR 0046 P4 zones; the user's call of 2026-11-16).
			AcUiHudZones::ApplySlot(*FrameSlot, GetHudPanelId(), AcUiHudZones::GReferenceViewport);
			FrameSlot->SetAutoSize(true);
		}

		UBorder* Panel = WidgetTree->ConstructWidget<UBorder>(
			UBorder::StaticClass(), TEXT("Panel"));
		AcTextStyle::RegisterBrushColor(Panel, AcTextStyle::EAcPaletteRole::PanelInset, 0.94f);
		Panel->SetPadding(FMargin(7.0f, 4.0f));
		Panel->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Frame->AddChild(Panel);

		// #2528: the slot area is what a resize sizes (the profile's `size`), in whole slots.
		const FVector2D DefaultSize = AcUiSlotGrid::SizeOfShape(DefaultItemShortcutShape, ItemSlotPitch);
		SlotArea = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ItemShortcutSlotArea"));
		SlotArea->SetWidthOverride(DefaultSize.X);
		SlotArea->SetHeightOverride(DefaultSize.Y);
		SlotArea->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Panel->AddChild(SlotArea);

		// P4-4 (#2217): no header or status line; a refusal or interruption is a centre-screen line.
		SlotGrid = WidgetTree->ConstructWidget<UUniformGridPanel>(
			UUniformGridPanel::StaticClass(), TEXT("SlotGrid"));
		SlotGrid->SetMinDesiredSlotWidth(ItemSlotPitch);
		SlotGrid->SetMinDesiredSlotHeight(ItemSlotPitch);
		SlotArea->AddChild(SlotGrid);
		SetHudResizableRoot(SlotArea, FVector2D(ItemSlotPitch, ItemSlotPitch));
	}
	return Super::RebuildWidget();
}

#if !UE_BUILD_SHIPPING
// P4-3 (#2216): ac.ItemShortcuts.Preview poses a slot as a drag over it or an edit in flight would, for
// the UI gallery's captures: no drag starts and nothing is sent (a UMG drag never starts from tooling).
static void RunItemShortcutPreviewCommand(const TArray<FString>& Args, UWorld* World)
{
	UAcBridgeSubsystem* Subsystem = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcItemShortcutDomain* Shortcuts = Subsystem ? Subsystem->GetDomain<UAcItemShortcutDomain>() : nullptr;
	UAcItemShortcutWidget* Bar = Shortcuts ? Shortcuts->GetWidget() : nullptr;
	const FString Op = Args.Num() > 0 ? Args[0].ToLower() : FString();
	if (!Bar)
	{
		UE_LOG(LogAcUi, Warning, TEXT("ac.ItemShortcuts.Preview %s: refused=no_item_shortcuts"), *Op);
		return;
	}
	const int32 SlotIndex = Args.Num() > 1 ? FCString::Atoi(*Args[1]) : INDEX_NONE;
	if (Op == TEXT("drop") && Args.Num() > 2)
	{
		const bool bAccept = Args[2].Equals(TEXT("accept"), ESearchCase::IgnoreCase);
		Bar->PreviewSlotForTooling(SlotIndex, bAccept ? EAcUiItemSlotDrop::Accept : EAcUiItemSlotDrop::Reject, false);
	}
	else if (Op == TEXT("pending"))
	{
		Bar->PreviewSlotForTooling(SlotIndex, EAcUiItemSlotDrop::None, true);
	}
	else if (Op == TEXT("size") && Args.Num() > 2)
	{
		// #2528: the bar at a shape for this session (never recorded); clear puts its size back.
		Bar->PreviewGridShapeForTooling(FIntPoint(FCString::Atoi(*Args[1]), FCString::Atoi(*Args[2])));
		UE_LOG(LogAcUi, Display, TEXT("ac.ItemShortcuts.Preview size %s"), *Bar->GetGridShape().ToString());
		return;
	}
	else if (Op == TEXT("clear"))
	{
		Bar->PreviewSlotForTooling(INDEX_NONE, EAcUiItemSlotDrop::None, false);
		Bar->ClearGridShapePreview();
	}
	else
	{
		UE_LOG(LogAcUi, Warning, TEXT("ac.ItemShortcuts.Preview: unknown op '%s'"), *Op);
		return;
	}
	UE_LOG(LogAcUi, Display, TEXT("ac.ItemShortcuts.Preview %s slot=%d"), *Op, SlotIndex);
}

static FAutoConsoleCommandWithWorldAndArgs GItemShortcutPreviewCommand(
	TEXT("ac.ItemShortcuts.Preview"),
	TEXT("ac.ItemShortcuts.Preview drop <slot> accept|reject | pending <slot> | size <columns> <rows> | clear -- pose an ")
	TEXT("item shortcut slot as a drag over it or an edit in flight would, without either, or the bar at a shape for ")
	TEXT("this session; clear puts both back."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&RunItemShortcutPreviewCommand));
#endif

#undef LOCTEXT_NAMESPACE
