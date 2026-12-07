#include "Kit/AcUiSlider.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiPresentation.h"
#include "Kit/AcUiKitStyle.h"

#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Input/Events.h"
#include "Layout/Geometry.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "Widgets/Input/SSlider.h"

// ADR 0046 kit: UAcUiSlider (#2397, its first consumer Settings). The pointer checks call the built Slate slider's own
// handlers on a root geometry, as Slate routes a press and a lost capture to it.

namespace AcUiKitSliderTests
{
	UAcUiSlider* MakeSlider(const TCHAR* Name)
	{
		return NewObject<UAcUiSlider>(GetTransientPackage(),
			MakeUniqueObjectName(GetTransientPackage(), UAcUiSlider::StaticClass(), FName(Name)));
	}

	/** A left press at X (layout units from the slider's left edge) on a slider laid out Width x 30 at the origin. */
	FReply PressAt(SSlider& Slate, float Width, float X)
	{
		const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(Width, 30.0f), FSlateLayoutTransform());
		const FVector2D Position(X, 15.0f);
		const FPointerEvent Press(0, 0, Position, Position, TSet<FKey>({EKeys::LeftMouseButton}),
			EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
		return Slate.OnMouseButtonDown(Geometry, Press);
	}
}

// The slider's range, step and clamping: a press beyond either end of the track gives that end's value, a press
// between gives the value under it, and with MouseUsesStep a press lands on a whole step. Each move fires
// OnValueChanged with the new value; a lost capture (the drag's end) fires OnMouseCaptureEnd, which the audio domain's
// release sound and Settings' scale preview bind.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitSliderValueTest,
	"Mattekar.UI.Kit.Slider.RangeStepAndEvents",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitSliderValueTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitSliderTests;
	UAcUiSlider* Slider = MakeSlider(TEXT("KitTestSlider"));
	TestFalse(TEXT("a kit slider is not focusable"), Slider->IsFocusable || Slider->IsShellFocusable());
	Slider->SetMinValue(0.2f);
	Slider->SetMaxValue(0.8f);
	Slider->SetStepSize(0.1f);
	Slider->SetValue(0.5f);
	// Observers, as a window binds them: OnValueChanged sets a probe's opacity to the value, and the drag's end takes a
	// second probe out of its box (both UFUNCTIONs a dynamic delegate can call).
	UVerticalBox* Box = NewObject<UVerticalBox>(GetTransientPackage());
	UTextBlock* ValueProbe = NewObject<UTextBlock>(GetTransientPackage());
	UTextBlock* EndProbe = NewObject<UTextBlock>(GetTransientPackage());
	Box->AddChildToVerticalBox(EndProbe);
	FScriptDelegate OnValue;
	OnValue.BindUFunction(ValueProbe, TEXT("SetRenderOpacity"));
	Slider->OnValueChanged.Add(OnValue);
	FScriptDelegate OnEnd;
	OnEnd.BindUFunction(EndProbe, TEXT("RemoveFromParent"));
	Slider->OnMouseCaptureEnd.Add(OnEnd);

	const TSharedRef<SWidget> Built = Slider->TakeWidget();
	ON_SCOPE_EXIT { Slider->ReleaseSlateResources(true); };
	TestFalse(TEXT("nor is its Slate slider"), Built->SupportsKeyboardFocus());
	SSlider& Slate = static_cast<SSlider&>(Built.Get());
	TestTrue(TEXT("a press takes the mouse"), PressAt(Slate, 400.0f, 390.0f).GetMouseCaptor().IsValid());
	TestTrue(FString::Printf(TEXT("past the right end it is the maximum (%.3f)"), Slider->GetValue()),
		FMath::IsNearlyEqual(Slider->GetValue(), 0.8f));
	TestTrue(TEXT("OnValueChanged carried it"), FMath::IsNearlyEqual(ValueProbe->GetRenderOpacity(), 0.8f));
	PressAt(Slate, 400.0f, -40.0f);
	TestTrue(FString::Printf(TEXT("past the left end it is the minimum (%.3f)"), Slider->GetValue()),
		FMath::IsNearlyEqual(Slider->GetValue(), 0.2f));
	TestTrue(TEXT("OnValueChanged carried that too"), FMath::IsNearlyEqual(ValueProbe->GetRenderOpacity(), 0.2f));
	// The track runs between the indented thumb's half-widths: its middle is the middle of the range.
	PressAt(Slate, 400.0f, 200.0f);
	TestTrue(FString::Printf(TEXT("its middle is the range's (%.3f)"), Slider->GetValue()),
		FMath::IsNearlyEqual(Slider->GetValue(), 0.5f, 0.005f));
	Slider->MouseUsesStep = true;
	Slider->SynchronizeProperties();
	PressAt(Slate, 400.0f, 262.0f);
	const float Stepped = Slider->GetValue();
	// From 0.5, a press at 0.602 of the range moves one whole step.
	TestTrue(FString::Printf(TEXT("with MouseUsesStep a press lands on a whole step (%.3f)"), Stepped),
		FMath::IsNearlyEqual(Stepped, 0.6f, 0.001f));
	TestTrue(TEXT("the drag has not ended yet"), EndProbe->GetParent() == Box);
	Slate.OnMouseCaptureLost(FCaptureLostEvent(0, 0));
	TestNull(TEXT("its end fires OnMouseCaptureEnd"), EndProbe->GetParent());
	return true;
}

// The slider paints from the control tokens in both contrast variants and repaints on a contrast change: the track
// control.trackFill in a horn edge (control.trackDisabledFill off), the thumb horn in a control.markEdge rim. Built
// shell-focusable it takes the keyboard; that is build time only.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitSliderPaintTest,
	"Mattekar.UI.Kit.Slider.PaintsFromThemeAndRepaints",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitSliderPaintTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitSliderTests;
	const TOptional<bool> PriorOverride = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorOverride); };
	UAcUiSlider* Slider = MakeSlider(TEXT("KitTestSliderPaint"));
	Slider->SetShellFocusable(true);
	TestTrue(TEXT("built for a shell it is focusable"), Slider->IsShellFocusable() && Slider->IsFocusable);
	const TSharedRef<SWidget> Built = Slider->TakeWidget();
	ON_SCOPE_EXIT { Slider->ReleaseSlateResources(true); };
	TestTrue(TEXT("and so is its Slate slider"), Built->SupportsKeyboardFocus());
	AddExpectedMessage(TEXT("SetShellFocusable is build time only"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1);
	Slider->SetShellFocusable(false);
	TestTrue(TEXT("once built the call is refused"), Slider->IsShellFocusable());
	TestFalse(TEXT("not holding the keyboard, it shows no focus edge"), Slider->IsShowingShellFocus());
	for (const bool bHighContrast : {false, true})
	{
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		const TCHAR* Variant = bHighContrast ? TEXT("high contrast") : TEXT("normal");
		const AcUiKitStyle::FSliderPaint Paint = AcUiKitStyle::ResolveSlider(bHighContrast);
		const FSliderStyle& Style = Slider->GetWidgetStyle();
		TestEqual(FString::Printf(TEXT("%s: the track"), Variant), Style.NormalBarImage.TintColor.GetSpecifiedColor(),
			Paint.Track);
		TestEqual(FString::Printf(TEXT("%s: the track's edge"), Variant),
			Style.NormalBarImage.OutlineSettings.Color.GetSpecifiedColor(), Paint.TrackEdge);
		TestEqual(FString::Printf(TEXT("%s: the disabled track"), Variant),
			Style.DisabledBarImage.TintColor.GetSpecifiedColor(), Paint.TrackDisabled);
		TestEqual(FString::Printf(TEXT("%s: the thumb"), Variant), Style.NormalThumbImage.TintColor.GetSpecifiedColor(),
			Paint.Thumb);
		TestEqual(FString::Printf(TEXT("%s: the thumb's rim"), Variant),
			Style.NormalThumbImage.OutlineSettings.Color.GetSpecifiedColor(), Paint.ThumbEdge);
	}
	const AcUiKitStyle::FSliderPaint Normal = AcUiKitStyle::ResolveSlider(false);
	const AcUiKitStyle::FSliderPaint High = AcUiKitStyle::ResolveSlider(true);
	TestFalse(TEXT("the contrast variants differ, so the repaint is seen"), Normal.Track == High.Track &&
		Normal.TrackEdge == High.TrackEdge && Normal.Thumb == High.Thumb && Normal.ThumbEdge == High.ThumbEdge);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
