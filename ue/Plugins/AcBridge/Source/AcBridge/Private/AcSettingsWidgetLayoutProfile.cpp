#include "AcSettingsWidget.h"

#include "AcBridgeSubsystem.h"
#include "AcConfirmationFocusScope.h"
#include "AcEditHudDomain.h"
#include "AcLobbyStore.h"
#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcTooltipWidget.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiKitTypes.h"
#include "Kit/AcUiStepper.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Engine/World.h"

using AcSettingsWidgetPrivate::AddVertical;
using AcSettingsWidgetPrivate::MakeBody;
using AcSettingsWidgetPrivate::MakeRowLabel;
using AcSettingsWidgetPrivate::SetSettingsAccessibleText;

// ADR 0046 P5-4 (#2304, the user's Q9(a)): Settings > Interface carries Edit HUD and the layout profile
// actions. Each action asks first, in place, on the kit's inline confirmation; out of the world each is off
// with the refusal the window manager gives; every action runs through UAcUiWindowManager::RunLayoutProfileAction.

static FName AcCopySourceKey(const FAcLayoutCharacterProfile& Character)
{
	// A key the dropdown acts on, never shown (the player reads the name). #8052: another account's carries a hash of
	// its token, never the token.
	return Character.AccountToken.IsEmpty() ? FName(*FString::Printf(TEXT("Character%08X"), Character.Gid))
		: FName(*FString::Printf(TEXT("Character%08X_%08X"), Character.Gid, GetTypeHash(Character.AccountToken)));
}

static FText AcCopySourceAccountName(const FAcLayoutCharacterProfile& Character)
{
	return Character.AccountName.IsEmpty() ? NSLOCTEXT("MattekarSettings", "CopyLayoutOtherAccount", "another account")
		: FText::FromString(Character.AccountName);
}

/** #8052: this account's characters by name; another account's with the account, "Ander (Main)". */
static FText AcCopySourceLabel(const FAcLayoutCharacterProfile& Character)
{
	return Character.AccountToken.IsEmpty() ? FText::FromString(Character.Name) : FText::Format(
		NSLOCTEXT("MattekarSettings", "CopyLayoutSourceOtherAccount", "{0} ({1})"), FText::FromString(Character.Name),
		AcCopySourceAccountName(Character));
}

static FText AcLayoutOutOfWorldText()
{
	return NSLOCTEXT("MattekarSettings", "LayoutProfileOutOfWorld", "Enter the world to change this character's layout.");
}

UAcUiConfirmation* UAcSettingsWidget::AddLayoutProfileActionRow(FName Name, const FText& Label, const FText& Description,
	bool bDestructive, TObjectPtr<UAcUiButton>& OutButton, UWidget* Leading)
{
	// Never "<Name>Label": that is the kit button's own label (UAcUiButton names it so), and a second widget of that
	// name would rebuild the heading in place as the button's label, leaving the painted heading behind (#2333).
	const int32 FirstRow = SettingsRows->GetChildrenCount();
	AddVertical(SettingsRows, MakeRowLabel(WidgetTree, *FString::Printf(TEXT("%sHeading"), *Name.ToString()), Label),
		FMargin(0.0f, 10.0f, 0.0f, 0.0f));
	AddVertical(SettingsRows, MakeBody(WidgetTree, *FString::Printf(TEXT("%sDescription"), *Name.ToString()),
		Description, true), FMargin(0.0f, 3.0f, 0.0f, 0.0f));
	OutButton = MakeActionButton(Name, Label, false, bDestructive);
	SetSettingsAccessibleText(OutButton, FText::Format(
		NSLOCTEXT("MattekarSettings", "LayoutActionAccessible", "{0}. {1}"), Label, Description));
	UHorizontalBox* Controls = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		*FString::Printf(TEXT("%sControls"), *Name.ToString()));
	if (Leading != nullptr)
	{
		if (UHorizontalBoxSlot* LeadingSlot = Controls->AddChildToHorizontalBox(Leading))
		{
			LeadingSlot->SetVerticalAlignment(VAlign_Center);
			LeadingSlot->SetPadding(FMargin(0.0f, 0.0f, 8.0f, 0.0f));
		}
	}
	// The question takes the button's place, from the button's leading edge and only as wide as it needs
	// (#2317, review 23: not across the row to its far end), claiming nothing: the shell has the keyboard, and
	// its Escape answers the question first.
	UAcUiConfirmation* Prompt = WidgetTree->ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(),
		*FString::Printf(TEXT("%sPrompt"), *Name.ToString()));
	Prompt->SetContent(OutButton);
	Prompt->SetPadFocusable(true);
	if (UHorizontalBoxSlot* PromptSlot = Controls->AddChildToHorizontalBox(Prompt))
	{
		PromptSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		PromptSlot->SetHorizontalAlignment(HAlign_Left);
		PromptSlot->SetVerticalAlignment(VAlign_Center);
	}
	if (bDestructive)
	{
		// What a no keeps (the player's own layout); set once, before the prompt is built.
		Prompt->SetCancelLabel(NSLOCTEXT("MattekarSettings", "LayoutActionKeep", "Keep"));
	}
	Prompt->OnPayloadConfirmed().AddUObject(this, &UAcSettingsWidget::HandleLayoutPromptConfirmed);
	Prompt->OnPayloadDismissed().AddUObject(this, &UAcSettingsWidget::HandleLayoutPromptDismissed);
	AddVertical(SettingsRows, Controls, FMargin(0.0f, 6.0f, 0.0f, 0.0f));
	JoinSearchRows(FirstRow, Label);
	return Prompt;
}

void UAcSettingsWidget::AddLayoutProfileRows()
{
	// #2534: the Interface page's last section, under the same plain heading as the others.
	AcSettingsWidgetPrivate::AddSectionHeading(WidgetTree, SettingsRows, TEXT("LayoutProfileHeading"),
		NSLOCTEXT("MattekarSettings", "LayoutProfileHeading", "HUD Layout"));
	LayoutProfileNote = MakeBody(WidgetTree, TEXT("LayoutProfileNote"), FText::GetEmpty(), true);
	AddVertical(SettingsRows, LayoutProfileNote, FMargin(0.0f, 3.0f, 0.0f, 0.0f));
	AddSearchSectionNote(*LayoutProfileNote);

	// Edit HUD is a mode with its own Cancel, so it asks nothing (as the System Menu's and the menu bar's).
	const FText EditHudLabel = NSLOCTEXT("MattekarSettings", "EditHudRow", "Edit HUD");
	const FText EditHudDescription = NSLOCTEXT("MattekarSettings", "EditHudRowDescription",
		"Move, hide, resize and fade this character's HUD. Closes Settings without applying unapplied changes.");
	const int32 FirstRow = SettingsRows->GetChildrenCount();
	AddVertical(SettingsRows, MakeRowLabel(WidgetTree, TEXT("EditHudRowHeading"), EditHudLabel),
		FMargin(0.0f, 10.0f, 0.0f, 0.0f));
	AddVertical(SettingsRows, MakeBody(WidgetTree, TEXT("EditHudRowDescription"), EditHudDescription, true),
		FMargin(0.0f, 3.0f, 0.0f, 0.0f));
	EditHudRowButton = MakeActionButton(TEXT("EditHudRow"), EditHudLabel);
	SetSettingsAccessibleText(EditHudRowButton, FText::Format(
		NSLOCTEXT("MattekarSettings", "LayoutActionAccessible", "{0}. {1}"), EditHudLabel, EditHudDescription));
	EditHudRowButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleEditHud);
	// At its own width, as the action rows' buttons are.
	UHorizontalBox* EditHudControls = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("EditHudRowControls"));
	EditHudControls->AddChildToHorizontalBox(EditHudRowButton);
	AddVertical(SettingsRows, EditHudControls, FMargin(0.0f, 6.0f, 0.0f, 0.0f));
	JoinSearchRows(FirstRow, EditHudLabel, NSLOCTEXT("MattekarSettings", "EditHudSearchWords",
		"interface UI drag unlock position opacity transparency"));

	// #2590: the character's spell bar mode (AcSettingsWidgetSpellBarMode.cpp).
	AddSpellBarModeRow();

	ResetHudPrompt = AddLayoutProfileActionRow(TEXT("ResetHudLayout"),
		NSLOCTEXT("MattekarSettings", "ResetHudLayout", "Reset HUD Layout"),
		NSLOCTEXT("MattekarSettings", "ResetHudLayoutDescription",
			"Restores this character's HUD and windows to their authored default positions and sizes. Available in the world."),
		true, ResetHudButton);
	ResetHudButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleResetHudLayout);

	RevertLayoutPrompt = AddLayoutProfileActionRow(TEXT("RevertLayout"),
		NSLOCTEXT("MattekarSettings", "RevertLayout", "Revert to Account Default"),
		NSLOCTEXT("MattekarSettings", "RevertLayoutDescription",
			"Discards this character's own layout, so it follows the account default again."),
		true, RevertLayoutButton);
	RevertLayoutButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleRevertLayout);

	SaveDefaultLayoutPrompt = AddLayoutProfileActionRow(TEXT("SaveDefaultLayout"),
		NSLOCTEXT("MattekarSettings", "SaveDefaultLayout", "Save as Account Default"),
		NSLOCTEXT("MattekarSettings", "SaveDefaultLayoutDescription",
			"Makes this character's layout the account default, which every character without its own layout follows."),
		false, SaveDefaultLayoutButton);
	SaveDefaultLayoutButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleSaveDefaultLayout);

	CopyLayoutSource = WidgetTree->ConstructWidget<UAcUiDropdown>(UAcUiDropdown::StaticClass(), TEXT("CopyLayoutSource"));
	CopyLayoutSource->SetShellFocusable(true);
	CopyLayoutSource->SetAccessibleLabel(NSLOCTEXT("MattekarSettings", "CopyLayoutSource", "Character to Copy From"));
	CopyLayoutPrompt = AddLayoutProfileActionRow(TEXT("CopyLayout"),
		NSLOCTEXT("MattekarSettings", "CopyLayout", "Copy Layout From"),
		NSLOCTEXT("MattekarSettings", "CopyLayoutDescription",
			"Replaces this character's layout with a copy of another character's on this computer, from any account. "
			"The other character's layout is not changed."),
		true, CopyLayoutButton, CopyLayoutSource);
	CopyLayoutButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleCopyLayout);

	// #8052: the machine-wide layout a new account starts from.
	NewAccountLayoutPrompt = AddLayoutProfileActionRow(TEXT("NewAccountLayout"),
		NSLOCTEXT("MattekarSettings", "NewAccountLayout", "Use for New Accounts"),
		NSLOCTEXT("MattekarSettings", "NewAccountLayoutDescription",
			"New accounts on this computer start with this character's layout. Accounts you already play keep theirs."),
		false, NewAccountLayoutButton);
	NewAccountLayoutButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleSaveNewAccountLayout);
	ClearNewAccountLayoutPrompt = AddLayoutProfileActionRow(TEXT("ClearNewAccountLayout"),
		NSLOCTEXT("MattekarSettings", "ClearNewAccountLayout", "Clear New Account Layout"),
		NSLOCTEXT("MattekarSettings", "ClearNewAccountLayoutDescription",
			"New accounts on this computer start with the game's default layout again."),
		true, ClearNewAccountLayoutButton);
	ClearNewAccountLayoutButton->OnClicked.AddUniqueDynamic(this, &UAcSettingsWidget::HandleClearNewAccountLayout);

	LayoutProfile.bRefreshed = false;
	RefreshLayoutProfileRows(true);
}

UAcUiWindowManager* UAcSettingsWidget::FindLayoutWindowManager() const
{
	if (UAcUiWindowManager* Override = LayoutWindowManagerOverride.Get())
	{
		return Override;
	}
	return UAcUiWindowManager::Get(GetWorld());
}

void UAcSettingsWidget::RefreshLayoutProfileRows(bool bForce)
{
	if (LayoutProfileNote == nullptr)
	{
		return;
	}
	const UAcUiWindowManager* WindowManager = FindLayoutWindowManager();
	const FAcLayoutProfileStore* Store = WindowManager != nullptr ? &WindowManager->GetLayoutProfiles() : nullptr;
	const bool bInWorld = WindowManager != nullptr && WindowManager->CanRunLayoutProfileAction();
	const uint32 Gid = bInWorld ? Store->GetGid() : 0u;
	const int32 Generation = bInWorld ? Store->GetGeneration() : INDEX_NONE;
	const bool bOwnProfile = bInWorld && Store->GetProfileSource() == EAcLayoutSource::Character;
	const bool bDefaultReadOnly = bInWorld && Store->IsAccountDefaultReadOnly();
	const EAcSpellBarMode SpellBarMode = bInWorld ? WindowManager->GetSpellBarMode() : EAcSpellBarMode::Single;
	if (!bForce && LayoutProfile.bRefreshed && LayoutProfile.bInWorld == bInWorld && LayoutProfile.Gid == Gid &&
		LayoutProfile.Generation == Generation && LayoutProfile.bOwnProfile == bOwnProfile &&
		LayoutProfile.bAccountDefaultReadOnly == bDefaultReadOnly && LayoutProfile.SpellBarMode == SpellBarMode)
	{
		return;
	}
	// #2590: a mode changed under a pending question (another character, a copy) answers it no.
	if (LayoutProfile.bRefreshed && (LayoutProfile.Gid != Gid || LayoutProfile.SpellBarMode != SpellBarMode) &&
		SpellBarModePrompt != nullptr)
	{
		SpellBarModePrompt->Dismiss();
	}
	LayoutProfile.bRefreshed = true;
	LayoutProfile.bInWorld = bInWorld;
	LayoutProfile.Gid = Gid;
	LayoutProfile.Generation = Generation;
	LayoutProfile.bOwnProfile = bOwnProfile;
	LayoutProfile.bAccountDefaultReadOnly = bDefaultReadOnly;
	LayoutProfile.SpellBarMode = SpellBarMode;
	// A directory read, so only when the profile may have changed (never every frame).
	LayoutProfile.Characters = bInWorld ? ListLayoutCopySources(*Store) : TArray<FAcLayoutCharacterProfile>();
	LayoutProfile.bHasNewAccountDefault = bInWorld && Store->HasNewAccountDefault();
	if (!bInWorld)
	{
		// What a question asked about is gone: answer it no.
		DismissLayoutPrompts();
	}

	const UAcBridgeSubsystem* Bridge = GetWorld() != nullptr ? GetWorld()->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const bool bCanEditHud = bInWorld && (LayoutWindowManagerOverride.IsValid() ||
		(Bridge != nullptr && Bridge->GetDomain<UAcEditHudDomain>() != nullptr));
	if (EditHudRowButton != nullptr)
	{
		const FText EditHudLabel = NSLOCTEXT("MattekarSettings", "EditHudRow", "Edit HUD");
		EditHudRowButton->SetIsEnabled(bCanEditHud);
		// Only an off button has a tooltip: on, it would repeat the button's label (#2317).
		EditHudRowButton->SetTooltip(bInWorld ? FText::GetEmpty() : FText::Format(
			NSLOCTEXT("MattekarSettings", "LayoutActionOff", "{0}: {1}"), EditHudLabel, AcLayoutOutOfWorldText()), false);
	}
	struct FRowState
	{
		UAcUiButton* Button;
		EAcLayoutProfileAction Action;
		FText Label;
	};
	const FRowState Rows[] = {
		{ResetHudButton, EAcLayoutProfileAction::ResetToGameDefault,
			NSLOCTEXT("MattekarSettings", "ResetHudLayout", "Reset HUD Layout")},
		{RevertLayoutButton, EAcLayoutProfileAction::RevertToAccountDefault,
			NSLOCTEXT("MattekarSettings", "RevertLayout", "Revert to Account Default")},
		{SaveDefaultLayoutButton, EAcLayoutProfileAction::SaveAsAccountDefault,
			NSLOCTEXT("MattekarSettings", "SaveDefaultLayout", "Save as Account Default")},
		{CopyLayoutButton, EAcLayoutProfileAction::CopyFromCharacter,
			NSLOCTEXT("MattekarSettings", "CopyLayout", "Copy Layout From")},
		{NewAccountLayoutButton, EAcLayoutProfileAction::SaveAsNewAccountDefault,
			NSLOCTEXT("MattekarSettings", "NewAccountLayout", "Use for New Accounts")},
		{ClearNewAccountLayoutButton, EAcLayoutProfileAction::ClearNewAccountDefault,
			NSLOCTEXT("MattekarSettings", "ClearNewAccountLayout", "Clear New Account Layout")},
	};
	TArray<FText> Reasons;
	for (const FRowState& Row : Rows)
	{
		if (Row.Button == nullptr)
		{
			continue;
		}
		const FText Reason = FindLayoutActionBlock(Row.Action);
		Row.Button->SetIsEnabled(Reason.IsEmpty());
		// A disabled control says why on its tooltip; an enabled one has none, which would repeat its label (#2317).
		Row.Button->SetTooltip(Reason.IsEmpty() ? FText::GetEmpty() : FText::Format(
			NSLOCTEXT("MattekarSettings", "LayoutActionOff", "{0}: {1}"), Row.Label, Reason), false);
		// #8052: Clear off with none set is a state, not a problem: its tooltip says so, the note does not.
		if (bInWorld && !Reason.IsEmpty() && Row.Action != EAcLayoutProfileAction::ClearNewAccountDefault)
		{
			Reasons.Add(Reason);
		}
	}
	if (CopyLayoutSource != nullptr)
	{
		TArray<FAcUiDropdownOption> Options;
		for (const FAcLayoutCharacterProfile& Character : LayoutProfile.Characters)
		{
			FAcUiDropdownOption& Option = Options.AddDefaulted_GetRef();
			Option.Key = AcCopySourceKey(Character);
			Option.Label = AcCopySourceLabel(Character);
		}
		CopyLayoutSource->SetOptions(Options);
		// Held while Copy asks: the question names the character it would copy.
		CopyLayoutSource->SetIsEnabled(bInWorld && !Options.IsEmpty() && !(CopyLayoutPrompt && CopyLayoutPrompt->IsPending()));
		CopyLayoutSource->SetVisibility(Options.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	}
	// Out of world one line says why everything is off; in world, each off row's reason.
	LayoutProfileNote->SetText(!bInWorld ? AcLayoutOutOfWorldText() : FText::Join(FText::FromString(TEXT(" ")), Reasons));
	LayoutProfileNote->SetVisibility(!bInWorld || !Reasons.IsEmpty() ? ESlateVisibility::HitTestInvisible
		: ESlateVisibility::Collapsed);
	RefreshSpellBarModeRow();
}

FText UAcSettingsWidget::FindLayoutActionBlock(EAcLayoutProfileAction Action) const
{
	if (!LayoutProfile.bInWorld)
	{
		return Action == EAcLayoutProfileAction::ResetToGameDefault
			? NSLOCTEXT("MattekarSettings", "HudLayoutResetOutOfWorld", "Enter the world to reset this character's layout.")
			: AcLayoutOutOfWorldText();
	}
	switch (Action)
	{
	case EAcLayoutProfileAction::RevertToAccountDefault:
		return LayoutProfile.bOwnProfile ? FText::GetEmpty() : NSLOCTEXT("MattekarSettings", "RevertLayoutFollows",
			"This character already follows the account default.");
	case EAcLayoutProfileAction::SaveAsAccountDefault:
		return !LayoutProfile.bAccountDefaultReadOnly ? FText::GetEmpty() : NSLOCTEXT("MattekarSettings",
			"SaveDefaultLayoutNewer", "The account default was saved by a newer version of Mattekar, so it can't be replaced here.");
	case EAcLayoutProfileAction::CopyFromCharacter:
		return !LayoutProfile.Characters.IsEmpty() ? FText::GetEmpty() : NSLOCTEXT("MattekarSettings", "CopyLayoutNone",
			"No other character on this computer has a saved layout yet.");
	case EAcLayoutProfileAction::ClearNewAccountDefault:
		return LayoutProfile.bHasNewAccountDefault ? FText::GetEmpty() : NSLOCTEXT("MattekarSettings",
			"ClearNewAccountLayoutNone", "New accounts already start with the game's default layout.");
	default:
		return FText::GetEmpty();
	}
}

void UAcSettingsWidget::AskLayoutProfileAction(EAcLayoutProfileAction Action, uint32 SourceGid,
	const FString& InSourceAccount)
{
	// A copy first: the caller's may live in LayoutProfile.Characters, which the refresh replaces.
	const FString SourceAccount = InSourceAccount;
	RefreshLayoutProfileRows(true);
	// A control that is off asks nothing and runs nothing: it says why (a click that raced the change).
	const FText Block = FindLayoutActionBlock(Action);
	if (!Block.IsEmpty())
	{
		LayoutProfile.LastResult = Block;
		if (UAcSettingsModel* Model = GetSettingsModel())
		{
			Model->SetStatus(Block);
		}
		return;
	}
	UAcUiConfirmation* Prompt = nullptr;
	FText Question;
	FText ConfirmLabel;
	EAcUiButtonRole Role = EAcUiButtonRole::Destructive;
	switch (Action)
	{
	case EAcLayoutProfileAction::ResetToGameDefault:
		Prompt = ResetHudPrompt;
		Question = NSLOCTEXT("MattekarSettings", "ResetHudLayoutQuestion",
			"Reset this character's HUD and windows to the game default? Its own layout is lost.");
		ConfirmLabel = NSLOCTEXT("MattekarSettings", "ResetHudLayoutConfirm", "Reset");
		break;
	case EAcLayoutProfileAction::RevertToAccountDefault:
		Prompt = RevertLayoutPrompt;
		Question = NSLOCTEXT("MattekarSettings", "RevertLayoutQuestion",
			"Discard this character's own layout and follow the account default?");
		ConfirmLabel = NSLOCTEXT("MattekarSettings", "RevertLayoutConfirm", "Revert");
		break;
	case EAcLayoutProfileAction::SaveAsAccountDefault:
		Prompt = SaveDefaultLayoutPrompt;
		Question = NSLOCTEXT("MattekarSettings", "SaveDefaultLayoutQuestion",
			"Make this character's layout the account default? Characters that follow it change too.");
		ConfirmLabel = NSLOCTEXT("MattekarSettings", "SaveDefaultLayoutConfirm", "Save");
		Role = EAcUiButtonRole::Primary;
		break;
	case EAcLayoutProfileAction::CopyFromCharacter:
	{
		Prompt = CopyLayoutPrompt;
		const FAcLayoutCharacterProfile* Source = LayoutProfile.Characters.FindByPredicate(
			[SourceGid, &SourceAccount](const FAcLayoutCharacterProfile& Character)
			{
				return Character.Gid == SourceGid && Character.AccountToken == SourceAccount;
			});
		if (Source == nullptr)
		{
			return;
		}
		Question = Source->AccountToken.IsEmpty()
			? FText::Format(NSLOCTEXT("MattekarSettings", "CopyLayoutQuestion",
				"Replace this character's layout with a copy of {0}'s?"), FText::FromString(Source->Name))
			: FText::Format(NSLOCTEXT("MattekarSettings", "CopyLayoutQuestionOtherAccount",
				"Replace this character's layout with a copy of {0}'s, from {1}?"), FText::FromString(Source->Name),
				AcCopySourceAccountName(*Source));
		ConfirmLabel = NSLOCTEXT("MattekarSettings", "CopyLayoutConfirm", "Copy");
		break;
	}
	case EAcLayoutProfileAction::SaveAsNewAccountDefault:
		Prompt = NewAccountLayoutPrompt;
		Question = NSLOCTEXT("MattekarSettings", "NewAccountLayoutQuestion",
			"Start new accounts on this computer with this character's layout?");
		ConfirmLabel = NSLOCTEXT("MattekarSettings", "NewAccountLayoutConfirm", "Use");
		Role = EAcUiButtonRole::Primary;
		break;
	case EAcLayoutProfileAction::ClearNewAccountDefault:
		Prompt = ClearNewAccountLayoutPrompt;
		Question = NSLOCTEXT("MattekarSettings", "ClearNewAccountLayoutQuestion",
			"Start new accounts with the game's default layout again?");
		ConfirmLabel = NSLOCTEXT("MattekarSettings", "ClearNewAccountLayoutConfirm", "Clear");
		break;
	}
	if (Prompt == nullptr)
	{
		return;
	}
	// One question at a time.
	DismissLayoutPrompts();
	FAcUiPayload Payload;
	Payload.Aux = static_cast<int32>(Action);
	Payload.Id = static_cast<int64>(SourceGid);
	// Internal: the copy's account, never shown.
	Payload.Text = SourceAccount;
	Prompt->Ask(Question, ConfirmLabel, Role, Payload, EAcUiClaim::None);
	if (Prompt == CopyLayoutPrompt && CopyLayoutSource != nullptr)
	{
		// The question names the character it would copy: the choice holds until it is answered.
		CopyLayoutSource->SetIsEnabled(false);
	}
	// The shell has the keyboard: the prompt takes it, so Enter answers yes (its focus scope) and Escape no.
	if (UAcConfirmationFocusScope* Scope = Prompt->GetFocusScope())
	{
		Scope->SetKeyboardFocus();
	}
}

bool UAcSettingsWidget::RunLayoutProfileAction(EAcLayoutProfileAction Action, uint32 SourceGid,
	const FString& InSourceAccount)
{
	// A copy: the caller's is the prompt's payload, and the prompt may change while the action runs.
	const FString SourceAccount = InSourceAccount;
	UAcUiWindowManager* WindowManager = FindLayoutWindowManager();
	FText SourceName;
	for (const FAcLayoutCharacterProfile& Character : LayoutProfile.Characters)
	{
		SourceName = Character.Gid == SourceGid && Character.AccountToken == SourceAccount
			? AcCopySourceLabel(Character) : SourceName;
	}
	const bool bInWorld = WindowManager != nullptr && WindowManager->CanRunLayoutProfileAction();
	FString Message;
	const bool bDone = WindowManager != nullptr &&
		WindowManager->RunLayoutProfileAction(Action, SourceGid, Message, SourceAccount);
	FText Result;
	if (bDone)
	{
		switch (Action)
		{
		case EAcLayoutProfileAction::ResetToGameDefault:
			Result = NSLOCTEXT("MattekarSettings", "HudLayoutReset", "HUD layout reset to the game default for this character.");
			break;
		case EAcLayoutProfileAction::RevertToAccountDefault:
			Result = NSLOCTEXT("MattekarSettings", "LayoutReverted", "This character's layout follows the account default again.");
			break;
		case EAcLayoutProfileAction::SaveAsAccountDefault:
			Result = NSLOCTEXT("MattekarSettings", "LayoutSavedAsDefault", "This character's layout is now the account default.");
			break;
		case EAcLayoutProfileAction::CopyFromCharacter:
			Result = FText::Format(NSLOCTEXT("MattekarSettings", "LayoutCopied", "This character's layout is copied from {0}."),
				SourceName);
			break;
		case EAcLayoutProfileAction::SaveAsNewAccountDefault:
			Result = NSLOCTEXT("MattekarSettings", "NewAccountLayoutSaved",
				"New accounts on this computer start with this character's layout.");
			break;
		case EAcLayoutProfileAction::ClearNewAccountDefault:
			Result = NSLOCTEXT("MattekarSettings", "NewAccountLayoutCleared",
				"New accounts on this computer start with the game's default layout.");
			break;
		}
	}
	else if (!bInWorld)
	{
		Result = Action == EAcLayoutProfileAction::ResetToGameDefault
			? NSLOCTEXT("MattekarSettings", "HudLayoutResetOutOfWorld", "Enter the world to reset this character's layout.")
			: AcLayoutOutOfWorldText();
	}
	else
	{
		// The window manager's reason may name a file; the player reads only that it failed.
		Result = NSLOCTEXT("MattekarSettings", "LayoutActionFailed", "The layout couldn't be saved. Try again in a moment.");
	}
	LayoutProfile.LastResult = Result;
	if (UAcSettingsModel* Model = GetSettingsModel())
	{
		Model->SetStatus(Result);
	}
	RefreshLayoutProfileRows(true);
	return bDone;
}

void UAcSettingsWidget::HandleLayoutPromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload)
{
	(void)Prompt;
	RunLayoutProfileAction(static_cast<EAcLayoutProfileAction>(Payload.Aux), static_cast<uint32>(Payload.Id), Payload.Text);
}

void UAcSettingsWidget::HandleLayoutPromptDismissed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload)
{
	(void)Payload;
	if (&Prompt == CopyLayoutPrompt && CopyLayoutSource != nullptr)
	{
		CopyLayoutSource->SetIsEnabled(LayoutProfile.bInWorld && !LayoutProfile.Characters.IsEmpty());
	}
	// The keyboard goes back to the control that asked.
	UButton* Asker = &Prompt == ResetHudPrompt ? ResetHudButton.Get()
		: &Prompt == RevertLayoutPrompt ? RevertLayoutButton.Get()
		: &Prompt == SaveDefaultLayoutPrompt ? SaveDefaultLayoutButton.Get()
		: &Prompt == CopyLayoutPrompt ? CopyLayoutButton.Get()
		: &Prompt == NewAccountLayoutPrompt ? NewAccountLayoutButton.Get()
		: &Prompt == ClearNewAccountLayoutPrompt ? ClearNewAccountLayoutButton.Get() : nullptr;
	if (Asker != nullptr && Asker->GetIsEnabled())
	{
		Asker->SetKeyboardFocus();
	}
}

bool UAcSettingsWidget::DismissLayoutPrompts()
{
	bool bDismissed = false;
	for (UAcUiConfirmation* Prompt : {ResetHudPrompt.Get(), RevertLayoutPrompt.Get(), SaveDefaultLayoutPrompt.Get(),
		CopyLayoutPrompt.Get(), NewAccountLayoutPrompt.Get(), ClearNewAccountLayoutPrompt.Get(), SpellBarModePrompt.Get()})
	{
		bDismissed |= Prompt != nullptr && Prompt->Dismiss();
	}
	return bDismissed;
}

bool UAcSettingsWidget::IsDestructiveControl(const UWidget& Widget) const
{
	for (const UWidget* Destructive : {static_cast<const UWidget*>(QuitButton), static_cast<const UWidget*>(ExitAnywayButton),
		static_cast<const UWidget*>(ReturnButton), static_cast<const UWidget*>(ApplyButton)})
	{
		if (Destructive == &Widget)
		{
			return true;
		}
	}
	for (const UAcUiConfirmation* Prompt : {ResetHudPrompt.Get(), RevertLayoutPrompt.Get(), SaveDefaultLayoutPrompt.Get(),
		CopyLayoutPrompt.Get(), NewAccountLayoutPrompt.Get(), ClearNewAccountLayoutPrompt.Get(), SpellBarModePrompt.Get()})
	{
		if (Prompt != nullptr && static_cast<const UWidget*>(Prompt->GetConfirmButton()) == &Widget)
		{
			return true;
		}
	}
	// #2590: in Split, an arrow of Spell Bar Mode writes Single at once (in Single it only asks).
	if (LayoutProfile.SpellBarMode == EAcSpellBarMode::Split)
	{
		if (const TObjectPtr<UAcUiStepper>* Found = ChoiceSteppers.Find(AcSettingsWidgetPrivate::SpellBarModeSettingId);
			Found != nullptr && Found->Get() != nullptr)
		{
			const UAcUiStepper& Stepper = *Found->Get();
			if (&Widget == static_cast<const UWidget*>(Stepper.GetDecreaseButton()) ||
				&Widget == static_cast<const UWidget*>(Stepper.GetIncreaseButton()))
			{
				return true;
			}
		}
	}
	return false;
}

void UAcSettingsWidget::HandleResetHudLayout() { AskLayoutProfileAction(EAcLayoutProfileAction::ResetToGameDefault); }
void UAcSettingsWidget::HandleRevertLayout() { AskLayoutProfileAction(EAcLayoutProfileAction::RevertToAccountDefault); }
void UAcSettingsWidget::HandleSaveDefaultLayout() { AskLayoutProfileAction(EAcLayoutProfileAction::SaveAsAccountDefault); }
void UAcSettingsWidget::HandleSaveNewAccountLayout() { AskLayoutProfileAction(EAcLayoutProfileAction::SaveAsNewAccountDefault); }
void UAcSettingsWidget::HandleClearNewAccountLayout() { AskLayoutProfileAction(EAcLayoutProfileAction::ClearNewAccountDefault); }

TArray<FAcLayoutCharacterProfile> UAcSettingsWidget::ListLayoutCopySources(const FAcLayoutProfileStore& Store) const
{
	TArray<FAcLayoutCharacterProfile> Sources = Store.ListCharacterProfiles();
	// #8052: the other accounts' too, named as the lobby names its saved accounts (a file read, as the listing is).
	Sources.Append(Store.ListOtherAccountProfiles(LayoutAccountNamesOverride.IsSet()
		? LayoutAccountNamesOverride.GetValue() : AcLobbyStore::DescribeSavedAccountScopes()));
	return Sources;
}

void UAcSettingsWidget::HandleCopyLayout()
{
	const FName Key = CopyLayoutSource != nullptr ? CopyLayoutSource->GetSelectedKey() : NAME_None;
	for (const FAcLayoutCharacterProfile& Character : LayoutProfile.Characters)
	{
		if (AcCopySourceKey(Character) == Key)
		{
			AskLayoutProfileAction(EAcLayoutProfileAction::CopyFromCharacter, Character.Gid, Character.AccountToken);
			return;
		}
	}
}
