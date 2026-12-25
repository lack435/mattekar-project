#include "AcSettingsWidget.h"

#include "AcShellGamepad.h"

#include "AcConfirmationFocusScope.h"
#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiKitTypes.h"
#include "Kit/AcUiStepper.h"

#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/VerticalBox.h"

using AcSettingsWidgetPrivate::AddVertical;
using AcSettingsWidgetPrivate::SpellBarModeSettingId;

// #2590 (the user's design and decisions of 4 October): Settings > Interface > HUD Layout's Spell Bar Mode, Single or
// Split, per character. It is the character's layout (the `ActionBar` entry's `spellBarMode`), not a machine setting,
// so it applies at once like the layout actions beside it rather than with Apply. Single -> Split asks first under the
// row (a no shows Single again); Split -> Single asks nothing and keeps the split arrangement for later.

static FText AcSpellBarModeLabel()
{
	return NSLOCTEXT("MattekarSettings", "SpellBarMode", "Spell Bar Mode");
}

static FText AcSpellBarModeDescription()
{
	return NSLOCTEXT("MattekarSettings", "SpellBarModeDescription",
		"Single shows one spell bar. Split lets you drag spell tabs off it into windows of their own. Saved for this character.");
}

static FText AcSpellBarModeText(EAcSpellBarMode Mode)
{
	return Mode == EAcSpellBarMode::Split ? NSLOCTEXT("MattekarSettings", "SpellBarModeSplit", "Split")
		: NSLOCTEXT("MattekarSettings", "SpellBarModeSingle", "Single");
}

void UAcSettingsWidget::AddSpellBarModeRow()
{
	const int32 FirstRow = SettingsRows->GetChildrenCount();
	AddVertical(SettingsRows, MakeChoiceRow(SpellBarModeSettingId, SpellBarModeSettingId, AcSpellBarModeLabel(),
		AcSpellBarModeDescription()), FMargin(0.0f, 10.0f, 0.0f, 0.0f));
	// The question asks under the row, in place, claiming nothing (the shell has the keyboard; Escape answers it no).
	SpellBarModePrompt = WidgetTree->ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(),
		TEXT("SpellBarModePrompt"));
	SpellBarModePrompt->SetPadFocusable(true);
	SpellBarModePrompt->SetCancelLabel(NSLOCTEXT("MattekarSettings", "SpellBarModeKeep", "Keep Single"));
	SpellBarModePrompt->OnPayloadConfirmed().AddUObject(this, &UAcSettingsWidget::HandleSpellBarModePromptConfirmed);
	SpellBarModePrompt->OnPayloadDismissed().AddUObject(this, &UAcSettingsWidget::HandleSpellBarModePromptDismissed);
	AddVertical(SettingsRows, SpellBarModePrompt, FMargin(0.0f, 4.0f, 0.0f, 0.0f));
	JoinSearchRows(FirstRow, AcSpellBarModeLabel(), NSLOCTEXT("MattekarSettings", "SpellBarModeSearchWords", "hotbar action bar magic tabs"));
}

void UAcSettingsWidget::RefreshSpellBarModeRow()
{
	const TObjectPtr<UAcUiStepper>* Found = ChoiceSteppers.Find(SpellBarModeSettingId);
	UAcUiStepper* Stepper = Found != nullptr ? Found->Get() : nullptr;
	if (Stepper == nullptr)
	{
		return;
	}
	if (!LayoutProfile.bInWorld)
	{
		// Off, its reason muted between the arrows (the row's accessible text says it in full).
		SetChoiceRow(SpellBarModeSettingId, AcSpellBarModeLabel(),
			NSLOCTEXT("MattekarSettings", "SpellBarModeOutOfWorld", "In the World Only"),
			AcSpellBarModeText(EAcSpellBarMode::Single), FText::Format(NSLOCTEXT("MattekarSettings",
				"SpellBarModeOutOfWorldDescription", "{0} Enter the world to change this character's layout."),
				AcSpellBarModeDescription()), false);
		SetChoiceRowEnabled(SpellBarModeSettingId, false);
		return;
	}
	// While Split asks, the row shows the choice it asks about, its arrows held until the answer.
	const bool bAsking = SpellBarModePrompt != nullptr && SpellBarModePrompt->IsPending();
	const EAcSpellBarMode Shown = bAsking ? EAcSpellBarMode::Split : LayoutProfile.SpellBarMode;
	SetChoiceRow(SpellBarModeSettingId, AcSpellBarModeLabel(), AcSpellBarModeText(Shown),
		AcSpellBarModeText(EAcSpellBarMode::Single), AcSpellBarModeDescription(), false);
	// Two modes: either arrow goes to the other one.
	Stepper->SetStepsAvailable(!bAsking, !bAsking);
}

void UAcSettingsWidget::HandleSpellBarModeStep()
{
	RefreshLayoutProfileRows(true);
	UAcSettingsModel* Model = GetSettingsModel();
	if (!LayoutProfile.bInWorld)
	{
		if (Model)
		{
			Model->SetStatus(NSLOCTEXT("MattekarSettings", "LayoutProfileOutOfWorld",
				"Enter the world to change this character's layout."));
		}
		return;
	}
	if (SpellBarModePrompt == nullptr || SpellBarModePrompt->IsPending())
	{
		return;
	}
	UAcUiWindowManager* WindowManager = FindLayoutWindowManager();
	if (LayoutProfile.SpellBarMode == EAcSpellBarMode::Split)
	{
		// Back to Single asks nothing: the split windows and gaps wait, unused, for Split again.
		const bool bDone = WindowManager && WindowManager->RecordSpellBarMode(EAcSpellBarMode::Single);
		if (Model)
		{
			Model->SetStatus(bDone ? NSLOCTEXT("MattekarSettings", "SpellBarModeSingleDone",
				"This character uses a single spell bar again.") : NSLOCTEXT("MattekarSettings", "LayoutActionFailed",
				"The layout couldn't be saved. Try again in a moment."));
		}
		RefreshLayoutProfileRows(true);
		return;
	}
	// One question at a time.
	DismissLayoutPrompts();
	SpellBarModePrompt->Ask(NSLOCTEXT("MattekarSettings", "SpellBarModeQuestion",
		"Split mode lets you drag spell tabs into their own windows. There can be at most 8 tabs, and the original "
		"client's spell bar will no longer match this layout."),
		NSLOCTEXT("MattekarSettings", "SpellBarModeConfirm", "Use Split"), EAcUiButtonRole::Primary, FAcUiPayload(),
		EAcUiClaim::None);
	// The shell has the keyboard: the prompt takes it, so Enter answers yes and Escape no.
	if (UAcConfirmationFocusScope* Scope = AcShellGamepad::IsLeading() ? nullptr : SpellBarModePrompt->GetFocusScope())
	{
		Scope->SetKeyboardFocus();
	}
	RefreshSpellBarModeRow();
}

void UAcSettingsWidget::HandleSpellBarModePromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload)
{
	(void)Prompt;
	(void)Payload;
	UAcUiWindowManager* WindowManager = FindLayoutWindowManager();
	const bool bDone = WindowManager && WindowManager->RecordSpellBarMode(EAcSpellBarMode::Split);
	if (UAcSettingsModel* Model = GetSettingsModel())
	{
		Model->SetStatus(bDone ? NSLOCTEXT("MattekarSettings", "SpellBarModeSplitDone",
			"This character's spell bar is in Split mode.") : NSLOCTEXT("MattekarSettings", "LayoutActionFailed",
			"The layout couldn't be saved. Try again in a moment."));
	}
	RefreshLayoutProfileRows(true);
}

void UAcSettingsWidget::HandleSpellBarModePromptDismissed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload)
{
	(void)Prompt;
	(void)Payload;
	// A no: the row shows the mode it kept, and the keyboard goes back to the row.
	RefreshSpellBarModeRow();
	const TObjectPtr<UAcUiStepper>* Found = ChoiceSteppers.Find(SpellBarModeSettingId);
	UAcUiButton* Arrow = Found != nullptr && Found->Get() != nullptr ? Found->Get()->GetIncreaseButton() : nullptr;
	if (Arrow != nullptr && Arrow->GetIsEnabled())
	{
		Arrow->SetKeyboardFocus();
	}
}
