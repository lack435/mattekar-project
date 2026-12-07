#include "Kit/AcUiSlider.h"

#include "AcAudioDomain.h"
#include "AcBridgeLog.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"

#include "Rendering/DrawElements.h"
#include "Widgets/Input/SSlider.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

/** USlider's Slate slider, which draws the shell focus edge just outside itself while it holds the keyboard. */
class SAcUiSlider final : public SSlider
{
public:
	void Construct(const SSlider::FArguments& InArgs)
	{
		SSlider::Construct(InArgs);
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override
	{
		const int32 Layer = SSlider::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId,
			InWidgetStyle, bParentEnabled);
		if (!HasKeyboardFocus() && !HasAnyUserFocus().IsSet())
		{
			return Layer;
		}
		FocusOutline = AcUiKitStyle::MakeShellFocusOutline(AcUiPresentation::IsHighContrast());
		const float Outset = AcUiKitMetrics::ShellFocusOutset;
		FSlateDrawElement::MakeBox(OutDrawElements, Layer + 1,
			AllottedGeometry.ToInflatedPaintGeometry(FVector2f(Outset, Outset)), &FocusOutline,
			ESlateDrawEffect::None, FocusOutline.GetTint(InWidgetStyle));
		return Layer + 1;
	}

private:
	/** The edge's brush, resolved each paint from the contrast in effect (a draw element keeps a pointer to it). */
	mutable FSlateBrush FocusOutline;
};

UAcUiSlider::UAcUiSlider(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Kit controls never take the keyboard: in-world it stays with the game (ADR 0046 section 6).
	// A shell opts in at build time (SetShellFocusable).
	IsFocusable = false;
	SetIndentHandle(true);
	SetSliderBarColor(FLinearColor::White);
	SetSliderHandleColor(FLinearColor::White);
}

void UAcUiSlider::SetShellFocusable(bool bInShellFocusable)
{
	if (MySlider.IsValid())
	{
		// Focusability is the built Slate slider's (SSlider reads it once, at construction).
		UE_LOG(LogAcUi, Warning, TEXT("Kit: %s is already built; SetShellFocusable is build time only and was "
			"refused"), *GetPathName());
		return;
	}
	bShellFocusable = bInShellFocusable;
	IsFocusable = bInShellFocusable;
}

bool UAcUiSlider::IsShowingShellFocus() const
{
	return bShellFocusable && MySlider.IsValid() &&
		(MySlider->HasKeyboardFocus() || MySlider->HasAnyUserFocus().IsSet());
}

void UAcUiSlider::ApplyTheme()
{
	SetWidgetStyle(AcUiKitStyle::MakeSliderStyle(AcUiKitStyle::ResolveSlider(AcUiPresentation::IsHighContrast())));
}

TSharedRef<SWidget> UAcUiSlider::RebuildWidget()
{
	// The style first: the Slate slider keeps a pointer to it.
	ApplyTheme();
	// USlider::RebuildWidget's slider, as the kit's own Slate class (the focus edge).
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	MySlider = SNew(SAcUiSlider)
		.Style(&WidgetStyle)
		.IsFocusable(IsFocusable)
		.OnMouseCaptureBegin(BIND_UOBJECT_DELEGATE(FSimpleDelegate, HandleOnMouseCaptureBegin))
		.OnMouseCaptureEnd(BIND_UOBJECT_DELEGATE(FSimpleDelegate, HandleOnMouseCaptureEnd))
		.OnControllerCaptureBegin(BIND_UOBJECT_DELEGATE(FSimpleDelegate, HandleOnControllerCaptureBegin))
		.OnControllerCaptureEnd(BIND_UOBJECT_DELEGATE(FSimpleDelegate, HandleOnControllerCaptureEnd))
		.OnValueChanged(BIND_UOBJECT_DELEGATE(FOnFloatValueChanged, HandleOnValueChanged))
		.PreventThrottling(bPreventThrottling);
PRAGMA_ENABLE_DEPRECATION_WARNINGS
	// The kit control carries its own interface cue, however late its panel adds it (#2424).
	UAcAudioDomain::BindInterfaceControlInWorld(*this);
	if (!IsTemplate() && !IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// Text Scale, High Contrast and a theme reload repaint the slider (AcTextStyle).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { ApplyTheme(); });
	}
	return MySlider.ToSharedRef();
}

void UAcUiSlider::SynchronizeProperties()
{
	// The kit's paint, before USlider hands its style to a built slider.
	ApplyTheme();
	Super::SynchronizeProperties();
}

#if WITH_EDITOR
const FText UAcUiSlider::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
