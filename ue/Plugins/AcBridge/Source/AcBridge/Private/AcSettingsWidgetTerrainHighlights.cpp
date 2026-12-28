#include "AcSettingsWidget.h"

#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "Kit/AcUiSlider.h"
#include "Components/HorizontalBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "MattekarSettingsSubsystem.h"

// #9967: Settings > Accessibility's terrain highlight colours and opacity, under the highlights' own rows. They preview on
// the ground at once, in both views (UAcTerrainHighlightDomain).

using AcSettingsWidgetPrivate::AddVertical;

static FText AcTerrainHighlightColorText(EAcTerrainHighlightColor Color)
{
	switch (Color)
	{
	case EAcTerrainHighlightColor::Orange:
		return NSLOCTEXT("MattekarSettings", "TerrainHighlightOrange", "Orange");
	case EAcTerrainHighlightColor::Yellow:
		return NSLOCTEXT("MattekarSettings", "TerrainHighlightYellow", "Yellow");
	case EAcTerrainHighlightColor::SkyBlue:
		return NSLOCTEXT("MattekarSettings", "TerrainHighlightSkyBlue", "Sky Blue");
	case EAcTerrainHighlightColor::Blue:
		return NSLOCTEXT("MattekarSettings", "TerrainHighlightBlue", "Blue");
	case EAcTerrainHighlightColor::Magenta:
		return NSLOCTEXT("MattekarSettings", "TerrainHighlightMagenta", "Magenta");
	default:
		return NSLOCTEXT("MattekarSettings", "TerrainHighlightRed", "Red");
	}
}

static FText AcTerrainHighlightOpacityText(float Percent)
{
	return FText::Format(NSLOCTEXT("MattekarSettings", "TerrainHighlightOpacityValue", "{0}%"),
		FText::AsNumber(FMath::RoundToInt(Percent)));
}

void UAcSettingsWidget::AddTerrainHighlightLookRows()
{
	const FText SearchWords = NSLOCTEXT("MattekarSettings", "TerrainHighlightColorSearchWords",
		"colour colorblind color blind terrain red magenta");
	AddVertical(SettingsRows, MakeChoiceRow(TEXT("SlopeHighlightColor"), TEXT("SlopeHighlightColor"),
		NSLOCTEXT("MattekarSettings", "SlopeHighlightColor", "Slope Highlight Color"),
		NSLOCTEXT("MattekarSettings", "SlopeHighlightColorDescription", "The tint on ground too steep to climb.")),
		FMargin(0.0f, 8.0f));
	AddSearchWords(SearchWords);
	AddVertical(SettingsRows, MakeChoiceRow(TEXT("WaterHighlightColor"), TEXT("WaterHighlightColor"),
		NSLOCTEXT("MattekarSettings", "WaterHighlightColor", "Water Highlight Color"),
		NSLOCTEXT("MattekarSettings", "WaterHighlightColorDescription", "The tint on water too deep to cross.")),
		FMargin(0.0f, 8.0f));
	AddSearchWords(SearchWords);
	AddVertical(SettingsRows, MakeSliderRow(TEXT("TerrainHighlightOpacity"),
		NSLOCTEXT("MattekarSettings", "TerrainHighlightOpacity", "Highlight Opacity"),
		NSLOCTEXT("MattekarSettings", "TerrainHighlightOpacityDescription",
			"Sets how strongly slope and water highlights cover the ground. 100% is the normal strength."),
		TerrainHighlightOpacitySlider, TerrainHighlightOpacityValue,
		UMattekarPlayerSettings::MinTerrainHighlightOpacity, UMattekarPlayerSettings::MaxTerrainHighlightOpacity,
		UMattekarPlayerSettings::TerrainHighlightOpacityStep), FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "TerrainHighlightOpacitySearchWords", "transparency see-through terrain"));
	if (TerrainHighlightOpacitySlider)
	{
		TerrainHighlightOpacitySlider->OnValueChanged.AddUniqueDynamic(this,
			&UAcSettingsWidget::HandleTerrainHighlightOpacityChanged);
	}
}

void UAcSettingsWidget::ClearTerrainHighlightLookRowWidgets()
{
	TerrainHighlightOpacitySlider = nullptr;
	TerrainHighlightOpacityValue = nullptr;
}

void UAcSettingsWidget::RefreshTerrainHighlightLookRows(const FMattekarLocalSettingsValues& Draft,
	const FMattekarLocalSettingsValues& Committed)
{
	SetChoiceRow(TEXT("SlopeHighlightColor"),
		NSLOCTEXT("MattekarSettings", "SlopeHighlightColorLabel", "Slope Highlight Color"),
		AcTerrainHighlightColorText(Draft.SlopeHighlightColor),
		AcTerrainHighlightColorText(UMattekarPlayerSettings::DefaultSlopeHighlightColor),
		NSLOCTEXT("MattekarSettings", "SlopeHighlightColorAccessible", "The tint on ground too steep to climb."),
		Draft.SlopeHighlightColor != Committed.SlopeHighlightColor);
	SetChoiceRow(TEXT("WaterHighlightColor"),
		NSLOCTEXT("MattekarSettings", "WaterHighlightColorLabel", "Water Highlight Color"),
		AcTerrainHighlightColorText(Draft.WaterHighlightColor),
		AcTerrainHighlightColorText(UMattekarPlayerSettings::DefaultWaterHighlightColor),
		NSLOCTEXT("MattekarSettings", "WaterHighlightColorAccessible", "The tint on water too deep to cross."),
		Draft.WaterHighlightColor != Committed.WaterHighlightColor);
	const bool bOpacityChanged = !FMath::IsNearlyEqual(Draft.TerrainHighlightOpacity, Committed.TerrainHighlightOpacity);
	SetRowValue(TerrainHighlightOpacityValue, AcTerrainHighlightOpacityText(Draft.TerrainHighlightOpacity), bOpacityChanged);
	if (TerrainHighlightOpacitySlider)
	{
		TerrainHighlightOpacitySlider->SetValue(Draft.TerrainHighlightOpacity);
		AcSettingsWidgetPrivate::SetSettingsAccessibleText(TerrainHighlightOpacitySlider, FText::Format(
			NSLOCTEXT("MattekarSettings", "TerrainHighlightOpacityAccessible",
				"Highlight Opacity, current {0}{1}, default {2}. Applies to slope and water highlights."),
			AcTerrainHighlightOpacityText(Draft.TerrainHighlightOpacity),
			AcSettingsWidgetPrivate::ChangedText(bOpacityChanged, Presentation.bChangedMarkersSuppressed),
			AcTerrainHighlightOpacityText(UMattekarPlayerSettings::DefaultTerrainHighlightOpacity)));
	}
}

void UAcSettingsWidget::HandleTerrainHighlightOpacityChanged(float Value)
{
	if (!Shell.bRefreshing && SettingsSubsystem)
	{
		SettingsSubsystem->SetDraftTerrainHighlightOpacity(Value);
	}
}

void UAcSettingsWidget::HandleTerrainHighlightOpacityDown()
{
	if (SettingsSubsystem && SettingsSubsystem->GetSettingsModel())
	{
		SettingsSubsystem->SetDraftTerrainHighlightOpacity(SettingsSubsystem->GetSettingsModel()->GetDraft()
			.TerrainHighlightOpacity - UMattekarPlayerSettings::TerrainHighlightOpacityStep);
	}
}

void UAcSettingsWidget::HandleTerrainHighlightOpacityUp()
{
	if (SettingsSubsystem && SettingsSubsystem->GetSettingsModel())
	{
		SettingsSubsystem->SetDraftTerrainHighlightOpacity(SettingsSubsystem->GetSettingsModel()->GetDraft()
			.TerrainHighlightOpacity + UMattekarPlayerSettings::TerrainHighlightOpacityStep);
	}
}
