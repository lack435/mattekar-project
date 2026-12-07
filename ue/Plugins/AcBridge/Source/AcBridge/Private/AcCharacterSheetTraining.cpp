// Training and advancement method bodies for UAcCharacterSheetWidget: the raise and train
// actions, the training question on the kit confirmation (CharacterTrainPrompt), and the
// diagnostic activators. Split out of AcCharacterSheet.cpp; shared helpers live in
// AcCharacterSheetInternal.h.

#include "AcCharacterSheet.h"
#include "AcCharacterSheetInternal.h"
#include "AcAudioDomain.h"
#include "AcBridgeSubsystem.h"

#include "AcCharacterDomain.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"

#include "Engine/World.h"

EAcCharacterAdvancementTarget
UAcCharacterSheetWidget::SelectedAdvancementTarget() const
{
	switch (SelectedKind)
	{
	case EAcCharacterSheetRowKind::Primary:
		return EAcCharacterAdvancementTarget::Primary;
	case EAcCharacterSheetRowKind::Vital:
		return EAcCharacterAdvancementTarget::Vital;
	case EAcCharacterSheetRowKind::Skill:
		return EAcCharacterAdvancementTarget::Skill;
	default:
		return EAcCharacterAdvancementTarget::None;
	}
}

void UAcCharacterSheetWidget::HandleRaise1Clicked()
{
	if (Model != nullptr)
	{
		Model->RequestRaise1(SelectedAdvancementTarget(), SelectedId);
	}
}

void UAcCharacterSheetWidget::HandleRaise10Clicked()
{
	if (Model != nullptr)
	{
		Model->RequestRaise10(SelectedAdvancementTarget(), SelectedId);
	}
}

void UAcCharacterSheetWidget::HandleTrainClicked()
{
	if (Model != nullptr &&
		SelectedKind == EAcCharacterSheetRowKind::Skill)
	{
		Model->RequestTrain(SelectedId);
	}
}

void UAcCharacterSheetWidget::HandleSetTitleClicked()
{
	if (TitleModel != nullptr && SelectedKind == EAcCharacterSheetRowKind::Title)
	{
		TitleModel->SelectTitle(SelectedId);
	}
}

void UAcCharacterSheetWidget::HandleTrainPromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload)
{
	(void)Prompt;
	(void)Payload;
	// The domain checks the proposal is still current before it spends anything.
	if (Domain != nullptr)
	{
		Domain->ConfirmTrainProposal();
	}
}

void UAcCharacterSheetWidget::HandleTrainPromptDismissed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload)
{
	(void)Prompt;
	(void)Payload;
	// The player said no (Cancel, Escape, a tab change, or the sheet closing): the proposal ends
	// silently. When the domain ended it first, it has no proposal left and this does nothing.
	if (Domain != nullptr && Domain->IsTrainConfirmationPending())
	{
		Domain->CancelTrainProposal(FString(), false);
	}
	RefreshFooter();
}

void UAcCharacterSheetWidget::ShowTrainConfirmation(
	const FString& SkillName, int32 CreditCost,
	int32 RemainingCredits)
{
	if (TrainPrompt == nullptr)
	{
		return;
	}
	// ADR 0018 section 8: the question names the skill, what it becomes, its cost and what is left.
	TrainPrompt->Ask(FText::Format(NSLOCTEXT("MattekarCharacter", "TrainQuestion",
			"Train {0}? It becomes trained for {1} {1}|plural(one=skill credit,other=skill credits); "
			"you'll have {2} left."),
			FText::FromString(SkillName), FText::AsNumber(CreditCost), FText::AsNumber(RemainingCredits)),
		NSLOCTEXT("MattekarCharacter", "TrainConfirm", "Train"), EAcUiButtonRole::Primary);
	if (UWorld* World = GetWorld())
	{
		if (UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>())
		{
			if (UAcAudioDomain* Audio = Bridge->GetDomain<UAcAudioDomain>())
			{
				Audio->PlayInterfaceSound(EAcInterfaceSoundCue::DialogQuery);
			}
		}
	}
	// The footer shows while the question is pending, with or without a selection.
	RefreshFooter();
}

void UAcCharacterSheetWidget::DismissTrainConfirmation()
{
	if (TrainPrompt != nullptr)
	{
		TrainPrompt->Dismiss();
	}
	RefreshFooter();
}

bool UAcCharacterSheetWidget::IsTrainPromptPending() const
{
	return TrainPrompt != nullptr && TrainPrompt->IsPending();
}

bool UAcCharacterSheetWidget::IsAbandonPromptPending() const
{
	return AbandonPrompt != nullptr && AbandonPrompt->IsPending();
}

bool UAcCharacterSheetWidget::ActivateTrainConfirmationForDiagnostic(
	bool bConfirm)
{
	// The same answer as the prompt's own buttons (CharacterTrainPrompt/Confirm or /Cancel).
	if (!IsTrainPromptPending())
	{
		return false;
	}
	return bConfirm ? TrainPrompt->Confirm() : TrainPrompt->Dismiss();
}

bool UAcCharacterSheetWidget::ActivateSetTitleForDiagnostic(int32 TitleId)
{
	if (!bCharacterSheetOpen || TitleModel == nullptr || SetTitleButton == nullptr)
	{
		return false;
	}
	SelectTab(EAcCharacterSheetTab::Titles);
	SelectRow(EAcCharacterSheetRowKind::Title, TitleId);
	if (!SetTitleButton->GetIsEnabled())
	{
		return false;
	}
	SetTitleButton->OnClicked.Broadcast();
	return true;
}
