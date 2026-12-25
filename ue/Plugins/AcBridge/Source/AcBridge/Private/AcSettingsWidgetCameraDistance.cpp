#include "AcSettingsWidget.h"

#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiSlider.h"
#include "MattekarSettingsSubsystem.h"

// #8415: Settings > Controls' default camera distance -- the follow camera's distance the view-default key (Num 0)
// returns to, 1.2-12 m in 0.2 m steps, 6 m (the distance it always had) by default -- and "Use Current Distance",
// which takes the camera's distance now. Machine scope, applied with Apply. Original View's retail camera keeps
// retail's default (retail has no such option), so the button is off there.

using AcSettingsWidgetPrivate::AddVertical;

static FText AcCameraDistanceText(float Metres)
{
	FNumberFormattingOptions OneDecimal;
	OneDecimal.MinimumFractionalDigits = 1;
	OneDecimal.MaximumFractionalDigits = 1;
	return FText::Format(NSLOCTEXT("MattekarSettings", "DefaultCameraDistanceValue", "{0} m"),
		FText::AsNumber(Metres, &OneDecimal));
}

static FText AcUseCurrentCameraDistanceLabel()
{
	return NSLOCTEXT("MattekarSettings", "UseCurrentCameraDistance", "Use Current Distance");
}

void UAcSettingsWidget::AddDefaultCameraDistanceRows()
{
	const int32 FirstRow = SettingsRows->GetChildrenCount();
	AddVertical(SettingsRows, MakeSliderRow(TEXT("DefaultCameraDistance"),
		NSLOCTEXT("MattekarSettings", "DefaultCameraDistance", "Default Camera Distance"),
		NSLOCTEXT("MattekarSettings", "DefaultCameraDistanceDescription",
			"How far behind your character the camera sits when you reset it (Default Camera View). Original View keeps retail's camera."),
		DefaultCameraDistanceSlider, DefaultCameraDistanceValue,
		FMattekarLocalSettingsValues::MinDefaultCameraDistance, FMattekarLocalSettingsValues::MaxDefaultCameraDistance,
		FMattekarLocalSettingsValues::DefaultCameraDistanceStep), FMargin(0.0f, 6.0f));
	if (DefaultCameraDistanceSlider)
	{
		DefaultCameraDistanceSlider->OnValueChanged.AddUniqueDynamic(this,
			&UAcSettingsWidget::HandleDefaultCameraDistanceChanged);
	}
	UseCurrentCameraDistanceButton = MakeActionButton(TEXT("UseCurrentCameraDistance"),
		AcUseCurrentCameraDistanceLabel());
	UseCurrentCameraDistanceButton->OnClicked.AddUniqueDynamic(this,
		&UAcSettingsWidget::HandleUseCurrentCameraDistance);
	AddVertical(SettingsRows, UseCurrentCameraDistanceButton, FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	// There is no field of view option; how far the camera sits is what a player after one can change.
	JoinSearchRows(FirstRow, NSLOCTEXT("MattekarSettings", "DefaultCameraDistance", "Default Camera Distance"),
		NSLOCTEXT("MattekarSettings", "DefaultCameraDistanceSearchWords", "zoom fov field of view third person"));
}

void UAcSettingsWidget::ClearDefaultCameraDistanceRowWidgets()
{
	DefaultCameraDistanceSlider = nullptr;
	DefaultCameraDistanceValue = nullptr;
	UseCurrentCameraDistanceButton = nullptr;
}

void UAcSettingsWidget::RefreshDefaultCameraDistanceRows(const FMattekarLocalSettingsValues& Draft,
	const FMattekarLocalSettingsValues& Committed)
{
	const bool bChanged = !FMath::IsNearlyEqual(Draft.DefaultCameraDistance, Committed.DefaultCameraDistance);
	if (DefaultCameraDistanceSlider)
	{
		DefaultCameraDistanceSlider->SetValue(Draft.DefaultCameraDistance);
		AcSettingsWidgetPrivate::SetSettingsAccessibleText(DefaultCameraDistanceSlider, FText::Format(
			NSLOCTEXT("MattekarSettings", "DefaultCameraDistanceAccessible",
				"Default Camera Distance, current {0}{1}, default 6.0 m. Where the camera returns when you reset it. Apply to commit."),
			AcCameraDistanceText(Draft.DefaultCameraDistance),
			AcSettingsWidgetPrivate::ChangedText(bChanged, Presentation.bChangedMarkersSuppressed)));
	}
	SetRowValue(DefaultCameraDistanceValue, AcCameraDistanceText(Draft.DefaultCameraDistance), bChanged);
	if (UseCurrentCameraDistanceButton)
	{
		float CurrentMetres = 0.0f;
		const bool bCanUse = SettingsSubsystem && SettingsSubsystem->GetCurrentCameraDistance(CurrentMetres);
		UseCurrentCameraDistanceButton->SetIsEnabled(bCanUse);
		// A disabled control says why on its tooltip; an enabled one has none, which would repeat its label (#2317).
		UseCurrentCameraDistanceButton->SetTooltip(bCanUse ? FText::GetEmpty() : FText::Format(
			NSLOCTEXT("MattekarSettings", "UseCurrentCameraDistanceOff", "{0}: {1}"),
			AcUseCurrentCameraDistanceLabel(),
			NSLOCTEXT("MattekarSettings", "UseCurrentCameraDistanceUnavailable",
				"Only the Remastered camera behind your character, in the world, has a distance to use.")), false);
	}
}

void UAcSettingsWidget::HandleDefaultCameraDistanceChanged(float Value)
{
	if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftDefaultCameraDistance(Value); }
}

void UAcSettingsWidget::HandleDefaultCameraDistanceDown()
{
	if (SettingsSubsystem && SettingsSubsystem->GetSettingsModel())
	{
		SettingsSubsystem->SetDraftDefaultCameraDistance(SettingsSubsystem->GetSettingsModel()->GetDraft()
			.DefaultCameraDistance - FMattekarLocalSettingsValues::DefaultCameraDistanceStep);
	}
}

void UAcSettingsWidget::HandleDefaultCameraDistanceUp()
{
	if (SettingsSubsystem && SettingsSubsystem->GetSettingsModel())
	{
		SettingsSubsystem->SetDraftDefaultCameraDistance(SettingsSubsystem->GetSettingsModel()->GetDraft()
			.DefaultCameraDistance + FMattekarLocalSettingsValues::DefaultCameraDistanceStep);
	}
}

void UAcSettingsWidget::HandleUseCurrentCameraDistance()
{
	float CurrentMetres = 0.0f;
	if (SettingsSubsystem && SettingsSubsystem->GetCurrentCameraDistance(CurrentMetres))
	{
		SettingsSubsystem->SetDraftDefaultCameraDistance(CurrentMetres);
	}
}
