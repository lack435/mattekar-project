#include "AcPreWorldDomain.h"

#include "AcLobbyDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcPreWorldNativeCreation.h"

bool UAcPreWorldDomain::SubmitNativeDeletion(uint32 CharacterId, const FString& ConfirmedName)
{
	if (PendingOperation.bActive || NativeCreation || NativeDeletionRequestId ||
		!Lobby->RequestNativeCharacterDeletion(CharacterId, ConfirmedName, NativeRevision, NativeDeletionRequestId))
	{
		return false;
	}
	PendingOperation.bActive = true;
	PendingOperation.Operation = AC_PREWORLD_OPERATION_DELETE;
	Model->SetOperationState(EAcPreWorldOperationStatus::Pending, TEXT("Deleting your character..."));
	return true;
}

void UAcPreWorldDomain::PublishNativeCreation(bool bAcknowledgeProposal)
{
	FAcPreWorldCreationCatalogState Catalog;
	FAcPreWorldCreationStateState State;
	NativeCreation->CopyPresentation(Catalog, State);
	Model->ReplaceCreationCatalog(MoveTemp(Catalog));
	if (bAcknowledgeProposal)
	{
		CreationDraft.OnApplied(State.Echo);
	}
	Model->ReplaceCreationState(MoveTemp(State));
}

bool UAcPreWorldDomain::SubmitNativeCreationOperation(uint32 Operation, const AcPreWorldCreationProposal* Proposal)
{
	const FAcNativeSessionUpdate* Update = Lobby->GetNativeUpdate();
	if (!Update || Update->Phase != EAcNativeSessionPhase::CharacterList || NativeCreationRequestId || NativeDeletionRequestId)
	{
		return false;
	}
	if (Operation == AC_PREWORLD_OPERATION_BEGIN_CREATE)
	{
		TSharedPtr<FAcPreWorldNativeCreation> Creator = MakeShared<FAcPreWorldNativeCreation>();
		const FString* DatDirectory = Lobby->FindNativeSessionDatDirectory();
		if (!Model->CanCreate() || !DatDirectory || !Creator->Open(*DatDirectory, Update->bHasThroneOfDestiny,
			Lobby->GetNativeClientRules()))
		{
			Model->SetOperationState(EAcPreWorldOperationStatus::Unavailable,
				TEXT("The installed character creation tables are unavailable."));
			return false;
		}
		NativeCreation = MoveTemp(Creator);
		NativeCreationPage = 0;
		NativeCreationName.Reset();
		ClearCreationAttributeLocks();
		CreationDraft.Reset();
		bCreationDraftAppliedThisTick = false;
		ApplyNativeRoster(*Update, static_cast<uint32>(Model->GetSelectedGid()), true);
		PublishNativeCreation();
		Model->SetOperationState(EAcPreWorldOperationStatus::Idle, FString());
		return true;
	}
	if (!NativeCreation || Model->GetMode() != EAcPreWorldPresentationMode::Creating)
	{
		return false;
	}
	if (Operation == AC_PREWORLD_OPERATION_CANCEL_CREATE)
	{
		NativeCreation.Reset();
		CreationDraft.Reset();
		bCreationDraftAppliedThisTick = false;
		Model->ClearCreationDraft();
		ApplyNativeRoster(*Update, static_cast<uint32>(Model->GetSelectedGid()));
		Model->SetOperationState(EAcPreWorldOperationStatus::Idle, FString());
		return true;
	}
	if (Operation == AC_PREWORLD_OPERATION_APPLY_PROPOSAL)
	{
		if (!Proposal)
		{
			return false;
		}
		const AcPreWorldCreationProposal& Echo = Model->GetCreationState().Echo;
		const bool bChooseProfession = Proposal->template_index != Echo.template_index;
		if (!NativeCreation->Apply(*Proposal, bChooseProfession))
		{
			return false;
		}
		if (bChooseProfession || Proposal->heritage_key != Echo.heritage_key)
		{
			ClearCreationAttributeLocks();
		}
		// The draft pump records the sent proposal before it publishes the fitted echo.
		bCreationDraftAppliedThisTick = true;
		return true;
	}
	if (Operation == AC_PREWORLD_OPERATION_RANDOMIZE)
	{
		NativeCreation->Randomize(RandomizeScope);
		CreationDraft.Reset();
		PublishNativeCreation();
		Model->SetOperationState(EAcPreWorldOperationStatus::Idle, FString());
		return true;
	}
	if ((Operation == AC_PREWORLD_OPERATION_SUBMIT_CREATE || Operation == AC_PREWORLD_OPERATION_CONFIRM_UNUSED_ATTRIBUTES) && Proposal)
	{
		AcCore::FCharacterCreation Choice;
		FString Reason;
		if (!NativeCreation->BuildSubmission(*Proposal, Choice, Reason))
		{
			Model->SetOperationState(EAcPreWorldOperationStatus::Rejected, Reason);
			return false;
		}
		if (!Lobby->RequestNativeCharacterCreation(Choice, NativeCreationRequestId))
		{
			Model->SetOperationState(EAcPreWorldOperationStatus::Unavailable,
				TEXT("Character creation is unavailable. Reconnect to check your characters."));
			return false;
		}
		PendingOperation.bActive = true;
		PendingOperation.Operation = Operation;
		Model->SetOperationState(EAcPreWorldOperationStatus::Pending, TEXT("Creating your character..."));
		return true;
	}
	return false;
}
