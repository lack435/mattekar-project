#include "AcSettingsWidget.h"

#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcUiTheme.h"
#include "AcUiThemePickerLayer.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Overlay.h"
#include "Components/ScaleBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Kit/AcUiButton.h"
#include "MattekarSettingsSubsystem.h"

// #7636: Settings > Interface > Choose Theme shows the theme picker over this frame, wherever the menu is (character
// select or the world). It is a sub-state of the Settings page, like the brightness calibration: a card puts its theme
// in the draft, which previews at once over everything on screen; Use this theme keeps it there for Apply, and Cancel
// and Escape put the draft back as it was. Either goes back to the Choose Theme button.

using AcSettingsWidgetPrivate::AddVertical;
using AcSettingsWidgetPrivate::MakeBody;
using AcSettingsWidgetPrivate::SetSettingsAccessibleText;

void UAcSettingsWidget::AddThemeRows()
{
	// No row while themes are switched off (ac.Ui.Themes): the shipped look is the only one.
	if (!AcUiTheme::AreThemesEnabled())
	{
		return;
	}
	const FText ThemeLabel = NSLOCTEXT("MattekarSettings", "ChooseTheme", "Choose Theme");
	const FText ThemeDescription = NSLOCTEXT("MattekarSettings", "ChooseThemeDescription",
		"How the windows look: Mattekar, Colorful or Classic. Pick one to see it on screen, then Apply to keep it.");
	AddVertical(SettingsRows, MakeBody(WidgetTree, TEXT("ChooseThemeDescription"), ThemeDescription, true));
	ThemeValue = MakeBody(WidgetTree, TEXT("ThemeValue"), FText::GetEmpty());
	AddVertical(SettingsRows, ThemeValue);
	ChooseThemeButton = MakeActionButton(TEXT("ChooseTheme"), ThemeLabel, false, false);
	SetSettingsAccessibleText(ChooseThemeButton, FText::Format(NSLOCTEXT(
		"MattekarSettings", "ChooseThemeAccessible", "{0}. {1}"), ThemeLabel, ThemeDescription));
	ChooseThemeButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleChooseTheme);
	AddVertical(SettingsRows, ChooseThemeButton, FMargin(0.0f, 6.0f));
}

void UAcSettingsWidget::BuildThemePicker(UOverlay& Root)
{
	if (ThemePicker || !WidgetTree || !SettingsScaleBox)
	{
		return;
	}
	FAcUiThemePickerHost Host;
	Host.NamePrefix = TEXT("SettingsTheme");
	Host.DeclineName = TEXT("Cancel");
	Host.DeclineLabel = NSLOCTEXT("MattekarSettings", "ThemeCancel", "Cancel");
	Host.Preview = [WeakShell = TWeakObjectPtr<UAcSettingsWidget>(this)](EAcUiStyle Style)
	{
		if (UAcSettingsWidget* Shell = WeakShell.Get(); Shell && Shell->SettingsSubsystem)
		{
			Shell->SettingsSubsystem->SetDraftUiStyle(Style);
		}
	};
	// The draft already holds the answer: Use this theme leaves it for Apply, and a decline was previewed back.
	Host.Answer = [](bool bContinue, EAcUiStyle Style)
	{
		(void)Style;
		return bContinue;
	};
	Host.OnClosed = [WeakShell = TWeakObjectPtr<UAcSettingsWidget>(this)]()
	{
		UAcSettingsWidget* Shell = WeakShell.Get();
		if (!Shell)
		{
			return;
		}
		Shell->RefreshFromModel();
		if (Shell->ChooseThemeButton)
		{
			Shell->ChooseThemeButton->SetKeyboardFocus();
		}
		else
		{
			Shell->FocusInitialControl();
		}
	};
	ThemePicker = NewObject<UAcUiThemePickerLayer>(this);
	// Over the scrim, in place of the frame: the world stays behind it, so the open windows show the theme too.
	ThemePicker->Build(*this, *WidgetTree, Root, *SettingsScaleBox, MoveTemp(Host));
}

bool UAcSettingsWidget::IsThemePickerOpen() const
{
	return ThemePicker && ThemePicker->IsOpen();
}

bool UAcSettingsWidget::CancelThemePicker()
{
	return IsThemePickerOpen() && ThemePicker->Answer(false);
}

void UAcSettingsWidget::HandleChooseTheme()
{
	if (!ThemePicker || BindingCapture.bActive || !AcUiTheme::AreThemesEnabled())
	{
		return;
	}
	// It starts where the draft stands now, unapplied changes included.
	const UAcSettingsModel* Model = GetSettingsModel();
	ThemePicker->Open(Model ? Model->GetDraft().UiStyle : AcUiTheme::GetStyle());
}
