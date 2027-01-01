// #10473: an empty spell bar's tip. A new character knows spells and has none on the bar, and nothing there says where
// they come from: one small line does, until any tab holds a spell.

#include "AcActionBar.h"
#include "AcActionBarMetrics.h"
#include "AcTextStyle.h"
#include "AcUiSlotGrid.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/BorderSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScaleBox.h"
#include "Components/SizeBox.h"
#include "Components/SizeBoxSlot.h"
#include "Components/TextBlock.h"
#include "Styling/CoreStyle.h"

#define LOCTEXT_NAMESPACE "MattekarActionBar"

static constexpr float SpellTipPaddingX = 10.0f;
static constexpr float SpellTipPaddingY = 4.0f;
/** A narrower bar than this (three slots) has no room for the whole sentence. */
static constexpr double SpellTipSentenceWidth = 3.0 * AcActionBarMetrics::SlotSize;

void UAcActionBarWidget::BuildSpellTip(UOverlay& Body)
{
	SpellTipBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("ActionBarSpellTip"));
	SpellTipBox->SetVisibility(ESlateVisibility::Collapsed);
	UBorder* const Plate = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("ActionBarSpellTipPlate"));
	Plate->SetBrush(*FCoreStyle::Get().GetBrush("WhiteBrush"));
	AcTextStyle::RegisterBrushColor(Plate, AcTextStyle::EAcPaletteRole::PanelRaised, 0.96f);
	Plate->SetPadding(FMargin(SpellTipPaddingX, SpellTipPaddingY));
	// The box is as tall as the cells and the plate in its middle, whatever else stands under the cells.
	if (USizeBoxSlot* const PlateSlot = Cast<USizeBoxSlot>(SpellTipBox->AddChild(Plate)))
	{
		PlateSlot->SetHorizontalAlignment(HAlign_Center);
		PlateSlot->SetVerticalAlignment(VAlign_Center);
	}
	// Large text shrinks to the cells it stands over, as a kit label does to its button.
	UScaleBox* const Fit = WidgetTree->ConstructWidget<UScaleBox>(UScaleBox::StaticClass(), TEXT("ActionBarSpellTipFit"));
	Fit->SetStretch(EStretch::ScaleToFit);
	Fit->SetStretchDirection(EStretchDirection::DownOnly);
	Plate->AddChild(Fit);
	SpellTipText = AcTextStyle::MakeText(WidgetTree, TEXT("ActionBarSpellTipText"), FText::GetEmpty(),
		AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud);
	// FitSpellTip gives the width it wraps at; wrapping to the shrinking box around it would feed on itself.
	SpellTipText->SetAutoWrapText(false);
	SpellTipText->SetJustification(ETextJustify::Center);
	Fit->AddChild(SpellTipText);
	if (UOverlaySlot* const TipSlot = Body.AddChildToOverlay(SpellTipBox))
	{
		TipSlot->SetHorizontalAlignment(HAlign_Center);
		TipSlot->SetVerticalAlignment(VAlign_Top);
	}
}

void UAcActionBarWidget::SetSpellTip(bool bKnowsSpells, const FText& SpellbookKey, ESpellbookWay Way)
{
	if (bKnowsSpells == bSpellTipKnowsSpells && Way == SpellTipWay && SpellbookKey.EqualTo(SpellTipKey))
	{
		return;
	}
	bSpellTipKnowsSpells = bKnowsSpells;
	SpellTipKey = SpellbookKey;
	SpellTipWay = Way;
	RefreshSpellTip();
}

void UAcActionBarWidget::RefreshSpellTip()
{
	if (!SpellTipBox)
	{
		return;
	}
	// A split window (#2590) holds only the tabs moved there: the spell bar itself says it, once.
	const bool bShown = bNoTabHasSpells && bSpellTipKnowsSpells && !bSpellBarWindow;
	SpellTipBox->SetVisibility(bShown ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
	if (bShown)
	{
		FitSpellTip();
	}
}

void UAcActionBarWidget::FitSpellTip()
{
	if (!SpellTipBox || !SpellTipText)
	{
		return;
	}
	const FVector2D Cells = AcUiSlotGrid::SizeOfShape(GetGridShape(), AcActionBarMetrics::SlotSize);
	SpellTipBox->SetMaxDesiredWidth(Cells.X);
	SpellTipBox->SetHeightOverride(Cells.Y);
	SpellTipText->SetWrapTextAt(FMath::Max(1.0f, static_cast<float>(Cells.X) - 2.0f * SpellTipPaddingX));
	if (Cells.X < SpellTipSentenceWidth)
	{
		SpellTipText->SetText(SpellTipKey.IsEmpty() ? LOCTEXT("SpellTipNarrowNoKey", "See your spellbook")
			: FText::Format(SpellTipWay == ESpellbookWay::PadWheel ? LOCTEXT("SpellTipNarrowHold", "Hold {0}")
				: LOCTEXT("SpellTipNarrow", "Press {0}"), SpellTipKey));
		return;
	}
	if (SpellTipWay != ESpellbookWay::Key)
	{
		SpellTipText->SetText(SpellTipKey.IsEmpty() ? LOCTEXT("SpellTipPadNoButton", "In your spellbook, press A on a spell.")
			: FText::Format(SpellTipWay == ESpellbookWay::PadWheel
				? LOCTEXT("SpellTipPadWheel", "Hold {0} and choose Magic, then press A on a spell.")
				: LOCTEXT("SpellTipPadButton", "Press {0} to open your spellbook, then A on a spell."), SpellTipKey));
		return;
	}
	SpellTipText->SetText(SpellTipKey.IsEmpty()
		? LOCTEXT("SpellTipNoKey", "Open your spellbook from the menu bar and drag spells here.")
		: FText::Format(LOCTEXT("SpellTip", "Press {0} to open your spellbook, then drag spells here."), SpellTipKey));
}

#undef LOCTEXT_NAMESPACE
