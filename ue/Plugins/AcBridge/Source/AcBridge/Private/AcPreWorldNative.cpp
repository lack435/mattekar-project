#include "AcPreWorldDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcCharacterLookDomain.h"
#include "AcCharacterSceneDomain.h"
#include "AcCharacterScreens.h"
#include "AcLobbyDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcPreWorldNativeCreation.h"
#include "AcPreWorldScreen.h"
#include "AcRetailRosterScreen.h"
#include "AcRetailCreationScreen.h"
#include "AcTeleportGate.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

void UAcPreWorldDomain::TickNative(const FAcNativeSessionUpdate* Update, float Dt)
{
	if (!Update)
	{
		bPreferRetailRoster = false;
		bAwaitingInitialLookSelection = false;
		if (NativeRevision)
		{
			NativeRevision = 0;
			EndNativeCreation();
			KeptNativeCreation = {};
			NativeDeletionRequestId = 0;
			NativeRestoreRequestId = 0;
			PendingOperation = {};
			Model->SetTransportState(false, EAcPreWorldPresentationMode::Disconnected, FString(), false);
			Model->SetOperationState(EAcPreWorldOperationStatus::Idle, FString());
		}
		TeardownRetailRosterScreen();
		TeardownScreen();
		TeardownPreview();
		return;
	}

	const UAcTeleportGate* Portal = Subsystem ? Subsystem->GetDomain<UAcTeleportGate>() : nullptr;
	if (Update->Phase == EAcNativeSessionPhase::InWorld && Screen && Portal && Portal->AwaitsFirstTunnel())
	{
		return;
	}
	if (NativeRevision != Update->Revision)
	{
		NativeRevision = Update->Revision;
		ServerName = Update->WorldName;
		switch (Update->Phase)
		{
		case EAcNativeSessionPhase::CharacterList:
		{
			if (EnteringCreatedId)
			{
				// The list may come again before the session acts on the entry.
				if (Update->EntryRefusedCharacterId == EnteringCreatedId)
				{
					ShowCreatedInRoster(*Update, EnteringCreatedId);
				}
				break;
			}
			const bool bRestoring = NativeRestoreRequestId && Update->Restoration.RequestId == NativeRestoreRequestId;
			const bool bDeleting = NativeDeletionRequestId && Update->Deletion.RequestId == NativeDeletionRequestId;
			if (bRestoring || bDeleting)
			{
				bAwaitingInitialLookSelection = false;
				using EResult = FAcNativeSessionUpdate::FCharacterMutationResult::EState;
				const FAcNativeSessionUpdate::FCharacterMutationResult& Mutation =
					bRestoring ? Update->Restoration : Update->Deletion;
				uint32& RequestId = bRestoring ? NativeRestoreRequestId : NativeDeletionRequestId;
				ApplyNativeRoster(*Update, static_cast<uint32>(Model->GetSelectedGid()));
				const EResult Result = Mutation.State;
				if (Result == EResult::Pending)
				{
					Model->SetOperationState(EAcPreWorldOperationStatus::Pending,
						bRestoring ? TEXT("Restoring your character...") : TEXT("Deleting your character..."));
				}
				else
				{
					PendingOperation = {};
					if (Result != EResult::Indeterminate)
					{
						RequestId = 0;
					}
					Model->SetOperationState(Result == EResult::Succeeded ? EAcPreWorldOperationStatus::Succeeded :
						Result == EResult::Indeterminate ? EAcPreWorldOperationStatus::Indeterminate :
						EAcPreWorldOperationStatus::Rejected, Mutation.Message);
				}
			}
			else if (!NativeCreation)
			{
				const uint32 SelectedId = static_cast<uint32>(Model->GetSelectedGid());
				uint32 DesiredId = SelectedId ? SelectedId : Update->LastPlayedCharacterId;
				if (DesiredId != 0u)
				{
					bAwaitingInitialLookSelection = false;
				}
				else
				{
					DesiredId = ResolveInitialNativeSelection(*Update);
				}
				ApplyNativeRoster(*Update, DesiredId);
				Model->SetOperationState(EAcPreWorldOperationStatus::Idle, FString());
			}
			else if (NativeCreationRequestId && Update->Creation.RequestId == NativeCreationRequestId &&
				Update->Creation.State != FAcNativeSessionUpdate::FCharacterMutationResult::EState::Pending)
			{
				bAwaitingInitialLookSelection = false;
				using EResult = FAcNativeSessionUpdate::FCharacterMutationResult::EState;
				PendingOperation = {};
				if (Update->Creation.State == EResult::Succeeded)
				{
					EnterCreated(*Update);
				}
				else
				{
					const bool bUnknown = Update->Creation.State == EResult::Indeterminate;
					if (!bUnknown)
					{
						NativeCreationRequestId = 0;
					}
					Model->SetOperationState(bUnknown ? EAcPreWorldOperationStatus::Indeterminate :
						EAcPreWorldOperationStatus::Rejected, Update->Creation.Message, true);
				}
			}
			break;
		}
		case EAcNativeSessionPhase::Entering:
			if (EnteringCreatedId && !RetailCreationScreen)
			{
				break;
			}
			EndNativeCreation();
			Model->SetTransportState(true, EAcPreWorldPresentationMode::Entering, TEXT("Entering the world..."), true);
			break;
		case EAcNativeSessionPhase::ReturningToCharacterList:
			Model->SetTransportState(true, EAcPreWorldPresentationMode::Entering, TEXT("Returning to Character Select..."), false);
			break;
		case EAcNativeSessionPhase::InWorld:
			EndNativeCreation();
			Model->ReplaceSnapshot(0, NativeRevision, AC_PREWORLD_MODE_IN_WORLD, 0, 0, 0, false, {});
			Model->SetOperationState(EAcPreWorldOperationStatus::Succeeded, FString());
			break;
		default:
			EnteringCreatedId = 0;
			Model->SetTransportState(false, EAcPreWorldPresentationMode::Disconnected, FString(), false);
			break;
		}
	}
	if (Update->Phase != EAcNativeSessionPhase::CharacterList)
	{
		bPreferRetailRoster = false;
		bAwaitingInitialLookSelection = false;
	}
	else if (bAwaitingInitialLookSelection)
	{
		if (NativeCreation || NativeCreationRequestId || NativeDeletionRequestId || NativeRestoreRequestId ||
			PendingOperation.bActive || !AcCharacterScreens::IsEnabled())
		{
			bAwaitingInitialLookSelection = false;
		}
		else if (UAcCharacterLookDomain* Looks = Subsystem ? Subsystem->GetDomain<UAcCharacterLookDomain>() : nullptr)
		{
			if (!Looks->IsLoading())
			{
				bAwaitingInitialLookSelection = false;
				const uint32 LastPlayedId = Looks->FindLastPlayedCharacterId(Update->Characters);
				if (LastPlayedId != 0u && LastPlayedId != static_cast<uint32>(Model->GetSelectedGid()))
				{
					ApplyNativeRoster(*Update, LastPlayedId);
					if (Screen)
					{
						Screen->ResetRosterFocusToSelection();
					}
				}
			}
		}
		else
		{
			bAwaitingInitialLookSelection = false;
		}
	}
	if (bPreferRetailRoster && Model->GetMode() == EAcPreWorldPresentationMode::Creating &&
		(!Portal || !Portal->IsPreWorldPresentationPending()) && EnsureRetailCreationScreen())
	{
		RetailCreationScreen->PresentCreation();
	}
	else if (bPreferRetailRoster && Model->GetMode() == EAcPreWorldPresentationMode::CharacterList &&
		(!Portal || !Portal->IsPreWorldPresentationPending()) && EnsureRetailRosterScreen())
	{
		RetailRosterScreen->PresentRoster(&Update->WorldName);
	}
	else if ((!Portal || !Portal->IsPreWorldPresentationPending()) &&
		(Update->Phase == EAcNativeSessionPhase::CharacterList || Update->Phase == EAcNativeSessionPhase::Entering ||
			Update->Phase == EAcNativeSessionPhase::ReturningToCharacterList))
	{
		TeardownRetailRosterScreen();
		EnsureScreen();
	}
	else
	{
		TeardownRetailRosterScreen();
		TeardownScreen();
	}
	if (EnteringCreatedId)
	{
		UpdatePreview(Dt);
	}
	else if (NativeCreation && Model->GetMode() == EAcPreWorldPresentationMode::Creating)
	{
		if (bCreationDraftAppliedThisTick)
		{
			bCreationDraftAppliedThisTick = false;
			CreationDraft.OnApplied(Model->GetCreationState().Echo);
			Model->OnPreWorldChanged.Broadcast();
		}
		CreationDraft.ReplayQueued(Model->GetCreationCatalog(), Model->GetCreationState());
		PumpCreationDraft(true);
		PumpQueuedCreationAction();
		UpdatePreview(Dt);
	}
	else
	{
		TeardownPreview();
	}
}

uint32 UAcPreWorldDomain::ResolveInitialNativeSelection(const FAcNativeSessionUpdate& Update)
{
	bAwaitingInitialLookSelection = false;
	if (!AcCharacterScreens::IsEnabled() || !Subsystem)
	{
		return 0u;
	}
	UAcCharacterLookDomain* Looks = Subsystem->GetDomain<UAcCharacterLookDomain>();
	if (!Looks)
	{
		return 0u;
	}
	if (!Looks->IsLoading())
	{
		return Looks->FindLastPlayedCharacterId(Update.Characters);
	}
	bAwaitingInitialLookSelection = true;
	const FString& AccountScope = Looks->GetLoadedScope();
	const UAcCharacterSceneDomain* Scene = Subsystem->GetDomain<UAcCharacterSceneDomain>();
	uint32 SceneCharacterId = 0u;
	FString SceneName;
	if (!AccountScope.IsEmpty() && Scene &&
		Scene->FindServerListLastPlayed(AccountScope, SceneCharacterId, SceneName))
	{
		for (const FAcNativeCharacter& Character : Update.Characters)
		{
			if (Character.Id == SceneCharacterId && !Character.bDeleted && Character.GreyedSeconds == 0u &&
				AcCharacterLooks::IsSameName(SceneName, Character.Name))
			{
				return SceneCharacterId;
			}
		}
	}
	return 0u;
}

void UAcPreWorldDomain::ApplyNativeRoster(const FAcNativeSessionUpdate& Update, uint32 DesiredId, bool bCreating)
{
	TArray<FAcPreWorldIdentityValue> Values;
	Values.Reserve(Update.Characters.Num());
	uint32 FirstEligible = 0;
	uint32 FirstRestorable = 0;
	uint32 SelectedId = 0;
	uint32 Active = 0;
	for (const FAcNativeCharacter& Character : Update.Characters)
	{
		Active += !Character.bDeleted;
		FAcPreWorldIdentityValue& Value = Values.AddDefaulted_GetRef();
		Value.Gid = Character.Id;
		Value.RawName = Character.Name;
		Value.DisplayName = Character.Name;
		Value.RosterOrder = Values.Num() - 1;
		Value.GreyedSeconds = static_cast<int32>(FMath::Min(Character.GreyedSeconds, static_cast<uint32>(MAX_int32)));
		Value.bDeletedSet = Character.bDeleted;
		Value.bSoftDeleted = Character.bDeleted || Character.GreyedSeconds != 0;
		Value.bEnterEligible = Character.Id && !Character.bDeleted && Character.GreyedSeconds == 0;
		Value.bDeleteEligible = Value.bEnterEligible;
		Value.bRestoreEligible = Character.IsRestorable();
		if (Value.bEnterEligible)
		{
			FirstEligible = FirstEligible ? FirstEligible : Character.Id;
		}
		if (Value.bRestoreEligible && !FirstRestorable)
		{
			FirstRestorable = Character.Id;
		}
		if (Character.Id == DesiredId && (Value.bEnterEligible || Value.bRestoreEligible))
		{
			SelectedId = DesiredId;
		}
	}
	using EResult = FAcNativeSessionUpdate::FCharacterMutationResult::EState;
	const bool bMutationPending = Update.Creation.State == EResult::Pending || Update.Creation.State == EResult::Indeterminate ||
		Update.Deletion.State == EResult::Pending || Update.Deletion.State == EResult::Indeterminate ||
		Update.Restoration.State == EResult::Pending || Update.Restoration.State == EResult::Indeterminate;
	const uint32 Availability = bMutationPending ? 0u : AC_PREWORLD_AVAILABLE_DELETE |
		(Active < Update.AllowedCharacters ? AC_PREWORLD_AVAILABLE_CREATE : 0u);
	const uint32 FallbackId = FirstEligible ? FirstEligible : FirstRestorable;
	Model->ReplaceSnapshot(Lobby->GetNativeSessionEpoch(), NativeRevision,
		bCreating ? AC_PREWORLD_MODE_CREATING : AC_PREWORLD_MODE_CHARACTER_LIST, Availability,
		SelectedId ? SelectedId : FallbackId, Update.AllowedCharacters, false, MoveTemp(Values));
}

bool UAcPreWorldDomain::CanRestoreSelectedCharacter() const
{
	FAcPreWorldIdentityValue Identity;
	return Lobby && Lobby->IsNativeBackend() && Model && Model->IsValid() && !Model->IsStale() &&
		Model->GetMode() == EAcPreWorldPresentationMode::CharacterList &&
		Model->GetBridgeEpoch() != 0 && Model->GetBridgeEpoch() == Lobby->GetNativeSessionEpoch() &&
		Model->GetGeneration() > 0 && !NativeRestoreRequestId && !PendingOperation.bActive &&
		Model->GetOperationStatus() != EAcPreWorldOperationStatus::Pending &&
		Model->GetOperationStatus() != EAcPreWorldOperationStatus::Indeterminate &&
		Model->FindIdentity(Model->GetSelectedGid(), Identity) && Identity.bRestoreEligible;
}

bool UAcPreWorldDomain::RequestRestoreSelectedCharacter()
{
	if (!CanRestoreSelectedCharacter() ||
		!Lobby->RequestNativeCharacterRestore(static_cast<uint32>(Model->GetSelectedGid()),
			static_cast<uint64>(Model->GetGeneration()), NativeRestoreRequestId))
	{
		return false;
	}
	Model->SetOperationState(EAcPreWorldOperationStatus::Pending, TEXT("Restoring your character..."));
	return true;
}
