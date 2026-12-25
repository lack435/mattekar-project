// The System Menu and Settings by gamepad (#9506): the bumpers change category and left and right set a value. The menu
// goes back with B and moves with the D-pad by itself. Everything here waits for ac.Gamepad (AcShellGamepad.h).

#include "AcSettingsWidget.h"

#include "AcBrightnessCalibrationLayer.h"
#include "AcShellGamepad.h"
#include "AcUiThemePickerLayer.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiStepper.h"

#include "Framework/Application/SlateApplication.h"

#define LOCTEXT_NAMESPACE "MattekarSettings"

class FAcSettingsPadShell final : public IAcGamepadShell
{
public:
	explicit FAcSettingsPadShell(UAcSettingsWidget& InMenu) : Menu(InMenu) {}

	UUserWidget& GetShellWidget() override { return Menu; }
	bool TakesGamepad() const override { return !Menu.IsCapturingBinding(); }
	bool IsOverOtherShells() const override { return true; }

	void RestoreGamepadFocus() override
	{
		if ((Menu.BrightnessCalibration && Menu.BrightnessCalibration->RestoreFocus()) ||
			(Menu.ThemePicker && Menu.ThemePicker->RestoreFocus()))
		{
			return;
		}
		Menu.FocusInitialControl();
	}

	TArray<FAcGamepadHint> GetGamepadHints() const override
	{
		if (Menu.IsCapturingBinding())
		{
			return {};
		}
		TArray<FAcGamepadHint> Hints = {{EKeys::Gamepad_FaceButton_Bottom, LOCTEXT("PadSelect", "Select")},
			{EKeys::Gamepad_FaceButton_Right, LOCTEXT("PadBack", "Back")}};
		if (IsOnPages())
		{
			if (Menu.FindFocusedGamepadBinding())
			{
				Hints.Add({EKeys::Gamepad_FaceButton_Left, LOCTEXT("PadClearBinding", "Clear")});
			}
			Hints.Add({EKeys::Gamepad_LeftShoulder, LOCTEXT("PadCategory", "Category"), EKeys::Gamepad_RightShoulder});
			Hints.Add({EKeys::Gamepad_DPad_Left, LOCTEXT("PadChange", "Change"), EKeys::Gamepad_DPad_Right});
		}
		return Hints;
	}

	bool IsOnPages() const
	{
		return Menu.Shell.bShowingSettings && !Menu.IsBrightnessCalibrationOpen() && !Menu.IsThemePickerOpen();
	}

private:
	UAcSettingsWidget& Menu;
};

void UAcSettingsWidget::StartPad()
{
	PadShell = MakeShared<FAcSettingsPadShell>(*this);
	AcShellGamepad::Register(*PadShell);
}

void UAcSettingsWidget::StopPad()
{
	if (PadShell)
	{
		AcShellGamepad::Unregister(*PadShell);
		PadShell.Reset();
	}
}

bool UAcSettingsWidget::HandlePadKey(const FKeyEvent& KeyEvent)
{
	const FKey Key = KeyEvent.GetKey();
	if (!AcShellGamepad::IsPadKey(Key) || !PadShell || !static_cast<FAcSettingsPadShell&>(*PadShell).IsOnPages())
	{
		return false;
	}
	if (Key == EKeys::Gamepad_LeftShoulder || Key == EKeys::Gamepad_RightShoulder)
	{
		// The rail's order.
		static const FName Categories[] = {TEXT("Interface"), TEXT("Presentation"), TEXT("Graphics"), TEXT("Controls"),
			TEXT("Gamepad"), TEXT("Accessibility"), TEXT("Audio"), TEXT("Gameplay")};
		static constexpr int32 Count = UE_ARRAY_COUNT(Categories);
		const int32 Current = FMath::Max(0, MakeArrayView(Categories).Find(Shell.ActiveCategory));
		SetCategory(Categories[(Current + (Key == EKeys::Gamepad_LeftShoulder ? Count - 1 : 1)) % Count]);
		FocusActiveCategoryButton();
		return true;
	}
	if (Key == EKeys::Gamepad_FaceButton_Left && FindFocusedGamepadBinding())
	{
		return ClearFocusedBinding();
	}
	const FIntPoint Way = AcShellGamepad::FindDirection(Key);
	const int32 Direction = Way.X;
	if (Direction == 0)
	{
		// Slate steps only to what is painted, so out of a long page's list from its last row in view.
		const TSharedPtr<SWidget> Root = GetCachedWidget();
		const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
		const TSharedPtr<SWidget> Next = Way.Y != 0 && Root && AcShellGamepad::IsUnder(Focused, *Root)
			? AcShellGamepad::FindBeside(*Root, Focused.ToSharedRef(), Way) : nullptr;
		if (Next)
		{
			AcShellGamepad::FocusWidget(Next.ToSharedRef());
		}
		return Next.IsValid();
	}
	for (UButton* Button : FocusButtons)
	{
		UAcUiStepper* const Stepper = Button && Button->HasKeyboardFocus() ? Button->GetTypedOuter<UAcUiStepper>() : nullptr;
		if (!Stepper)
		{
			continue;
		}
		Stepper->Step(Direction);
		// At its end an arrow is off; the other one keeps the pad on the row.
		UAcUiButton* const Other = Button == Stepper->GetDecreaseButton() ? Stepper->GetIncreaseButton()
			: Stepper->GetDecreaseButton();
		if (!Button->GetIsEnabled() && Other && Other->GetIsEnabled())
		{
			Other->SetKeyboardFocus();
		}
		return true;
	}
	return false;
}

#undef LOCTEXT_NAMESPACE
