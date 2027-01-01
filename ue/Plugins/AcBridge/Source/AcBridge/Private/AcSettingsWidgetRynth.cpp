// #10611: Interface > General's Rynth Window Size slider, shown directly under UI Scale while RynthCore plugins
// are in use or enabled (native backend). Previews live through RynthLink's magnification; Apply commits.

#include "AcSettingsWidget.h"

#include "AcBridgeSubsystem.h"
#include "AcLobbyDomain.h"
#include "AcNativeSession.h"
#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "Components/HorizontalBox.h"
#include "Components/TextBlock.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Kit/AcUiSlider.h"
#include "MattekarSettingsSubsystem.h"

static float SnapRynthWindowSize(const UAcUiSlider* Slider, float Value)
{
	const float Step = Slider ? Slider->GetStepSize() : FMattekarLocalSettingsValues::RynthWindowSizeStep;
	if (Step <= 0.0f)
	{
		return Value;
	}
	const float MinValue = Slider ? Slider->GetMinValue() : FMattekarLocalSettingsValues::MinRynthWindowSize;
	const float MaxValue = Slider ? Slider->GetMaxValue() : FMattekarLocalSettingsValues::MaxRynthWindowSize;
	return FMath::Clamp(FMath::RoundToFloat(Value / Step) * Step, MinValue, MaxValue);
}

bool UAcSettingsWidget::AreRynthPluginsInUse() const
{
	const UAcBridgeSubsystem* Bridge = GetWorld() ? GetWorld()->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcLobbyDomain* Lobby = Bridge ? Bridge->GetDomain<UAcLobbyDomain>() : nullptr;
	if (Lobby)
	{
		if (!Lobby->IsNativeBackend())
		{
			return false;
		}
		if (const FAcNativeSession* Session = Lobby->FindNativeInWorldSession(); Session && Session->IsRynthUiReady())
		{
			return true;
		}
		if (Lobby->IsLoadRynthCoreChosen() && UAcLobbyDomain::IsLoadRynthCoreOffered())
		{
			return true;
		}
	}
	if (const IConsoleVariable* RynthLink = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Native.RynthLink"));
		RynthLink && RynthLink->GetBool())
	{
		return true;
	}
	return false;
}

void UAcSettingsWidget::AddRynthWindowSizeRow()
{
	RynthWindowSizeRow = MakeSliderRow(TEXT("RynthWindowSize"),
		NSLOCTEXT("MattekarSettings", "RynthWindowSize", "Rynth Window Size"),
		NSLOCTEXT("MattekarSettings", "RynthWindowSizeDescription",
			"Scales RynthCore plugin windows independently of UI Scale."),
		RynthWindowSizeSlider, RynthWindowSizeValue,
		FMattekarLocalSettingsValues::MinRynthWindowSize,
		FMattekarLocalSettingsValues::MaxRynthWindowSize,
		FMattekarLocalSettingsValues::RynthWindowSizeStep);
	bRynthWindowSizeAvailable = AreRynthPluginsInUse();
	if (RynthWindowSizeRow)
	{
		RynthWindowSizeRow->SetVisibility(bRynthWindowSizeAvailable ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	AcSettingsWidgetPrivate::AddVertical(SettingsRows, RynthWindowSizeRow, FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "RynthWindowSizeSearchWords",
		"Rynth RynthCore RynthAi plugin scale size big bigger large larger small smaller tiny zoom"));
	if (RynthWindowSizeSlider)
	{
		RynthWindowSizeSlider->OnValueChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleRynthWindowSizeChanged);
	}
}

void UAcSettingsWidget::ClearRynthWindowSizeRowWidgets()
{
	RynthWindowSizeRow = nullptr;
	RynthWindowSizeSlider = nullptr;
	RynthWindowSizeValue = nullptr;
	bRynthWindowSizeAvailable = false;
}

void UAcSettingsWidget::RefreshRynthWindowSizeRow(const FMattekarLocalSettingsValues& Draft,
	const FMattekarLocalSettingsValues& Committed)
{
	const bool bAvailable = AreRynthPluginsInUse();
	bRynthWindowSizeAvailable = bAvailable;
	if (RynthWindowSizeRow)
	{
		RynthWindowSizeRow->SetVisibility(bAvailable ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	if (RynthWindowSizeSlider)
	{
		RynthWindowSizeSlider->SetValue(Draft.RynthWindowSize);
	}
	const bool bChanged = !FMath::IsNearlyEqual(Draft.RynthWindowSize, Committed.RynthWindowSize);
	SetRowValue(RynthWindowSizeValue, AcSettingsWidgetPrivate::PercentText(Draft.RynthWindowSize * 100.0f), bChanged);
	if (RynthWindowSizeSlider)
	{
		FNumberFormattingOptions WholeNumberFormat;
		WholeNumberFormat.MinimumFractionalDigits = 0;
		WholeNumberFormat.MaximumFractionalDigits = 0;
		AcSettingsWidgetPrivate::SetSettingsAccessibleText(RynthWindowSizeSlider, FText::Format(
			NSLOCTEXT("MattekarSettings", "RynthWindowSizeAccessible",
				"Rynth Window Size, current {0} percent{1}, default 100 percent. Scales RynthCore plugin windows independently of UI Scale."),
			FText::AsNumber(Draft.RynthWindowSize * 100.0f, &WholeNumberFormat),
			AcSettingsWidgetPrivate::ChangedText(bChanged, Presentation.bChangedMarkersSuppressed)));
	}
}

void UAcSettingsWidget::FollowRynthAvailability()
{
	if (RynthWindowSizeRow && AreRynthPluginsInUse() != bRynthWindowSizeAvailable)
	{
		if (const UAcSettingsModel* Model = GetSettingsModel())
		{
			RefreshPageRows(*Model);
			if (IsSearching())
			{
				LayOutSearchResults();
			}
		}
	}
}

void UAcSettingsWidget::HandleRynthWindowSizeChanged(float Value)
{
	if (!Shell.bRefreshing && SettingsSubsystem)
	{
		SettingsSubsystem->SetDraftRynthWindowSize(SnapRynthWindowSize(RynthWindowSizeSlider, Value));
	}
}

void UAcSettingsWidget::HandleRynthWindowSizeDown()
{
	if (SettingsSubsystem && SettingsSubsystem->GetSettingsModel())
	{
		SettingsSubsystem->SetDraftRynthWindowSize(
			SettingsSubsystem->GetSettingsModel()->GetDraft().RynthWindowSize
			- FMattekarLocalSettingsValues::RynthWindowSizeStep);
	}
}

void UAcSettingsWidget::HandleRynthWindowSizeUp()
{
	if (SettingsSubsystem && SettingsSubsystem->GetSettingsModel())
	{
		SettingsSubsystem->SetDraftRynthWindowSize(
			SettingsSubsystem->GetSettingsModel()->GetDraft().RynthWindowSize
			+ FMattekarLocalSettingsValues::RynthWindowSizeStep);
	}
}
