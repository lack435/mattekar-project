#include "AcSettingsWidget.h"

#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Kit/AcUiCheckBox.h"
#include "MattekarSettingsSubsystem.h"

// Settings > Interface's item comparison row (the user's call of 2026-11-16: the item tooltip's "Compared with"
// section is too much for a new player, so it is off by default). Machine scope, applied with Apply, as the low-health
// warning's rows are.

using AcSettingsWidgetPrivate::AddVertical;
using AcSettingsWidgetPrivate::MakeBody;

void UAcSettingsWidget::AddItemTooltipComparisonRow()
{
	AddVertical(SettingsRows, MakeToggleRow(TEXT("ItemTooltipComparison"),
		NSLOCTEXT("MattekarSettings", "ItemTooltipComparison", "Item Comparisons"),
		NSLOCTEXT("MattekarSettings", "ItemTooltipComparisonDescription",
			"Item tooltips compare the item with what you are wearing in its place."),
		ItemTooltipComparisonCheckBox), FMargin(0.0f, 8.0f));
	ItemTooltipComparisonValue = MakeBody(WidgetTree, TEXT("ItemTooltipComparisonValue"), FText::GetEmpty());
	AddVertical(SettingsRows, ItemTooltipComparisonValue);
	if (ItemTooltipComparisonCheckBox)
	{
		ItemTooltipComparisonCheckBox->OnCheckStateChanged.AddUniqueDynamic(this,
			&UAcSettingsWidget::HandleItemTooltipComparisonChanged);
	}
}

void UAcSettingsWidget::AddExamineSpellDescriptionsRow()
{
	// #7751: where the target's Examine details put each spell's description. Its value refreshes with the other
	// choice rows (AcSettingsWidgetPresentationRows.cpp).
	AddVertical(SettingsRows, MakeChoiceRow(TEXT("ExamineSpellDescriptions"), TEXT("ExamineSpellDescriptions"),
		NSLOCTEXT("MattekarSettings", "ExamineSpellDescriptions", "Examine Spell Descriptions"),
		NSLOCTEXT("MattekarSettings", "ExamineSpellDescriptionsDescription",
			"Where the target's Examine details put each spell's description: together at the end, under each spell, or not at all.")),
		FMargin(0.0f, 8.0f));
}

void UAcSettingsWidget::ClearItemTooltipComparisonRowWidgets()
{
	ItemTooltipComparisonCheckBox = nullptr;
	ItemTooltipComparisonValue = nullptr;
}

void UAcSettingsWidget::RefreshItemTooltipComparisonRow(const FMattekarLocalSettingsValues& Draft,
	const FMattekarLocalSettingsValues& Committed)
{
	using AcSettingsWidgetPrivate::OnOffText;
	using AcSettingsWidgetPrivate::SetSettingsAccessibleText;
	const bool bChanged = Draft.bItemTooltipComparison != Committed.bItemTooltipComparison;
	if (ItemTooltipComparisonCheckBox)
	{
		ItemTooltipComparisonCheckBox->SetIsChecked(Draft.bItemTooltipComparison);
		SetSettingsAccessibleText(ItemTooltipComparisonCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "ItemTooltipComparisonAccessible",
				"Item Comparisons, current {0}{1}, default off. Item tooltips compare the item with what you are wearing in its place. Apply to commit."),
			OnOffText(Draft.bItemTooltipComparison),
			AcSettingsWidgetPrivate::ChangedText(bChanged, Presentation.bChangedMarkersSuppressed)));
	}
	SetRowValue(ItemTooltipComparisonValue, OnOffText(Draft.bItemTooltipComparison), bChanged);
}

void UAcSettingsWidget::HandleItemTooltipComparisonChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftItemTooltipComparison(bChecked); }
}
