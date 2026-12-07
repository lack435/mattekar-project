#include "Kit/AcUiVitalMeter.h"

#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

UAcUiVitalMeter::UAcUiVitalMeter(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// A meter shows; it takes no clicks (a row above it selects).
	SetVisibilityInternal(ESlateVisibility::HitTestInvisible);
	SetPercent(0.0f);
}

void UAcUiVitalMeter::SetVital(EAcUiVital InVital)
{
	if (Vital != InVital)
	{
		Vital = InVital;
		ApplyTheme();
	}
}

void UAcUiVitalMeter::SetValues(int32 InCurrent, int32 InMaximum)
{
	Current = FMath::Max(InCurrent, 0);
	Maximum = FMath::Max(InMaximum, 0);
	SetPercent(ShareOf(Current, Maximum));
}

float UAcUiVitalMeter::ShareOf(int32 InCurrent, int32 InMaximum)
{
	return InMaximum > 0
		? FMath::Clamp(static_cast<float>(InCurrent) / static_cast<float>(InMaximum), 0.0f, 1.0f)
		: 0.0f;
}

void UAcUiVitalMeter::ApplyTheme()
{
	SetWidgetStyle(AcUiKitStyle::MakeVitalMeterStyle(
		AcUiKitStyle::ResolveVitalMeter(Vital, AcUiPresentation::IsHighContrast())));
	// The colour is the fill brush's; the fill sits inside the track's edge.
	SetFillColorAndOpacity(FLinearColor::White);
	SetBorderPadding(FVector2D(AcUiKitMetrics::VitalMeterEdgeWidth, AcUiKitMetrics::VitalMeterEdgeWidth));
}

TSharedRef<SWidget> UAcUiVitalMeter::RebuildWidget()
{
	TSharedRef<SWidget> Built = Super::RebuildWidget();
	if (!IsTemplate() && !IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// High Contrast and a theme reload repaint the meter (AcTextStyle).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { ApplyTheme(); });
	}
	ApplyTheme();
	SetPercent(ShareOf(Current, Maximum));
	return Built;
}

void UAcUiVitalMeter::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	// A designer edit to the vital or the values reaches a built meter here.
	ApplyTheme();
	SetPercent(ShareOf(Current, Maximum));
}

#if WITH_EDITOR
const FText UAcUiVitalMeter::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
