#pragma once

#include "Kit/AcUiKitSkin.h"
#include "Kit/AcUiSkinTab.h"
#include "Kit/SAcUiPlateButton.h"
#include "Rendering/DrawElements.h"
#include "Widgets/Input/SButton.h"

/**
 * What a kit tab's drag reports to its strip (SAcUiTabButton). Started once the press has moved the
 * drag distance, with where the tab was pressed; Moved on every move from then on (the first one too),
 * with where the pointer is; Released when the button lets go, with where; Cancelled when the drag
 * ends any other way (the mouse capture was taken away). A drag ends with exactly one of Released
 * or Cancelled.
 */
struct FAcUiTabDragHandlers
{
	FPointerEventHandler Started;
	FPointerEventHandler Moved;
	FPointerEventHandler Released;
	FSimpleDelegate Cancelled;
};

/**
 * A kit tab's Slate button (UAcUiKitButton): SButton, plus two gestures its strip opts into. A right
 * press is offered to the strip first (it opens the tab's menu: no capture, no selection), as the kit
 * item slot's is (SAcUiItemSlot). A left press that moves the drag distance while the button is
 * pressed (SButton captures the mouse for it) becomes a drag: the button keeps the capture for the
 * whole gesture and reports it to the strip (FAcUiTabDragHandlers); its release ends the press
 * without a click, never selecting.
 */
class SAcUiTabButton final : public SButton
{
public:
	/** A left press that travels this far (Slate units, screen space) is a drag, not a click. */
	static constexpr float DragDistance = 12.0f;

	void Construct(const SButton::FArguments& InArgs, FPointerEventHandler InRightPressed,
		FAcUiTabDragHandlers InDrag, TFunction<bool()> InIsDraggable)
	{
		RightPressed = MoveTemp(InRightPressed);
		Drag = MoveTemp(InDrag);
		IsDraggable = MoveTemp(InIsDraggable);
		SButton::Construct(InArgs);
	}

	virtual FReply OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override
	{
		if (InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton && RightPressed.IsBound())
		{
			const FReply Reply = RightPressed.Execute(InGeometry, InMouseEvent);
			if (Reply.IsEventHandled())
			{
				return Reply;
			}
		}
		bTrackingPress = InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && IsDraggable && IsDraggable();
		bDragging = false;
		PressPosition = InMouseEvent.GetScreenSpacePosition();
		return SButton::OnMouseButtonDown(InGeometry, InMouseEvent);
	}

	virtual FReply OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override
	{
		if (bTrackingPress && !bDragging && IsPressed() &&
			FVector2D::Distance(PressPosition, InMouseEvent.GetScreenSpacePosition()) >= DragDistance)
		{
			bDragging = true;
			if (Drag.Started.IsBound())
			{
				// Where the tab was grabbed: its owner keeps it under the pointer from there.
				const FPointerEvent AtPress(InMouseEvent.GetUserIndex(), InMouseEvent.GetPointerIndex(), PressPosition,
					PressPosition, InMouseEvent.GetPressedButtons(), InMouseEvent.GetEffectingButton(), 0.0f,
					InMouseEvent.GetModifierKeys());
				Drag.Started.Execute(InGeometry, AtPress);
			}
		}
		if (bDragging && Drag.Moved.IsBound())
		{
			Drag.Moved.Execute(InGeometry, InMouseEvent);
		}
		return SButton::OnMouseMove(InGeometry, InMouseEvent);
	}

	virtual FReply OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override
	{
		if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && bTrackingPress)
		{
			const bool bWasDragging = bDragging;
			// Cleared first: the capture loss this release causes is not a cancel.
			bTrackingPress = false;
			bDragging = false;
			if (bWasDragging)
			{
				// No click: the press ends here, and the strip decides what the drop means.
				Release();
				if (Drag.Released.IsBound())
				{
					Drag.Released.Execute(InGeometry, InMouseEvent);
				}
				return FReply::Handled().ReleaseMouseCapture();
			}
		}
		return SButton::OnMouseButtonUp(InGeometry, InMouseEvent);
	}

	virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override
	{
		const bool bWasDragging = bDragging;
		bTrackingPress = false;
		bDragging = false;
		SButton::OnMouseCaptureLost(CaptureLostEvent);
		if (bWasDragging && Drag.Cancelled.IsBound())
		{
			Drag.Cancelled.Execute();
		}
	}

	/** A left press is being dragged (tests). */
	bool IsDragging() const { return bDragging; }

	/** The focus it holds came from a pointer press: a shell tab shows its focus edge for the keyboard's only (#7714). */
	bool WasFocusedByPointer() const { return bFocusedByPointer; }

	virtual FReply OnFocusReceived(const FGeometry& MyGeometry, const FFocusEvent& InFocusEvent) override
	{
		// Set before SButton's delegate, which the owner's focus edge reads.
		bFocusedByPointer = InFocusEvent.GetCause() == EFocusCause::Mouse;
		return SButton::OnFocusReceived(MyGeometry, InFocusEvent);
	}

	/** The kit's edge is its only focus mark (#10350): the style's or SetOutline's, or OnPaint's over a skin's piece. */
	virtual const FSlateBrush* GetFocusBrush() const override { return nullptr; }

	/** Called when a key reaches the tab while it holds a pointer's focus: the keyboard has it now. */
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

	/**
	 * An outline drawn over the button's plate (a drop verdict's ring, the shell focus edge) where the plate is art a
	 * rounded box cannot carry (Classic's bar and tab images, #7687); unset draws none.
	 */
	void SetOutline(const TOptional<FSlateBrush>& InOutline)
	{
		Outline = InOutline;
		Invalidate(EInvalidateWidgetReason::Paint);
	}
	bool HasOutline() const { return Outline.IsSet(); }

	/**
	 * Classic's rollover light over the middle while the pointer is over the enabled tab, between its art and its label
	 * (AcUiHoverGlow, #7687); unset draws none.
	 */
	void SetHoverGlow(const TOptional<FLinearColor>& InLight)
	{
		if (Light != InLight)
		{
			Light = InLight;
			Invalidate(EInvalidateWidgetReason::Paint);
		}
	}
	bool HasHoverGlow() const { return Light.IsSet(); }

	/**
	 * #8689: draw an interface skin's tab family (AcUiSkinTab) as the plate, its state following the pointer, in place of
	 * the button style's (which the owner leaves clear); None draws the style's.
	 */
	void SetSkinTab(FName InFamily, bool bInSelected, bool bInFilledFace)
	{
		if (SkinFamily != InFamily || bSkinSelected != bInSelected || bSkinFilledFace != bInFilledFace ||
			!SkinSegmentSelectedFamily.IsNone() || !SkinSegmentIdleFamily.IsNone())
		{
			SkinFamily = InFamily;
			bSkinSelected = bInSelected;
			bSkinFilledFace = bInFilledFace;
			SkinSegmentSelectedFamily = NAME_None;
			SkinSegmentIdleFamily = NAME_None;
			Invalidate(EInvalidateWidgetReason::Paint);
		}
	}
	FName GetSkinTab() const { return SkinFamily; }

	/**
	 * #8689: draw an interface skin's low button families for a Segmented strip (e.g. button_red_low when selected,
	 * button_grey_low when idle), in place of the unskinned Mattekar rectangle. None clears it.
	 */
	void SetSkinSegment(FName InSelectedFamily, FName InIdleFamily, bool bInSelected)
	{
		if (SkinSegmentSelectedFamily != InSelectedFamily || SkinSegmentIdleFamily != InIdleFamily ||
			bSkinSelected != bInSelected || !SkinFamily.IsNone())
		{
			SkinFamily = NAME_None;
			bSkinFilledFace = false;
			SkinSegmentSelectedFamily = InSelectedFamily;
			SkinSegmentIdleFamily = InIdleFamily;
			bSkinSelected = bInSelected;
			Invalidate(EInvalidateWidgetReason::Paint);
		}
	}
	bool IsSkinSegment() const { return !SkinSegmentSelectedFamily.IsNone() && !SkinSegmentIdleFamily.IsNone(); }

	/** #8689: shell keyboard focus shows the skin's hover state rather than a white focus box over the bevel. */
	void SetShellFocused(bool bInShellFocused)
	{
		if (bShellFocused != bInShellFocused)
		{
			bShellFocused = bInShellFocused;
			Invalidate(EInvalidateWidgetReason::Paint);
		}
	}

	/** Minimum tab height from the theme's `size.tabHeight` (0 leaves SButton's desired height). */
	void SetMinHeight(float InMinHeight)
	{
		if (!FMath::IsNearlyEqual(MinHeight, InMinHeight, 0.01f))
		{
			MinHeight = InMinHeight;
			Invalidate(EInvalidateWidgetReason::Layout);
		}
	}
	float GetMinHeight() const { return MinHeight; }

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override
	{
		int32 Layer = LayerId;
		const bool bEnabled = ShouldBeEnabled(bParentEnabled);
		if (!SkinFamily.IsNone())
		{
			// An off tab rests on its ready picture (no disabled one), faded below.
			AcUiKitSkin::EInteraction Interaction = AcUiKitSkin::GetInteraction(bEnabled, IsPressed(), IsHovered());
			if (bShellFocused && Interaction == AcUiKitSkin::EInteraction::Ready)
			{
				Interaction = AcUiKitSkin::EInteraction::Hover;
			}
			const FName State = bSkinSelected ? AcUiSkinTab::Selected : AcUiKitSkin::HeldState(Interaction);
			const FLinearColor Tint = InWidgetStyle.GetColorAndOpacityTint() * (bEnabled ? 1.0f : AcUiSkinTab::DisabledAlpha);
			Layer = AcUiSkinTab::Paint(SkinFamily, State, bSkinFilledFace, AllottedGeometry, OutDrawElements, LayerId, Tint);
			Layer = SButton::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, Layer + 1, InWidgetStyle,
				bParentEnabled);
		}
		else if (IsSkinSegment())
		{
			AcUiKitSkin::EInteraction Interaction = AcUiKitSkin::GetInteraction(bEnabled, IsPressed(), IsHovered());
			if (bShellFocused && Interaction == AcUiKitSkin::EInteraction::Ready)
			{
				Interaction = AcUiKitSkin::EInteraction::Hover;
			}
			const FName Family = bSkinSelected ? SkinSegmentSelectedFamily : SkinSegmentIdleFamily;
			const AcUiSkin::FPiece* Piece = nullptr;
			if (Interaction == AcUiKitSkin::EInteraction::Disabled)
			{
				// Low button pieces have no disabled picture; fall back to the full plate's disabled art.
				const FName FullFamily = bSkinSelected ? FName(TEXT("button_red")) : FName(TEXT("button_grey"));
				Piece = AcUiSkin::Find(FullFamily, AcUiKitSkin::PressState(Interaction));
			}
			else
			{
				const AcUiKitSkin::EInteraction Shown = bSkinSelected
					? (Interaction == AcUiKitSkin::EInteraction::Pressed ? AcUiKitSkin::EInteraction::Pressed
						: AcUiKitSkin::EInteraction::Ready)
					: Interaction;
				Piece = AcUiSkin::Find(Family, AcUiKitSkin::PressState(Shown));
			}
			if (Piece)
			{
				AcUiSkin::Draw(*Piece, OutDrawElements, LayerId, AllottedGeometry, FVector2f::ZeroVector,
					FVector2f(AllottedGeometry.GetLocalSize()), ESlateDrawEffect::None,
					InWidgetStyle.GetColorAndOpacityTint());
			}
			Layer = SButton::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId + 1, InWidgetStyle,
				bParentEnabled);
		}
		else if (Light.IsSet() && IsHovered() && bEnabled && AcUiClassicArt::FindHoverGlow())
		{
			// SButton's own paint of an enabled button (its plate, then its content), with the light between the two.
			if (const FSlateBrush* Plate = GetBorderImage(); Plate && Plate->DrawAs != ESlateBrushDrawType::NoDrawType)
			{
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), Plate,
					ESlateDrawEffect::None, Plate->GetTint(InWidgetStyle) * InWidgetStyle.GetColorAndOpacityTint() *
						GetBorderBackgroundColor().GetColor(InWidgetStyle));
			}
			AcUiHoverGlow::Paint(AllottedGeometry, OutDrawElements, LayerId, InWidgetStyle, Light.GetValue());
			Layer = SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle,
				bEnabled);
		}
		else
		{
			Layer = SButton::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle,
				bParentEnabled);
		}
		if ((!SkinFamily.IsNone() || IsSkinSegment()) && AcShellGamepad::ShowsFocus(*this))
		{
			FocusOutline = AcUiKitStyle::MakeShellFocusOutline(AcUiPresentation::IsHighContrast());
			++Layer;
			FSlateDrawElement::MakeBox(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(), &FocusOutline,
				ESlateDrawEffect::None, FocusOutline.GetTint(InWidgetStyle));
		}
		if (!Outline.IsSet())
		{
			return Layer;
		}
		FSlateDrawElement::MakeBox(OutDrawElements, Layer + 1, AllottedGeometry.ToPaintGeometry(), &Outline.GetValue(),
			ESlateDrawEffect::None, Outline->GetTint(InWidgetStyle));
		return Layer + 1;
	}

private:
	virtual FVector2D ComputeDesiredSize(float LayoutScaleMultiplier) const override
	{
		FVector2D Desired = SButton::ComputeDesiredSize(LayoutScaleMultiplier);
		if (MinHeight > 0.0f)
		{
			Desired.Y = FMath::Max(Desired.Y, static_cast<double>(MinHeight));
		}
		return Desired;
	}

	FPointerEventHandler RightPressed;
	FAcUiTabDragHandlers Drag;
	TFunction<bool()> IsDraggable;
	FVector2D PressPosition = FVector2D::ZeroVector;
	bool bTrackingPress = false;
	bool bDragging = false;
	FSimpleDelegate KeyboardTookFocus;
	bool bFocusedByPointer = false;
	/** SetOutline's brush (a draw element keeps a pointer to it, so it lives here). */
	TOptional<FSlateBrush> Outline;
	mutable FSlateBrush FocusOutline;
	/** SetHoverGlow's light. */
	TOptional<FLinearColor> Light;
	/** SetSkinTab's family (None: the style's plate), and whether it is the open tab and draws its whole face. */
	FName SkinFamily;
	FName SkinSegmentSelectedFamily;
	FName SkinSegmentIdleFamily;
	bool bSkinSelected = false;
	bool bSkinFilledFace = false;
	bool bShellFocused = false;
	float MinHeight = 0.0f;
};
