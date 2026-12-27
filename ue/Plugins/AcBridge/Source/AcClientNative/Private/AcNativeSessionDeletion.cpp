#include "AcNativeSessionWorker.h"

#include "Misc/ScopeLock.h"

using FNativeDeletionResult = FAcNativeSessionUpdate::FCharacterMutationResult;

bool FAcNativeSessionWorker::IsCharacterMutationPendingLocked() const
{
	using EState = FNativeDeletionResult::EState;
	const auto IsPending = [](EState State)
	{
		return State == EState::Pending || State == EState::Indeterminate;
	};
	return IsPending(Update.Creation.State) || IsPending(Update.Deletion.State) || IsPending(Update.Restoration.State);
}

bool FAcNativeSessionWorker::RequestDeleteCharacter(uint32 CharacterId, const FString& ConfirmedName,
	uint64 ExpectedRevision, uint32& OutRequestId)
{
	OutRequestId = 0;
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::CharacterList ||
		Update.Revision != ExpectedRevision || IsCharacterMutationPendingLocked() || RequestedCharacter.load())
	{
		return false;
	}
	const FAcNativeCharacter* Character = Update.Characters.FindByPredicate([CharacterId](const FAcNativeCharacter& Entry)
	{
		return CharacterId && Entry.Id == CharacterId && !Entry.bDeleted && !Entry.GreyedSeconds;
	});
	if (!Character || !Character->Name.Equals(ConfirmedName, ESearchCase::CaseSensitive))
	{
		return false;
	}
	if (++NextDeletionRequest == 0)
	{
		++NextDeletionRequest;
	}
	if (GetClientRules().bOriginalHeritagesOnly && UnlistedCreatedCharacters.Contains(CharacterId))
	{
		Update.Deletion = {NextDeletionRequest, FNativeDeletionResult::EState::Rejected, 0, CharacterId,
			TEXT("This server can't delete a character you just made. Log in again, then delete it.")};
		++Update.Revision;
		OutRequestId = NextDeletionRequest;
		return true;
	}
	Update.Deletion = {NextDeletionRequest, FNativeDeletionResult::EState::Pending, 0, CharacterId, FString()};
	QueuedCharacterDeletionRevision = ++Update.Revision;
	OutRequestId = NextDeletionRequest;
	return true;
}

std::vector<uint8_t> FAcNativeSessionWorker::TakeCharacterDeletionRequest()
{
	FScopeLock Lock(&UpdateMutex);
	if (!QueuedCharacterDeletionRevision.IsSet())
	{
		return {};
	}
	const uint64 ExpectedRevision = QueuedCharacterDeletionRevision.GetValue();
	QueuedCharacterDeletionRevision.Reset();
	if (Update.Revision != ExpectedRevision || Phase != EAcNativeSessionPhase::CharacterList)
	{
		return {};
	}
	int32 Slot = 0;
	for (const FAcNativeCharacter& Character : Update.Characters)
	{
		if (Character.bDeleted)
		{
			continue;
		}
		if (Character.Id == Update.Deletion.CharacterId)
		{
			return !Character.GreyedSeconds ? AcCore::EncodeCharacterDelete(AccountBytes, Slot) : std::vector<uint8_t>();
		}
		++Slot;
	}
	return {};
}

void FAcNativeSessionWorker::FinishCharacterDeletion(FNativeDeletionResult::EState Result, const FString& Message)
{
	CharacterDeletionDeadline = 0;
	FScopeLock Lock(&UpdateMutex);
	Update.Deletion.State = Result;
	Update.Deletion.Message = Message;
	++Update.Revision;
}

bool FAcNativeSessionWorker::PumpCharacterDeletion(double Now)
{
	bool bQueued = false;
	{
		FScopeLock Lock(&UpdateMutex);
		if (Update.Deletion.State == FNativeDeletionResult::EState::Indeterminate)
		{
			return true;
		}
		if (Update.Deletion.State != FNativeDeletionResult::EState::Pending)
		{
			return false;
		}
		bQueued = QueuedCharacterDeletionRevision.IsSet();
	}
	if (bQueued)
	{
		std::vector<uint8_t> Bytes = TakeCharacterDeletionRequest();
		if (Bytes.empty())
		{
			FinishCharacterDeletion(FNativeDeletionResult::EState::Rejected,
				TEXT("The roster changed. Review it and confirm the current name again."));
			return true;
		}
		bCharacterDeletionSent = true;
		CharacterDeletionDeadline = Now + 30.0;
		if (!Send(4, std::move(Bytes)))
		{
			FinishCharacterDeletion(FNativeDeletionResult::EState::Indeterminate,
				TEXT("Deletion was not confirmed. Reconnect to check your characters before continuing."));
		}
	}
	else if (CharacterDeletionDeadline && Now >= CharacterDeletionDeadline)
	{
		FinishCharacterDeletion(FNativeDeletionResult::EState::Indeterminate,
			TEXT("Deletion was not confirmed. Reconnect to check your characters before continuing."));
	}
	return true;
}

void FAcNativeSessionWorker::ObserveCharacterDeletion(const uint8* Data, size_t Size)
{
	if (!bCharacterDeletionSent || !AcCore::DecodeCharacterDeleteResponse(Data, Size))
	{
		return;
	}
	FScopeLock Lock(&UpdateMutex);
	using EState = FNativeDeletionResult::EState;
	if (Phase != EAcNativeSessionPhase::CharacterList ||
		(Update.Deletion.State != EState::Pending && Update.Deletion.State != EState::Indeterminate))
	{
		return;
	}
	const uint32 CharacterId = Update.Deletion.CharacterId;
	Update.Characters.RemoveAll([CharacterId](const FAcNativeCharacter& Entry) { return Entry.Id == CharacterId; });
	Update.Deletion.State = EState::Succeeded;
	Update.Deletion.Message = TEXT("Character deleted.");
	CharacterDeletionDeadline = 0;
	bCharacterDeletionSent = false;
	++Update.Revision;
}

void FAcNativeSessionWorker::SettleClassicGdlDeletionLocked()
{
	using EState = FNativeDeletionResult::EState;
	if (!GetClientRules().bOriginalHeritagesOnly || !bCharacterDeletionSent ||
		Phase != EAcNativeSessionPhase::CharacterList ||
		(Update.Deletion.State != EState::Pending && Update.Deletion.State != EState::Indeterminate))
	{
		return;
	}
	const uint32 CharacterId = Update.Deletion.CharacterId;
	const FAcNativeCharacter* Entry = Update.Characters.FindByPredicate([CharacterId](const FAcNativeCharacter& Character)
	{
		return Character.Id == CharacterId;
	});
	if (Entry && !Entry->bDeleted && Entry->GreyedSeconds == 0)
	{
		return;
	}
	Update.Deletion.State = EState::Succeeded;
	Update.Deletion.Message = TEXT("Character deleted.");
	CharacterDeletionDeadline = 0;
	bCharacterDeletionSent = false;
}

