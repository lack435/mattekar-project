#include "AcSettingsWidget.h"

#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "Blueprint/WidgetTree.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiSlider.h"
#include "Components/HorizontalBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "MattekarSettingsSubsystem.h"

// #2400: Settings > Interface's low-health warning rows -- on or off (default on) and the share of health it
// starts under (25-75%, default 50%, the user's "defaults"). Machine scope, applied with Apply, as the
// floating combat text and nameplate rows are.

using AcSettingsWidgetPrivate::AddVertical;
using AcSettingsWidgetPrivate::MakeBody;

/** The threshold slider and its -/+ steps move in whole 5% steps. */
static constexpr float GAcLowHealthThresholdStep = 5.0f;

static FText AcLowHealthThresholdText(float Percent)
{
	return FText::Format(NSLOCTEXT("MattekarSettings", "LowHealthWarningThresholdValue", "{0}%"),
		FText::AsNumber(FMath::RoundToInt(Percent)));
}

void UAcSettingsWidget::AddLowHealthWarningRows()
{
	AddVertical(SettingsRows, MakeToggleRow(TEXT("LowHealthWarning"),
		NSLOCTEXT("MattekarSettings", "LowHealthWarning", "Low Health Warning"),
		NSLOCTEXT("MattekarSettings", "LowHealthWarningDescription",
			"Reddens the edges of the screen while your health is low, more strongly as it falls."),
		LowHealthWarningCheckBox), FMargin(0.0f, 8.0f));
	LowHealthWarningValue = MakeBody(WidgetTree, TEXT("LowHealthWarningValue"), FText::GetEmpty());
	AddVertical(SettingsRows, LowHealthWarningValue);
	if (LowHealthWarningCheckBox)
	{
		LowHealthWarningCheckBox->OnCheckStateChanged.AddUniqueDynamic(this,
			&UAcSettingsWidget::HandleLowHealthWarningChanged);
	}

	AddVertical(SettingsRows, MakeSliderRow(TEXT("LowHealthWarningThreshold"),
		NSLOCTEXT("MattekarSettings", "LowHealthWarningThreshold", "Low Health Threshold"),
		NSLOCTEXT("MattekarSettings", "LowHealthWarningThresholdDescription",
			"The warning starts once your health falls below this share of its maximum."),
		LowHealthWarningThresholdSlider, LowHealthWarningThresholdValue,
		FMattekarLocalSettingsValues::MinLowHealthWarningThreshold,
		FMattekarLocalSettingsValues::MaxLowHealthWarningThreshold, GAcLowHealthThresholdStep), FMargin(0.0f, 8.0f));
	if (LowHealthWarningThresholdSlider)
	{
		LowHealthWarningThresholdSlider->OnValueChanged.AddUniqueDynamic(this,
			&UAcSettingsWidget::HandleLowHealthWarningThresholdChanged);
	}
}

void UAcSettingsWidget::ClearLowHealthWarningRowWidgets()
{
	LowHealthWarningCheckBox = nullptr;
	LowHealthWarningValue = nullptr;
	LowHealthWarningThresholdSlider = nullptr;
	LowHealthWarningThresholdValue = nullptr;
}

void UAcSettingsWidget::RefreshLowHealthWarningRows(const FMattekarLocalSettingsValues& Draft,
	const FMattekarLocalSettingsValues& Committed)
{
	using AcSettingsWidgetPrivate::OnOffText;
	using AcSettingsWidgetPrivate::SetSettingsAccessibleText;
	const auto Changed = [this](bool bChanged)
	{
		return AcSettingsWidgetPrivate::ChangedText(bChanged, Presentation.bChangedMarkersSuppressed);
	};
	if (LowHealthWarningCheckBox) { LowHealthWarningCheckBox->SetIsChecked(Draft.bLowHealthWarning); }
	if (LowHealthWarningThresholdSlider) { LowHealthWarningThresholdSlider->SetValue(Draft.LowHealthWarningThreshold); }
	const bool bWarningChanged = Draft.bLowHealthWarning != Committed.bLowHealthWarning;
	const bool bThresholdChanged =
		!FMath::IsNearlyEqual(Draft.LowHealthWarningThreshold, Committed.LowHealthWarningThreshold);
	SetRowValue(LowHealthWarningValue, OnOffText(Draft.bLowHealthWarning), bWarningChanged);
	SetRowValue(LowHealthWarningThresholdValue, AcLowHealthThresholdText(Draft.LowHealthWarningThreshold),
		bThresholdChanged);

	if (LowHealthWarningCheckBox)
	{
		SetSettingsAccessibleText(LowHealthWarningCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "LowHealthWarningAccessible",
				"Low Health Warning, current {0}{1}, default on. Reddens the edges of the screen while your health is low. Apply to commit."),
			OnOffText(Draft.bLowHealthWarning), Changed(bWarningChanged)));
	}
	if (LowHealthWarningThresholdSlider)
	{
		SetSettingsAccessibleText(LowHealthWarningThresholdSlider, FText::Format(
			NSLOCTEXT("MattekarSettings", "LowHealthWarningThresholdAccessible",
				"Low Health Threshold, current {0}{1}, default 50%. The warning starts below this share of your health. Apply to commit."),
			AcLowHealthThresholdText(Draft.LowHealthWarningThreshold), Changed(bThresholdChanged)));
	}
}

void UAcSettingsWidget::HandleLowHealthWarningChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftLowHealthWarning(bChecked); }
}

void UAcSettingsWidget::HandleLowHealthWarningThresholdChanged(float Value)
{
	if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftLowHealthWarningThreshold(Value); }
}

void UAcSettingsWidget::HandleLowHealthWarningThresholdDown()
{
	if (SettingsSubsystem && SettingsSubsystem->GetSettingsModel())
	{
		SettingsSubsystem->SetDraftLowHealthWarningThreshold(
			SettingsSubsystem->GetSettingsModel()->GetDraft().LowHealthWarningThreshold - GAcLowHealthThresholdStep);
	}
}

void UAcSettingsWidget::HandleLowHealthWarningThresholdUp()
{
	if (SettingsSubsystem && SettingsSubsystem->GetSettingsModel())
	{
		SettingsSubsystem->SetDraftLowHealthWarningThreshold(
			SettingsSubsystem->GetSettingsModel()->GetDraft().LowHealthWarningThreshold + GAcLowHealthThresholdStep);
	}
}
