#pragma once

#include "AcGamepad.h"
#include "AcShellGamepad.h"
#include "AcUiPresentation.h"
#include "AcUiSkin.h"
#include "InputCoreTypes.h"
#include "Kit/AcUiKitSkin.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiPadLight.h"
#include "Kit/AcUiQuietRow.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/Input/SButton.h"

/**
 * The Slate button a kit list row (UAcUiListRow) builds: an SButton that offers a left double-click
 * to its row before SButton turns it into a second press, and a right press (#7127). The row answers
 * Handled only while its window listens, so a row nobody listens to behaves exactly as SButton does.
 * #8689: when SetSkinRow is active, paints the skin's row piece (row_ready, row_hover, row_held or
 * row_selected) through AcUiSkin::Draw at the skin's density instead of SButton's style plates.
 */
class SAcUiListRowButton final : public SButton
{
public:
	void Construct(const SButton::FArguments& InArgs, FPointerEventHandler InDoubleClicked,
		FPointerEventHandler InRightPressed)
	{
		DoubleClicked = MoveTemp(InDoubleClicked);
		RightPressed = MoveTemp(InRightPressed);
		SButton::Construct(InArgs);
	}

	void SetSkinRow(bool bInSkinRow, bool bInSelected)
	{
		if (bSkinRow != bInSkinRow || bSkinSelected != bInSelected)
		{
			bSkinRow = bInSkinRow;
			bSkinSelected = bInSelected;
			Invalidate(EInvalidateWidgetReason::Paint);
		}
	}

	bool IsSkinRow() const { return bSkinRow; }

	/** #9476: the row's plate is FAcUiQuietRow's light, which moves while it settles. */
	void SetQuiet(bool bInQuiet, bool bInChosen)
	{
		bQuiet = bInQuiet;
		bQuietChosen = bInChosen;
		UpdateVolatile();
	}

	void SetChosen(bool bInChosen)
	{
		bChosen = bInChosen;
		UpdateVolatile();
	}
	void SetRow(UAcUiListRow* InRow) { Row = InRow; }
	const UAcUiListRow* GetRow() const { return Row.Get(); }
	/** Widget as a list row, when it is one. */
	static const SAcUiListRowButton* Cast(const SWidget& Widget)
	{
		static const FName Type(TEXT("SAcUiListRowButton"));
		return Widget.GetType() == Type ? static_cast<const SAcUiListRowButton*>(&Widget) : nullptr;
	}

	/** #9506: the row takes the focus while a gamepad may play, and is the mouse's alone otherwise. */
	void SetPadFocusable(bool bInPadFocusable)
	{
		bPadFocusable = bInPadFocusable;
		UpdateVolatile();
	}

	bool SupportsKeyboardFocus() const override
	{
		return SButton::SupportsKeyboardFocus() || (bPadFocusable && AcGamepad::IsEnabled());
	}

	/** The edge below is its only focus mark (#10350). */
	const FSlateBrush* GetFocusBrush() const override { return nullptr; }

	/** The skin's row piece for Interaction (selected keeps row_selected in every state); null when unskinned. */
	const AcUiSkin::FPiece* FindSkinPiece(AcUiKitSkin::EInteraction Interaction) const
	{
		if (!bSkinRow)
		{
			return nullptr;
		}
		static const FName Family(TEXT("row"));
		static const FName SelectedState(TEXT("selected"));
		return AcUiSkin::Find(Family, bSkinSelected ? SelectedState : AcUiKitSkin::HeldState(Interaction));
	}

	int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const override
	{
		if (bQuiet)
		{
			const bool bEnabled = ShouldBeEnabled(bParentEnabled);
			QuietLight.Paint(OutDrawElements, LayerId, AllottedGeometry, {bEnabled && IsHovered(), bEnabled && IsPressed(),
				bQuietChosen, AcShellGamepad::ShowsFocus(*this), FAcUiPadLight::IsOn(*this), IsPadElsewhere()}, Args.GetCurrentTime(),
				InWidgetStyle.GetColorAndOpacityTint().A);
			return SButton::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId + 2, InWidgetStyle,
				bParentEnabled);
		}
		const int32 Layer = PaintRow(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle,
			bParentEnabled);
		if (!AcShellGamepad::ShowsFocus(*this))
		{
			return Layer;
		}
		// A list keeps its selection plate while the pad is elsewhere, so the plate alone does not say where the pad is.
		if (FAcUiPadLight::IsOn(*this))
		{
			return PadLight.PaintEdge(OutDrawElements, Layer + 1, AllottedGeometry, InWidgetStyle);
		}
		FocusOutline = AcUiKitStyle::MakeShellFocusOutline(AcUiPresentation::IsHighContrast());
		FSlateDrawElement::MakeBox(OutDrawElements, Layer + 1, AllottedGeometry.ToPaintGeometry(), &FocusOutline,
			ESlateDrawEffect::None, FocusOutline.GetTint(InWidgetStyle));
		return Layer + 1;
	}

	virtual FReply OnMouseButtonDoubleClick(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override
	{
		if (InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && DoubleClicked.IsBound())
		{
			const FReply Reply = DoubleClicked.Execute(InGeometry, InMouseEvent);
			if (Reply.IsEventHandled())
			{
				return Reply;
			}
		}
		return SButton::OnMouseButtonDoubleClick(InGeometry, InMouseEvent);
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
		return SButton::OnMouseButtonDown(InGeometry, InMouseEvent);
	}

private:
	/** A quiet row's light moves, and a shell's chosen row dims as the pad takes over, with no focus of its own to tell. */
	void UpdateVolatile() { ForceVolatile(bQuiet || (bChosen && bPadFocusable)); }

	/** In a shell alone: a window's list in the world keeps its choice lit, as the pad has a mark of its own there. */
	bool IsPadElsewhere() const { return bPadFocusable && FAcUiPadLight::IsElsewhere(*this); }

	int32 PaintRow(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle,
		bool bParentEnabled) const
	{
		if (bChosen && IsPadElsewhere())
		{
			PadLight.PaintChoice(OutDrawElements, LayerId, AllottedGeometry, InWidgetStyle);
			return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId + 2,
				InWidgetStyle, ShouldBeEnabled(bParentEnabled));
		}
		if (bSkinRow)
		{
			const bool bEnabled = ShouldBeEnabled(bParentEnabled);
			const AcUiKitSkin::EInteraction Interaction = AcUiKitSkin::GetInteraction(bEnabled, IsPressed(), IsHovered());
			if (const AcUiSkin::FPiece* Piece = FindSkinPiece(Interaction))
			{
				const ESlateDrawEffect Effect = bEnabled ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
				AcUiSkin::Draw(*Piece, OutDrawElements, LayerId, AllottedGeometry, FVector2f::ZeroVector,
					FVector2f(AllottedGeometry.GetLocalSize()), Effect, InWidgetStyle.GetColorAndOpacityTint());
				return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId + 1,
					InWidgetStyle, bEnabled);
			}
		}
		return SButton::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle,
			bParentEnabled);
	}

	TWeakObjectPtr<UAcUiListRow> Row;
	FPointerEventHandler DoubleClicked;
	FPointerEventHandler RightPressed;
	bool bSkinRow = false;
	bool bSkinSelected = false;
	bool bPadFocusable = false;
	bool bQuiet = false;
	bool bChosen = false;
	FAcUiPadLight PadLight;
	bool bQuietChosen = false;
	FAcUiQuietRow QuietLight;
	mutable FSlateBrush FocusOutline;
};
