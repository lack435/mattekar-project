#include "AcActionBarSlotWidget.h"

#include "AcActionBar.h"
#include "AcActionBarDomain.h"
#include "AcActionBarMetrics.h"
#include "AcActionBarSpellDrop.h"
#include "AcSpellDragOperation.h"
#include "AcTooltipWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Components/SizeBox.h"
#include "InputCoreTypes.h"

void UAcActionBarSlotWidget::InitializeSlot(UAcActionBarWidget* InOwner, int32 InSlotIndex)
{
	ActionBarOwner = InOwner;
	SlotIndex = InSlotIndex;
}

void UAcActionBarSlotWidget::NativeConstruct()
{
	Super::NativeConstruct();
	if (Tile)
	{
		Tile->OnSlotClicked().RemoveAll(this);
		Tile->OnSlotDoubleClicked().RemoveAll(this);
		Tile->OnSlotClicked().AddUObject(this, &UAcActionBarSlotWidget::HandleTileClicked);
		Tile->OnSlotDoubleClicked().AddUObject(this, &UAcActionBarSlotWidget::HandleTileDoubleClicked);
		// ADR 0035 P1: a slot's spell drags along the bar (a reorder) or off it (a removal). The tile is
		// built in this widget's tree, so the drag is this widget's and its cancellation reaches it. #3209: the
		// endowment is the wielded caster's, not a favorite, so it never drags.
		Tile->SetDragProvider(IsEndowmentSlot() ? FAcUiItemSlotDragProvider()
			: FAcUiItemSlotDragProvider::CreateUObject(this, &UAcActionBarSlotWidget::HandleTileDrag));
	}
	ApplyToTile();
}

void UAcActionBarSlotWidget::NativeDestruct()
{
	if (Tile)
	{
		Tile->OnSlotClicked().RemoveAll(this);
		Tile->OnSlotDoubleClicked().RemoveAll(this);
		Tile->SetDragProvider(FAcUiItemSlotDragProvider());
	}
	// #2590 PR5: the owner is kept. A slot is constructed again whenever its bar is (re-presented, lifted), and
	// InitializeSlot runs once, so a slot that dropped it here never clicked, cast or dragged again.
	Super::NativeDestruct();
}

void UAcActionBarSlotWidget::ApplySpell(const FAcUiActionBarSpell& Spell, bool bSelected,
	const FAcUiItemArt& Art)
{
	DisplayedSpell = Spell;
	bDisplayedSelected = bSelected;
	DisplayedArt = Art;
	ApplyToTile();
}

void UAcActionBarSlotWidget::ApplyEndowment(const FAcUiActionBarSpell& Spell, const FString& ItemName, bool bSelected,
	const FAcUiItemArt& Art)
{
	EndowmentItemName = ItemName;
	ApplySpell(Spell, bSelected, Art);
}

void UAcActionBarSlotWidget::SetHotkeyLabel(const FText& Label)
{
	HotkeyLabel = Label;
	if (Tile)
	{
		Tile->SetKeyLabel(HotkeyLabel);
	}
}

void UAcActionBarSlotWidget::ApplyToTile()
{
	if (!Tile)
	{
		return;
	}
	Tile->SetKeyLabel(HotkeyLabel);
	FAcUiPayload Payload;
	Payload.Key = TEXT("Spell");
	Payload.Id = DisplayedSpell.SpellId;
	Payload.Aux = SlotIndex;
	Tile->SetPayload(Payload);
	if (DisplayedSpell.SpellId <= 0)
	{
		Tile->ClearArt();
		Tile->SetSelected(false);
		UAcTooltipWidget::Apply(Tile, FText::GetEmpty());
		return;
	}
	// Retail's composed icon (#2334): the scarab level's bubble, the filled icon and the corner mark. The
	// art fills the tile, as an Inventory item's does (#2335).
	Tile->SetArt(DisplayedArt);
	Tile->SetSelected(bDisplayedSelected);
	const bool bCooldown = DisplayedSpell.bCooldownActive && DisplayedSpell.CooldownDuration > 0.0f &&
		DisplayedSpell.CooldownRemaining > 0.0f;
	Tile->SetCooldown(bCooldown ? DisplayedSpell.CooldownRemaining / DisplayedSpell.CooldownDuration : 0.0f,
		bCooldown ? DisplayedSpell.CooldownRemaining : 0.0f);
	FString Details = FString::Printf(TEXT("%s\nMana: %d"), *DisplayedSpell.Name, DisplayedSpell.BaseMana);
	if (IsEndowmentSlot())
	{
		// #3209: retail's endowment tooltip names the spell and the item that casts it.
		Details = EndowmentItemName.IsEmpty()
			? FString::Printf(TEXT("%s\nCast by the item you wield"), *DisplayedSpell.Name)
			: FString::Printf(TEXT("%s\nCast by your %s"), *DisplayedSpell.Name, *EndowmentItemName);
	}
	if (DisplayedSpell.bSelfTargeted)
	{
		// P4-3 (#2216): the "*" mark on the tile is this line now.
		Details += TEXT("\nCast on yourself");
	}
	if (!DisplayedSpell.Description.IsEmpty())
	{
		Details += TEXT("\n") + DisplayedSpell.Description;
	}
	UAcTooltipWidget::Apply(Tile, FText::FromString(Details));
}

UAcSpellDragOperation* UAcActionBarSlotWidget::MakeSpellDrag()
{
	if (DisplayedSpell.SpellId <= 0 || ActionBarOwner == nullptr || IsEndowmentSlot())
	{
		return nullptr;
	}
	UAcSpellDragOperation* Drag = AcSpellDrag::MakeOperation(*this, GetWorld(), DisplayedSpell.SpellId,
		DisplayedSpell.IconId, DisplayedSpell.IconPowerLevel, DisplayedSpell.Name, DisplayedArt);
	Drag->Source = EAcSpellDragSource::ActionBar;
	Drag->SourceTab = ActionBarOwner->GetShownActiveTab();
	Drag->SourceIndex = SlotIndex;
	return Drag;
}

UDragDropOperation* UAcActionBarSlotWidget::HandleTileDrag(UAcUiItemSlot& DraggedTile, const FPointerEvent& Event)
{
	(void)DraggedTile;
	(void)Event;
	return MakeSpellDrag();
}

void UAcActionBarSlotWidget::NativeOnDragCancelled(const FDragDropEvent& InDragDropEvent,
	UDragDropOperation* InOperation)
{
	// Escape ends a drag through an empty pointer event (no button); a release carries the left button.
	if (const UAcSpellDragOperation* Drag = Cast<UAcSpellDragOperation>(InOperation))
	{
		HandleSpellDragEnded(*Drag, InDragDropEvent.GetEffectingButton() == EKeys::LeftMouseButton);
	}
	Super::NativeOnDragCancelled(InDragDropEvent, InOperation);
}

bool UAcActionBarSlotWidget::HandleSpellDragEnded(const UAcSpellDragOperation& Drag, bool bReleased)
{
	if (!bReleased || Drag.bDropHandled || Drag.Source != EAcSpellDragSource::ActionBar ||
		Drag.SourceIndex != SlotIndex || Drag.SpellId <= 0 || Drag.SpellId != DisplayedSpell.SpellId ||
		ActionBarOwner == nullptr || ActionBarOwner->GetShownActiveTab() != Drag.SourceTab)
	{
		return false;
	}
	UAcActionBarDomain* Domain = ActionBarOwner->GetActionBarDomain();
	if (Domain == nullptr)
	{
		return false;
	}
	// #2590: in the split view the tab this window shows, which may not be retail's open tab.
	if (ActionBarOwner->RequestRemoveSpell(Drag.SpellId))
	{
		return true;
	}
	// Refused before anything was sent (an edit pending, no game): the spell stays, so say why.
	const FAcUiActionBarState Empty;
	const FAcUiActionBarState* Bar = Domain->GetActionBarState();
	Domain->PostFavoriteRefusal(AcActionBarSpellDropRefusal(Bar != nullptr ? *Bar : Empty,
		Domain->IsFavoriteEditPending(), 1));
	return false;
}

void UAcActionBarSlotWidget::HandleTileClicked(UAcUiItemSlot& ClickedTile, const FAcUiPayload& Payload)
{
	(void)ClickedTile;
	(void)Payload;
	if (ActionBarOwner != nullptr && IsEndowmentSlot())
	{
		ActionBarOwner->SelectEndowment();
	}
	else if (ActionBarOwner != nullptr)
	{
		ActionBarOwner->SelectSlot(SlotIndex);
	}
}

void UAcActionBarSlotWidget::HandleTileDoubleClicked(UAcUiItemSlot& ClickedTile, const FAcUiPayload& Payload)
{
	(void)ClickedTile;
	(void)Payload;
	if (ActionBarOwner != nullptr && DisplayedSpell.SpellId > 0 && IsEndowmentSlot())
	{
		ActionBarOwner->CastEndowment();
	}
	else if (ActionBarOwner != nullptr && DisplayedSpell.SpellId > 0)
	{
		ActionBarOwner->CastSlot(SlotIndex);
	}
}

TSharedRef<SWidget> UAcActionBarSlotWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		USizeBox* Root = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("SlotSize"));
		Root->SetWidthOverride(AcActionBarMetrics::SlotSize);
		Root->SetHeightOverride(AcActionBarMetrics::SlotSize);
		WidgetTree->RootWidget = Root;
		// The kit's item slot, built in this widget's own tree (its drag's source is this widget). The bar draws
		// the insertion marker over its grid (#2528 S2), so the slot is the tile alone.
		Tile = WidgetTree->ConstructWidget<UAcUiItemSlot>(UAcUiItemSlot::StaticClass(), TEXT("Slot"));
		Tile->SetTileSize(static_cast<int32>(AcActionBarMetrics::SlotSize));
		Tile->SetArtInset(AcActionBarMetrics::ArtInset);
		Root->AddChild(Tile);
	}
	return Super::RebuildWidget();
}
