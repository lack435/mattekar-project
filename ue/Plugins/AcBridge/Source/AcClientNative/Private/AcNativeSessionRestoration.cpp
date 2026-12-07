#include "AcNativeSessionWorker.h"

#include "Misc/ScopeLock.h"

using ERestoreState = FAcNativeSessionUpdate::FCharacterMutationResult::EState;

bool FAcNativeSessionWorker::RequestRestoreCharacter(uint32 CharacterId, uint64 ExpectedRevision, uint32& OutRequestId)
{
	OutRequestId = 0;
	FScopeLock Lock(&UpdateMutex);
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::CharacterList ||
		Update.Revision != ExpectedRevision || IsCharacterMutationPendingLocked() || RequestedCharacter.load())
	{
		return false;
	}
	if (!Update.Characters.ContainsByPredicate([CharacterId](const FAcNativeCharacter& Entry)
	{
		return Entry.Id == CharacterId && Entry.IsRestorable();
	}))
	{
		return false;
	}
	if (++NextRestoreRequest == 0)
	{
		++NextRestoreRequest;
	}
	Update.Restoration = {NextRestoreRequest, ERestoreState::Pending, 0, CharacterId, FString()};
	QueuedCharacterRestoreRevision = ++Update.Revision;
	OutRequestId = NextRestoreRequest;
	return true;
}

void FAcNativeSessionWorker::FinishCharacterRestore(ERestoreState Result, const FString& Message)
{
	CharacterRestoreDeadline = 0;
	FScopeLock Lock(&UpdateMutex);
	Update.Restoration.State = Result;
	Update.Restoration.Message = Message;
	++Update.Revision;
}

bool FAcNativeSessionWorker::PumpCharacterRestore(double Now)
{
	TOptional<uint64> QueuedRevision;
	uint32 CharacterId = 0;
	{
		FScopeLock Lock(&UpdateMutex);
		if (Update.Restoration.State == ERestoreState::Indeterminate)
		{
			return true;
		}
		if (Update.Restoration.State != ERestoreState::Pending)
		{
			return false;
		}
		QueuedRevision = QueuedCharacterRestoreRevision;
		QueuedCharacterRestoreRevision.Reset();
		if (QueuedRevision.IsSet() && Update.Revision == QueuedRevision.GetValue() &&
			Phase == EAcNativeSessionPhase::CharacterList)
		{
			CharacterId = Update.Restoration.CharacterId;
		}
	}
	const TCHAR* Unconfirmed = TEXT("Restore was not confirmed. Reconnect to check your characters before continuing.");
	if (QueuedRevision.IsSet())
	{
		if (!CharacterId)
		{
			FinishCharacterRestore(ERestoreState::Rejected, TEXT("The roster changed. Select the character again."));
			return true;
		}
		bCharacterRestoreSent = true;
		CharacterRestoreDeadline = Now + 30.0;
		if (!Send(2, AcCore::EncodeCharacterRestore(CharacterId)))
		{
			FinishCharacterRestore(ERestoreState::Indeterminate, Unconfirmed);
		}
	}
	else if (CharacterRestoreDeadline && Now >= CharacterRestoreDeadline)
	{
		FinishCharacterRestore(ERestoreState::Indeterminate, Unconfirmed);
	}
	return true;
}

bool FAcNativeSessionWorker::ObserveCharacterRestoreLocked(const AcCore::FCharacterCreateResponse& Response)
{
	FAcNativeSessionUpdate::FCharacterMutationResult& Restore = Update.Restoration;
	if (!bCharacterRestoreSent ||
		(Restore.State != ERestoreState::Pending && Restore.State != ERestoreState::Indeterminate))
	{
		return false;
	}
	if (Response.Character)
	{
		const AcCore::FCharacterIdentity& Identity = *Response.Character;
		if (Identity.CharacterId != Restore.CharacterId)
		{
			return true;
		}
		FAcNativeCharacter* Entry = Update.Characters.FindByPredicate([&Restore](const FAcNativeCharacter& Character)
		{
			return Character.Id == Restore.CharacterId && !Character.bDeleted;
		});
		if (Entry && Identity.SecondsGreyedOut == 0)
		{
			const FUTF8ToTCHAR Name(Identity.Name.data(), static_cast<int32>(Identity.Name.size()));
			*Entry = {Identity.CharacterId, FString(Name.Length(), Name.Get()), 0, false};
			Restore.State = ERestoreState::Succeeded;
			Restore.Message = TEXT("Character restored.");
		}
	}
	if (Restore.State != ERestoreState::Succeeded)
	{
		Restore.State = ERestoreState::Rejected;
		Restore.Message = TEXT("The server did not restore this character. Check the roster and try again.");
	}
	Restore.ServerResult = Response.Result;
	CharacterRestoreDeadline = 0;
	bCharacterRestoreSent = false;
	++Update.Revision;
	return true;
}
