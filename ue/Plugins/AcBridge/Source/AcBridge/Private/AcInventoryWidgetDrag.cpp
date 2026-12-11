// ADR 0046 P3: starting an Inventory drag. An owned item's drag carries the selection when the item is
// in it (else the item alone). Its picture is the item's art at its tile's size, its bottom-right on
// the pointer's hotspot (AcInventoryHelpers::MakeDragPicture: a selection's extra art behind it and an
// "xN" badge). It has no caption: the slot under the pointer shows the verdict (retail's accept ring,
// drop-in arrow on a pack, or reject slash), which says where a drop goes. Every drag keeps the pointer
// visible until it ends (ADR 0023) with the game's action cursor, as retail does (#1953). The tooling
// here paints a drag's verdict without a drag.

#include "AcInventoryWidget.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcCraftingDomain.h"
#include "AcCraftingWidget.h"
#include "AcExternalContainerWidget.h"
#include "AcExternalInventoryDragOperation.h"
#include "AcHousingContextWidget.h"
#include "AcHousingDomain.h"
#include "AcHudPanel.h"
#include "AcInventoryDomain.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryItemWidget.h"
#include "AcInventoryWidgetParts.h"
#include "AcPaperDollFigureWidget.h"
#include "AcRetailUiDomain.h"
#include "AcUiModel.h"
#include "AcVendorWidget.h"
#include "AcWorldObjectDragOperation.h"
#include "MattekarCursorSubsystem.h"
#include "ac_bridge_protocol.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Slate/SObjectWidget.h"
#include "Slate/UMGDragDropOp.h"

#define LOCTEXT_NAMESPACE "MattekarInventory"

namespace InvParts = AcInventoryWidgetParts;

static constexpr int32 InventoryDragCursorPriority = 700;

void UAcCursorLeasedDragOperation::BeginCursorLease(
	UMattekarCursorSubsystem& InCursorSubsystem, FName LeaseFamily)
{
	check(IsInGameThread());
	EndCursorLease();
	static uint64 NextLeaseId = 0u;
	// The cursor cert's release check finds an item drag's lease by the cursor.item_drag. prefix.
	CursorLeaseOwner = FName(*FString::Printf(
		TEXT("cursor.item_drag.%s.%llu"), *LeaseFamily.ToString(), ++NextLeaseId));
	CursorLeaseSubsystem = &InCursorSubsystem;
	OnDrop.AddUniqueDynamic(
		this, &UAcCursorLeasedDragOperation::HandleDragFinished);
	OnDragCancelled.AddUniqueDynamic(
		this, &UAcCursorLeasedDragOperation::HandleDragFinished);
	// The action cursor for the current mode, above every hover role. With an item on the cursor retail
	// shows its state cursor with a found object (the item pressed) and no UI element's own cursor: the
	// drag element holds capture and has no cursor, so UIElementManager::CheckCursor falls back to the
	// default, and capture keeps hover from changing the found object (verified live, #1953).
	InCursorSubsystem.SetRoleLease(
		CursorLeaseOwner, AC_CURSOR_ROLE_ACTION, InventoryDragCursorPriority);
	InCursorSubsystem.SetVisibilityLease(
		CursorLeaseOwner, true, InventoryDragCursorPriority);
}

void UAcCursorLeasedDragOperation::BeginDestroy()
{
	HideRetailDrag();
	EndCursorLease();
	Super::BeginDestroy();
}

void UAcCursorLeasedDragOperation::SetRetailDragIcon(UTexture2D* Icon)
{
	RetailDragIcon = Icon;
}

void UAcCursorLeasedDragOperation::StartRetailDrag(UWorld* World, const FVector2D& PointerScreen)
{
	UAcBridgeSubsystem* Subsystem = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcRetailUiDomain* Host = Subsystem ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr;
	if (!RetailDragIcon || !Host || !Host->SetDragIcon(RetailDragIcon, PointerScreen))
	{
		return;
	}
	RetailDragHost = Host;
	// Keep UMG's gesture and payload, with the hosted image painted directly at the pointer.
	DefaultDragVisual = nullptr;
	Tag.Reset();
	OnDrop.AddUniqueDynamic(this, &UAcCursorLeasedDragOperation::HandleDragFinished);
	OnDragCancelled.AddUniqueDynamic(this, &UAcCursorLeasedDragOperation::HandleDragFinished);
}

void UAcCursorLeasedDragOperation::Dragged_Implementation(const FPointerEvent& PointerEvent)
{
	if (UAcRetailUiDomain* Host = RetailDragHost.Get();
		Host && !Host->SetDragIcon(RetailDragIcon, PointerEvent.GetScreenSpacePosition()))
	{
		RetailDragHost.Reset();
	}
	Super::Dragged_Implementation(PointerEvent);
}

void UAcCursorLeasedDragOperation::HideRetailDrag()
{
	if (UAcRetailUiDomain* Host = RetailDragHost.Get())
	{
		Host->SetDragIcon(nullptr, FVector2D::ZeroVector);
	}
	RetailDragHost.Reset();
}

void UAcCursorLeasedDragOperation::HandleDragFinished(
	UDragDropOperation* Operation)
{
	if (Operation == this)
	{
		HideRetailDrag();
		EndCursorLease();
	}
}

void UAcCursorLeasedDragOperation::EndCursorLease()
{
	OnDrop.RemoveDynamic(
		this, &UAcCursorLeasedDragOperation::HandleDragFinished);
	OnDragCancelled.RemoveDynamic(
		this, &UAcCursorLeasedDragOperation::HandleDragFinished);
	if (UMattekarCursorSubsystem* CursorSubsystem =
		CursorLeaseSubsystem.Get())
	{
		CursorSubsystem->ClearVisibilityLease(CursorLeaseOwner);
		CursorSubsystem->ClearRoleLease(CursorLeaseOwner);
	}
	CursorLeaseSubsystem.Reset();
	CursorLeaseOwner = NAME_None;
}

void UAcWorldObjectDragOperation::ShowArt(UAcInventoryDomain& Domain, const FAcUiInventoryItem& Object,
	UAcUiItemSlot& Front)
{
	StopArtUpdates();
	ArtObject = Object;
	ArtDomain = &Domain;
	ArtFront = &Front;
	Domain.OnItemIconsChanged().AddUObject(this, &UAcWorldObjectDragOperation::ApplyArt);
	ApplyArt();
}

void UAcWorldObjectDragOperation::BeginDestroy()
{
	StopArtUpdates();
	Super::BeginDestroy();
}

void UAcWorldObjectDragOperation::ApplyArt()
{
	UAcInventoryDomain* Domain = ArtDomain.Get();
	UAcUiItemSlot* Front = ArtFront.Get();
	if (!Domain || !Front)
	{
		return;
	}
	Front->SetArt(AcInventoryHelpers::WorldObjectDragArt(ArtObject, [Domain](int64 Did, bool bRequired)
	{
		return Did > 0 && Did <= 0xFFFFFFFFll ? Domain->ResolveItemIcon(static_cast<uint32>(Did), bRequired) : nullptr;
	}, Domain));
}

void UAcWorldObjectDragOperation::StopArtUpdates()
{
	if (UAcInventoryDomain* Domain = ArtDomain.Get())
	{
		Domain->OnItemIconsChanged().RemoveAll(this);
	}
	ArtDomain.Reset();
}

void UAcInventoryDragOperation::ConfigurePreview(UAcInventoryWidget* InOwner, const TArray<UWidget*>& InMultiOnly)
{
	PreviewOwner = InOwner;
	MultiOnlyPreview.Reset(InMultiOnly.Num());
	for (UWidget* Widget : InMultiOnly)
	{
		MultiOnlyPreview.Add(Widget);
	}
	SetWorldTargetPreview(false);
}

void UAcInventoryDragOperation::Dragged_Implementation(const FPointerEvent& PointerEvent)
{
	Super::Dragged_Implementation(PointerEvent);
	const UAcInventoryWidget* OwnerWidget = PreviewOwner.Get();
	SetWorldTargetPreview(OwnerWidget == nullptr ||
		!OwnerWidget->IsPointerOverMultiItemDropTarget(PointerEvent.GetScreenSpacePosition()));
}

void UAcInventoryDragOperation::SetWorldTargetPreview(bool bWorldTarget)
{
	// Over the world one item is dropped: the selection's extra art and its count go.
	for (UWidget* Widget : MultiOnlyPreview)
	{
		if (Widget != nullptr)
		{
			Widget->SetVisibility(bWorldTarget ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
		}
	}
}

UDragDropOperation* UAcInventoryWidget::CreateOwnedDrag(UUserWidget& Source, const FAcUiInventoryItem& Item,
	int32 TileSize)
{
	UAcInventoryDragOperation* Operation = NewObject<UAcInventoryDragOperation>(&Source);
	Operation->PrimaryIid = Item.Iid;
	Operation->SourceIids = PrepareOwnedItemDrag(Item.Iid);
	if (Operation->SourceIids.IsEmpty())
	{
		return nullptr;
	}
	// Retail's picture: the item's art up-left of the pointer at the size of the tile picked up (the grid's
	// icon size, a doll place's, or the doll's for one lifted off its figure), a selection's next two behind it.
	TArray<FAcUiInventoryItem> Shown;
	Shown.Add(Item);
	for (const int64 Iid : Operation->SourceIids)
	{
		FAcUiInventoryItem Other;
		if (Iid != Item.Iid && Shown.Num() < 3 && FindOwnedItem(Iid, Other))
		{
			Shown.Add(Other);
		}
	}
	const AcInventoryHelpers::FDragPicture Picture = AcInventoryHelpers::MakeDragPicture(*Operation, Shown,
		Operation->SourceIids.Num(), [this](int64 Did, bool bRequired) { return ResolveItemIcon(Did, bRequired); },
		TileSize > 0 ? TileSize : CurrentIconSize);
	AcInventoryHelpers::AttachDragPicture(*Operation, Picture);
	Operation->ConfigurePreview(this, Picture.MultiOnly);
	if (Domain && Picture.Root)
	{
		Domain->PrewarmDropVerdictArt();
	}
	TrackWorldDrag(Operation);
	// The doll's places that would take it show so until the drag ends.
	BeginDollDragFeedback(Operation);
	return Operation;
}

UAcWorldObjectDragOperation* UAcInventoryWidget::MakeWorldObjectDrag(const FAcUiInventoryItem& Object)
{
	if (Domain == nullptr || !Domain->IsGroundObject(Object.Iid))
	{
		return nullptr;
	}
	constexpr int64 ItemTypeContainer = 0x200;
	UAcWorldObjectDragOperation* Operation = NewObject<UAcWorldObjectDragOperation>(this);
	Operation->SourceIid = Object.Iid;
	Operation->SourceName = Object.Name;
	Operation->SourceWcid = Object.Wcid;
	Operation->SourceStackSize = Object.StackSize;
	Operation->bPack = (Object.ItemType & ItemTypeContainer) != 0;
	AcInventoryHelpers::LeaseDragCursor(GetWorld(), *Operation, TEXT("world_object_drag"));
	// Retail's picture: the object's own icon, as the bridge named it with the object (else its item type's tile).
	const auto Resolve = [this](int64 Did, bool bRequired) { return ResolveItemIcon(Did, bRequired); };
	const AcInventoryHelpers::FDragPicture Picture = AcInventoryHelpers::MakeDragPicture(*Operation,
		MakeArrayView(&Object, 1), 1, Resolve, CurrentIconSize);
	if (Picture.Front != nullptr)
	{
		Operation->ShowArt(*Domain, Object, *Picture.Front);
	}
	AcInventoryHelpers::AttachDragPicture(*Operation, Picture);
	if (Picture.Root)
	{
		Domain->PrewarmDropVerdictArt();
	}
	AcInventoryHelpers::PlayPickupCue(GetWorld());
	// Released over the world it may land on the player (DropWorldObjectToWorld).
	TrackWorldDrag(Operation);
	return Operation;
}

bool UAcInventoryWidget::BeginWorldObjectDrag(const FAcUiInventoryItem& Object, const FPointerEvent& Event)
{
	// UMG's drag needs a user widget to come from: the Inventory, which takes the drop (open or not).
	const TSharedPtr<SObjectWidget> Source = StaticCastSharedPtr<SObjectWidget>(GetCachedWidget());
	if (!Source.IsValid() || !FSlateApplication::IsInitialized() || FSlateApplication::Get().IsDragDropping())
	{
		return false;
	}
	// The path under the pointer, as Slate's own drag start routes it: its drag enter reads each level's pointer
	// position, which a path generated to a widget does not carry.
	FSlateApplication& Slate = FSlateApplication::Get();
	FWidgetPath Path = Slate.LocateWindowUnderMouse(Event.GetScreenSpacePosition(), Slate.GetInteractiveTopLevelWindows(),
		false, Event.GetUserIndex());
	if (!Path.IsValid())
	{
		return false;
	}
	UAcWorldObjectDragOperation* Operation = MakeWorldObjectDrag(Object);
	if (Operation == nullptr)
	{
		return false;
	}
	const FVector2D Position = Event.GetScreenSpacePosition();
	Operation->StartRetailDrag(GetWorld(), Position);
	const TSharedRef<FUMGDragDropOp> DragDrop = FUMGDragDropOp::New(Operation, Event.GetPointerIndex(), Position,
		Position, UWidgetLayoutLibrary::GetViewportScale(this), Source);
	Slate.ProcessReply(Path, FReply::Handled().BeginDragDrop(DragDrop), &Path, &Event, Event.GetUserIndex());
	UE_LOG(LogAcInventory, Log, TEXT("Inventory drag: world object 0x%08X item type 0x%X icon 0x%08X pack=%s"),
		static_cast<uint32>(Object.Iid), static_cast<uint32>(Object.ItemType), static_cast<uint32>(Object.BaseIconDid),
		Operation->bPack ? TEXT("true") : TEXT("false"));
	return true;
}

bool UAcInventoryWidget::DropWorldObjectToWorld(const UAcWorldObjectDragOperation& Drag, const FVector2D& ScreenPosition)
{
	// Released over a window it is not a world drop (a seam between docked windows reaches this target too).
	if (UAcHudPanel::IsPointerOverHud(ScreenPosition) || BoundModel == nullptr)
	{
		return true;
	}
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Bridge = World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	// Not the click pick: that defers the player to anything near the pointer, and an object dropped at the
	// player's feet always has something there -- often itself (#3499).
	if (Bridge != nullptr && Bridge->IsPlayerAt(BoundModel->GetPlayerIid(), ScreenPosition))
	{
		PickUpWorldObjectOntoSelf(Drag);
		return true;
	}
	if (RetailUiHost && Domain && Bridge &&
		Bridge->PickInventoryGiveTargetUnderCursor(Bridge->GetLastPublishedPlayerId(), ScreenPosition) != 0u)
	{
		if (UAcUiModel* UiModel = Bridge->GetUiModel())
		{
			const FString PluralName = Drag.SourceStackSize > 1 ? Domain->FindStackPluralName(Drag.SourceIid) : FString();
			const FString& Name = PluralName.IsEmpty() ? Drag.SourceName : PluralName;
			UiModel->ShowLocalNotice(Name.IsEmpty() ? TEXT("You must first pick up that item") :
				FString::Printf(TEXT("You must first pick up the %s"), *Name));
		}
	}
	return true;
}

void UAcInventoryWidget::PickUpWorldObjectOntoSelf(const UAcWorldObjectDragOperation& Drag)
{
	if (BoundModel == nullptr || Domain == nullptr || !Domain->IsWorldObject(Drag.SourceIid))
	{
		return;
	}
	const int64 PlayerIid = static_cast<int64>(BoundModel->GetPlayerIid());
	// GetChildren is in ordinal order: the side packs in the pack column's order.
	const TArray<FAcUiInventoryItem> Children = BoundModel->GetChildren(PlayerIid);
	int64 ContainerIid = 0;
	int32 Place = 0;
	if (Drag.bPack)
	{
		int32 Packs = 0;
		for (const FAcUiInventoryItem& Child : Children)
		{
			if (Child.bContainerSlot)
			{
				++Packs;
				Place = FMath::Max(Place, Child.Ordinal + 1);
			}
		}
		ContainerIid = Packs < BoundModel->GetContainerCapacity() ? PlayerIid : 0;
	}
	else if (PackFreeRoom(PlayerIid) > 0)
	{
		ContainerIid = PlayerIid;
	}
	else
	{
		for (const FAcUiInventoryItem& Child : Children)
		{
			if (Child.bContainerSlot && PackFreeRoom(Child.Iid) > 0)
			{
				ContainerIid = Child.Iid;
				break;
			}
		}
	}
	if (ContainerIid == 0)
	{
		Domain->Notify(Drag.bPack ? LOCTEXT("WorldPackNoRoom", "You can't carry another pack.")
			: LOCTEXT("WorldItemNoRoom", "You have no room for that."));
		return;
	}
	if (!Drag.bPack)
	{
		Place = PackOrder(ContainerIid).Num();
	}
	const bool bSent = Domain->PickUpWorldObject(Drag.SourceIid, ContainerIid, Place, 1);
	UE_LOG(LogAcInventory, Log, TEXT("Inventory drag: world object 0x%08X onto the player, into 0x%08X at %d sent=%s"),
		static_cast<uint32>(Drag.SourceIid), static_cast<uint32>(ContainerIid), Place, bSent ? TEXT("true") : TEXT("false"));
	if (!bSent)
	{
		Domain->Notify(LOCTEXT("WorldPickUpUnavailable", "You can't pick that up right now."));
	}
}

bool UAcInventoryWidget::SelectItemForTooling(int64 Iid, bool bCtrlDown)
{
	if (Iid == 0)
	{
		SetSelectionMode(false);
		SelectItem(0);
		return true;
	}
	FAcUiInventoryItem Item;
	if (BoundModel == nullptr || !BoundModel->FindItem(Iid, Item))
	{
		return false;
	}
	SelectItemFromInput(Iid, bCtrlDown, false);
	return true;
}

FString UAcInventoryWidget::PreviewDropForTooling(int64 SourceIid, const FString& Target, bool bTrailing)
{
	ClearItemDropPreviews();
	if (BoundModel == nullptr)
	{
		return FString();
	}
	// The drag a pointer would start on the source: an owned item (with the selection it is in), or a
	// loot item from the open container.
	UDragDropOperation* Operation = nullptr;
	FAcUiInventoryItem Source;
	if (BoundModel->FindItem(SourceIid, Source))
	{
		UAcInventoryDragOperation* Owned = NewObject<UAcInventoryDragOperation>(this);
		Owned->PrimaryIid = SourceIid;
		Owned->SourceIids = BulkSelectedIids.Contains(SourceIid) ? GetBulkSelectionArray() : TArray<int64>{SourceIid};
		Operation = Owned;
	}
	else if (BoundModel->FindExternalItem(SourceIid, Source))
	{
		UAcExternalInventoryDragOperation* External = NewObject<UAcExternalInventoryDragOperation>(this);
		const FAcUiExternalContainer Container = BoundModel->GetExternalContainer();
		External->SourceIid = SourceIid;
		External->SourceRootIid = Container.RootIid;
		External->SourceSessionGeneration = Container.SessionGeneration;
		Operation = External;
	}
	if (Operation == nullptr)
	{
		return FString();
	}
	// Where the pointer would be: the target's middle (an item's leading or trailing quarter).
	const auto PointIn = [](const UWidget& Widget, double FX)
	{
		const FGeometry& Geometry = Widget.GetCachedGeometry();
		return FVector2D(Geometry.LocalToAbsolute(FVector2D(Geometry.GetLocalSize().X * FX, Geometry.GetLocalSize().Y * 0.5)));
	};
	const UWidget* TargetWidget = nullptr;
	double Across = 0.5;
	// A drag of an owned item shows the doll's places that would take it for as long as it runs.
	if (Cast<UAcInventoryDragOperation>(Operation) != nullptr)
	{
		BeginDollDragFeedback(Operation);
	}
	if (Target.Equals(TEXT("container"), ESearchCase::IgnoreCase))
	{
		// The loot window's first empty slot (P3-20e): what a drop on the container would do.
		UAcExternalContainerWidget* Loot = Domain != nullptr ? Domain->GetExternalContainerWidget() : nullptr;
		const EAcUiItemSlotDrop Shown = Loot != nullptr ? Loot->PreviewDropForTooling(Operation) : EAcUiItemSlotDrop::None;
		return Shown == EAcUiItemSlotDrop::Accept ? TEXT("accept") : Shown == EAcUiItemSlotDrop::Reject ? TEXT("reject")
			: Loot != nullptr && Loot->HasEmptySlots() ? TEXT("none") : FString();
	}
	if (Target.Equals(TEXT("vendor"), ESearchCase::IgnoreCase))
	{
		// The Vendor window (#1951): what a drop on it would do, its mark centred on the trade area.
		UAcVendorWidget* Vendor = Domain ? Domain->GetVendorWidget() : nullptr;
		if (!Vendor || !Vendor->IsVisible())
		{
			return FString();
		}
		const EAcUiItemSlotDrop Shown = Vendor->PreviewDropForTooling(Operation);
		return Shown == EAcUiItemSlotDrop::Accept ? TEXT("accept") : Shown == EAcUiItemSlotDrop::Reject ? TEXT("reject")
			: TEXT("none");
	}
	if (Target.Equals(TEXT("crafting"), ESearchCase::IgnoreCase))
	{
		// The salvage window's first empty slot (P3-23): what a drop on it would do, by retail's accept rule.
		UAcCraftingWidget* Crafting = FindCraftingWindow();
		if (!Crafting || !Crafting->IsEffectivelyShown())
		{
			return FString();
		}
		const EAcUiItemSlotDrop Shown = Crafting->PreviewDropForTooling(Operation);
		return Shown == EAcUiItemSlotDrop::Accept ? TEXT("accept") : Shown == EAcUiItemSlotDrop::Reject ? TEXT("reject")
			: TEXT("none");
	}
	if (Target.Equals(TEXT("housing"), ESearchCase::IgnoreCase))
	{
		// The Housing window's first empty slot (P3-24): what a drop on it would do, by retail's accept rule.
		UAcHousingContextWidget* Housing = FindHousingWindow();
		if (!Housing || !Housing->IsEffectivelyShown())
		{
			return FString();
		}
		const EAcUiItemSlotDrop Shown = Housing->PreviewDropForTooling(Operation);
		return Shown == EAcUiItemSlotDrop::Accept ? TEXT("accept") : Shown == EAcUiItemSlotDrop::Reject ? TEXT("reject")
			: TEXT("none");
	}
	if (Target.StartsWith(TEXT("slot="), ESearchCase::IgnoreCase))
	{
		// A place on the doll, by the location a drop on it asks for (slot=0x200 the chest).
		const int64 Location = AcInventoryHelpers::ParseDollTarget(Target);
		const TArray<AcInventoryHelpers::FDollSlot>& Places = AcInventoryHelpers::DollSlots();
		for (int32 Index = 0; Index < Places.Num() && Index < DollWidgets.Num(); ++Index)
		{
			if (static_cast<int64>(Places[Index].Location) == Location)
			{
				TargetWidget = DollWidgets[Index];
			}
		}
	}
	else if (Target.Equals(TEXT("portrait"), ESearchCase::IgnoreCase))
	{
		// #1944, #2914: the doll's figure (its verdict is a mark on it).
		TargetWidget = IsPortraitShown() ? DollFigure.Get() : nullptr;
	}
	else if (Target.Equals(TEXT("empty"), ESearchCase::IgnoreCase))
	{
		TargetWidget = ActiveEmptyCells > 0 ? EmptyCellPool[0].Get() : nullptr;
	}
	else if (Target.Equals(TEXT("pack_slot"), ESearchCase::IgnoreCase))
	{
		TargetWidget = ActiveEmptySlotCount > 0 ? EmptyPackSlots[0].Get() : nullptr;
	}
	else
	{
		const int64 TargetIid = static_cast<int64>(FCString::Strtoui64(*Target, nullptr, 0));
		for (int32 Index = 0; TargetIid > 0 && Index < ActivePackCount && Index < PackSlots.Num(); ++Index)
		{
			if (PackSlots[Index] != nullptr && PackSlots[Index]->GetPayload().Id == TargetIid)
			{
				TargetWidget = PackSlots[Index];
			}
		}
		for (const UAcInventoryItemWidget* Widget : ItemWidgets)
		{
			if (TargetWidget == nullptr && TargetIid > 0 && Widget != nullptr && Widget->GetItemIid() == TargetIid)
			{
				TargetWidget = Widget;
				Across = bTrailing ? 0.75 : 0.25;
			}
		}
	}
	if (TargetWidget == nullptr || TargetWidget->GetCachedGeometry().GetLocalSize().X <= 0.0)
	{
		return FString();
	}
	PreviewDropAt(Operation, PointIn(*TargetWidget, Across));
	// What shows now: on the slot the verdict landed on, if any.
	const UEnum* Feedback = StaticEnum<EAcUiItemSlotDrop>();
	EAcUiItemSlotDrop Shown = DropPreviewSlot != nullptr ? DropPreviewSlot->GetDropFeedback()
		: DollHoverIndex != INDEX_NONE ? DollHoverFeedback
		: DollFigure != nullptr ? DollFigure->GetShownVerdict() : EAcUiItemSlotDrop::None;
	for (const UAcInventoryItemWidget* Widget : ItemWidgets)
	{
		if (Shown == EAcUiItemSlotDrop::None && Widget != nullptr && Widget->GetTile() != nullptr)
		{
			Shown = Widget->GetTile()->GetDropFeedback();
		}
	}
	FString Name = Feedback != nullptr ? Feedback->GetNameStringByValue(static_cast<int64>(Shown)) : FString();
	// InsertBefore -> insert_before, and the rest lower case.
	FString Snake;
	for (int32 Index = 0; Index < Name.Len(); ++Index)
	{
		if (Index > 0 && FChar::IsUpper(Name[Index]))
		{
			Snake.AppendChar(TEXT('_'));
		}
		Snake.AppendChar(FChar::ToLower(Name[Index]));
	}
	return Snake;
}

void UAcInventoryWidget::ClearDropPreviewForTooling()
{
	ClearItemDropPreviews();
	EndDollDragFeedback();
	if (UAcExternalContainerWidget* Loot = Domain != nullptr ? Domain->GetExternalContainerWidget() : nullptr)
	{
		Loot->ClearDropPreview();
	}
	if (UAcVendorWidget* Vendor = Domain ? Domain->GetVendorWidget() : nullptr)
	{
		Vendor->ClearDropPreview();
	}
	if (UAcCraftingWidget* Crafting = FindCraftingWindow())
	{
		Crafting->ClearDropPreview();
	}
	if (UAcHousingContextWidget* Housing = FindHousingWindow())
	{
		Housing->ClearDropPreview();
	}
}

UAcHousingContextWidget* UAcInventoryWidget::FindHousingWindow() const
{
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcHousingDomain* Housing = Bridge ? Bridge->GetHousingDomain() : nullptr;
	return Housing ? Housing->GetContextWidget() : nullptr;
}

UAcCraftingWidget* UAcInventoryWidget::FindCraftingWindow() const
{
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Bridge = World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcCraftingDomain* Crafting = Bridge != nullptr ? Bridge->GetCraftingDomain() : nullptr;
	return Crafting != nullptr ? Crafting->GetWidget() : nullptr;
}

int32 UAcInventoryWidget::SetIconSizeForTooling(int32 Index)
{
	if (Domain != nullptr)
	{
		ToolingIconSize = 0;
		Domain->SetToolingItemIconSize(Index);
	}
	else
	{
		ToolingIconSize = Index >= 0 && Index < UE_ARRAY_COUNT(InvParts::IconSteps) ? InvParts::IconSteps[Index] : 0;
	}
	ApplyViewPreferences();
	RebuildItems();
	return CurrentIconSize;
}

#undef LOCTEXT_NAMESPACE
