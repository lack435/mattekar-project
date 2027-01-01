#include "Kit/AcUiSlider.h"

#include "AcAudioDomain.h"
#include "AcBridgeLog.h"
#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitSkin.h"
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

	/** #9506: a pad's left and right set the value at once, with no A before and after; the keyboard's move on (#10651). */
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
	{
		SetRequiresControllerLock(!AcShellGamepad::IsPadKey(InKeyEvent.GetKey()));
		return SSlider::OnKeyDown(MyGeometry, InKeyEvent);
	}

	/** The edge below is its only focus mark (#9634). */
	virtual const FSlateBrush* GetFocusBrush() const override { return nullptr; }

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override
	{
		const TOptional<int32> Skinned = PaintSkinned(AllottedGeometry, OutDrawElements, LayerId, InWidgetStyle,
			bParentEnabled);
		const int32 Layer = Skinned.IsSet() ? Skinned.GetValue() : SSlider::OnPaint(Args, AllottedGeometry, MyCullingRect,
			OutDrawElements, LayerId, InWidgetStyle, bParentEnabled);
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
	/**
	 * #8689: the skin's track along the whole slider at its own height, and its handle where SSlider places the thumb
	 * (at the kit thumb's size, so the layout is the kit's); unset, with nothing drawn, without the pieces.
	 */
	TOptional<int32> PaintSkinned(const FGeometry& AllottedGeometry, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
	{
		static const FName TrackFamily(TEXT("slider_track"));
		static const FName HandleFamily(TEXT("slider_handle"));
		if (Orientation != Orient_Horizontal)
		{
			return {};
		}
		const bool bEnabled = ShouldBeEnabled(bParentEnabled);
		const AcUiKitSkin::EInteraction Interaction = AcUiKitSkin::GetInteraction(bEnabled, HasMouseCapture(),
			IsHovered());
		const AcUiSkin::FPiece* Track = AcUiSkin::Find(TrackFamily);
		const AcUiSkin::FPiece* Handle = AcUiSkin::Find(HandleFamily, AcUiKitSkin::HeldState(Interaction));
		if (!Track || !Handle)
		{
			return {};
		}
		const ESlateDrawEffect Effect = bEnabled ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
		const FLinearColor Tint = InWidgetStyle.GetColorAndOpacityTint();
		const FVector2f Size = FVector2f(AllottedGeometry.GetLocalSize());
		const float TrackHeight = FMath::Min(static_cast<float>(Track->GetBoxSize().Y), Size.Y);
		AcUiSkin::Draw(*Track, OutDrawElements, LayerId, AllottedGeometry, FVector2f(0.0f, (Size.Y - TrackHeight) * 0.5f),
			FVector2f(Size.X, TrackHeight), Effect, Tint);
		// SSlider::OnPaint's thumb place.
		const FVector2f HandleSize = GetThumbImage()->ImageSize;
		const float Indentation = GetIndentHandleAttribute().Get() ? HandleSize.X : 0.0f;
		const float Travel = Size.X - (Indentation + HandleSize.X);
		const FVector2f HandleTopLeft(FMath::Clamp(GetNormalizedValue(), 0.0f, 1.0f) * Travel + 0.5f * Indentation,
			0.5f * Size.Y - 0.5f * HandleSize.Y);
		AcUiSkin::Draw(*Handle, OutDrawElements, LayerId + 1, AllottedGeometry, HandleTopLeft, HandleSize, Effect, Tint);
		return LayerId + 1;
	}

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
