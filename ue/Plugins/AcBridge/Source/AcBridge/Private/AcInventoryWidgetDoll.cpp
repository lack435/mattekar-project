// ADR 0046 P3-20c: the Inventory's paper doll (ADR 0017 s12). A collapsible band above the grid (it
// replaced the Equipment tab) shows retail's places where retail's paper doll puts them: the head at the
// top, the feet at the bottom, the arms and legs either side of the body, jewellery down the sides and
// the weapon, shield and ammunition along the bottom. Each place is a kit item slot holding what is worn
// there (a multi-region item shows, and is selected, in every place it covers); an empty place shows
// retail's slot-type underlay. A drop on a place equips the item there (retail's doll drop, one
// EQUIP_SLOT request; an occupied weapon or jewellery place swaps); what cannot go there is refused
// without asking the game, and the footer says why. A sigil place shows only once its aetheria bit is
// known and set, as retail's does; one still holding a sigil stays shown, locked, with a warning. No
// place is hidden or refused by heritage (retail's doll never does; the server decides). While an owned
// item's drag runs, every place that would take it shows Legal. #2914: as on retail's doll, the figure stands among
// the places (AcInventoryWidgetPortrait.cpp) and the nine armour places show only with the doll's Slots option.

#include "AcInventoryWidget.h"
#include "AcBridgeLog.h"
#include "AcExternalInventoryDragOperation.h"
#include "AcInventoryDomain.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryItemWidget.h"
#include "AcInventoryPackDragOperation.h"
#include "AcServerFeatures.h"
#include "AcShellGamepad.h"
#include "AcTooltipWidget.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiSection.h"

#include "AcInventoryWidgetParts.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/SizeBox.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

#define LOCTEXT_NAMESPACE "MattekarInventory"

using AcInventoryHelpers::DollSlots;
using AcInventoryHelpers::FDollSlot;

/** Armour, clothing and the cloak: what retail's drop on the doll's figure wears (AutoWear). */
static constexpr int64 DollWearableLocations = 0x08007FFF;
/**
 * The armour places the figure stands in for (head, chest, abdomen, upper and lower arms, hands, upper and lower
 * legs, feet): retail's doll shows them only with its Slots option (gmPaperDollUI ListenToElementMessage).
 */
static constexpr uint32 DollFigurePlaceLocations = 0x00007F21u;

UWidget* UAcInventoryWidget::BuildDollBand()
{
	DollSection = WidgetTree->ConstructWidget<UAcUiSection>(UAcUiSection::StaticClass(), TEXT("InventoryEquipment"));
	DollSection->SetTitle(LOCTEXT("EquipmentBand", "Equipment"));
	FAcUiPayload Payload;
	Payload.Key = TEXT("equipment_open");
	DollSection->SetPayload(Payload);
	DollSection->OnSectionExpansionChanged().AddUObject(this, &UAcInventoryWidget::HandleDollExpansionChanged);
	UVerticalBox* Body = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("InventoryDollBody"));
	DollSection->AddChild(Body);
	// The band's ground: a fixed canvas as big as retail's doll (its top-left is retail's), centred in the band, the
	// figure standing on it among the places.
	const FIntPoint BandSize = AcInventoryHelpers::DollBandSize();
	USizeBox* Ground = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("InventoryDollGround"));
	Ground->SetWidthOverride(static_cast<float>(BandSize.X));
	Ground->SetHeightOverride(static_cast<float>(BandSize.Y));
	DollCanvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("InventoryDollCanvas"));
	Ground->AddChild(DollCanvas);
	if (UVerticalBoxSlot* GroundSlot = Body->AddChildToVerticalBox(Ground))
	{
		// No gap of its own: the section's rule and content gap already set the band off (#2532), and the
		// minimum window keeps its grid row. Centred in the band, as the figure stands in it now (#2914).
		GroundSlot->SetHorizontalAlignment(HAlign_Center);
	}
	// #1944, #2914: the figure first, so every place stands over it, and the Slots option under it.
	BuildDollFigure();
	const TArray<FDollSlot>& Places = DollSlots();
	DollWidgets.Reset();
	const float Cell = static_cast<float>(AcInventoryWidgetParts::PackSlotSize);
	for (int32 Index = 0; Index < Places.Num(); ++Index)
	{
		UAcInventoryItemWidget* Place = CreateWidget<UAcInventoryItemWidget>(this, UAcInventoryItemWidget::StaticClass(),
			*FString::Printf(TEXT("InventoryDoll%s"), Places[Index].Name));
		Place->InitializeDollSlot(this, Index, FAcUiInventoryItem(), Places[Index].Label, false);
		// A sigil place shows once its aetheria bit is known to be set (RebuildDoll).
		Place->SetVisibility(Places[Index].AetheriaBit != 0u ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
		DollWidgets.Add(Place);
		if (UCanvasPanelSlot* PlaceSlot = DollCanvas->AddChildToCanvas(Place))
		{
			PlaceSlot->SetAutoSize(false);
			PlaceSlot->SetPosition(FVector2D(Places[Index].Cell));
			PlaceSlot->SetSize(FVector2D(Cell, Cell));
		}
	}
	DollLegal.Init(false, Places.Num());
	return DollSection;
}

void UAcInventoryWidget::RebuildDoll()
{
	if (DollCanvas == nullptr || BoundModel == nullptr)
	{
		return;
	}
	const TArray<FDollSlot>& Places = DollSlots();
	const TArray<FAcUiInventoryItem> Worn = BoundModel->GetEquippedItems();
	for (int32 Index = 0; Index < Places.Num() && Index < DollWidgets.Num(); ++Index)
	{
		FAcUiInventoryItem Shown;
		for (const FAcUiInventoryItem& Item : Worn)
		{
			if ((static_cast<uint32>(Item.CurrentWieldLocation) & Places[Index].Shows) != 0u)
			{
				Shown = Item;
				break;
			}
		}
		if (UAcInventoryItemWidget* Place = DollWidgets[Index])
		{
			const bool bLocked = IsDollSlotLocked(Index);
			Place->InitializeDollSlot(this, Index, Shown, DollSlotTooltip(Index), bLocked);
			// Retail hides a sigil place until its unlock; a sigil still worn there stays in sight. An armour place
			// shows only with the Slots option: otherwise the figure stands where it would be.
			const bool bFigurePlace = (Places[Index].Location & DollFigurePlaceLocations) == Places[Index].Location;
			Place->SetVisibility((bLocked && Shown.Iid == 0) || (bFigurePlace && !AreDollSlotsShown())
				? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
		}
	}
	// #2682: a worn item on the sell list (a drag from the doll stages it) shows the mark here too.
	ApplySellStagedMarks();
	// A running owned item's drag: its Legal places, and the verdict under the pointer, follow what is worn
	// now. Any other drag over a place (a loot item's) is refused whatever is worn, so its verdict stands.
	if (DollDragOperation != nullptr)
	{
		BeginDollDragFeedback(DollDragOperation);
	}
	else
	{
		PaintDollFeedback();
	}
}

bool UAcInventoryWidget::IsEquipmentOpen() const
{
	return ToolingEquipmentOpen.IsSet() ? ToolingEquipmentOpen.GetValue()
		: Domain == nullptr || Domain->IsEquipmentOpen();
}

bool UAcInventoryWidget::SetEquipmentOpenForTooling(TOptional<bool> bOpen)
{
	ToolingEquipmentOpen = bOpen;
	if (DollSection != nullptr)
	{
		DollSection->SetExpanded(IsEquipmentOpen());
	}
	LastMeasuredOverhead = 0.0f;
	UnmeasuredMinFloor = 0.0f;
	RequestLayoutSettle();
	return IsEquipmentOpen();
}

void UAcInventoryWidget::HandleDollExpansionChanged(UAcUiSection& Section, bool bExpanded, const FAcUiPayload& Payload)
{
	(void)Section;
	(void)Payload;
	// The player's own choice, kept per character.
	ToolingEquipmentOpen.Reset();
	if (Domain != nullptr)
	{
		Domain->SetEquipmentOpen(bExpanded);
	}
	LastMeasuredOverhead = 0.0f;
	UnmeasuredMinFloor = 0.0f;
	RequestLayoutSettle();
}

bool UAcInventoryWidget::IsDollSlotLocked(int32 DollIndex) const
{
	// Unknown (an older bridge, a snapshot still arriving) is locked too: retail's doll starts with every
	// sigil place hidden and shows one only once its bit is set.
	if (!DollSlots().IsValidIndex(DollIndex))
	{
		return false;
	}
	const FDollSlot& Place = DollSlots()[DollIndex];
	return !AcServerFeatures::IsEquipLocationSupported(*this, Place.Location) || (Place.AetheriaBit != 0u &&
		(BoundModel == nullptr || !BoundModel->IsAetheriaKnown() ||
			(static_cast<uint32>(BoundModel->GetAetheriaBitfield()) & Place.AetheriaBit) == 0u));
}

FText UAcInventoryWidget::DollSlotTooltip(int32 DollIndex) const
{
	if (!DollSlots().IsValidIndex(DollIndex))
	{
		return FText::GetEmpty();
	}
	const FDollSlot& Place = DollSlots()[DollIndex];
	if (Place.AetheriaBit != 0u)
	{
		// Retail's empty sigil tooltips (a locked place is hidden while empty; one still holding a sigil
		// shows the sigil's own tooltip with a warning: BuildDollTooltip).
		const FText Hint = Place.AetheriaBit == 1u
			? AcShellGamepad::ForDevice(LOCTEXT("DollSigilBlueHint", "Drag a blue aetheria sigil here to activate it."),
				LOCTEXT("DollSigilBlueHintPad", "Move a blue aetheria sigil here to activate it."))
			: Place.AetheriaBit == 2u
			? AcShellGamepad::ForDevice(LOCTEXT("DollSigilYellowHint", "Drag a yellow aetheria sigil here to activate it."),
				LOCTEXT("DollSigilYellowHintPad", "Move a yellow aetheria sigil here to activate it."))
			: AcShellGamepad::ForDevice(LOCTEXT("DollSigilRedHint", "Drag a red aetheria sigil here to activate it."),
				LOCTEXT("DollSigilRedHintPad", "Move a red aetheria sigil here to activate it."));
		return FText::Format(LOCTEXT("DollSigilTooltip", "{0}\n{1}"), Place.Label, Hint);
	}
	if (Place.bCorePlated && BoundModel != nullptr && BoundModel->GetHeritage() == EAcHeritageGroup::GearKnight)
	{
		// The server's rule for Gear Knights (a hint: its switches decide, and it gives the refusal).
		return FText::Format(LOCTEXT("DollCorePlatedTooltip",
			"{0}\nGear Knights wear only core-plated armor and clothing."), Place.Label);
	}
	return Place.Label;
}

FAcUiRichTooltipContent UAcInventoryWidget::BuildDollTooltip(int32 DollIndex, int64 Iid) const
{
	// A sigil still worn in a place its unlock no longer opens (after enlightenment) says so.
	return BuildItemTooltip(Iid, UAcTooltipWidget::IsFullDetailHeld(), IsDollSlotLocked(DollIndex)
		? LOCTEXT("DollSigilLockedWorn", "This sigil slot is locked.") : FText::GetEmpty());
}

bool UAcInventoryWidget::IsOneOwnedItem(const UDragDropOperation* Operation, FAcUiInventoryItem& OutItem) const
{
	const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation);
	return Drag != nullptr && Drag->SourceIids.Num() == 1 && BoundModel != nullptr &&
		BoundModel->FindItem(Drag->SourceIids[0], OutItem);
}

bool UAcInventoryWidget::IsDollSlotLegal(const FAcUiInventoryItem& Item, int32 DollIndex) const
{
	if (BoundModel == nullptr || !DollSlots().IsValidIndex(DollIndex) || IsDollSlotLocked(DollIndex))
	{
		return false;
	}
	const FDollSlot& Place = DollSlots()[DollIndex];
	if (!UAcInventoryDomain::CanEquipToSlot(Item, Place.Location) ||
		(Item.bWielded && (static_cast<uint32>(Item.CurrentWieldLocation) & Place.Shows) != 0u))
	{
		return false;
	}
	// Armour or clothing over a worn piece is refused (retail's AutoWearIsLegal); the server decides the rest.
	return AcInventoryHelpers::EquipBlockerName(*BoundModel, Item.Iid).IsEmpty();
}

EAcUiItemSlotDrop UAcInventoryWidget::DollSlotFeedback(const UDragDropOperation* Operation, int32 DollIndex) const
{
	FAcUiInventoryItem Item;
	if (IsOneOwnedItem(Operation, Item) && DollSlots().IsValidIndex(DollIndex))
	{
		// Its own place: the drop leaves it where it is.
		if (Item.bWielded && (static_cast<uint32>(Item.CurrentWieldLocation) & DollSlots()[DollIndex].Shows) != 0u)
		{
			return EAcUiItemSlotDrop::None;
		}
		return IsDollSlotLegal(Item, DollIndex) ? EAcUiItemSlotDrop::Accept : EAcUiItemSlotDrop::Reject;
	}
	// Several items, or a loot item: one owned item at a time goes on the doll.
	return Cast<UAcInventoryDragOperation>(Operation) != nullptr || Cast<UAcExternalInventoryDragOperation>(Operation) != nullptr
		? EAcUiItemSlotDrop::Reject : EAcUiItemSlotDrop::None;
}

void UAcInventoryWidget::BeginDollDragFeedback(UDragDropOperation* Operation)
{
	if (Operation == nullptr)
	{
		return;
	}
	if (DollDragOperation != Operation)
	{
		EndDollDragFeedback();
		DollDragOperation = Operation;
		Operation->OnDrop.AddUniqueDynamic(this, &UAcInventoryWidget::HandleDollDragFinished);
		Operation->OnDragCancelled.AddUniqueDynamic(this, &UAcInventoryWidget::HandleDollDragFinished);
	}
	DollLegal.Init(false, DollWidgets.Num());
	FAcUiInventoryItem Item;
	if (IsOneOwnedItem(Operation, Item) && !Item.bContainerSlot)
	{
		for (int32 Index = 0; Index < DollLegal.Num(); ++Index)
		{
			DollLegal[Index] = IsDollSlotLegal(Item, Index);
		}
	}
	if (DollHoverIndex != INDEX_NONE)
	{
		DollHoverFeedback = DollSlotFeedback(Operation, DollHoverIndex);
	}
	PaintDollFeedback();
}

void UAcInventoryWidget::EndDollDragFeedback()
{
	if (DollDragOperation != nullptr)
	{
		DollDragOperation->OnDrop.RemoveDynamic(this, &UAcInventoryWidget::HandleDollDragFinished);
		DollDragOperation->OnDragCancelled.RemoveDynamic(this, &UAcInventoryWidget::HandleDollDragFinished);
		DollDragOperation = nullptr;
	}
	DollLegal.Init(false, DollWidgets.Num());
	DollHoverIndex = INDEX_NONE;
	DollHoverFeedback = EAcUiItemSlotDrop::None;
	PaintDollFeedback();
}

void UAcInventoryWidget::HandleDollDragFinished(UDragDropOperation* Operation)
{
	if (Operation == DollDragOperation)
	{
		EndDollDragFeedback();
	}
}

void UAcInventoryWidget::PaintDollFeedback()
{
	for (int32 Index = 0; Index < DollWidgets.Num(); ++Index)
	{
		UAcUiItemSlot* Tile = DollWidgets[Index] != nullptr ? DollWidgets[Index]->GetTile() : nullptr;
		if (Tile != nullptr)
		{
			const EAcUiItemSlotDrop Feedback = Index == DollHoverIndex ? DollHoverFeedback
				: DollLegal.IsValidIndex(Index) && DollLegal[Index] ? EAcUiItemSlotDrop::Legal : EAcUiItemSlotDrop::None;
			Tile->SetDropFeedback(Feedback, DropVerdictArt(Feedback));
		}
	}
}

int32 UAcInventoryWidget::FindDollSlotAt(const FVector2D& ScreenPosition) const
{
	// A collapsed band, or a hidden sigil place, keeps its last geometry: only a shown place is under the pointer.
	if (DollSection == nullptr || DollCanvas == nullptr || !DollSection->IsVisible() || !DollSection->IsContentShown() ||
		!IsEffectivelyShown() || !DollCanvas->GetCachedGeometry().IsUnderLocation(ScreenPosition))
	{
		return INDEX_NONE;
	}
	for (int32 Index = 0; Index < DollWidgets.Num(); ++Index)
	{
		if (DollWidgets[Index] != nullptr && DollWidgets[Index]->IsVisible() &&
			DollWidgets[Index]->GetCachedGeometry().IsUnderLocation(ScreenPosition))
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

bool UAcInventoryWidget::IsOverDollBand(const FVector2D& ScreenPosition) const
{
	return DollSection != nullptr && DollSection->IsVisible() && IsEffectivelyShown() &&
		DollSection->GetCachedGeometry().IsUnderLocation(ScreenPosition);
}

bool UAcInventoryWidget::IsOverDollFigure(const FVector2D& ScreenPosition) const
{
	// Retail's figure is its drag mask alone: the ground between the places, and the doll with its Slots shown, is not.
	return IsOverPortrait(ScreenPosition);
}

bool UAcInventoryWidget::DropOnDollSlot(int32 DollIndex, UDragDropOperation* Operation)
{
	if (!DollSlots().IsValidIndex(DollIndex) || BoundModel == nullptr)
	{
		return false;
	}
	ClearItemDropPreviews();
	const FDollSlot& Place = DollSlots()[DollIndex];
	const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation);
	if (Cast<UAcExternalInventoryDragOperation>(Operation) != nullptr)
	{
		SetFooter(LOCTEXT("DollTakeFirst", "Take the item before you equip it."), EAcUiTone::Warning);
		return true;
	}
	if (Drag == nullptr)
	{
		return false;
	}
	if (Cast<UAcInventoryPackDragOperation>(Operation) != nullptr)
	{
		SetFooter(LOCTEXT("DollWrongPlace", "You can't put that item there."), EAcUiTone::Warning);
		return true;
	}
	if (Drag->SourceIids.Num() != 1)
	{
		SetFooter(LOCTEXT("DollOneAtATime", "Equip one item at a time."), EAcUiTone::Warning);
		return true;
	}
	FAcUiInventoryItem Item;
	if (!BoundModel->FindItem(Drag->SourceIids[0], Item))
	{
		SetFooter(LOCTEXT("DollNotOwned", "You no longer have that item."), EAcUiTone::Warning);
		return true;
	}
	if (Item.bWielded && (static_cast<uint32>(Item.CurrentWieldLocation) & Place.Shows) != 0u)
	{
		// Its own place: it stays.
		return true;
	}
	FText Refusal;
	if (IsDollSlotLocked(DollIndex))
	{
		// Never asked of the game: retail hides a locked sigil place.
		Refusal = LOCTEXT("DollSigilLocked", "That sigil slot is locked.");
	}
	else if (!UAcInventoryDomain::CanEquipToSlot(Item, Place.Location))
	{
		Refusal = LOCTEXT("DollWrongPlace", "You can't put that item there.");
	}
	else
	{
		const FString Blocker = AcInventoryHelpers::EquipBlockerName(*BoundModel, Item.Iid);
		if (!Blocker.IsEmpty())
		{
			Refusal = FText::Format(NSLOCTEXT("MattekarInventory", "EquipBlocked", "Couldn't equip that: remove your {0} first."),
				FText::FromString(Blocker));
		}
	}
	const bool bSent = Refusal.IsEmpty() && Domain != nullptr && BoundModel->IsComplete() &&
		Domain->EquipItemToSlot(Item.Iid, Place.Location);
	UE_LOG(LogAcInventory, Log, TEXT("Inventory drag: doll place %s source=0x%08X location=0x%08X sent=%s"),
		Place.Name, static_cast<uint32>(Item.Iid), Place.Location, bSent ? TEXT("true") : TEXT("false"));
	if (!bSent)
	{
		SetFooter(!Refusal.IsEmpty() ? Refusal : LOCTEXT("DollEquipUnavailable", "That item can't be equipped right now."),
			EAcUiTone::Warning);
	}
	// A request it sent fades its item until it lands.
	RefreshSelectionPresentation();
	return true;
}

bool UAcInventoryWidget::DropOnDollLocation(UDragDropOperation* Operation, int64 Location)
{
	const TArray<FDollSlot>& Places = DollSlots();
	for (int32 Index = 0; Index < Places.Num(); ++Index)
	{
		// Compared whole: a value past 32 bits names no place (never a narrowed one).
		if (static_cast<int64>(Places[Index].Location) == Location)
		{
			return DropOnDollSlot(Index, Operation);
		}
	}
	return false;
}

/**
 * What a drop of Operation on the figure does (retail's drop on the figure): Accept
 * wears one owned, unworn piece of armour or clothing where it goes (OutItem); None leaves a worn item worn
 * (or it is no item drag at all); Reject refuses anything else, with the footer's reason in OutRefusal.
 */
static EAcUiItemSlotDrop JudgeDollFigureDrop(const UAcUiInventoryModel* Model, const UDragDropOperation* Operation,
	FAcUiInventoryItem& OutItem, FText& OutRefusal)
{
	OutRefusal = FText::GetEmpty();
	if (Cast<UAcExternalInventoryDragOperation>(Operation) != nullptr)
	{
		OutRefusal = LOCTEXT("DollTakeFirst", "Take the item before you equip it.");
		return EAcUiItemSlotDrop::Reject;
	}
	const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(Operation);
	if (Drag == nullptr || Model == nullptr)
	{
		return EAcUiItemSlotDrop::None;
	}
	if (Cast<UAcInventoryPackDragOperation>(Operation) != nullptr)
	{
		// A pack from the pack column (the main pack too) is never worn.
		OutRefusal = LOCTEXT("DollWrongPlace", "You can't put that item there.");
		return EAcUiItemSlotDrop::Reject;
	}
	if (Drag->SourceIids.Num() != 1)
	{
		OutRefusal = LOCTEXT("DollOneAtATime", "Equip one item at a time.");
		return EAcUiItemSlotDrop::Reject;
	}
	if (!Model->FindItem(Drag->SourceIids[0], OutItem) || OutItem.bWielded)
	{
		// A worn item dropped back on the doll stays worn.
		return EAcUiItemSlotDrop::None;
	}
	// Retail's drop on the figure wears armour and clothing where it goes (AutoWear); nothing else goes there.
	if (OutItem.bContainerSlot || (OutItem.ValidWieldLocations & DollWearableLocations) == 0)
	{
		OutRefusal = LOCTEXT("DollWrongPlace", "You can't put that item there.");
		return EAcUiItemSlotDrop::Reject;
	}
	const FString Blocker = AcInventoryHelpers::EquipBlockerName(*Model, OutItem.Iid);
	if (!Blocker.IsEmpty())
	{
		OutRefusal = FText::Format(NSLOCTEXT("MattekarInventory", "EquipBlocked", "Couldn't equip that: remove your {0} first."),
			FText::FromString(Blocker));
		return EAcUiItemSlotDrop::Reject;
	}
	return EAcUiItemSlotDrop::Accept;
}

EAcUiItemSlotDrop UAcInventoryWidget::DollFigureDropVerdict(const UDragDropOperation* Operation) const
{
	FAcUiInventoryItem Item;
	FText Refusal;
	return JudgeDollFigureDrop(BoundModel, Operation, Item, Refusal);
}

bool UAcInventoryWidget::DropOnDollBand(UDragDropOperation* Operation, const FVector2D& ScreenPosition)
{
	if (IsOverDollFigure(ScreenPosition))
	{
		return DropOnDollFigure(Operation);
	}
	ClearItemDropPreviews();
	// Between the places, or the doll with its Slots shown, an item drag ends on the band.
	return Cast<UAcInventoryDragOperation>(Operation) != nullptr ||
		Cast<UAcExternalInventoryDragOperation>(Operation) != nullptr;
}

bool UAcInventoryWidget::DropOnDollFigure(UDragDropOperation* Operation)
{
	ClearItemDropPreviews();
	FAcUiInventoryItem Item;
	FText Refusal;
	const EAcUiItemSlotDrop Verdict = JudgeDollFigureDrop(BoundModel, Operation, Item, Refusal);
	if (Verdict == EAcUiItemSlotDrop::None)
	{
		// Not an item drag (the window's ground takes it), or a worn item that stays worn.
		return Cast<UAcInventoryDragOperation>(Operation) != nullptr && BoundModel != nullptr;
	}
	if (Verdict == EAcUiItemSlotDrop::Reject && Item.Iid == 0)
	{
		// A loot item or several items: refused before any one item is looked at.
		SetFooter(Refusal, EAcUiTone::Warning);
		return true;
	}
	const bool bSent = Verdict == EAcUiItemSlotDrop::Accept && Domain != nullptr && BoundModel->IsComplete() &&
		Domain->EquipItemAutomatic(Item.Iid);
	UE_LOG(LogAcInventory, Log, TEXT("Inventory drag: doll figure source=0x%08X sent=%s"), static_cast<uint32>(Item.Iid),
		bSent ? TEXT("true") : TEXT("false"));
	if (!bSent)
	{
		SetFooter(!Refusal.IsEmpty() ? Refusal : LOCTEXT("DollEquipUnavailable", "That item can't be equipped right now."),
			EAcUiTone::Warning);
	}
	RefreshSelectionPresentation();
	return true;
}

#undef LOCTEXT_NAMESPACE
