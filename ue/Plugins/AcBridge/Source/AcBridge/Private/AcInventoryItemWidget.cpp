#include "AcInventoryItemWidget.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcTooltipWidget.h"
#include "AcAudioDomain.h"
#include "AcBridgeSubsystem.h"
#include "AcExternalContainerWidget.h"
#include "AcExternalInventoryDragOperation.h"
#include "AcInventoryWidget.h"
#include "AcTargetHud.h"
#include "AcInventoryHelpers.h"
#include "AcItemCooldowns.h"
#include "AcInventoryWidgetParts.h"
#include "AcTextStyle.h"
#include "MattekarCursorSubsystem.h"

#include "AcBridgeLog.h"
#include "AcInventoryDomain.h"
#include "AcTargetedUse.h"
#include "AcTargetedUseDomain.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "Layout/FlowDirection.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/UObjectIterator.h"

using AcInventoryHelpers::MakeInventoryText;
using AcInventoryHelpers::ItemTooltip;

namespace
{
	FAutoConsoleCommandWithWorldAndArgs GCursorCertInventoryFixtureCmd(
		TEXT("ac.CursorCert.DumpInventoryDragFixture"),
		TEXT("Log a nonce-tagged visible owned-inventory drag source center."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				const FString Nonce = Args.Num() > 0 ? Args[0] : TEXT("0");
				TSet<uint32> ExcludedIids;
				for (int32 ArgIndex = 1; ArgIndex < Args.Num(); ++ArgIndex)
				{
					const TCHAR* Begin = *Args[ArgIndex];
					TCHAR* End = nullptr;
					const uint64 Parsed = FCString::Strtoui64(Begin, &End, 10);
					if (End != Begin && End != nullptr && *End == 0 && Parsed <= MAX_uint32)
					{
						ExcludedIids.Add(static_cast<uint32>(Parsed));
					}
				}
				// Cert-only command: resolve PIE explicitly before filtering live
				// widget instances by world, regardless of the editor console caller.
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
				for (TObjectIterator<UAcInventoryItemWidget> It; It; ++It)
				{
					UAcInventoryItemWidget* Item = *It;
					if (Item == nullptr || Item->IsTemplate())
					{
						continue;
					}
					if (ExcludedIids.Contains(Item->GetItemIid()))
					{
						continue;
					}
					FVector2D Position;
					if (Item->GetWorld() == World &&
						Item->GetCursorCertDragFixture(Position))
					{
						UE_LOG(LogAcInventory, Display,
							TEXT("AC_CURSOR_CERT_INVENTORY_FIXTURE nonce=%s ok=1 x=%.0f y=%.0f iid=0x%08X"),
							*Nonce, Position.X, Position.Y,
							static_cast<uint32>(Item->GetItemIid()));
						return;
					}
				}
				UE_LOG(LogAcInventory, Warning,
					TEXT("AC_CURSOR_CERT_INVENTORY_FIXTURE nonce=%s ok=0"), *Nonce);
			}));

	FAutoConsoleCommandWithWorldAndArgs GCursorCertExternalFixtureCmd(
		TEXT("ac.CursorCert.DumpExternalDragFixture"),
		TEXT("Log a nonce-tagged visible external-container drag source center."),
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
				for (TObjectIterator<UAcInventoryItemWidget> It; It; ++It)
				{
					UAcInventoryItemWidget* Item = *It;
					if (Item == nullptr || Item->IsTemplate())
					{
						continue;
					}
					FVector2D Position;
					if (Item->GetWorld() == World &&
						Item->GetCursorCertExternalDragFixture(Position))
					{
						UE_LOG(LogAcInventory, Display,
							TEXT("AC_CURSOR_CERT_EXTERNAL_FIXTURE nonce=%s ok=1 x=%.0f y=%.0f iid=0x%08X"),
							*Nonce, Position.X, Position.Y,
							static_cast<uint32>(Item->GetItemIid()));
						return;
					}
				}
				UE_LOG(LogAcInventory, Warning,
					TEXT("AC_CURSOR_CERT_EXTERNAL_FIXTURE nonce=%s ok=0"), *Nonce);
			}));
}

void UAcInventoryItemWidget::InitializeItem(UAcInventoryWidget* InOwner,
	const FAcUiInventoryItem& InItem, bool bInListStyle, int32 InIconSize,
	bool bInReadOnly)
{
	// A pooled widget re-targeted at another item carries no drag verdict over. (Its menu is the
	// window's, keyed on the item, not on this slot: ADR 0046 P3-20d.)
	if (InItem.Iid != Item.Iid)
	{
		SetDropPreview(EAcInventoryItemDrop::None);
	}
	Owner = InOwner;
	ExternalOwner = nullptr;
	IconDomain = nullptr;
	Item = InItem;
	bListStyle = bInListStyle;
	IconSize = FMath::Clamp(InIconSize, 32, 96);
	bReadOnly = bInReadOnly;
	bExternalTakeSource = false;
	bTradeItem = false;
	DollIndex = -1;
	bDollLocked = false;
	ReadOnlyDragProvider.Unbind();
	ApplyItem();
}

void UAcInventoryItemWidget::InitializeReadOnlyItem(UAcInventoryDomain* InDomain,
	const FAcUiInventoryItem& InItem, bool bInListStyle, int32 InIconSize)
{
	Owner = nullptr;
	ExternalOwner = nullptr;
	IconDomain = InDomain;
	Item = InItem;
	bListStyle = bInListStyle;
	IconSize = FMath::Clamp(InIconSize, 32, 96);
	bReadOnly = true;
	bExternalTakeSource = false;
	bTradeItem = false;
	DollIndex = -1;
	bDollLocked = false;
	ReadOnlyDragProvider.Unbind();
	ApplyItem();
}

void UAcInventoryItemWidget::SetReadOnlyDragProvider(FAcUiItemSlotDragProvider InProvider)
{
	ReadOnlyDragProvider = MoveTemp(InProvider);
	if (Tile != nullptr && bReadOnly && !bExternalTakeSource && DollIndex < 0)
	{
		Tile->SetDragProvider(ReadOnlyDragProvider);
	}
}

void UAcInventoryItemWidget::InitializeExternalItem(UAcInventoryDomain* InDomain,
	UAcExternalContainerWidget* InExternalOwner, const FAcUiInventoryItem& InItem,
	bool bInListStyle, int32 InIconSize)
{
	// The loot window pools its slots: one shown for another item carries no drag verdict over, and
	// (#2325) a slot rebound under the pointer moves its hover, and so the appraisal, to what it shows now.
	const bool bRebound = InItem.Iid != Item.Iid;
	if (bRebound)
	{
		SetDropPreview(EAcInventoryItemDrop::None);
		if (Tile != nullptr && HoveredIid != 0)
		{
			HandleTileUnhovered(*Tile, Tile->GetPayload());
		}
	}
	Owner = nullptr;
	ExternalOwner = InExternalOwner;
	IconDomain = InDomain;
	Item = InItem;
	bListStyle = bInListStyle;
	IconSize = FMath::Clamp(InIconSize, 32, 96);
	bReadOnly = true;
	bExternalTakeSource = true;
	bTradeItem = false;
	DollIndex = -1;
	bDollLocked = false;
	ReadOnlyDragProvider.Unbind();
	ApplyItem();
	if (bRebound && Tile != nullptr && Tile->IsHovered())
	{
		HandleTileHovered(*Tile, Tile->GetPayload());
	}
}

void UAcInventoryItemWidget::InitializeTradeItem(UAcInventoryDomain* InDomain, const FAcUiInventoryItem& InItem,
	int32 InIconSize)
{
	// The trade window pools its slots: one shown for another item moves its hover, and so the appraisal, to what it
	// shows now (as a loot slot, #2325).
	const bool bRebound = InItem.Iid != Item.Iid;
	if (bRebound && Tile != nullptr && HoveredIid != 0)
	{
		HandleTileUnhovered(*Tile, Tile->GetPayload());
	}
	Owner = nullptr;
	ExternalOwner = nullptr;
	IconDomain = InDomain;
	Item = InItem;
	bListStyle = false;
	IconSize = FMath::Clamp(InIconSize, 32, 96);
	bReadOnly = true;
	bExternalTakeSource = false;
	bTradeItem = true;
	DollIndex = -1;
	bDollLocked = false;
	ReadOnlyDragProvider.Unbind();
	ApplyItem();
	if (bRebound && Tile != nullptr && Tile->IsHovered())
	{
		HandleTileHovered(*Tile, Tile->GetPayload());
	}
}

void UAcInventoryItemWidget::InitializeDollSlot(UAcInventoryWidget* InOwner, int32 InDollIndex,
	const FAcUiInventoryItem& InItem, const FText& EmptyTooltip, bool bInLocked)
{
	if (InItem.Iid != Item.Iid)
	{
		SetDropPreview(EAcInventoryItemDrop::None);
	}
	Owner = InOwner;
	ExternalOwner = nullptr;
	IconDomain = nullptr;
	Item = InItem;
	bListStyle = false;
	IconSize = AcInventoryWidgetParts::PackSlotSize;
	// An empty place has no item to act on; a worn one is the player's own.
	bReadOnly = InItem.Iid == 0;
	bExternalTakeSource = false;
	bTradeItem = false;
	DollIndex = InDollIndex;
	DollEmptyTooltip = EmptyTooltip;
	bDollLocked = bInLocked;
	ReadOnlyDragProvider.Unbind();
	ApplyItem();
}

void UAcInventoryItemWidget::SetSelected(bool bInSelected)
{
	if (Tile != nullptr)
	{
		Tile->SetSelected(bInSelected);
	}
}

void UAcInventoryItemWidget::SetCheckMark(EAcUiItemSlotCheck Check)
{
	if (Tile != nullptr)
	{
		Tile->SetCheckMark(Check);
	}
}

void UAcInventoryItemWidget::SetPending(bool bPending)
{
	if (Tile != nullptr)
	{
		Tile->SetPending(bPending);
	}
}

void UAcInventoryItemWidget::SetRepaintThrough(UWidget* Target)
{
	RepaintThrough = Target;
	if (Tile)
	{
		Tile->SetRepaintThrough(Target);
	}
}

void UAcInventoryItemWidget::SetDimmed(bool bInDimmed)
{
	bDimmed = bInDimmed;
	if (Tile != nullptr)
	{
		Tile->SetDimmed(bDimmed);
	}
}

void UAcInventoryItemWidget::ForEachKitControl(TFunctionRef<void(UWidget&)> Visitor) const
{
	if (Tile != nullptr)
	{
		Visitor(*Tile);
	}
}

UAcTargetedUseDomain* UAcInventoryItemWidget::GetTargetedUse() const
{
	const UAcInventoryDomain* Domain = Owner != nullptr ? Owner->GetInventoryDomain() : IconDomain.Get();
	return Domain != nullptr ? Domain->GetTargetedUse() : nullptr;
}

void UAcInventoryItemWidget::HandleTileClicked(UAcUiItemSlot& TileSlot, const FAcUiPayload& Payload)
{
	(void)TileSlot;
	(void)Payload;
	// Target mode (ADR 0040): a click on any item -- a pack's, the paper doll's, the loot window's -- picks
	// it as the target (retail's HandleTargetedUseLeftClick), and selects nothing.
	if (UAcTargetedUseDomain* TargetedUse = GetTargetedUse(); TargetedUse != nullptr && TargetedUse->IsArmed())
	{
		if (Item.Iid > 0)
		{
			TargetedUse->Acquire(Item.Iid);
		}
		return;
	}
	if (bExternalTakeSource && ExternalOwner != nullptr && Item.bContainerSlot)
	{
		// A pack in the loot window's strip: its items show (retail's ItemList_OpenContainer, #1800).
		ExternalOwner->ShowContainer(Item.Iid);
		return;
	}
	if (bExternalTakeSource && IconDomain != nullptr && Item.Iid > 0)
	{
		// #7127: a loot item is selected, as Original View's loot page does.
		IconDomain->SelectOtherItem(Item.Iid);
		return;
	}
	bool bSelectForGameplay = false;
	if (Owner != nullptr && DollIndex >= 0)
	{
		// A worn item is chosen on its own: it never joins a selection of the packs' items.
		Owner->SelectItem(Item.Iid);
		bSelectForGameplay = true;
	}
	else if (Owner != nullptr)
	{
		const FModifierKeysState Modifiers = FSlateApplication::Get().GetModifierKeys();
		bSelectForGameplay = Owner->SelectItemFromInput(Item.Iid, Modifiers.IsControlDown(), Modifiers.IsShiftDown());
	}
	// #7487: a single chosen item is the game's selection too (the target frame, its Examine and the toolbar follow
	// it), as retail's click and Original View's pack page select it; a bulk selection changes nothing in game.
	UAcInventoryDomain* Domain = Owner != nullptr ? Owner->GetInventoryDomain() : nullptr;
	if (bSelectForGameplay && Domain != nullptr && Item.Iid > 0)
	{
		Domain->SelectOtherItem(Item.Iid);
	}
}

void UAcInventoryItemWidget::HandleTileDoubleClicked(UAcUiItemSlot& TileSlot, const FAcUiPayload& Payload)
{
	(void)TileSlot;
	(void)Payload;
	// The second click of a double-click on a target just picked belongs to the pick, not a Use of it.
	if (const UAcTargetedUseDomain* TargetedUse = GetTargetedUse();
		TargetedUse != nullptr && (TargetedUse->IsArmed() || TargetedUse->ShouldSwallowDoubleClick(Item.Iid)))
	{
		return;
	}
	if (bExternalTakeSource)
	{
		if (ExternalOwner != nullptr)
		{
			ExternalOwner->TakePreferred(Item.Iid);
		}
	}
	else if (Owner != nullptr && !bReadOnly && Item.Iid > 0)
	{
		Owner->UseItemFromDoubleClick(Item.Iid);
	}
}

void UAcInventoryItemWidget::HandleTileRightPressed(UAcUiItemSlot& TileSlot, const FAcUiPayload& Payload,
	const FVector2D& ScreenPosition)
{
	(void)TileSlot;
	(void)Payload;
	if (Item.Iid <= 0)
	{
		return;
	}
	// A right-click leaves target mode (its press already did); it opens no menu.
	if (UAcTargetedUseDomain* TargetedUse = GetTargetedUse(); TargetedUse != nullptr && TargetedUse->IsArmed())
	{
		TargetedUse->Cancel();
		return;
	}
	if (bExternalTakeSource && ExternalOwner != nullptr)
	{
		ExternalOwner->OpenItemMenu(Item.Iid, ScreenPosition);
	}
	else if (Owner != nullptr && !bReadOnly)
	{
		Owner->OpenItemMenu(Item.Iid, ScreenPosition);
	}
	else if (IconDomain != nullptr)
	{
		// #7127: a slot with no menu (a trade's, a staged crafting or housing item) examines what it shows.
		IconDomain->ExamineItem(Item.Iid);
	}
}

void UAcInventoryItemWidget::HandleTileHovered(UAcUiItemSlot& TileSlot, const FAcUiPayload& Payload)
{
	(void)TileSlot;
	(void)Payload;
	if (UAcTargetedUseDomain* TargetedUse = GetTargetedUse(); TargetedUse != nullptr && Item.Iid > 0)
	{
		TargetedUse->NoteSlotHovered(Item.Iid, true);
	}
	// Only the slots with a rich tooltip: the one whose details the appraisal fills in.
	if (Owner != nullptr && !bReadOnly && !bExternalTakeSource && Item.Iid > 0)
	{
		HoveredIid = Item.Iid;
		Owner->NoteItemHovered(HoveredIid, true);
	}
	else if ((bExternalTakeSource || bTradeItem) && IconDomain != nullptr && Item.Iid > 0 && !Item.bContainerSlot)
	{
		// #2325: a loot slot has no Inspect; a fresh hover asks again for an appraisal given up on. (A pack
		// in the strip keeps its own tooltip, what it holds, so it asks for none.)
		HoveredIid = Item.Iid;
		bHoveredWithoutInspect = true;
		IconDomain->NoteItemHovered(HoveredIid, true);
	}
}

void UAcInventoryItemWidget::HandleTileUnhovered(UAcUiItemSlot& TileSlot, const FAcUiPayload& Payload)
{
	(void)TileSlot;
	(void)Payload;
	if (UAcTargetedUseDomain* TargetedUse = GetTargetedUse(); TargetedUse != nullptr && Item.Iid > 0)
	{
		TargetedUse->NoteSlotHovered(Item.Iid, false);
	}
	if (bHoveredWithoutInspect && IconDomain != nullptr && HoveredIid != 0)
	{
		IconDomain->NoteItemHovered(HoveredIid, false);
	}
	else if (Owner != nullptr && HoveredIid != 0)
	{
		Owner->NoteItemHovered(HoveredIid, false);
	}
	HoveredIid = 0;
	bHoveredWithoutInspect = false;
}

UDragDropOperation* UAcInventoryItemWidget::HandleTileDrag(UAcUiItemSlot& TileSlot, const FPointerEvent& Event)
{
	(void)TileSlot;
	(void)Event;
	if (bExternalTakeSource)
	{
		return CreateExternalDragOperation();
	}
	UAcCursorLeasedDragOperation* Operation = Cast<UAcCursorLeasedDragOperation>(CreateOwnedDragOperation());
	if (Operation != nullptr)
	{
		AcInventoryHelpers::LeaseDragCursor(GetWorld(), *Operation, TEXT("inventory_drag"));
	}
	return Operation;
}

bool UAcInventoryItemWidget::HandleTileDrop(UAcUiItemSlot& TileSlot, UDragDropOperation* Operation,
	const FVector2D& ScreenPosition)
{
	const bool bHandled = HandleItemDropAt(Operation, TileSlot.GetCachedGeometry(), ScreenPosition);
	UE_LOG(LogAcInventory, Log, TEXT("Inventory drag: item-slot drop payload=%s handled=%s"),
		Operation != nullptr ? *Operation->GetClass()->GetName() : TEXT("none"), bHandled ? TEXT("true") : TEXT("false"));
	return bHandled;
}

bool UAcInventoryItemWidget::HandleDollDrop(UAcUiItemSlot& TileSlot, UDragDropOperation* Operation,
	const FVector2D& ScreenPosition)
{
	(void)TileSlot;
	(void)ScreenPosition;
	return Owner != nullptr && Owner->DropOnDollSlot(DollIndex, Operation);
}

UDragDropOperation* UAcInventoryItemWidget::CreateExternalDragOperation()
{
	UAcExternalInventoryDragOperation* Operation = NewObject<UAcExternalInventoryDragOperation>(this);
	Operation->SourceIid = Item.Iid;
	AcInventoryHelpers::LeaseDragCursor(GetWorld(), *Operation, TEXT("external_inventory_drag"));
	if (ExternalOwner != nullptr)
	{
		ExternalOwner->TrackExternalDrag(Operation);
	}
	// Retail's picture up-left of the pointer, at the size of the loot slot it came from.
	AcInventoryHelpers::AttachDragPicture(*Operation, AcInventoryHelpers::MakeDragPicture(*Operation,
		MakeArrayView(&Item, 1), 1, [this](int64 Did, bool bRequired) { return ResolveIcon(Did, bRequired); },
		IconSize));
	if (IconDomain != nullptr)
	{
		IconDomain->PrewarmDropVerdictArt();
	}
	AcInventoryHelpers::PlayPickupCue(GetWorld());
	return Operation;
}

UDragDropOperation* UAcInventoryItemWidget::CreateOwnedDragOperation()
{
	if (Owner == nullptr || bReadOnly || bExternalTakeSource)
	{
		return nullptr;
	}
	UDragDropOperation* Operation = Owner->CreateOwnedDrag(*this, Item,
		Tile != nullptr ? Tile->GetTileSize() : IconSize);
	if (Operation != nullptr)
	{
		AcInventoryHelpers::PlayPickupCue(GetWorld());
	}
	return Operation;
}

void UAcInventoryItemWidget::NativeOnDragCancelled(
	const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(InOperation);
	// A left-button release over the 3D viewport has no ordinary UMG drop target and
	// arrives here as a cancellation. Route that release through the same world-drop
	// path as the transparent viewport surface. Keyboard/Escape cancellation carries
	// no left effecting button and remains a true cancellation.
	if (Owner != nullptr && Drag != nullptr && Drag->PrimaryIid == Item.Iid &&
		InDragDropEvent.GetEffectingButton() == EKeys::LeftMouseButton &&
		!UAcHudPanel::IsPointerOverHud(InDragDropEvent.GetScreenSpacePosition()))
	{
		Owner->DropInventoryOperationToWorld(
			InOperation, InDragDropEvent.GetScreenSpacePosition());
	}
	Super::NativeOnDragCancelled(InDragDropEvent, InOperation);
}

bool UAcInventoryItemWidget::GetCursorCertDragFixture(FVector2D& OutScreenPosition) const
{
	// A pooled slot parked in the grid (collapsed, #2416) keeps its tile and its last geometry: not a source.
	if (Owner == nullptr || bReadOnly || bExternalTakeSource || Tile == nullptr ||
		GetVisibility() == ESlateVisibility::Collapsed)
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
	return true;
}

bool UAcInventoryItemWidget::GetCursorCertExternalDragFixture(
	FVector2D& OutScreenPosition) const
{
	if (!bExternalTakeSource || ExternalOwner == nullptr || Tile == nullptr)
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
	return true;
}

bool UAcInventoryItemWidget::IsTrailingPoint(const FGeometry& Geometry, const FVector2D& ScreenPosition) const
{
	const FVector2D Local = Geometry.AbsoluteToLocal(ScreenPosition);
	const FVector2D Size = Geometry.GetLocalSize();
	// A list reads down: its rows go before or after one another by the pointer's height.
	return bListStyle
		? AcInventoryWidgetParts::IsTrailingHalf(static_cast<float>(Local.Y), static_cast<float>(Size.Y), false)
		: AcInventoryWidgetParts::IsTrailingHalf(static_cast<float>(Local.X), static_cast<float>(Size.X),
			FLayoutLocalization::GetLocalizedLayoutDirection() == EFlowDirection::RightToLeft);
}

bool UAcInventoryItemWidget::HandleItemDropAt(UDragDropOperation* Operation, const FGeometry& Geometry,
	const FVector2D& ScreenPosition)
{
	return HandleItemDrop(Operation, IsTrailingPoint(Geometry, ScreenPosition));
}

void UAcInventoryItemWidget::SetDropPreview(EAcInventoryItemDrop Preview)
{
	DropPreview = Preview;
	if (Tile == nullptr)
	{
		return;
	}
	// The tile shows it: a bar on its leading or trailing edge, retail's accept ring where the stacks
	// combine, its drop-in arrow or its reject slash.
	const EAcUiItemSlotDrop Feedback = Preview == EAcInventoryItemDrop::Merge ? EAcUiItemSlotDrop::Accept
		: Preview == EAcInventoryItemDrop::InsertBefore ? EAcUiItemSlotDrop::InsertBefore
		: Preview == EAcInventoryItemDrop::InsertAfter ? EAcUiItemSlotDrop::InsertAfter
		: Preview == EAcInventoryItemDrop::Into ? EAcUiItemSlotDrop::Into
		: Preview == EAcInventoryItemDrop::Reject ? EAcUiItemSlotDrop::Reject : EAcUiItemSlotDrop::None;
	UTexture2D* const VerdictArt = Owner ? Owner->DropVerdictArt(Feedback)
		: ResolveIcon(AcInventoryHelpers::DropVerdictArtDid(Feedback), false);
	Tile->SetDropFeedback(Feedback, VerdictArt);
}

bool UAcInventoryItemWidget::HandleItemDrop(UDragDropOperation* Operation, bool bTrailingHalf)
{
	if (Owner == nullptr)
	{
		UE_LOG(LogAcInventory, Warning,
			TEXT("Inventory drag: item drop has no inventory owner"));
		return false;
	}
	SetDropPreview(EAcInventoryItemDrop::None);
	if (!Item.bWielded && Item.ItemCapacity <= 0)
	{
		// An item: combine with it, or go before or after it; else the window's ground takes the drop.
		const bool bHandled = Owner->DropOntoItem(Operation, Item.Iid, bTrailingHalf);
		UE_LOG(LogAcInventory, Log,
			TEXT("Inventory drag: item target 0x%08X trailing=%s payload=%s handled=%s"),
			static_cast<uint32>(Item.Iid), bTrailingHalf ? TEXT("true") : TEXT("false"),
			Operation != nullptr ? *Operation->GetClass()->GetName() : TEXT("none"),
			bHandled ? TEXT("true") : TEXT("false"));
		return bHandled;
	}
	if (Item.bWielded)
	{
		const bool bInventoryPayload =
			Cast<UAcInventoryDragOperation>(Operation) != nullptr ||
			Cast<UAcExternalInventoryDragOperation>(Operation) != nullptr;
		UE_LOG(LogAcInventory, Log,
			TEXT("Inventory drag: rejected item target 0x%08X name='%s' wielded=%s capacity=%d payload=%s consumed=%s"),
			static_cast<uint32>(Item.Iid), *Item.Name,
			Item.bWielded ? TEXT("true") : TEXT("false"), Item.ItemCapacity,
			Operation != nullptr ? *Operation->GetClass()->GetName() : TEXT("none"),
			bInventoryPayload ? TEXT("true") : TEXT("false"));
		return bInventoryPayload;
	}
	UE_LOG(LogAcInventory, Log,
		TEXT("Inventory drag: accepted container target 0x%08X name='%s' capacity=%d payload=%s"),
		static_cast<uint32>(Item.Iid), *Item.Name, Item.ItemCapacity,
		Operation != nullptr ? *Operation->GetClass()->GetName() : TEXT("none"));
	return Owner->DropInventoryOperation(Operation, Item.Iid);
}

UTexture2D* UAcInventoryItemWidget::ResolveIcon(int64 Did, bool bRequired) const
{
	if (Owner != nullptr)
	{
		return Owner->ResolveItemIcon(Did, bRequired);
	}
	return IconDomain != nullptr && Did > 0 && Did <= 0xFFFFFFFFll
		? IconDomain->ResolveItemIcon(static_cast<uint32>(Did), bRequired) : nullptr;
}

bool UAcInventoryItemWidget::DrawsAnyIcon(const TSet<uint32>& IconDids) const
{
	if (DollIndex >= 0)
	{
		return true;
	}
	bool bDraws = false;
	AcInventoryHelpers::ItemArt(Item, [&IconDids, &bDraws](int64 Did, bool bRequired) -> UTexture2D*
	{
		(void)bRequired;
		bDraws = bDraws || IconDids.Contains(static_cast<uint32>(Did));
		return nullptr;
	});
	return bDraws;
}

FAcUiItemArt UAcInventoryItemWidget::ResolveArt()
{
	if (Owner && Owner->OriginalViewAppearance)
	{
		return Owner->OriginalViewAppearance->ResolveItemArt(Item, EAcOriginalViewItemArtUse::Slot);
	}
	FAcUiItemArt Art = AcInventoryHelpers::ItemArt(Item, [this](int64 Did, bool bRequired)
	{
		return ResolveIcon(Did, bRequired);
	}, Owner != nullptr ? Owner->GetIconLoader() : IconDomain.Get());
	// ADR 0027 P3: the magical/elemental status is a colored rim traced around the item's own
	// silhouette, NOT a flat full-tile layer (without the material the flat gradient shows).
	AcInventoryHelpers::ApplyEffectRim(Art, *this, EffectRimMid);
	return Art;
}

void UAcInventoryItemWidget::ApplyDollSlot()
{
	const float Cell = static_cast<float>(AcInventoryWidgetParts::PackSlotSize);
	if (ItemSize != nullptr)
	{
		ItemSize->SetWidthOverride(Cell);
		ItemSize->SetHeightOverride(Cell);
		ItemSize->SetMinDesiredWidth(Cell);
		ItemSize->SetMinDesiredHeight(Cell);
	}
	if (Tile == nullptr)
	{
		return;
	}
	// Retail's 32 px art in a 36 cell, as the pack column shows a pack.
	Tile->SetTileSize(AcInventoryWidgetParts::PackSlotSize);
	Tile->SetArtInset(AcInventoryWidgetParts::PackArtInset);
	Tile->SetLabel(FText::GetEmpty());
	Tile->SetLocked(bDollLocked);
	FAcUiPayload Payload;
	Payload.Id = Item.Iid;
	Payload.Aux = DollIndex;
	Tile->SetPayload(Payload);
	Tile->SetDropHandler(Owner != nullptr
		? FAcUiItemSlotDropHandler::CreateUObject(this, &UAcInventoryItemWidget::HandleDollDrop)
		: FAcUiItemSlotDropHandler());
	// Retail's slot-type underlay for the place, from the player's DATs (not there yet: the kit's well; a
	// late load repaints through RefreshIcon).
	const TArray<AcInventoryHelpers::FDollSlot>& Places = AcInventoryHelpers::DollSlots();
	Tile->SetEmptyArt((!Owner || !Owner->OriginalViewAppearance) && Places.IsValidIndex(DollIndex)
		? ResolveIcon(Places[DollIndex].UnderlayDid, false) : nullptr);
	if (Item.Iid == 0)
	{
		// An empty place: its underlay and its name, no drag, nothing to act on.
		Tile->ClearArt();
		Tile->SetDragProvider(FAcUiItemSlotDragProvider());
		UAcTooltipWidget::ApplyRich(this, FAcUiRichTooltipProvider());
		UAcTooltipWidget::Apply(Tile, DollEmptyTooltip);
		return;
	}
	Tile->SetArt(ResolveArt());
	Tile->SetCount(Item.MaxStackSize > 1 ? Item.StackSize : -1);
	Tile->SetMarks(Item.bFavorite, Item.bProtected);
	Tile->SetDimmed(bDimmed);
	ApplyStructureMeter();
	ApplyCooldown();
	Tile->SetDragProvider(Owner != nullptr
		? FAcUiItemSlotDragProvider::CreateUObject(this, &UAcInventoryItemWidget::HandleTileDrag)
		: FAcUiItemSlotDragProvider());
	UAcTooltipWidget::Apply(Tile, FText::GetEmpty());
	UAcTooltipWidget::ApplyRich(this, FAcUiRichTooltipProvider::CreateWeakLambda(this, [this]()
	{
		return Owner != nullptr ? Owner->BuildDollTooltip(DollIndex, Item.Iid) : FAcUiRichTooltipContent();
	}));
}

void UAcInventoryItemWidget::ApplyStructureMeter()
{
	// Retail's units meter (UpdateStructureDisplay) where a pack shows its fullness: a partly used kit or
	// a salvage bag short of its units, in the warning tone for a bag that can't be used yet.
	Tile->SetFullness(AcInventoryHelpers::StructureRatio(Item),
		AcTargetedUse::IsIncompleteSalvage(Item) ? EAcUiTone::Warning : EAcUiTone::Positive);
}

UAcInventoryDomain* UAcInventoryItemWidget::GetCooldownDomain() const
{
	return Owner != nullptr ? Owner->GetInventoryDomain() : IconDomain.Get();
}

void UAcInventoryItemWidget::ApplyCooldown()
{
	UAcInventoryDomain* Domain = GetCooldownDomain();
	if (Domain != WatchedCooldownDomain.Get())
	{
		if (UAcInventoryDomain* Previous = WatchedCooldownDomain.Get())
		{
			Previous->OnItemCooldownsChanged().RemoveAll(this);
		}
		WatchedCooldownDomain = Domain;
		if (Domain != nullptr)
		{
			Domain->OnItemCooldownsChanged().AddUObject(this, &UAcInventoryItemWidget::HandleItemCooldownsChanged);
		}
	}
	if (Tile == nullptr)
	{
		return;
	}
	// An empty doll place shows none (ClearArt hid it); every other item its group's, as the shortcut bar does.
	if (Domain != nullptr && Item.Iid != 0)
	{
		AcItemCooldownTiles::ApplyToSlot(*Tile, Domain->GetItemCooldowns(), Item.CooldownId);
	}
	else
	{
		Tile->SetCooldown(0.0f, 0.0f);
	}
}

void UAcInventoryItemWidget::HandleItemCooldownsChanged()
{
	if (Tile != nullptr)
	{
		ApplyCooldown();
	}
}

void UAcInventoryItemWidget::ApplyItem()
{
	if (DollIndex >= 0)
	{
		ApplyDollSlot();
		return;
	}
	if (ItemSize != nullptr)
	{
		const float ListWidth = bReadOnly ? 260.0f : 330.0f;
		const float Width = bListStyle ? ListWidth : static_cast<float>(IconSize);
		ItemSize->SetWidthOverride(Width);
		ItemSize->SetHeightOverride(static_cast<float>(IconSize));
		ItemSize->SetMinDesiredWidth(Width);
		ItemSize->SetMinDesiredHeight(static_cast<float>(IconSize));
	}
	if (Tile == nullptr)
	{
		return;
	}
	Tile->SetTileSize(IconSize);
	Tile->SetArtInset(0);
	Tile->SetLocked(false);
	Tile->SetEmptyArt(nullptr);
	FAcUiPayload Payload;
	Payload.Id = Item.Iid;
	Tile->SetPayload(Payload);
	Tile->SetArt(ResolveArt());
	Tile->SetCount(Item.MaxStackSize > 1 ? Item.StackSize : -1);
	Tile->SetMarks(Item.bFavorite, Item.bProtected);
	ApplyStructureMeter();
	ApplyCooldown();
	Tile->SetLabel(bListStyle ? FText::FromString(Item.Name) : FText::GetEmpty());
	// ADR 0017 P9a: re-target the drag and the drop on every apply, not only at construction. A
	// pooled slot can be re-initialized as a different item -- and in principle with a different
	// owner or read-only mode -- so a binding captured once would act for the previous item.
	const bool bOwned = Owner != nullptr && !bReadOnly;
	Tile->SetDragProvider(bOwned || bExternalTakeSource
		? FAcUiItemSlotDragProvider::CreateUObject(this, &UAcInventoryItemWidget::HandleTileDrag)
		: ReadOnlyDragProvider);
	Tile->SetDropHandler(bOwned
		? FAcUiItemSlotDropHandler::CreateUObject(this, &UAcInventoryItemWidget::HandleTileDrop)
		: FAcUiItemSlotDropHandler());
	if (bExternalTakeSource)
	{
		// #2325: a loot slot's tooltip is the Inventory's item tooltip, built as it shows so an appraisal
		// that lands while it is up appears (its hover asks for one). The slot is pooled: the provider
		// reads the item it shows now.
		UAcTooltipWidget::Apply(Tile, FText::GetEmpty());
		UAcTooltipWidget::ApplyRich(this, FAcUiRichTooltipProvider::CreateWeakLambda(this, [this]()
		{
			return BuildExternalTooltip();
		}));
	}
	else if (bTradeItem)
	{
		// #3019: what the partner offers is read before accepting; its tooltip is the item's, appraised on hover.
		UAcTooltipWidget::Apply(Tile, FText::GetEmpty());
		UAcTooltipWidget::ApplyRich(this, FAcUiRichTooltipProvider::CreateWeakLambda(this, [this]()
		{
			return BuildTradeTooltip();
		}));
	}
	else if (bOwned)
	{
		// ADR 0046 P3-14: an owned item's details are its rich tooltip, built as it shows, so
		// an appraisal that lands while it is up appears. It is the slot's own (tooling reaches
		// it by the slot's name); the slot is pooled, so the provider reads the item it shows now.
		UAcTooltipWidget::Apply(Tile, FText::GetEmpty());
		UAcTooltipWidget::ApplyRich(this, FAcUiRichTooltipProvider::CreateWeakLambda(this, [this]()
		{
			return Owner != nullptr ? Owner->BuildItemTooltip(Item.Iid, UAcTooltipWidget::IsFullDetailHeld())
				: FAcUiRichTooltipContent();
		}));
	}
	else
	{
		UAcTooltipWidget::ApplyRich(this, FAcUiRichTooltipProvider());
		UAcTooltipWidget::Apply(Tile, FText::FromString(ItemTooltip(Item, bReadOnly)));
	}
}

FAcUiRichTooltipContent UAcInventoryItemWidget::BuildExternalTooltip() const
{
	const FText Hint = AcInventoryHelpers::LootSlotActionHint();
	if (const UAcInventoryWidget* Inventory = IconDomain != nullptr ? IconDomain->GetInventoryWidget() : nullptr)
	{
		FAcUiRichTooltipContent Content = Inventory->BuildExternalItemTooltip(Item.Iid, Hint, UAcTooltipWidget::IsFullDetailHeld());
		if (!Content.IsEmpty())
		{
			return Content;
		}
	}
	// No Inventory to build it (or the item has just left the container): its name and how to take it.
	FAcUiRichTooltipContent Content;
	Content.AddTitle(Item.Name.IsEmpty() ? NSLOCTEXT("MattekarInventory", "UnknownItem", "Unknown item")
		: FText::FromString(Item.Name));
	Content.AddNote(Hint, EAcUiTone::Muted);
	return Content;
}

FAcUiRichTooltipContent UAcInventoryItemWidget::BuildTradeTooltip() const
{
	if (const UAcInventoryWidget* Inventory = IconDomain != nullptr ? IconDomain->GetInventoryWidget() : nullptr)
	{
		FAcUiRichTooltipContent Content = Inventory->BuildTradeItemTooltip(Item.Iid, UAcTooltipWidget::IsFullDetailHeld());
		if (!Content.IsEmpty())
		{
			return Content;
		}
	}
	FAcUiRichTooltipContent Content;
	Content.AddTitle(Item.Name.IsEmpty() ? NSLOCTEXT("MattekarInventory", "UnknownItem", "Unknown item")
		: FText::FromString(Item.Name));
	return Content;
}

TSharedRef<SWidget> UAcInventoryItemWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		ItemSize = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ItemSize"));
		WidgetTree->RootWidget = ItemSize;
		Tile = WidgetTree->ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(), TEXT("Slot"));
		Tile->OnSlotClicked().AddUObject(this, &UAcInventoryItemWidget::HandleTileClicked);
		Tile->OnSlotDoubleClicked().AddUObject(this, &UAcInventoryItemWidget::HandleTileDoubleClicked);
		Tile->OnSlotHovered().AddUObject(this, &UAcInventoryItemWidget::HandleTileHovered);
		Tile->OnSlotUnhovered().AddUObject(this, &UAcInventoryItemWidget::HandleTileUnhovered);
		Tile->OnSlotRightPressed().AddUObject(this, &UAcInventoryItemWidget::HandleTileRightPressed);
		ItemSize->AddChild(Tile);
		Tile->SetRepaintThrough(RepaintThrough.Get());
	}
	ApplyItem();
	return Super::RebuildWidget();
}
