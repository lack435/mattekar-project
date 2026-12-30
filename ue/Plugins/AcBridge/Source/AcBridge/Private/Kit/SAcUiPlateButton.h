#pragma once

#include "AcGamepad.h"
#include "AcShellGamepad.h"
#include "AcUiClassicArt.h"
#include "AcUiPresentation.h"
#include "AcUiSkin.h"
#include "Kit/AcUiKitSkin.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiKitTypes.h"
#include "Kit/AcUiPadLight.h"
#include "Kit/AcUiSoftLight.h"
#include "Layout/ArrangedChildren.h"
#include "Layout/FlowDirection.h"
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

/** #8689: what a kit button draws from the skin in effect (SAcUiPlateButton::SetSkin). */
struct FAcUiButtonSkin
{
	enum class EKind : uint8
	{
		/** The style's own plates (tokens, or Classic's art). */
		None,
		/** A plated role's button piece, stretched over the box (button_red, button_grey, or their low pieces). */
		Plate,
		/** A round gem in a square centred in the box, lit while toggled, with Sign over it when given. */
		Gem,
		/** Family's piece in a square centred in the box (a window button, a stepper arrow). */
		Fixed,
		/** Family's piece stretched over the box in ready, hover or held (a menu's row: menu_row). */
		Row,
	};

	EKind Kind = EKind::None;
	/** Plate: the role, whose family follows the box's height. */
	EAcUiButtonRole Role = EAcUiButtonRole::Secondary;
	/** Fixed: the family. Gem: the sign's family (none: no sign). */
	FName Family;
	/** The art carries the glyph (a sign, winbtn_close's cross, a stepper's arrow): the label is not drawn. */
	bool bArtCarriesGlyph = false;
	/** Shown as on: a gem is lit, a plate held down. */
	bool bToggled = false;
	/** #8689: shell keyboard focus shows the skin's hover state rather than a white focus box over the bevel. */
	bool bShellFocused = false;
	/** #8689: Fixed copies drawn side-by-side (2 for double-chevron first/last page arrows). */
	int32 RepeatCount = 1;

	bool operator==(const FAcUiButtonSkin& Other) const
	{
		return Kind == Other.Kind && Role == Other.Role && Family == Other.Family &&
			bArtCarriesGlyph == Other.bArtCarriesGlyph && bToggled == Other.bToggled &&
			bShellFocused == Other.bShellFocused && RepeatCount == Other.RepeatCount;
	}
};

/**
 * A kit button's Slate button (UAcUiButton): SButton, plus Classic's rollover light (#7687). While SetHoverGlow gives a
 * light and the pointer is over the enabled button, a soft round glow of it is added over its middle, between the
 * plate's art and the label (AcUiHoverGlow). #8689: with a skin (SetSkin) it draws the skin's piece for its state
 * instead, over its box grown by the piece's glow padding, so the layout does not move; the style's plates then draw
 * nothing. Without the piece it paints as SButton.
 */
class SAcUiPlateButton final : public SButton
{
public:
	void SetSkin(const FAcUiButtonSkin& InSkin)
	{
		if (!(Skin == InSkin))
		{
			Skin = InSkin;
			Invalidate(EInvalidateWidgetReason::Paint);
		}
	}
	const FAcUiButtonSkin& GetSkin() const { return Skin; }

	/** Minimum desired box size from the theme's `size` tokens (0 per axis leaves SButton's desired size). */
	void SetMinBoxSize(const FVector2f& InMinBoxSize)
	{
		if (!MinBoxSize.Equals(InMinBoxSize, 0.01f))
		{
			MinBoxSize = InMinBoxSize;
			Invalidate(EInvalidateWidgetReason::Layout);
		}
	}
	FVector2f GetMinBoxSize() const { return MinBoxSize; }

	/** The skin's piece for the button's state at a box of Size; null without one. */
	const AcUiSkin::FPiece* FindSkinPiece(AcUiKitSkin::EInteraction Interaction, const FVector2f& Size) const
	{
		using namespace AcUiKitSkin;
		switch (Skin.Kind)
		{
		case FAcUiButtonSkin::EKind::Plate:
		{
			const FName Family = ButtonFamily(Skin.Role, Size.Y);
			if (Interaction == EInteraction::Disabled)
			{
				// The low pieces have no disabled picture; the full one's box is the same.
				return AcUiSkin::Find(ButtonFamily(Skin.Role, 0.0f), PressState(Interaction));
			}
			// An active toggle shows held down, as Classic's bar does.
			const EInteraction Shown = Skin.bToggled ? EInteraction::Pressed : Interaction;
			return AcUiSkin::Find(Family, PressState(Shown));
		}
		case FAcUiButtonSkin::EKind::Gem:
			return AcUiSkin::Find(GemFamily(FMath::Min(Size.X, Size.Y)), GemState(Skin.bToggled, Interaction));
		case FAcUiButtonSkin::EKind::Fixed:
			return AcUiSkin::Find(EffectiveFixedFamily(), HeldState(Interaction));
		case FAcUiButtonSkin::EKind::Row:
			return AcUiSkin::Find(Skin.Family, HeldState(Interaction));
		default:
			return nullptr;
		}
	}

	/** While the pad is on it (#10353): a glyph takes no light around it, and a bare button gets a plate. */
	void SetPadLightShape(bool bInGlyph, bool bInBare)
	{
		bIsGlyph = bInGlyph;
		bIsBare = bInBare;
	}

	void SetHoverGlow(const TOptional<FLinearColor>& InLight)
	{
		if (Light != InLight)
		{
			Light = InLight;
			Invalidate(EInvalidateWidgetReason::Paint);
		}
	}
	bool HasHoverGlow() const { return Light.IsSet(); }

	/** #9476: the plate is lit from within (UAcUiButton::SetLuminous); unset, the style's own plate. */
	struct FLuminous
	{
		bool bFocusEdge = false;
		/** Reduced motion: the glow holds still. */
		bool bStill = false;
		bool operator==(const FLuminous& Other) const { return bFocusEdge == Other.bFocusEdge && bStill == Other.bStill; }
	};
	void SetLuminous(const TOptional<FLuminous>& InLuminous)
	{
		if (Luminous != InLuminous)
		{
			Luminous = InLuminous;
			// It breathes, and its light eases.
			ForceVolatile(Luminous.IsSet());
			Invalidate(EInvalidateWidgetReason::Paint);
		}
	}
	bool IsLuminous() const { return Luminous.IsSet(); }

	/** The focus it holds came from a pointer press: a shell button shows its focus edge for the keyboard's only (#7714). */
	bool WasFocusedByPointer() const { return bFocusedByPointer; }

	/** #9506: the button takes the focus while a gamepad may play, and is the mouse's alone otherwise. */
	void SetPadFocusable(bool bInPadFocusable) { bPadFocusable = bInPadFocusable; }

	virtual bool SupportsKeyboardFocus() const override
	{
		return SButton::SupportsKeyboardFocus() || (bPadFocusable && AcGamepad::IsEnabled());
	}

	/** The kit's edge is its only focus mark (#10350): a shell button's own plate carries it, or OnPaint draws it. */
	virtual const FSlateBrush* GetFocusBrush() const override { return nullptr; }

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
		const bool bPadHere = FAcUiPadLight::IsOn(*this) && !Luminous;
		const bool bGlows = bPadHere && !bIsGlyph;
		if (bGlows)
		{
			LayerId = PadLight.PaintGlow(OutDrawElements, LayerId, AllottedGeometry, InWidgetStyle) + 1;
		}
		const int32 Layer = PaintButton(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle,
			bParentEnabled);
		if (bPadHere)
		{
			return PadLight.PaintEdge(OutDrawElements, Layer + 1, AllottedGeometry, InWidgetStyle, bGlows ? FAcUiPadLight::GlowEdgeOut : 0.0f);
		}
		// A skin's piece carries no edge, and a button that only the pad focuses has none in its style.
		const bool bPlateEdge = SButton::SupportsKeyboardFocus() && Skin.Kind == FAcUiButtonSkin::EKind::None;
		if (bPlateEdge || !AcShellGamepad::ShowsFocus(*this))
		{
			return Layer;
		}
		FocusOutline = AcUiKitStyle::MakeShellFocusOutline(AcUiPresentation::IsHighContrast());
		FSlateDrawElement::MakeBox(OutDrawElements, Layer + 1, AllottedGeometry.ToPaintGeometry(), &FocusOutline,
			ESlateDrawEffect::None, FocusOutline.GetTint(InWidgetStyle));
		return Layer + 1;
	}

private:
	bool bIsGlyph = false;
	bool bIsBare = false;
	FAcUiPadLight PadLight;

	int32 PaintButton(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const
	{
		const bool bEnabled = ShouldBeEnabled(bParentEnabled);
		if (Luminous && bEnabled)
		{
			LayerId = PaintLuminous(Args, AllottedGeometry, OutDrawElements, LayerId, InWidgetStyle) + 1;
			return SButton::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle,
				bParentEnabled);
		}
		if (bIsBare && bEnabled && FAcUiPadLight::IsOn(*this))
		{
			PadLight.PaintPlate(OutDrawElements, LayerId, AllottedGeometry, InWidgetStyle, IsPressed());
			return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId + 1,
				InWidgetStyle, bEnabled);
		}
		if (Skin.Kind != FAcUiButtonSkin::EKind::None)
		{
			AcUiKitSkin::EInteraction Interaction = AcUiKitSkin::GetInteraction(bEnabled, IsPressed(), IsHovered());
			if (Skin.bShellFocused && Interaction == AcUiKitSkin::EInteraction::Ready)
			{
				Interaction = AcUiKitSkin::EInteraction::Hover;
			}
			if (const AcUiSkin::FPiece* Piece = FindSkinPiece(Interaction, FVector2f(AllottedGeometry.GetLocalSize())))
			{
				return PaintSkinned(*Piece, Interaction, Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId,
					InWidgetStyle, bEnabled);
			}
		}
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

	int32 PaintLuminous(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle) const
	{
		const double Now = Args.GetCurrentTime();
		// The first paint shows the state it is in; later ones ease to it.
		const float Step = LightSeconds > 0.0 ? static_cast<float>(FMath::Clamp(Now - LightSeconds, 0.0, 0.25)) : 1.0f;
		LightSeconds = Now;
		PlateLight.Hover = FMath::FInterpConstantTo(PlateLight.Hover, IsHovered() ? 1.0f : 0.0f, Step, 7.0f);
		PlateLight.Press = FMath::FInterpConstantTo(PlateLight.Press, IsPressed() ? 1.0f : 0.0f, Step, 14.0f);
		// The pad's place is the one that glows.
		PlateLight.Around = FMath::FInterpConstantTo(PlateLight.Around,
			FAcUiPadLight::IsElsewhere(*this) ? 0.0f : 1.0f, Step, 6.0f);
		PlateLight.Glow = AcUiSoftLight::GlowAt(Now, Luminous->bStill);
		PlateLight.bFocusEdge = Luminous->bFocusEdge;
		return AcUiSoftLight::PaintPlate(OutDrawElements, LayerId, AllottedGeometry, PlateLight,
			InWidgetStyle.GetColorAndOpacityTint().A);
	}

	/** Under RTL flow, mirror horizontal page-arrow families so previous/first and next/last point in flow direction. */
	FName EffectiveFixedFamily() const
	{
		if (GSlateFlowDirection == EFlowDirection::RightToLeft)
		{
			static const FName PageLeft(TEXT("page_arrow_left"));
			static const FName PageRight(TEXT("page_arrow_right"));
			if (Skin.Family == PageLeft)
			{
				return PageRight;
			}
			if (Skin.Family == PageRight)
			{
				return PageLeft;
			}
		}
		return Skin.Family;
	}

	int32 PaintSkinned(const AcUiSkin::FPiece& Piece, AcUiKitSkin::EInteraction Interaction, const FPaintArgs& Args,
		const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bEnabled) const
	{
		const FVector2f Size = FVector2f(AllottedGeometry.GetLocalSize());
		const FLinearColor Tint = InWidgetStyle.GetColorAndOpacityTint();
		if (Skin.Kind == FAcUiButtonSkin::EKind::Plate || Skin.Kind == FAcUiButtonSkin::EKind::Row)
		{
			AcUiSkin::Draw(Piece, OutDrawElements, LayerId, AllottedGeometry, FVector2f::ZeroVector, Size,
				ESlateDrawEffect::None, Tint);
		}
		else if (Skin.Kind == FAcUiButtonSkin::EKind::Fixed)
		{
			// #8689: pieces without their own disabled picture (e.g. page_arrow_left/right) draw at half strength
			// when disabled (ACUI standards/02_colors.md:55).
			const bool bDimMissingDisabled = Interaction == AcUiKitSkin::EInteraction::Disabled &&
				!AcUiSkin::HasExactState(EffectiveFixedFamily(), AcUiKitSkin::HeldState(Interaction));
			const FLinearColor PieceTint = bDimMissingDisabled ? Tint * FLinearColor(0.5f, 0.5f, 0.5f, 1.0f) : Tint;
			const FVector2f Box = FVector2f(Piece.GetBoxSize());
			if (Skin.RepeatCount > 1 && Box.X > 0.0f && Box.Y > 0.0f)
			{
				// Double chevrons (<< / >>): overlap slightly so both arrows read cleanly inside the button box.
				const float StepRatio = 0.65f;
				const float TotalWidth = Box.X * (1.0f + StepRatio * static_cast<float>(Skin.RepeatCount - 1));
				const float Scale = FMath::Min(1.0f, FMath::Min(Size.X / TotalWidth, Size.Y / Box.Y));
				const FVector2f Drawn = Box * Scale;
				const float Step = Drawn.X * StepRatio;
				const float SpanX = Drawn.X + Step * static_cast<float>(Skin.RepeatCount - 1);
				const float StartX = (Size.X - SpanX) * 0.5f;
				const float TopY = (Size.Y - Drawn.Y) * 0.5f;
				for (int32 Copy = 0; Copy < Skin.RepeatCount; ++Copy)
				{
					AcUiSkin::Draw(Piece, OutDrawElements, LayerId, AllottedGeometry,
						FVector2f(StartX + Step * static_cast<float>(Copy), TopY), Drawn,
						ESlateDrawEffect::None, PieceTint);
				}
			}
			else if (FMath::Abs(Box.X - Box.Y) > 1.0f)
			{
				AcUiKitSkin::DrawCentredBox(Piece, OutDrawElements, LayerId, AllottedGeometry, FVector2f::ZeroVector,
					Size, ESlateDrawEffect::None, PieceTint);
			}
			else
			{
				AcUiKitSkin::DrawCentredSquare(Piece, OutDrawElements, LayerId, AllottedGeometry, FVector2f::ZeroVector,
					Size, ESlateDrawEffect::None, PieceTint);
			}
		}
		else
		{
			AcUiKitSkin::DrawCentredSquare(Piece, OutDrawElements, LayerId, AllottedGeometry, FVector2f::ZeroVector,
				Size, ESlateDrawEffect::None, Tint);
		}
		int32 Layer = LayerId + 1;
		bool bGlyphDrawn = Skin.bArtCarriesGlyph;
		if (Skin.Kind == FAcUiButtonSkin::EKind::Gem && !Skin.Family.IsNone())
		{
			// The sign over its gem, at half strength while the gem cannot be used (ACUI 05_controls).
			if (const AcUiSkin::FPiece* Sign = AcUiSkin::Find(Skin.Family, AcUiKitSkin::SignState(Skin.bToggled)))
			{
				const FLinearColor SignTint = Interaction == AcUiKitSkin::EInteraction::Disabled
					? Tint * FLinearColor(0.5f, 0.5f, 0.5f, 1.0f) : Tint;
				AcUiKitSkin::DrawCentredSquare(*Sign, OutDrawElements, Layer, AllottedGeometry, FVector2f::ZeroVector,
					Size, ESlateDrawEffect::None, SignTint);
				++Layer;
				bGlyphDrawn = true;
			}
		}
		// A shell's focus edge, which the style carries on its otherwise empty plates.
		if (const FSlateBrush* Plate = GetBorderImage(); Plate && Plate->DrawAs != ESlateBrushDrawType::NoDrawType)
		{
			FSlateDrawElement::MakeBox(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(), Plate,
				ESlateDrawEffect::None, Plate->GetTint(InWidgetStyle) * Tint *
					GetBorderBackgroundColor().GetColor(InWidgetStyle));
			++Layer;
		}
		if (bGlyphDrawn)
		{
			return Layer;
		}
		if (!bEnabled)
		{
			// #8689: skinned buttons already paint their disabled plate and resolve their disabled label colour
			// (ACUI ink_disabled #7D7A73). Paint the content with DisabledForeground without Slate's DisabledEffect
			// so disabled labels on buttons and context menus are not dimmed twice.
			FArrangedChildren ArrangedChildren(EVisibility::Visible);
			ArrangeChildren(AllottedGeometry, ArrangedChildren);
			if (ArrangedChildren.Num() > 0)
			{
				const FArrangedWidget& TheChild = ArrangedChildren[0];
				const FWidgetStyle ChildStyle = FWidgetStyle(InWidgetStyle)
					.BlendColorAndOpacityTint(GetColorAndOpacity())
					.SetForegroundColor(GetDisabledForegroundColor());
				return TheChild.Widget->Paint(Args.WithNewParent(this), TheChild.Geometry, MyCullingRect,
					OutDrawElements, Layer + 1, ChildStyle, /*bParentEnabled=*/ true);
			}
			return Layer;
		}
		return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, Layer, InWidgetStyle,
			bEnabled);
	}

	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override
	{
		FVector2D Desired = SButton::ComputeDesiredSize(LayoutScaleMultiplier);
		if (MinBoxSize.X > 0.0f)
		{
			Desired.X = FMath::Max(Desired.X, static_cast<double>(MinBoxSize.X));
		}
		if (MinBoxSize.Y > 0.0f)
		{
			Desired.Y = FMath::Max(Desired.Y, static_cast<double>(MinBoxSize.Y));
		}
		return Desired;
	}

	/** SetSkin's art; None paints as SButton. */
	FAcUiButtonSkin Skin;
	/** Minimum desired size in layout units (0 leaves SButton's own). */
	FVector2f MinBoxSize = FVector2f::ZeroVector;
	/** SetHoverGlow's light; unset draws none. */
	TOptional<FLinearColor> Light;
	TOptional<FLuminous> Luminous;
	mutable AcUiSoftLight::FPlateLight PlateLight;
	mutable double LightSeconds = 0.0;
	FSimpleDelegate KeyboardTookFocus;
	bool bFocusedByPointer = false;
	bool bPadFocusable = false;
	/** The pad's edge, resolved each paint (a draw element keeps a pointer to it). */
	mutable FSlateBrush FocusOutline;
};
