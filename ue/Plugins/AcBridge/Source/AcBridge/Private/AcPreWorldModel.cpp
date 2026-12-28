#include "AcPreWorldModel.h"

#include "AcBridgeReaderTypes.h"
#include "AcPreWorldDomain.h"

bool UAcPreWorldModel::SelectCharacter(int64 Gid)
{
	return OwnerDomain.IsValid() &&
		Gid > 0 && Gid <= MAX_uint32 &&
		OwnerDomain->RequestSelect(static_cast<uint32>(Gid));
}

bool UAcPreWorldModel::EnterSelectedCharacter()
{
	return OwnerDomain.IsValid() &&
		OwnerDomain->RequestEnter();
}

bool UAcPreWorldModel::DeleteCharacterWithExactName(
	int64 Gid, const FString& ConfirmedName)
{
	return OwnerDomain.IsValid() &&
		Gid > 0 && Gid <= MAX_uint32 &&
		Generation >= 0 &&
		OwnerDomain->RequestDelete(
			static_cast<uint32>(Gid), ConfirmedName,
			BridgeEpoch,
			static_cast<uint64>(Generation));
}

bool UAcPreWorldModel::QuitFromRoster()
{
	return OwnerDomain.IsValid() &&
		OwnerDomain->RequestShutdown();
}

bool UAcPreWorldModel::BeginCharacterCreation()
{
	return OwnerDomain.IsValid() &&
		OwnerDomain->RequestBeginCreation();
}

bool UAcPreWorldModel::RandomizeCharacterCreation()
{
	return OwnerDomain.IsValid() &&
		OwnerDomain->RequestRandomizeCreation();
}

bool UAcPreWorldModel::CancelCharacterCreation()
{
	return OwnerDomain.IsValid() &&
		OwnerDomain->RequestCancelCreation();
}

bool UAcPreWorldModel::FindIdentity(
	int64 Gid, FAcPreWorldIdentityValue& Out) const
{
	const FAcPreWorldIdentityValue* Found =
		Identities.FindByPredicate(
			[Gid](const FAcPreWorldIdentityValue& Value)
			{
				return Value.Gid == Gid;
			});
	if (Found == nullptr)
	{
		return false;
	}
	Out = *Found;
	return true;
}

void UAcPreWorldModel::ReplaceSnapshot(
	uint32 InBridgeEpoch, uint64 InGeneration, uint32 InMode,
	uint32 InAvailability, uint32 InSelectedGid,
	uint32 InAllowedCharacters, bool bInStale,
	TArray<FAcPreWorldIdentityValue>&& InIdentities)
{
	const bool bInWorld = InMode == AC_PREWORLD_MODE_IN_WORLD;
	bConnected = true;
	bValid = true;
	bStale = bInStale;
	BridgeEpoch = InBridgeEpoch;
	Generation = InGeneration <= static_cast<uint64>(MAX_int64)
		? static_cast<int64>(InGeneration) : MAX_int64;
	SelectedGid = bInWorld ? 0 : static_cast<int64>(InSelectedGid);
	AllowedCharacters = bInWorld
		? 0 : static_cast<int32>(InAllowedCharacters);
	Availability = bInWorld ? 0u : InAvailability;
	bCanCreate =
		(Availability & AC_PREWORLD_AVAILABLE_CREATE) != 0u;
	bCanDelete =
		(Availability & AC_PREWORLD_AVAILABLE_DELETE) != 0u;
	switch (InMode)
	{
	case AC_PREWORLD_MODE_CHARACTER_LIST:
		Mode = EAcPreWorldPresentationMode::CharacterList;
		break;
	case AC_PREWORLD_MODE_CREATING:
		Mode = EAcPreWorldPresentationMode::Creating;
		break;
	case AC_PREWORLD_MODE_ENTERING:
		Mode = EAcPreWorldPresentationMode::Entering;
		break;
	case AC_PREWORLD_MODE_IN_WORLD:
		Mode = EAcPreWorldPresentationMode::InWorld;
		break;
	default:
		Mode = EAcPreWorldPresentationMode::Unavailable;
		break;
	}
	if (bInWorld)
	{
		Identities.Reset();
		ClearCreationDraft();
	}
	else
	{
		Identities = MoveTemp(InIdentities);
	}
	TransportStatusMessage = bStale
		? TEXT("Character data is temporarily stale. Actions are disabled.")
		: FString();
	OnPreWorldChanged.Broadcast();
}

void UAcPreWorldModel::SetTransportState(
	bool bInConnected, EAcPreWorldPresentationMode InMode,
	const FString& InMessage, bool bPreserveRoster)
{
	const bool bChanged =
		bConnected != bInConnected || Mode != InMode ||
		TransportStatusMessage != InMessage || bValid;
	bConnected = bInConnected;
	bValid = false;
	bStale = false;
	Mode = InMode;
	TransportStatusMessage = InMessage;
	Availability = 0u;
	bCanCreate = false;
	bCanDelete = false;
	if (!bInConnected)
	{
		ClearCreationDraft();
	}
	if (!bPreserveRoster)
	{
		BridgeEpoch = 0u;
		Generation = 0;
		SelectedGid = 0;
		AllowedCharacters = 0;
		Identities.Reset();
		ClearCreationDraft();
	}
	if (bChanged)
	{
		OnPreWorldChanged.Broadcast();
	}
}

void UAcPreWorldModel::ReplaceCreationCatalog(
	FAcPreWorldCreationCatalogState&& InCatalog)
{
	CreationCatalog = MoveTemp(InCatalog);
	OnPreWorldChanged.Broadcast();
}

void UAcPreWorldModel::ReplaceCreationState(
	FAcPreWorldCreationStateState&& InState)
{
	CreationState = MoveTemp(InState);
	OnPreWorldChanged.Broadcast();
}

void UAcPreWorldModel::ClearCreationDraft()
{
	CreationCatalog = FAcPreWorldCreationCatalogState();
	CreationState = FAcPreWorldCreationStateState();
}

void UAcPreWorldModel::SetOperationState(
	EAcPreWorldOperationStatus InStatus,
	const FString& InMessage, bool bInCreationAnswer)
{
	if (OperationStatus == InStatus &&
		OperationStatusMessage == InMessage && bCreationAnswer == bInCreationAnswer)
	{
		return;
	}
	OperationStatus = InStatus;
	bCreationAnswer = bInCreationAnswer;
	OperationStatusMessage = InMessage;
	OnPreWorldChanged.Broadcast();
}
