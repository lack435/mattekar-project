#include "AcSettingsWidget.h"

#include "AcRetailKeymap.h"
#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcTextStyle.h"
#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTextField.h"
#include "MattekarSettingsSubsystem.h"
#include "Misc/Paths.h"

// Settings > Controls' profiles, factory resets and keymap import, above the binding rows. Apply saves the draft.

void UAcSettingsWidget::AddBindingProfileRows()
{
	using AcSettingsWidgetPrivate::AddVertical;
	using AcSettingsWidgetPrivate::MakeBody;
	using AcSettingsWidgetPrivate::SetSettingsAccessibleText;
	const FText Description = NSLOCTEXT("MattekarSettings", "BindingProfilesDescription",
		"Switch between profiles to keep separate bindings. Apply to save your changes.");
	const int32 FirstRow = SettingsRows->GetChildrenCount();
	AddVertical(SettingsRows, MakeBody(WidgetTree, TEXT("BindingProfilesDescription"), Description, true));
	UHorizontalBox* ProfileRow = WidgetTree->ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("BindingProfileRow"));
	BindingProfileStepper = WidgetTree->ConstructWidget<UAcUiStepper>(
		UAcUiStepper::StaticClass(), TEXT("SettingsBindingProfile"));
	BindingProfileStepper->SetMode(EAcUiStepperMode::Choice);
	BindingProfileStepper->SetShellFocusable(true, AcTextStyle::EAcTextSurface::Settings);
	BindingProfileStepper->SetValueName(NSLOCTEXT("MattekarSettings", "BindingProfileValueName", "keybind profile"));
	BindingProfileStepper->OnStepperStepRequested().AddUObject(this, &UAcSettingsWidget::HandleBindingProfileStep);
	BindingProfileStepper->BuildControls();
	for (UAcUiButton* Arrow : {BindingProfileStepper->GetDecreaseButton(), BindingProfileStepper->GetIncreaseButton()})
	{
		if (Arrow)
		{
			FocusButtons.Add(Arrow);
		}
	}
	UHorizontalBoxSlot* ProfileSlot = ProfileRow->AddChildToHorizontalBox(BindingProfileStepper);
	ProfileSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	ProfileSlot->SetVerticalAlignment(VAlign_Center);
	SaveBindingProfileAsButton = MakeActionButton(TEXT("SettingsSaveBindingProfileAs"),
		NSLOCTEXT("MattekarSettings", "SaveBindingProfileAs", "Save As..."), false, false);
	SaveBindingProfileAsButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleSaveBindingProfileAs);
	ProfileRow->AddChildToHorizontalBox(SaveBindingProfileAsButton)->SetPadding(FMargin(8.0f, 0.0f, 0.0f, 0.0f));
	AddVertical(SettingsRows, ProfileRow, FMargin(0.0f, 6.0f));

	BindingProfileNameRow = WidgetTree->ConstructWidget<UHorizontalBox>(
		UHorizontalBox::StaticClass(), TEXT("BindingProfileNameRow"));
	BindingProfileName = WidgetTree->ConstructWidget<UAcUiTextField>(
		UAcUiTextField::StaticClass(), TEXT("SettingsBindingProfileName"));
	const FText NameLabel = NSLOCTEXT("MattekarSettings", "BindingProfileName", "New Profile Name");
	BindingProfileName->SetPlaceholder(NameLabel);
	SetSettingsAccessibleText(BindingProfileName, NameLabel);
	BindingProfileName->OnTextCommitted.AddUniqueDynamic(this, &UAcSettingsWidget::HandleBindingProfileNameCommitted);
	BindingProfileNameRow->AddChildToHorizontalBox(BindingProfileName)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	SaveBindingProfileNameButton = MakeActionButton(TEXT("SettingsSaveBindingProfileName"),
		NSLOCTEXT("MattekarSettings", "SaveBindingProfileName", "Save Profile"), true, false);
	SaveBindingProfileNameButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleSaveBindingProfileName);
	BindingProfileNameRow->AddChildToHorizontalBox(SaveBindingProfileNameButton)->SetPadding(FMargin(8.0f, 0.0f, 0.0f, 0.0f));
	BindingProfileNameRow->SetVisibility(ESlateVisibility::Collapsed);
	AddVertical(SettingsRows, BindingProfileNameRow, FMargin(0.0f, 6.0f));
	JoinSearchRows(FirstRow, NSLOCTEXT("MattekarSettings", "BindingProfilesSearchName", "Binding Profile"),
		NSLOCTEXT("MattekarSettings", "BindingProfilesSearchWords", "key keybind hotkey shortcut layout save preset"));
}

void UAcSettingsWidget::HandleBindingProfileStep(UAcUiStepper&, int32 Direction)
{
	if (UAcSettingsModel* Model = SettingsSubsystem ? SettingsSubsystem->GetSettingsModel() : nullptr)
	{
		DismissBindingProfileName();
		Model->SelectDraftBindingProfile(Model->GetDraftBindingProfiles().GetActiveIndex() + Direction);
	}
}

bool UAcSettingsWidget::DismissBindingProfileName()
{
	if (!BindingProfileNameRow || BindingProfileNameRow->GetVisibility() == ESlateVisibility::Collapsed)
	{
		return false;
	}
	BindingProfileNameRow->SetVisibility(ESlateVisibility::Collapsed);
	BindingProfileName->SetText(FText::GetEmpty());
	return true;
}

void UAcSettingsWidget::HandleSaveBindingProfileAs()
{
	if (!DismissBindingProfileName())
	{
		BindingProfileNameRow->SetVisibility(ESlateVisibility::Visible);
		BindingProfileName->SetKeyboardFocus();
		if (SettingsScroll)
		{
			SettingsScroll->ScrollWidgetIntoView(BindingProfileName);
		}
	}
}

void UAcSettingsWidget::HandleSaveBindingProfileName()
{
	if (UAcSettingsModel* Model = SettingsSubsystem ? SettingsSubsystem->GetSettingsModel() : nullptr)
	{
		if (Model->SaveDraftBindingProfile(BindingProfileName->GetText().ToString()))
		{
			DismissBindingProfileName();
			SaveBindingProfileAsButton->SetKeyboardFocus();
		}
	}
}

void UAcSettingsWidget::HandleBindingProfileNameCommitted(const FText&, ETextCommit::Type Commit)
{
	if (Commit == ETextCommit::OnEnter)
	{
		HandleSaveBindingProfileName();
	}
}

void UAcSettingsWidget::AddBindingPresetRows()
{
	using AcSettingsWidgetPrivate::AddVertical;
	using AcSettingsWidgetPrivate::MakeBody;
	using AcSettingsWidgetPrivate::SetSettingsAccessibleText;
	AddBindingProfileRows();
	const FText ResetDescription = NSLOCTEXT("MattekarSettings", "ResetBindingsDescription",
		"Reset the selected profile to the Modern or Classic default keys.");
	const int32 FirstResetRow = SettingsRows->GetChildrenCount();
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
	JoinSearchRows(FirstResetRow, NSLOCTEXT("MattekarSettings", "ResetBindingsSearchName", "Reset Bindings"),
		NSLOCTEXT("MattekarSettings", "ResetBindingsSearchWords", "key keybind hotkey shortcut default restore preset"));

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
	const int32 FirstImportRow = SettingsRows->GetChildrenCount();
	const FText ImportName = NSLOCTEXT("MattekarSettings", "ImportKeymap", "Import from Asheron's Call");
	const FText ImportWords = NSLOCTEXT("MattekarSettings", "ImportKeymapSearchWords",
		"key keybind keymap hotkey shortcut retail original");
	if (KeymapFiles.IsEmpty())
	{
		AddVertical(SettingsRows, MakeBody(WidgetTree, TEXT("ImportKeymapNone"), FText::Format(
			NSLOCTEXT("MattekarSettings", "KeymapNone", "No Asheron's Call keymap was found in {0} to import."),
			FText::FromString(FPaths::ConvertRelativePathToFull(AcRetailKeymap::KeymapDirectory()))), true),
			FMargin(0.0f, 6.0f, 0.0f, 0.0f));
		JoinSearchRows(FirstImportRow, ImportName, ImportWords);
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
	ImportKeymapButton = MakeActionButton(TEXT("ImportKeymap"), ImportName, false, false);
	ImportKeymapButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleImportKeymap);
	ImportRow->AddChildToHorizontalBox(ImportKeymapButton)->SetPadding(FMargin(8.0f, 0.0f, 0.0f, 0.0f));
	AddVertical(SettingsRows, ImportRow, FMargin(0.0f, 6.0f));
	JoinSearchRows(FirstImportRow, ImportName, ImportWords);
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
	const bool bEnabled = bAccountBindingsWritable && bCanChangeDraft;
	if (BindingProfileStepper)
	{
		const FAcInputBindingProfiles& Profiles = SettingsSubsystem->GetSettingsModel()->GetDraftBindingProfiles();
		const int32 Index = Profiles.GetActiveIndex();
		BindingProfileStepper->SetChoiceText(Profiles.GetDisplayName(Index));
		BindingProfileStepper->SetStepsAvailable(bEnabled && Index > 0, bEnabled && Index + 1 < Profiles.Num());
		BindingProfileName->SetIsEnabled(bEnabled);
	}
	for (UAcUiButton* Button : {ResetBindingsModernButton.Get(), ResetBindingsClassicButton.Get(),
		ImportKeymapButton.Get(), SaveBindingProfileAsButton.Get(), SaveBindingProfileNameButton.Get()})
	{
		if (Button)
		{
			Button->SetIsEnabled(bEnabled);
		}
	}
}

void UAcSettingsWidget::ClearBindingPresetControls()
{
	ResetBindingsModernButton = nullptr;
	ResetBindingsClassicButton = nullptr;
	BindingProfileStepper = nullptr;
	SaveBindingProfileAsButton = nullptr;
	BindingProfileNameRow = nullptr;
	BindingProfileName = nullptr;
	SaveBindingProfileNameButton = nullptr;
	ImportKeymapButton = nullptr;
	KeymapStepper = nullptr;
}
