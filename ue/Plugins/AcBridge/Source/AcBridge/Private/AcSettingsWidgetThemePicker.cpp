#include "AcSettingsWidget.h"

#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcUiTheme.h"
#include "AcUiThemePickerLayer.h"
#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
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
	const FText ThemeLabel = NSLOCTEXT("MattekarSettings", "ChooseTheme", "Choose Theme");
	const FText ThemeDescription = NSLOCTEXT("MattekarSettings", "ChooseThemeDescription",
		"How the windows look. Pick one to see it on screen, then Apply to keep it.");
	const int32 FirstRow = SettingsRows->GetChildrenCount();
	AddVertical(SettingsRows, MakeBody(WidgetTree, TEXT("ChooseThemeDescription"), ThemeDescription, true));
	ThemeValue = MakeBody(WidgetTree, TEXT("ThemeValue"), FText::GetEmpty());
	AddVertical(SettingsRows, ThemeValue);
	ChooseThemeButton = MakeActionButton(TEXT("ChooseTheme"), ThemeLabel, false, false);
	SetSettingsAccessibleText(ChooseThemeButton, FText::Format(NSLOCTEXT(
		"MattekarSettings", "ChooseThemeAccessible", "{0}. {1}"), ThemeLabel, ThemeDescription));
	ChooseThemeButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleChooseTheme);
	AddVertical(SettingsRows, ChooseThemeButton, FMargin(0.0f, 6.0f));
	JoinSearchRows(FirstRow, ThemeLabel, NSLOCTEXT("MattekarSettings", "ChooseThemeSearchWords",
		"skin style look appearance window color Mattekar Classic ACUI"));
	// #8689: the ACUI theme's Background Color, shown only while ACUI is the draft's theme (RefreshThemeRows).
	AcuiGroundRow = MakeChoiceRow(TEXT("AcuiGround"), TEXT("AcuiGround"),
		NSLOCTEXT("MattekarSettings", "AcuiGround", "Background Color"),
		NSLOCTEXT("MattekarSettings", "AcuiGroundDescription",
			"The color of the ground gvbz's ACUI windows sit on."));
	AddVertical(SettingsRows, AcuiGroundRow, FMargin(0.0f, 8.0f));
	AddUnavailableRow(TEXT("AcuiGroundUnavailable"), NSLOCTEXT("MattekarSettings", "AcuiGround", "Background Color"),
		NSLOCTEXT("MattekarSettings", "AcuiGroundDescription", "The color of the ground gvbz's ACUI windows sit on."),
		AcSettingsWidgetPrivate::AcuiOnlyText(), AcuiGroundRow);
}

FText UAcSettingsWidget::AcuiGroundText(EAcUiGround Ground)
{
	switch (Ground)
	{
	case EAcUiGround::Umber: return NSLOCTEXT("MattekarSettings", "AcuiGroundUmber", "Umber");
	case EAcUiGround::Grey: return NSLOCTEXT("MattekarSettings", "AcuiGroundGrey", "Grey");
	case EAcUiGround::SlateBlue: return NSLOCTEXT("MattekarSettings", "AcuiGroundSlateBlue", "Slate Blue");
	case EAcUiGround::Oxblood: return NSLOCTEXT("MattekarSettings", "AcuiGroundOxblood", "Oxblood");
	case EAcUiGround::Moss: return NSLOCTEXT("MattekarSettings", "AcuiGroundMoss", "Moss");
	case EAcUiGround::VioletDusk: return NSLOCTEXT("MattekarSettings", "AcuiGroundVioletDusk", "Violet Dusk");
	default: return NSLOCTEXT("MattekarSettings", "AcuiGroundOxblood", "Oxblood");
	}
}

bool UAcSettingsWidget::IsAcuiDraftTheme(const FMattekarLocalSettingsValues& Draft)
{
	return Draft.UiStyle == EAcUiStyle::Acui;
}

void UAcSettingsWidget::RefreshThemeRows(const FMattekarLocalSettingsValues& Draft,
	const FMattekarLocalSettingsValues& Committed)
{
	SetRowValue(ThemeValue, FText::Format(NSLOCTEXT("MattekarSettings", "ThemeValue", "Theme: {0}"),
		AcUiThemePicker::DisplayName(Draft.UiStyle)), Draft.UiStyle != Committed.UiStyle);
	if (AcuiGroundRow)
	{
		AcuiGroundRow->SetVisibility(IsAcuiDraftTheme(Draft) ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	SetChoiceRow(TEXT("AcuiGround"), NSLOCTEXT("MattekarSettings", "AcuiGroundLabel", "Background Color"),
		AcuiGroundText(Draft.AcuiGround), AcuiGroundText(EAcUiGround::Oxblood),
		NSLOCTEXT("MattekarSettings", "AcuiGroundAccessibleDescription",
			"Umber, Grey, Slate Blue, Oxblood, Moss, or Violet Dusk. The ground of gvbz's ACUI windows. Apply to commit."),
		Draft.AcuiGround != Committed.AcuiGround);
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
	if (!ThemePicker || BindingCapture.bActive)
	{
		return;
	}
	// It starts where the draft stands now, unapplied changes included.
	const UAcSettingsModel* Model = GetSettingsModel();
	ThemePicker->Open(Model ? Model->GetDraft().UiStyle : AcUiTheme::GetStyle());
}
