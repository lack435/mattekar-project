#include "Kit/AcUiVitalMeter.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "Kit/AcUiKitStyle.h"

#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

// ADR 0046 P3-10 kit: the vital meter. It paints the theme's meter group on the control track, in the
// field edge, in both variants and for each vital, repaints on a contrast change, fills the share of
// its values, and takes no clicks.

namespace AcUiKitVitalMeterTests
{
	const TCHAR* TokenFor(EAcUiVital Vital)
	{
		return Vital == EAcUiVital::Stamina ? TEXT("meter.stamina")
			: Vital == EAcUiVital::Mana ? TEXT("meter.mana") : TEXT("meter.health");
	}

	FLinearColor Tint(const FSlateBrush& Brush)
	{
		return Brush.TintColor.GetSpecifiedColor();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitVitalMeterPaintsTest,
	"Mattekar.UI.Kit.VitalMeter.PaintsMeterTokens",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitVitalMeterPaintsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitVitalMeterTests;
	const TOptional<bool> PriorContrast = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorContrast); };
	const FAcUiResolvedTheme& Theme = AcUiTheme::Get();
	for (const bool bHighContrast : {false, true})
	{
		const TCHAR* Variant = bHighContrast ? TEXT("high contrast") : TEXT("normal");
		for (const EAcUiVital Vital : {EAcUiVital::Health, EAcUiVital::Stamina, EAcUiVital::Mana})
		{
			const AcUiKitStyle::FVitalMeterPaint Paint = AcUiKitStyle::ResolveVitalMeter(Vital, bHighContrast);
			TestEqual(FString::Printf(TEXT("%s %s: the fill is its meter token"), TokenFor(Vital), Variant),
				Paint.Fill, Theme.Get(TokenFor(Vital), bHighContrast));
			TestEqual(FString::Printf(TEXT("%s %s: the track is control.trackFill"), TokenFor(Vital), Variant),
				Paint.Track, Theme.Get(TEXT("control.trackFill"), bHighContrast));
			TestEqual(FString::Printf(TEXT("%s %s: the edge is control.fieldEdge"), TokenFor(Vital), Variant),
				Paint.Edge, Theme.Get(TEXT("control.fieldEdge"), bHighContrast));
			const FProgressBarStyle Style = AcUiKitStyle::MakeVitalMeterStyle(Paint);
			TestEqual(FString::Printf(TEXT("%s %s: the style fills in it"), TokenFor(Vital), Variant),
				Tint(Style.FillImage), Paint.Fill);
			TestEqual(FString::Printf(TEXT("%s %s: on the track"), TokenFor(Vital), Variant),
				Tint(Style.BackgroundImage), Paint.Track);
			TestEqual(FString::Printf(TEXT("%s %s: in the edge"), TokenFor(Vital), Variant),
				Style.BackgroundImage.OutlineSettings.Color.GetSpecifiedColor(), Paint.Edge);
			TestTrue(FString::Printf(TEXT("%s %s: a 1 px edge"), TokenFor(Vital), Variant),
				FMath::IsNearlyEqual(Style.BackgroundImage.OutlineSettings.Width, 1.0f));
		}
	}

	// A built meter paints its vital in the variant in effect, and repaints when either changes.
	UAcUiVitalMeter* Meter = NewObject<UAcUiVitalMeter>(GetTransientPackage());
	AcUiPresentation::SetHighContrastOverride(false);
	TSharedRef<SWidget> Built = Meter->TakeWidget();
	ON_SCOPE_EXIT { Meter->ReleaseSlateResources(true); };
	TestEqual(TEXT("a new meter shows health"), Tint(Meter->GetWidgetStyle().FillImage),
		Theme.Get(TEXT("meter.health"), false));
	Meter->SetVital(EAcUiVital::Mana);
	TestEqual(TEXT("a mana meter fills in meter.mana"), Tint(Meter->GetWidgetStyle().FillImage),
		Theme.Get(TEXT("meter.mana"), false));
	// The override repaints what registered for a presentation refresh, as a Settings change does.
	AcUiPresentation::SetHighContrastOverride(true);
	TestEqual(TEXT("high contrast repaints it"), Tint(Meter->GetWidgetStyle().FillImage),
		Theme.Get(TEXT("meter.mana"), true));
	TestFalse(TEXT("the meter takes no clicks"), Meter->GetVisibility() == ESlateVisibility::Visible);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitVitalMeterShareTest,
	"Mattekar.UI.Kit.VitalMeter.FillsItsShare",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitVitalMeterShareTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TestTrue(TEXT("61 of 140"), FMath::IsNearlyEqual(UAcUiVitalMeter::ShareOf(61, 140), 61.0f / 140.0f));
	TestTrue(TEXT("an unknown maximum is empty"), FMath::IsNearlyZero(UAcUiVitalMeter::ShareOf(50, 0)));
	TestTrue(TEXT("more than the maximum is full"), FMath::IsNearlyEqual(UAcUiVitalMeter::ShareOf(200, 100), 1.0f));
	TestTrue(TEXT("less than nothing is empty"), FMath::IsNearlyZero(UAcUiVitalMeter::ShareOf(-5, 100)));
	UAcUiVitalMeter* Meter = NewObject<UAcUiVitalMeter>(GetTransientPackage());
	Meter->SetValues(30, 120);
	TestTrue(TEXT("SetValues fills the share"), FMath::IsNearlyEqual(Meter->GetPercent(), 0.25f));
	TestTrue(TEXT("and keeps the values"), Meter->GetCurrent() == 30 && Meter->GetMaximum() == 120);
	Meter->SetValues(-3, -1);
	TestTrue(TEXT("negative values read as nothing"), Meter->GetCurrent() == 0 && Meter->GetMaximum() == 0 &&
		FMath::IsNearlyZero(Meter->GetPercent()));
	return true;
}

#endif
