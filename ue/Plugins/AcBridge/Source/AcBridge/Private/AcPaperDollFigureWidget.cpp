#include "AcPaperDollFigureWidget.h"

#include "AcHudPanel.h"
#include "AcInventoryDomain.h"
#include "AcInventoryDragOperation.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryWidget.h"
#include "AcPaperDollPortraitDomain.h"
#include "AcShellGamepad.h"
#include "AcTargetedUseDomain.h"
#include "AcTooltipWidget.h"
#include "AcUiInventoryModel.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Engine/Texture2D.h"
#include "InputCoreTypes.h"
#include "Materials/MaterialInterface.h"

#define LOCTEXT_NAMESPACE "MattekarInventory"

/** Retail's accept ring or reject slash over the figure (gmPaperDollUI's Paperdoll_Icon_DragAccept, 32 px). */
static constexpr float GAcFigureMarkSize = 32.0f;
/** A lifted item's picture is a doll place's size (retail's 32 px art in its 36 cell). */
static constexpr int32 GAcFigureDragTileSize = 36;

TSharedRef<SWidget> UAcPaperDollFigureWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UOverlay* Layers = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("FigureLayers"));
		WidgetTree->RootWidget = Layers;
		// The figure on the page under it, no well or box (the stage's figure material composites it).
		FigureImage = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("FigureImage"));
		FigureImage->SetVisibility(ESlateVisibility::HitTestInvisible);
		FigureImage->SetRenderOpacity(0.0f);
		if (UOverlaySlot* FigureSlot = Layers->AddChildToOverlay(FigureImage))
		{
			FigureSlot->SetHorizontalAlignment(HAlign_Fill);
			FigureSlot->SetVerticalAlignment(VAlign_Fill);
		}
		USizeBox* MarkBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("FigureVerdictBox"));
		MarkBox->SetWidthOverride(GAcFigureMarkSize);
		MarkBox->SetHeightOverride(GAcFigureMarkSize);
		MarkBox->SetVisibility(ESlateVisibility::HitTestInvisible);
		VerdictImage = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("FigureVerdict"));
		VerdictImage->SetVisibility(ESlateVisibility::Collapsed);
		MarkBox->AddChild(VerdictImage);
		if (UOverlaySlot* MarkSlot = Layers->AddChildToOverlay(MarkBox))
		{
			MarkSlot->SetHorizontalAlignment(HAlign_Center);
			MarkSlot->SetVerticalAlignment(VAlign_Center);
		}
		// The worn item under the pointer, or retail's words for the figure.
		UAcTooltipWidget::ApplyRich(this, FAcUiRichTooltipProvider::CreateUObject(this, &UAcPaperDollFigureWidget::BuildTooltip));
	}
	return Super::RebuildWidget();
}

void UAcPaperDollFigureWidget::SetFigure(UMaterialInterface* Figure, UAcPaperDollPortraitDomain* InSource)
{
	Source = Figure != nullptr ? InSource : nullptr;
	if (FigureImage != nullptr)
	{
		FigureImage->SetBrushResourceObject(Figure);
		FigureImage->SetRenderOpacity(Figure != nullptr ? 1.0f : 0.0f);
	}
	if (Figure == nullptr)
	{
		SetHovered(0, 0u);
		PressedIid = 0;
	}
}

bool UAcPaperDollFigureWidget::HasFigure() const
{
	return Source.IsValid();
}

void UAcPaperDollFigureWidget::ShowVerdict(EAcUiItemSlotDrop Verdict, UTexture2D* Art)
{
	// Repainted only when it changes (a drag over the window asks on every move; the art may arrive mid-drag).
	if (VerdictImage == nullptr || (Verdict == ShownVerdict && Art == ShownArt.Get()))
	{
		return;
	}
	ShownVerdict = Verdict;
	ShownArt = Art;
	AcInventoryHelpers::ApplyDropVerdictMark(*VerdictImage, Verdict, Art);
}

FVector2D UAcPaperDollFigureWidget::GetPresentedSize() const
{
	const FGeometry& Geometry = GetCachedGeometry();
	return Geometry.GetLocalSize() * Geometry.Scale;
}

bool UAcPaperDollFigureWidget::HoverForTooling(const TOptional<FVector2D>& Uv, int64& OutIid, uint32& OutRegion)
{
	OutIid = 0;
	OutRegion = 0u;
	const UAcPaperDollPortraitDomain* Figure = Source.Get();
	if (Figure == nullptr)
	{
		return false;
	}
	if (Uv.IsSet())
	{
		OutIid = Figure->PickWornItem(Uv.GetValue(), OutRegion);
	}
	SetHovered(OutIid, OutRegion);
	return true;
}

int64 UAcPaperDollFigureWidget::PickAt(const FVector2D& ScreenPosition, uint32& OutRegion) const
{
	OutRegion = 0u;
	const UAcPaperDollPortraitDomain* Figure = Source.Get();
	const FGeometry& Geometry = GetCachedGeometry();
	const FVector2D Size = Geometry.GetLocalSize();
	if (Figure == nullptr || Size.X < 1.0 || Size.Y < 1.0)
	{
		return 0;
	}
	return Figure->PickWornItem(Geometry.AbsoluteToLocal(ScreenPosition) / Size, OutRegion);
}

void UAcPaperDollFigureWidget::SetHovered(int64 Iid, uint32 Region)
{
	if (Region != HoveredRegion)
	{
		HoveredRegion = Region;
		if (UAcPaperDollPortraitDomain* Figure = Source.Get())
		{
			Figure->SetHoveredRegion(Region);
		}
	}
	if (Iid == HoveredIid)
	{
		return;
	}
	// The item's details come with the appraisal the hover asks for, as a place's hover does (ADR 0046 P3-14b).
	if (Owner != nullptr && HoveredIid != 0)
	{
		Owner->NoteItemHovered(HoveredIid, false);
	}
	HoveredIid = Iid;
	if (Owner != nullptr && HoveredIid != 0)
	{
		Owner->NoteItemHovered(HoveredIid, true);
	}
}

FAcUiRichTooltipContent UAcPaperDollFigureWidget::BuildTooltip() const
{
	if (Owner != nullptr && HoveredIid != 0)
	{
		return Owner->BuildItemTooltip(HoveredIid, UAcTooltipWidget::IsFullDetailHeld());
	}
	// Retail's tooltip on its figure (gmPaperDollUI's PaperDollDragMask).
	FAcUiRichTooltipContent Content;
	Content.AddNote(AcShellGamepad::ForDevice(LOCTEXT("DollFigureTip", "Drag clothing and armor here to wear them."),
		LOCTEXT("DollFigureTipPad", "Move clothing and armor here to wear them.")), EAcUiTone::Normal);
	return Content;
}

bool UAcPaperDollFigureWidget::IsTargetModeArmed() const
{
	const UAcInventoryDomain* Domain = Owner != nullptr ? Owner->GetInventoryDomain() : nullptr;
	const UAcTargetedUseDomain* TargetedUse = Domain != nullptr ? Domain->GetTargetedUse() : nullptr;
	return TargetedUse != nullptr && TargetedUse->IsArmed();
}

FReply UAcPaperDollFigureWidget::NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	uint32 Region = 0u;
	const int64 Iid = PickAt(InMouseEvent.GetScreenSpacePosition(), Region);
	SetHovered(Iid, Region);
	return Super::NativeOnMouseMove(InGeometry, InMouseEvent);
}

void UAcPaperDollFigureWidget::NativeOnMouseLeave(const FPointerEvent& InMouseEvent)
{
	SetHovered(0, 0u);
	Super::NativeOnMouseLeave(InMouseEvent);
}

FReply UAcPaperDollFigureWidget::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton || !HasFigure() || Owner == nullptr)
	{
		return Super::NativeOnMouseButtonDown(InGeometry, InMouseEvent);
	}
	PressedIid = 0;
	if (IsTargetModeArmed())
	{
		// Retail's figure in target mode is the player (gmPaperDollUI ExecuteTargetModeForItem); the targeted use
		// domain took this press and picks the player on its release. Nothing is selected.
		return FReply::Handled();
	}
	uint32 Region = 0u;
	const int64 Iid = PickAt(InMouseEvent.GetScreenSpacePosition(), Region);
	if (Region == 0u)
	{
		// Between the figure's parts: nothing to pick.
		return FReply::Handled();
	}
	if (Iid != 0)
	{
		// The worn item there, chosen on its own as a place's is; a drag from here lifts it.
		Owner->SelectItem(Iid);
		PressedIid = Iid;
		return FReply::Handled().DetectDrag(TakeWidget(), EKeys::LeftMouseButton);
	}
	// Nothing worn there: retail's figure answers with the player.
	if (UAcPaperDollPortraitDomain* Figure = Source.Get())
	{
		Figure->SelectPlayer(false);
		if (const UAcUiInventoryModel* Model = Owner->GetBoundModel())
		{
			Figure->FlashSelection(Model->GetPlayerIid());
		}
	}
	return FReply::Handled();
}

FReply UAcPaperDollFigureWidget::NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton || !HasFigure() || Owner == nullptr)
	{
		return Super::NativeOnMouseButtonDoubleClick(InGeometry, InMouseEvent);
	}
	// The second click of a target mode pick belongs to the pick.
	const UAcInventoryDomain* Domain = Owner->GetInventoryDomain();
	const UAcTargetedUseDomain* TargetedUse = Domain != nullptr ? Domain->GetTargetedUse() : nullptr;
	const UAcUiInventoryModel* Model = Owner->GetBoundModel();
	const int64 PlayerIid = Model != nullptr ? Model->GetPlayerIid() : 0;
	if (TargetedUse != nullptr && (TargetedUse->IsArmed() || TargetedUse->ShouldSwallowDoubleClick(PlayerIid)))
	{
		return FReply::Handled();
	}
	uint32 Region = 0u;
	const int64 Iid = PickAt(InMouseEvent.GetScreenSpacePosition(), Region);
	if (Region == 0u)
	{
		return FReply::Handled();
	}
	// Retail's double-click on its figure selects and examines what is there (the player where nothing is worn).
	if (Iid != 0)
	{
		Owner->SelectItem(Iid);
		Owner->ExecuteItemAction(Iid, EAcInventoryItemAction::Details);
	}
	else if (const UAcPaperDollPortraitDomain* Figure = Source.Get())
	{
		Figure->SelectPlayer(true);
	}
	return FReply::Handled();
}

void UAcPaperDollFigureWidget::NativeOnDragDetected(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent,
	UDragDropOperation*& OutOperation)
{
	(void)InGeometry;
	(void)InMouseEvent;
	FAcUiInventoryItem Item;
	if (Owner == nullptr || PressedIid == 0 || !Owner->FindOwnedItem(PressedIid, Item) || !Item.bWielded)
	{
		return;
	}
	// The worn item lifted off the figure, as from its place (gmPaperDollUI PrepareDragIcon).
	if (UAcInventoryDragOperation* Operation = Cast<UAcInventoryDragOperation>(
			Owner->CreateOwnedDrag(*this, Item, GAcFigureDragTileSize)))
	{
		AcInventoryHelpers::LeaseDragCursor(GetWorld(), *Operation, TEXT("inventory_drag"));
		AcInventoryHelpers::PlayPickupCue(GetWorld());
		OutOperation = Operation;
	}
}

void UAcPaperDollFigureWidget::NativeOnDragCancelled(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	// A left-button release over the 3D viewport has no UMG drop target and arrives as a cancellation: it is the
	// world drop an item slot's drag makes (UAcInventoryItemWidget::NativeOnDragCancelled).
	const UAcInventoryDragOperation* Drag = Cast<UAcInventoryDragOperation>(InOperation);
	if (Owner != nullptr && Drag != nullptr && InDragDropEvent.GetEffectingButton() == EKeys::LeftMouseButton &&
		!UAcHudPanel::IsPointerOverHud(InDragDropEvent.GetScreenSpacePosition()))
	{
		Owner->DropInventoryOperationToWorld(InOperation, InDragDropEvent.GetScreenSpacePosition());
	}
	Super::NativeOnDragCancelled(InDragDropEvent, InOperation);
}

#undef LOCTEXT_NAMESPACE
