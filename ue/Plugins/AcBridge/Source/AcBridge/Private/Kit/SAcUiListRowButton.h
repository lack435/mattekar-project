#pragma once

#include "InputCoreTypes.h"
#include "Widgets/Input/SButton.h"

/**
 * The Slate button a kit list row (UAcUiListRow) builds: an SButton that offers a left double-click
 * to its row before SButton turns it into a second press, and a right press (#7127). The row answers
 * Handled only while its window listens, so a row nobody listens to behaves exactly as SButton does.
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
	FPointerEventHandler DoubleClicked;
	FPointerEventHandler RightPressed;
};
