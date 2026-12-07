#pragma once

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

private:
	FPointerEventHandler RightPressed;
	FAcUiTabDragHandlers Drag;
	TFunction<bool()> IsDraggable;
	FVector2D PressPosition = FVector2D::ZeroVector;
	bool bTrackingPress = false;
	bool bDragging = false;
};
