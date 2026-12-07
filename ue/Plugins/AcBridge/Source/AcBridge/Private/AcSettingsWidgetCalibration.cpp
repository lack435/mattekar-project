#include "AcSettingsWidget.h"

#include "AcBrightnessCalibrationLayer.h"
#include "AcSettingsModel.h"
#include "Components/Overlay.h"
#include "Components/ScaleBox.h"
#include "MattekarSettingsSubsystem.h"

// #2440: Settings > Graphics > Calibrate Brightness shows the first-run calibration over this frame, wherever the
// menu is (character select or the world). It is a sub-state of the Settings page, like a slider drag: Continue puts
// the chosen brightness in the Brightness row's draft (previewed, Apply keeps it), Cancel and Escape leave the draft
// as it was, and either goes back to the Calibrate Brightness button.

void UAcSettingsWidget::BuildBrightnessCalibration(UOverlay& Root)
{
	if (BrightnessCalibration || !WidgetTree || !SettingsScaleBox)
	{
		return;
	}
	FAcBrightnessCalibrationHost Host;
	Host.NamePrefix = TEXT("SettingsCalibration");
	Host.DeclineName = TEXT("Cancel");
	Host.DeclineLabel = NSLOCTEXT("MattekarSettings", "CalibrationCancel", "Cancel");
	Host.Answer = [WeakShell = TWeakObjectPtr<UAcSettingsWidget>(this)](bool bContinue, float BrightnessEV)
	{
		UAcSettingsWidget* Shell = WeakShell.Get();
		if (!bContinue || !Shell || !Shell->SettingsSubsystem)
		{
			return false;
		}
		Shell->SettingsSubsystem->SetDraftBrightnessEV(BrightnessEV);
		return true;
	};
	Host.OnClosed = [WeakShell = TWeakObjectPtr<UAcSettingsWidget>(this)]()
	{
		UAcSettingsWidget* Shell = WeakShell.Get();
		if (!Shell)
		{
			return;
		}
		if (Shell->CalibrateBrightnessButton)
		{
			Shell->CalibrateBrightnessButton->SetKeyboardFocus();
		}
		else
		{
			Shell->FocusInitialControl();
		}
	};
	BrightnessCalibration = NewObject<UAcBrightnessCalibrationLayer>(this);
	// Over the scrim, in place of the frame: the world stays dimmed behind it, as behind the menu.
	BrightnessCalibration->Build(*this, *WidgetTree, Root, *SettingsScaleBox, MoveTemp(Host));
}

bool UAcSettingsWidget::IsBrightnessCalibrationOpen() const
{
	return BrightnessCalibration && BrightnessCalibration->IsOpen();
}

void UAcSettingsWidget::HandleCalibrateBrightness()
{
	if (!BrightnessCalibration || BindingCapture.bActive)
	{
		return;
	}
	// It starts where the Brightness row stands now, unapplied changes included.
	const UAcSettingsModel* Model = GetSettingsModel();
	BrightnessCalibration->Open(Model ? Model->GetDraft().BrightnessEV : 0.0f);
}
