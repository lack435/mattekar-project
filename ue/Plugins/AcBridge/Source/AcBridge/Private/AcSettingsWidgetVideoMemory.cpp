#include "AcSettingsWidget.h"

#include "AcBridgeSubsystem.h"
#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcTextStyle.h"
#include "AcVideoMemoryEstimate.h"
#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "MattekarSettingsSubsystem.h"

// #4679: Settings > Graphics' video memory meter. What the settings being edited would use against the budget Windows
// gives the game, before Apply: the live use, less the modelled cost of the settings in force, plus the draft's. It warns;
// it never caps a setting.

using AcSettingsWidgetPrivate::AddVertical;
using AcSettingsWidgetPrivate::MakeBody;

/** How often the meter takes a fresh reading while Graphics shows (the world's use moves as it streams). */
static constexpr double GAcVideoMemoryRefreshSeconds = 1.0;

static FText AcGigabytes(uint64 Bytes)
{
	FNumberFormattingOptions OneDecimal;
	OneDecimal.MinimumFractionalDigits = 1;
	OneDecimal.MaximumFractionalDigits = 1;
	return FText::AsNumber(Bytes / (1024.0 * 1024.0 * 1024.0), &OneDecimal);
}

static FText AcVideoMemoryMeterText(const FAcVideoMemoryEstimate& Estimate)
{
	if (Estimate.Band == EAcVideoMemoryBand::Unknown)
	{
		return NSLOCTEXT("MattekarSettings", "VideoMemoryUnknown", "Video memory: not measured on this system.");
	}
	const FText Amount = FText::Format(Estimate.bApproximate
		? NSLOCTEXT("MattekarSettings", "VideoMemoryAmountApproximate", "Video memory: about {0} of {1} GB in a typical place")
		: NSLOCTEXT("MattekarSettings", "VideoMemoryAmount", "Video memory: about {0} of {1} GB"),
		AcGigabytes(Estimate.Bytes), AcGigabytes(Estimate.BudgetBytes));
	switch (Estimate.Band)
	{
	case EAcVideoMemoryBand::Tight:
		return FText::Format(NSLOCTEXT("MattekarSettings", "VideoMemoryTight",
			"{0}. Tight: teleports and busy towns may stutter."), Amount);
	case EAcVideoMemoryBand::Over:
		return FText::Format(NSLOCTEXT("MattekarSettings", "VideoMemoryOver",
			"{0}. Too close to the limit: likely to stutter badly or crash the graphics driver. Lower Overall Quality, Resolution or Resolution Scale."),
			Amount);
	default:
		return FText::Format(NSLOCTEXT("MattekarSettings", "VideoMemoryComfortable", "{0}."), Amount);
	}
}

void UAcSettingsWidget::AddVideoMemoryRow()
{
	VideoMemoryValue = MakeBody(WidgetTree, TEXT("VideoMemoryValue"), FText::GetEmpty());
	AddVertical(SettingsRows, VideoMemoryValue, FMargin(0.0f, 2.0f));
	JoinSearchRows(SettingsRows->GetChildrenCount() - 1, NSLOCTEXT("MattekarSettings", "VideoMemorySearchName", "Video Memory"),
		NSLOCTEXT("MattekarSettings", "VideoMemorySearchWords", "vram gpu graphics card stutter"));
	VideoMemoryRefreshedSeconds = 0.0;
}

void UAcSettingsWidget::RefreshVideoMemoryRow(const UAcSettingsModel& Model)
{
	if (!VideoMemoryValue) { return; }
	VideoMemoryRefreshedSeconds = FPlatformTime::Seconds();
	const UAcBridgeSubsystem* Bridge = GetWorld() ? GetWorld()->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const FAcVideoMemoryEstimate Estimate = AcVideoMemory::Estimate(FAcVideoMemoryModel::Get(), AcVideoMemory::Read(),
		Bridge && Bridge->WasLastFrameInWorld(), Model.GetCommittedEngine(), Model.GetDraftEngine());
	const FText Text = AcVideoMemoryMeterText(Estimate);
	VideoMemoryValue->SetText(Text);
	// The band is in the words too, so colour is never the only sign of it.
	VideoMemoryValue->SetColorAndOpacity(FSlateColor(
		Estimate.Band == EAcVideoMemoryBand::Over ? AcTextStyle::Negative()
		: Estimate.Band == EAcVideoMemoryBand::Tight ? AcTextStyle::Warning()
		: Estimate.Band == EAcVideoMemoryBand::Unknown ? AcTextStyle::TextMuted() : AcTextStyle::Positive()));
	AcSettingsWidgetPrivate::SetSettingsAccessibleText(VideoMemoryValue, Text);
}

void UAcSettingsWidget::TickVideoMemoryRow()
{
	if (!VideoMemoryValue || !SettingsSubsystem || FPlatformTime::Seconds() - VideoMemoryRefreshedSeconds < GAcVideoMemoryRefreshSeconds)
	{
		return;
	}
	if (const UAcSettingsModel* Model = SettingsSubsystem->GetSettingsModel()) { RefreshVideoMemoryRow(*Model); }
}
