#include "AcSettingsWidget.h"

#include "AcRetailKeymap.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcTextStyle.h"
#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiStepper.h"
#include "MattekarSettingsSubsystem.h"
#include "Misc/Paths.h"

// Settings > Controls' binding presets (#3699) and retail keymap import (#3700), above the binding rows. Each puts
// bindings in the draft; Apply keeps them, as any rebind.

void UAcSettingsWidget::AddBindingPresetRows()
{
	using AcSettingsWidgetPrivate::AddVertical;
	using AcSettingsWidgetPrivate::MakeBody;
	using AcSettingsWidgetPrivate::SetSettingsAccessibleText;
	const FText ResetDescription = NSLOCTEXT("MattekarSettings", "ResetBindingsDescription",
		"Puts every binding on Mattekar's Modern keys, or on Asheron's Call's original keys. Apply to keep them.");
	AddVertical(SettingsRows, MakeBody(WidgetTree, TEXT("ResetBindingsDescription"), ResetDescription, true));
	UHorizontalBox* ResetRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("ResetBindingsRow"));
	ResetBindingsModernButton = MakeActionButton(TEXT("ResetBindingsModern"),
		NSLOCTEXT("MattekarSettings", "ResetBindingsModern", "Reset to Modern"), false, false);
	ResetBindingsClassicButton = MakeActionButton(TEXT("ResetBindingsClassic"),
		NSLOCTEXT("MattekarSettings", "ResetBindingsClassic", "Reset to Classic"), false, false);
	ResetBindingsModernButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleResetBindingsModern);
	ResetBindingsClassicButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleResetBindingsClassic);
	for (UAcUiButton* Button : {ResetBindingsModernButton.Get(), ResetBindingsClassicButton.Get()})
	{
		SetSettingsAccessibleText(Button, FText::Format(NSLOCTEXT("MattekarSettings", "ResetBindingsAccessible",
			"{0}. {1}"), Button->GetLabel(), ResetDescription));
		ResetRow->AddChildToHorizontalBox(Button)->SetPadding(FMargin(0.0f, 0.0f, 8.0f, 0.0f));
	}
	AddVertical(SettingsRows, ResetRow, FMargin(0.0f, 6.0f));

	// #3700: the player's retail keymaps, the one the client uses first; the arrows pick another.
	KeymapFiles.Reset();
	for (const AcRetailKeymap::FKeymapFile& File : AcRetailKeymap::FindKeymaps())
	{
		FKeymapChoice& Choice = KeymapFiles.AddDefaulted_GetRef();
		Choice.Path = File.Path;
		Choice.Label = File.bActive
			? FText::Format(NSLOCTEXT("MattekarSettings", "KeymapActive", "{0} (in use)"), FText::FromString(File.Name))
			: FText::FromString(File.Name);
	}
	KeymapFileIndex = 0;
	if (KeymapFiles.IsEmpty())
	{
		AddVertical(SettingsRows, MakeBody(WidgetTree, TEXT("ImportKeymapNone"), FText::Format(
			NSLOCTEXT("MattekarSettings", "KeymapNone", "No Asheron's Call keymap was found in {0} to import."),
			FText::FromString(FPaths::ConvertRelativePathToFull(AcRetailKeymap::KeymapDirectory()))), true),
			FMargin(0.0f, 6.0f, 0.0f, 0.0f));
		return;
	}
	const FText ImportDescription = NSLOCTEXT("MattekarSettings", "ImportKeymapDescription",
		"Uses the key bindings from one of your Asheron's Call keymaps. Your Asheron's Call files are not changed. Apply to keep them.");
	AddVertical(SettingsRows, MakeBody(WidgetTree, TEXT("ImportKeymapDescription"), ImportDescription, true),
		FMargin(0.0f, 8.0f, 0.0f, 0.0f));
	UHorizontalBox* ImportRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("ImportKeymapRow"));
	KeymapStepper = WidgetTree->ConstructWidget<UAcUiStepper>(UAcUiStepper::StaticClass(), TEXT("ImportKeymapFile"));
	KeymapStepper->SetMode(EAcUiStepperMode::Choice);
	KeymapStepper->SetShellFocusable(true, AcTextStyle::EAcTextSurface::Settings);
	KeymapStepper->SetValueName(NSLOCTEXT("MattekarSettings", "KeymapValueName", "keymap"));
	KeymapStepper->OnStepperStepRequested().AddUObject(this, &UAcSettingsWidget::HandleKeymapStepRequested);
	KeymapStepper->BuildControls();
	for (UAcUiButton* Arrow : {KeymapStepper->GetDecreaseButton(), KeymapStepper->GetIncreaseButton()})
	{
		if (Arrow)
		{
			FocusButtons.Add(Arrow);
		}
	}
	ImportRow->AddChildToHorizontalBox(KeymapStepper)->SetVerticalAlignment(VAlign_Center);
	ImportKeymapButton = MakeActionButton(TEXT("ImportKeymap"),
		NSLOCTEXT("MattekarSettings", "ImportKeymap", "Import from Asheron's Call"), false, false);
	ImportKeymapButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleImportKeymap);
	ImportRow->AddChildToHorizontalBox(ImportKeymapButton)->SetPadding(FMargin(8.0f, 0.0f, 0.0f, 0.0f));
	AddVertical(SettingsRows, ImportRow, FMargin(0.0f, 6.0f));
	RefreshKeymapChoice();
}

void UAcSettingsWidget::RefreshKeymapChoice()
{
	if (!KeymapStepper || !KeymapFiles.IsValidIndex(KeymapFileIndex))
	{
		return;
	}
	KeymapStepper->SetChoiceText(KeymapFiles[KeymapFileIndex].Label);
	KeymapStepper->SetStepsAvailable(KeymapFileIndex > 0, KeymapFileIndex < KeymapFiles.Num() - 1);
	if (ImportKeymapButton)
	{
		AcSettingsWidgetPrivate::SetSettingsAccessibleText(ImportKeymapButton, FText::Format(NSLOCTEXT(
			"MattekarSettings", "ImportKeymapAccessible", "Import the key bindings from {0}. Apply to keep them."),
			KeymapFiles[KeymapFileIndex].Label));
	}
}

void UAcSettingsWidget::HandleKeymapStepRequested(UAcUiStepper& Stepper, int32 Direction)
{
	(void)Stepper;
	KeymapFileIndex = FMath::Clamp(KeymapFileIndex + Direction, 0, FMath::Max(KeymapFiles.Num() - 1, 0));
	RefreshKeymapChoice();
}

void UAcSettingsWidget::HandleImportKeymap()
{
	if (SettingsSubsystem && KeymapFiles.IsValidIndex(KeymapFileIndex))
	{
		SettingsSubsystem->ImportKeymapIntoDraft(KeymapFiles[KeymapFileIndex].Path);
	}
}

void UAcSettingsWidget::RefreshBindingPresetControls(bool bCanChangeDraft)
{
	for (UAcUiButton* Button : {ResetBindingsModernButton.Get(), ResetBindingsClassicButton.Get(),
		ImportKeymapButton.Get()})
	{
		if (Button)
		{
			Button->SetIsEnabled(bAccountBindingsWritable && bCanChangeDraft);
		}
	}
}
