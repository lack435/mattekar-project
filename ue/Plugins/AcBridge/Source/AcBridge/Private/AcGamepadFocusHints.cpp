#include "AcGamepadFocus.h"

#include "AcGamepadCursor.h"
#include "AcShellGamepad.h"
#include "Kit/SAcUiItemSlot.h"

// What FAcGamepadFocus's buttons do now, for the line along the screen's foot.

#define LOCTEXT_NAMESPACE "MattekarGamepadFocus"

void FAcGamepadFocus::DescribeButtons(const FScene& Scene, TArray<FAcGamepadHint>& Out) const
{
	const FKey A = EKeys::Gamepad_FaceButton_Bottom;
	const FKey B = EKeys::Gamepad_FaceButton_Right;
	const FKey LB = EKeys::Gamepad_LeftShoulder;
	const FKey RB = EKeys::Gamepad_RightShoulder;
	const FKey LT = EKeys::Gamepad_LeftTrigger;
	const FKey RT = EKeys::Gamepad_RightTrigger;
	const FText Pane = LOCTEXT("Pane", "Next Area");
	if (IsAskingQuantity(Scene))
	{
		Out.Add({EKeys::Gamepad_DPad_Left, LOCTEXT("ByOne", "By 1"), EKeys::Gamepad_DPad_Right});
		Out.Add({LB, LOCTEXT("ByTen", "By 10"), RB});
		Out.Add({LT, LOCTEXT("LeastMost", "Least or Most"), RT});
		Out.Add({A, LOCTEXT("Confirm", "Confirm")});
		Out.Add({B, LOCTEXT("Cancel", "Cancel")});
		Out.Add({EKeys::Gamepad_Special_Left, LOCTEXT("BackToGame", "Back to Game")});
		return;
	}
	if (Layer)
	{
		if (!IsMarkOff(Scene))
		{
			Out.Add({A, LOCTEXT("Select", "Select")});
		}
		Out.Add({B, Question && !Scene.Menu ? Question->DeclineLabel : LOCTEXT("Back", "Back")});
		Out.Add({EKeys::Gamepad_Special_Left, LOCTEXT("BackToGame", "Back to Game")});
		return;
	}
	const FWindow* Window = FindWindow(Scene, Mark.Window);
	const FAcGamepadWindow::FView* View = FindMarkedView(Scene);
	FText ShoulderLabel = Window && Window->Offer.bShouldersTakePanes ? Pane : Window && Window->Offer.Shoulder ? Window->Offer.ShoulderLabel
		: Window && Window->StepTab ? LOCTEXT("Tab", "Tab") : FText::GetEmpty();
	const auto AddShoulders = [&]()
	{
		if (!ShoulderLabel.IsEmpty())
		{
			Out.Add({LB, ShoulderLabel, RB});
		}
		int32 Panes = 0;
		for (const FWindow& Each : Scene.Windows)
		{
			Panes += Each.Offer.bShouldersTakePanes ? 1 : FMath::Max(Each.Offer.Panes.Num(), 1);
		}
		if (Panes > 1 && !View)
		{
			Out.Add({LT, Pane, RT});
		}
	};
	if (Carried)
	{
		Out.Add({A, LOCTEXT("PutDown", "Put Down")});
		Out.Add({B, LOCTEXT("PutBack", "Put Back")});
		AddShoulders();
		return;
	}
	if (IsOnActions(Scene))
	{
		if (!IsMarkOff(Scene))
		{
			Out.Add({A, Window->Offer.ActionsLabel});
		}
		Out.Add({B, LOCTEXT("Back", "Back")});
		if (!ShoulderLabel.IsEmpty())
		{
			Out.Add({LB, ShoulderLabel, RB});
		}
		Out.Add({EKeys::Gamepad_Special_Left, LOCTEXT("BackToGame", "Back to Game")});
		return;
	}
	const TSharedPtr<SWidget> Widget = Mark.Widget.Pin();
	const FAcGamepadWindow::FItemPress Press = FindItemPress(Scene);
	const FAcGamepadWindow::FLine* Line = FindMarkedLine(Scene);
	const FText Options = Press.OptionsLabel.IsEmpty() ? LOCTEXT("Options", "Options") : Press.OptionsLabel;
	if (View)
	{
		if (!View->PressLabel.IsEmpty())
		{
			Out.Add({A, View->PressLabel});
		}
		Out.Add({EKeys::Gamepad_FaceButton_Left, Options});
		Out.Add({LT, LOCTEXT("Zoom", "Zoom"), RT});
		if (View->StepFloor)
		{
			Out.Add({EKeys::Gamepad_DPad_Up, LOCTEXT("Floor", "Level"), EKeys::Gamepad_DPad_Down});
		}
	}
	else if (Line)
	{
		Out.Add({A, Line->Label});
		if (Line->Step)
		{
			Out.Add({EKeys::Gamepad_DPad_Left, LOCTEXT("ByOne", "By 1"), EKeys::Gamepad_DPad_Right});
			ShoulderLabel = LOCTEXT("ByTen", "By 10");
		}
	}
	else if (Press.bOnlyPress || Press.bToActions || Press.bNoClick)
	{
		if (!Press.Label.IsEmpty())
		{
			Out.Add({A, Press.Label});
		}
		if (Press.Options)
		{
			Out.Add({EKeys::Gamepad_FaceButton_Left, Options});
		}
	}
	else if (Widget && SAcUiItemSlot::Cast(*Widget))
	{
		Out.Add({A, Press.Label.IsEmpty() ? LOCTEXT("OnlyMove", "Hold: Move")
			: FText::Format(LOCTEXT("ItemPress", "{0} (Hold: Move)"), Press.Label)});
		if (!Press.bNoMenu)
		{
			Out.Add({EKeys::Gamepad_FaceButton_Left, Options});
		}
	}
	else if (Press.Add)
	{
		Out.Add({A, FText::Format(LOCTEXT("AddPress", "{0} (Hold: More)"), Press.Label)});
		Out.Add({EKeys::Gamepad_FaceButton_Left, Options});
	}
	else if (Press.Act)
	{
		Out.Add({A, Press.Label});
		if (Press.Options)
		{
			Out.Add({EKeys::Gamepad_FaceButton_Left, Options});
		}
	}
	else
	{
		Out.Add({A, LOCTEXT("Select", "Select")});
	}
	if (Press.Main)
	{
		Out.Add({EKeys::Gamepad_FaceButton_Top, Press.MainLabel});
	}
	else if (const FWindow* Main = FindMainWindow(Scene))
	{
		FAcGamepadHint& Hint = Out.Add_GetRef({EKeys::Gamepad_FaceButton_Top, Main->Offer.MainLabel});
		if (Main->Offer.bMainHeld)
		{
			Hint.Label = FText::Format(LOCTEXT("MainHeld", "Hold: {0}"), Hint.Label);
			Hint.bHeld = true;
		}
	}
	if (Window && Window->Offer.Other)
	{
		Out.Add({EKeys::Gamepad_RightThumbstick, Window->Offer.OtherLabel});
	}
	AddShoulders();
	Out.Add({B, Scene.bCancelsFirst || (Window && Window->Offer.Over) ? LOCTEXT("Cancel", "Cancel") : LOCTEXT("Close", "Close")});
	Out.Add({EKeys::Gamepad_LeftThumbstick, LOCTEXT("Cursor", "Cursor")});
	Out.Add({EKeys::Gamepad_Special_Left, Scene.bAimsAtWorld ? LOCTEXT("ChooseInWorld", "Choose in the World")
		: LOCTEXT("BackToGame", "Back to Game")});
}

#undef LOCTEXT_NAMESPACE
