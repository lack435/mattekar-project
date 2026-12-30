#include "AcPreWorldDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcCharacterSceneDomain.h"
#include "AcCharacterScreens.h"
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
	FAcPreWorldCreationStateState State;
	if (!bAcknowledgeProposal)
	{
		FAcPreWorldCreationCatalogState Catalog;
		NativeCreation->CopyPresentation(Catalog, State);
		Model->ReplaceCreationCatalog(MoveTemp(Catalog));
		Model->ReplaceCreationState(MoveTemp(State));
		return;
	}
	// The draft showed the edit already, and the catalog holds: only a refit the draft did not foresee is news (#10297).
	NativeCreation->CopyState(State);
	const bool bWasSettling = IsCreationIdentityPending();
	const AcPreWorldCreationProposal Shown = GetPresentedCreation();
	const int32 ShownAttributeCredits = GetPresentedRemainingAttributeCredits();
	const int32 ShownSkillCredits = GetPresentedRemainingSkillCredits();
	CreationDraft.OnApplied(State.Echo);
	Model->CreationState = MoveTemp(State);
	if (bWasSettling || FMemory::Memcmp(&Shown, &GetPresentedCreation(), sizeof(Shown)) != 0 ||
		ShownAttributeCredits != GetPresentedRemainingAttributeCredits() ||
		ShownSkillCredits != GetPresentedRemainingSkillCredits())
	{
		Model->OnPreWorldChanged.Broadcast();
	}
}

void UAcPreWorldDomain::OpenNativeCreation(const FAcNativeSessionUpdate& Update, FKeptNativeCreation&& Opening)
{
	NativeCreation = MoveTemp(Opening.Creation);
	NativeCreationPage = Opening.Page;
	NativeCreationName.Reset();
	if (!Opening.Name.IsEmpty())
	{
		NativeCreationName = Opening.Name;
	}
	ClearCreationAttributeLocks();
	CreationDraft.Reset();
	bCreationDraftAppliedThisTick = false;
	ApplyNativeRoster(Update, static_cast<uint32>(Model->GetSelectedGid()), true);
	PublishNativeCreation();
	NativeCreationOpening = {Model->GetCreationState().Echo, Opening.Name, Opening.bKept};
	Model->SetOperationState(EAcPreWorldOperationStatus::Idle, FString());
}

void UAcPreWorldDomain::LeaveNativeCreation(const FAcNativeSessionUpdate& Update)
{
	if (bKeepNativeCreation && (NativeCreationOpening.bKept || HasCreationChanged()))
	{
		KeptNativeCreation = {NativeCreation, NativeCreationName.Get(FString()), NativeCreationPage, true};
	}
	NativeCreation.Reset();
	CreationDraft.Reset();
	bCreationDraftAppliedThisTick = false;
	Model->ClearCreationDraft();
	ApplyNativeRoster(Update, static_cast<uint32>(Model->GetSelectedGid()));
	Model->SetOperationState(EAcPreWorldOperationStatus::Idle, FString());
}

void UAcPreWorldDomain::EndNativeCreation()
{
	EnteringCreatedId = 0;
	NativeCreation.Reset();
	NativeCreationRequestId = 0;
	CreationDraft.Reset();
	bCreationDraftAppliedThisTick = false;
	Model->ClearCreationDraft();
}

void UAcPreWorldDomain::EnterCreated(const FAcNativeSessionUpdate& Update)
{
	RememberCreatedLook(Update);
	NativeCreationRequestId = 0;
	const uint32 CharacterId = Update.Creation.CharacterId;
	const bool bEnters = TestOperationSender ? TestOperationSender(AC_PREWORLD_OPERATION_ENTER)
		: Lobby && Lobby->RequestNativeEnter(CharacterId);
	if (!bEnters)
	{
		ShowCreatedInRoster(Update, CharacterId);
		return;
	}
	EnteringCreatedId = CharacterId;
	Model->SetOperationState(EAcPreWorldOperationStatus::Pending, TEXT("Entering the world..."));
}

void UAcPreWorldDomain::ShowCreatedInRoster(const FAcNativeSessionUpdate& Update, uint32 CharacterId)
{
	EndNativeCreation();
	ApplyNativeRoster(Update, CharacterId);
	Model->SetOperationState(EAcPreWorldOperationStatus::Rejected,
		TEXT("Your character was created but could not enter the world. Choose Enter World to try again."));
}

bool UAcPreWorldDomain::IsEntering() const
{
	return EnteringCreatedId != 0 || (Model && Model->GetMode() == EAcPreWorldPresentationMode::Entering);
}

bool UAcPreWorldDomain::HasCreationChanged() const
{
	if (!NativeCreation || !Model->HasCreationState())
	{
		return false;
	}
	AcPreWorldCreationProposal Now = GetPresentedCreation();
	AcPreWorldCreationProposal Opened = NativeCreationOpening.Choices;
	// The name is only sent with the finished character; until then the screen's own is the one that counts.
	FMemory::Memzero(Now.requested_name);
	FMemory::Memzero(Opened.requested_name);
	return FMemory::Memcmp(&Now, &Opened, sizeof(Now)) != 0 ||
		!NativeCreationName.Get(FString()).Equals(NativeCreationOpening.Name, ESearchCase::CaseSensitive);
}

bool UAcPreWorldDomain::SubmitNativeCreationOperation(uint32 Operation, const AcPreWorldCreationProposal* Proposal)
{
	const FAcNativeSessionUpdate* Update = Lobby->GetNativeUpdate();
	if (!Update || Update->Phase != EAcNativeSessionPhase::CharacterList || NativeCreationRequestId ||
		EnteringCreatedId || NativeDeletionRequestId)
	{
		return false;
	}
	if (Operation == AC_PREWORLD_OPERATION_BEGIN_CREATE)
	{
		if (!AcCharacterScreens::IsEnabled())
		{
			KeptNativeCreation = {};
		}
		if (KeptNativeCreation.Creation && Model->CanCreate())
		{
			OpenNativeCreation(*Update, MoveTemp(KeptNativeCreation));
			KeptNativeCreation = {};
			return true;
		}
		TSharedPtr<FAcPreWorldNativeCreation> Creator = MakeShared<FAcPreWorldNativeCreation>();
		const FString* DatDirectory = Lobby->FindNativeSessionDatDirectory();
		if (!Model->CanCreate() || !DatDirectory || !Creator->Open(*DatDirectory, Update->bHasThroneOfDestiny,
			Lobby->GetNativeClientRules()))
		{
			Model->SetOperationState(EAcPreWorldOperationStatus::Unavailable,
				TEXT("The installed character creation tables are unavailable."));
			return false;
		}
		if (AcCharacterScreens::IsEnabled())
		{
			// Retail opens its creator on a random character (gmCharGenMainUI, CharGenState_RandomizeCharacter 0x5C7D60);
			// the first choice of everything is bald and all in black. One of the place already standing shows at once.
			const UAcCharacterSceneDomain* Scene = Subsystem ? Subsystem->GetDomain<UAcCharacterSceneDomain>() : nullptr;
			Creator->RandomizeFirst(Scene ? Scene->GetPlaceHeritage() : 0u);
		}
		OpenNativeCreation(*Update, {MoveTemp(Creator)});
		return true;
	}
	if (!NativeCreation || Model->GetMode() != EAcPreWorldPresentationMode::Creating)
	{
		return false;
	}
	if (Operation == AC_PREWORLD_OPERATION_CANCEL_CREATE)
	{
		LeaveNativeCreation(*Update);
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
		if (!NativeCreation->Apply(*Proposal, bChooseProfession, AcCharacterScreens::IsEnabled()))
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
		SetCreationBareHeaded(false);
		NativeCreation->Randomize(RandomizeScope, AcCharacterScreens::IsEnabled());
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
			Model->SetOperationState(EAcPreWorldOperationStatus::Rejected, Reason, true);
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
