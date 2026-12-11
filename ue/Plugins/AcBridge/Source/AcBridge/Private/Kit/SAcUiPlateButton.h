#pragma once

#include "AcUiClassicArt.h"
#include "Misc/Optional.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Input/SButton.h"

namespace AcUiHoverGlow
{
	/** The glow's share of the button's width and height: a round light over the middle, inside the plate's border. */
	inline constexpr float WidthShare = 0.95f;
	inline constexpr float HeightShare = 0.9f;

	/** The light a bar's enamel takes under the pointer: its own hue, brighter (the blue bar's, or the red's). */
	inline FLinearColor BarLight(bool bDestructive)
	{
		return bDestructive ? FLinearColor(0.95f, 0.22f, 0.08f) : FLinearColor(0.30f, 0.42f, 0.95f);
	}

	/**
	 * #7687 Classic: retail's rollover light over a bar button's middle, Light added to what is painted there
	 * (FindHoverGlow); nothing outside Classic. Returns whether it drew, at Layer.
	 */
	inline bool Paint(const FGeometry& Geometry, FSlateWindowElementList& OutDrawElements, int32 Layer,
		const FWidgetStyle& Style, const FLinearColor& Light)
	{
		const FSlateBrush* Glow = AcUiClassicArt::FindHoverGlow();
		if (!Glow)
		{
			return false;
		}
		const FVector2f Size = FVector2f(Geometry.GetLocalSize());
		const FVector2f GlowSize(Size.X * WidthShare, Size.Y * HeightShare);
		FSlateDrawElement::MakeBox(OutDrawElements, Layer,
			Geometry.ToPaintGeometry(GlowSize, FSlateLayoutTransform((Size - GlowSize) * 0.5f)), Glow,
			ESlateDrawEffect::PreMultipliedAlpha, Light * Style.GetColorAndOpacityTint());
		return true;
	}
}

/**
 * A kit button's Slate button (UAcUiButton): SButton, plus Classic's rollover light (#7687). While SetHoverGlow gives a
 * light and the pointer is over the enabled button, a soft round glow of it is added over its middle, between the
 * plate's art and the label (AcUiHoverGlow).
 */
class SAcUiPlateButton final : public SButton
{
public:
	void SetHoverGlow(const TOptional<FLinearColor>& InLight)
	{
		if (Light != InLight)
		{
			Light = InLight;
			Invalidate(EInvalidateWidgetReason::Paint);
		}
	}
	bool HasHoverGlow() const { return Light.IsSet(); }

	/** The focus it holds came from a pointer press: a shell button shows its focus edge for the keyboard's only (#7714). */
	bool WasFocusedByPointer() const { return bFocusedByPointer; }

	virtual FReply OnFocusReceived(const FGeometry& MyGeometry, const FFocusEvent& InFocusEvent) override
	{
		// Set before SButton's delegate, which the owner's focus edge reads.
		bFocusedByPointer = InFocusEvent.GetCause() == EFocusCause::Mouse;
		return SButton::OnFocusReceived(MyGeometry, InFocusEvent);
	}

	/** Called when a key reaches the button while it holds a pointer's focus: the keyboard has it now. */
	void SetOnKeyboardTookFocus(const FSimpleDelegate& InDelegate) { KeyboardTookFocus = InDelegate; }

	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override
	{
		if (bFocusedByPointer)
		{
			bFocusedByPointer = false;
			KeyboardTookFocus.ExecuteIfBound();
		}
		return SButton::OnKeyDown(MyGeometry, InKeyEvent);
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override
	{
		const bool bEnabled = ShouldBeEnabled(bParentEnabled);
		if (!Light.IsSet() || !IsHovered() || !bEnabled || !AcUiClassicArt::FindHoverGlow())
		{
			return SButton::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle,
				bParentEnabled);
		}
		// SButton's own paint of an enabled button (its plate, then its content), with the light between the two.
		if (const FSlateBrush* Plate = GetBorderImage(); Plate && Plate->DrawAs != ESlateBrushDrawType::NoDrawType)
		{
			FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), Plate,
				ESlateDrawEffect::None, Plate->GetTint(InWidgetStyle) * InWidgetStyle.GetColorAndOpacityTint() *
					GetBorderBackgroundColor().GetColor(InWidgetStyle));
		}
		AcUiHoverGlow::Paint(AllottedGeometry, OutDrawElements, LayerId, InWidgetStyle, Light.GetValue());
		return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle,
			bEnabled);
	}

private:
	/** SetHoverGlow's light; unset draws none. */
	TOptional<FLinearColor> Light;
	FSimpleDelegate KeyboardTookFocus;
	bool bFocusedByPointer = false;
};
