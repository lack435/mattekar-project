// Issues #1944 and #2914: the paper doll's figure. Retail's doll stands its figure in the doll itself, between its
// places, with the nine armour places hidden until its Slots option shows them instead (gmPaperDollUI, layout
// 0x21000024: the viewport, its drag mask and Paperdoll_Slots_Checkbox). Here UAcPaperDollPortraitDomain stands the
// player's character on a preview stage and the figure widget (UAcPaperDollFigureWidget) shows it in the column
// retail's drag mask covers; the figure is the doll's surface: a drop there wears armour and clothing
// (DropOnDollBand), target mode's click there targets the player (IsOverDollFigure), and its pointer picks, lights,
// selects, examines and lifts the worn item on the body region under it.

#include "AcInventoryWidget.h"
#include "AcInventoryDomain.h"
#include "AcInventoryHelpers.h"
#include "AcPaperDollFigureWidget.h"
#include "AcTooltipWidget.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiSection.h"

#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"

#define LOCTEXT_NAMESPACE "MattekarInventory"

/**
 * The figure's column on the doll's ground: retail's drag mask (51, 0, 100 wide), less the 8 px margin the places'
 * cells lose (AcInventoryHelpers::DollSlots), and stopping above the Slots option's row.
 */
static const FVector2D GAcDollFigurePosition(43.0, 0.0);
static const FVector2D GAcDollFigureSize(100.0, 178.0);
/** Retail's Slots option, under the arms' column (retail's (42, 190), moved onto the places' grid). */
static const FVector2D GAcDollSlotsPosition(40.0, 182.0);

void UAcInventoryWidget::BuildDollFigure()
{
	DollFigure = CreateWidget<UAcPaperDollFigureWidget>(this, UAcPaperDollFigureWidget::StaticClass(),
		TEXT("InventoryDollFigure"));
	DollFigure->SetOwner(*this);
	// Under the places: a sigil place shown over the figure's corner stays on top of it.
	if (UCanvasPanelSlot* FigureSlot = DollCanvas->AddChildToCanvas(DollFigure))
	{
		FigureSlot->SetAutoSize(false);
		FigureSlot->SetPosition(GAcDollFigurePosition);
		FigureSlot->SetSize(GAcDollFigureSize);
		FigureSlot->SetZOrder(-1);
	}
	DollSlotsCheck = WidgetTree->ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), TEXT("InventoryDollSlots"));
	DollSlotsCheck->SetLabel(LOCTEXT("DollSlots", "Slots"));
	DollSlotsCheck->OnPayloadCheckChanged().AddUObject(this, &UAcInventoryWidget::HandleDollSlotsChanged);
	// Retail's words for its option.
	UAcTooltipWidget::Apply(DollSlotsCheck,
		LOCTEXT("DollSlotsTip", "When this option is chosen, you will see explicit equipment slots instead of a portrait."));
	if (UCanvasPanelSlot* CheckSlot = DollCanvas->AddChildToCanvas(DollSlotsCheck))
	{
		CheckSlot->SetAutoSize(true);
		CheckSlot->SetPosition(GAcDollSlotsPosition);
	}
}

void UAcInventoryWidget::SetPortraitFigure(UMaterialInterface* Figure, UAcPaperDollPortraitDomain* Source)
{
	if (DollFigure != nullptr)
	{
		DollFigure->SetFigure(Figure, Source);
	}
}

bool UAcInventoryWidget::AreDollSlotsShown() const
{
	return ToolingDollSlots.IsSet() ? ToolingDollSlots.GetValue()
		: bGamepadInDoll || (Domain != nullptr && Domain->AreDollSlotsShown());
}

bool UAcInventoryWidget::SetDollSlotsShownForTooling(TOptional<bool> bShown)
{
	ToolingDollSlots = bShown;
	ApplyDollMode();
	return AreDollSlotsShown();
}

FString UAcInventoryWidget::HoverDollFigureForTooling(const TOptional<FVector2D>& Uv)
{
	int64 Iid = 0;
	uint32 Region = 0u;
	if (DollFigure == nullptr || !IsPortraitShown() || !DollFigure->HoverForTooling(Uv, Iid, Region))
	{
		return FString();
	}
	return FString::Printf(TEXT("region=0x%04X iid=0x%08X"), Region, static_cast<uint32>(Iid));
}

void UAcInventoryWidget::HandleDollSlotsChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload)
{
	(void)CheckBox;
	(void)Payload;
	// The player's own choice, kept per character.
	ToolingDollSlots.Reset();
	if (Domain != nullptr)
	{
		Domain->SetDollSlotsShown(bChecked);
	}
	ApplyDollMode();
}

void UAcInventoryWidget::ApplyDollMode()
{
	const bool bSlots = AreDollSlotsShown();
	if (DollSlotsCheck != nullptr && DollSlotsCheck->IsChecked() != bSlots)
	{
		DollSlotsCheck->SetIsChecked(bSlots);
	}
	if (DollFigure != nullptr)
	{
		DollFigure->SetVisibility(bSlots ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	}
	// The armour places show or hide with it (RebuildDoll's rule).
	RebuildDoll();
}

bool UAcInventoryWidget::IsPortraitShown() const
{
	// Retail's window draws its own figure (UAcPaperDollPortraitDomain's retail doll).
	return DollFigure != nullptr && DollSection != nullptr && DollSection->IsVisible() && DollSection->IsContentShown() &&
		IsEffectivelyShown() && !AreDollSlotsShown() && !RetailWindow.IsValid();
}

FVector2D UAcInventoryWidget::GetPortraitPresentedSize() const
{
	return DollFigure != nullptr ? DollFigure->GetPresentedSize() : FVector2D::ZeroVector;
}

bool UAcInventoryWidget::IsOverPortrait(const FVector2D& ScreenPosition) const
{
	// A sigil place over the figure's corner is the place's, not the figure's.
	return IsPortraitShown() && DollFigure->GetCachedGeometry().IsUnderLocation(ScreenPosition) &&
		FindDollSlotAt(ScreenPosition) == INDEX_NONE;
}

void UAcInventoryWidget::ShowPortraitVerdict(EAcUiItemSlotDrop Verdict)
{
	if (DollFigure != nullptr)
	{
		DollFigure->ShowVerdict(Verdict, Verdict != EAcUiItemSlotDrop::None ? DropVerdictArt(Verdict) : nullptr);
	}
}

#undef LOCTEXT_NAMESPACE
