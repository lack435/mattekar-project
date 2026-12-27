#include "AcNativeSessionWorker.h"

#include "AcCore/AcCharacterGenerationDat.h"
#include "AcNativeWireText.h"
#include "Containers/StringConv.h"
#include "Logging/LogMacros.h"
#include "Misc/ScopeLock.h"

using FNativeCreationResult = FAcNativeSessionUpdate::FCharacterMutationResult;

DEFINE_LOG_CATEGORY_STATIC(LogAcNativeCreation, Log, All);

FString FAcNativeSessionWorker::CharacterCreationFailureText(uint32 Result) const
{
	const char* Token = "ID_Character_Err_NameDBDown";
	FString Fallback = FString::Printf(TEXT("The character-name service could not complete creation (result %u). Try again later."), Result);
	switch (Result)
	{
	case 3:
		Token = "ID_Character_Err_NameReserved";
		Fallback = TEXT("That character name is unavailable. Choose another name.");
		break;
	case 4:
		Token = "ID_Character_Err_NameBanned";
		Fallback = TEXT("That character name is not permitted. Choose another name.");
		break;
	case 5:
		// The character itself is not one the server can make. Retail words this as a server that is down, which sends
		// the player back to try the same again.
		return TEXT("The server refused this character. Your game data files may not match the server's. Check the Game "
			"Data Folder chosen for this server on My servers.");
	case 7:
		Token = "ID_Character_Err_NameAdminDenied";
		Fallback = TEXT("That character name requires administrator permission. Choose another name.");
		break;
	default:
		break;
	}

	return ReadLocalizedCharacterMessage(0x10000002u, Token, Fallback);
}

bool FAcNativeSessionWorker::RequestCreateCharacter(const AcCore::FCharacterCreation& Choice, uint32& OutRequestId)
{
	OutRequestId = 0;
	FScopeLock Lock(&UpdateMutex);
	uint32 Active = 0;
	for (const FAcNativeCharacter& Character : Update.Characters)
	{
		Active += !Character.bDeleted;
	}
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::CharacterList ||
		Active >= Update.AllowedCharacters ||
		IsCharacterMutationPendingLocked() || RequestedCharacter.load() || Choice.bIsAdmin || Choice.bIsEnvoy)
	{
		return false;
	}
	if (++NextCreationRequest == 0)
	{
		++NextCreationRequest;
	}
	QueuedCharacterCreation = Choice;
	Update.Creation = {NextCreationRequest, FNativeCreationResult::EState::Pending, 0, 0, FString()};
	++Update.Revision;
	OutRequestId = NextCreationRequest;
	return true;
}

void FAcNativeSessionWorker::FinishCharacterCreation(FNativeCreationResult::EState Result, const FString& Message)
{
	CharacterCreationDeadline = 0;
	FScopeLock Lock(&UpdateMutex);
	Update.Creation.State = Result;
	Update.Creation.Message = Message;
	UE_LOG(LogAcNativeCreation, Log, TEXT("Native create terminal request=%u state=%u phase=%u transport=%u: %s"),
		Update.Creation.RequestId, static_cast<uint32>(Result), static_cast<uint32>(Phase),
		static_cast<uint32>(State), *Message);
	++Update.Revision;
}

bool FAcNativeSessionWorker::PumpCharacterCreation(double Now)
{
	std::optional<AcCore::FCharacterCreation> Choice;
	bool bPending = false;
	bool bHasExpansion = false;
	{
		FScopeLock Lock(&UpdateMutex);
		if (Update.Creation.State == FNativeCreationResult::EState::Indeterminate)
		{
			return true;
		}
		Choice.swap(QueuedCharacterCreation);
		bPending = Update.Creation.State == FNativeCreationResult::EState::Pending;
		bHasExpansion = Update.bHasThroneOfDestiny;
	}
	if (!bPending)
	{
		return false;
	}
	if (Choice)
	{
		AcCore::FDatContainer Portal;
		AcCore::FCharacterGenerationTables Tables;
		const AcCore::FCharacterCreationRules Rules = GetClientRules().GetCreationRules(bHasExpansion);
		if (Phase != EAcNativeSessionPhase::CharacterList ||
			!Portal.Open(std::filesystem::path(*DatDirectory) / "client_portal.dat") ||
			!AcCore::LoadCharacterGenerationTables(Portal, Tables) ||
			AcCore::ValidateCharacterCreation(Tables, *Choice, Rules) != AcCore::ECharacterCreationError::None)
		{
			FinishCharacterCreation(FNativeCreationResult::EState::Rejected,
				TEXT("The character choices are unavailable or invalid. Review them and try again."));
			return true;
		}
		std::vector<uint8_t> Bytes = AcCore::EncodeCharacterCreate(AccountBytes, *Choice);
		uint32 Trained = 0;
		uint32 Specialized = 0;
		for (AcCore::ECreationSkill Skill : Choice->Skills)
		{
			Trained += Skill == AcCore::ECreationSkill::Trained;
			Specialized += Skill == AcCore::ECreationSkill::Specialized;
		}
		// Character choices are diagnostic data; authentication fields and account bytes are never logged.
		UE_LOG(LogAcNativeCreation, Log, TEXT("Native create send request=%u opcode=F656 queue=4 bytes=%llu name=\"%s\" heritage=%u gender=%u template=%d slot=%d class=%u attributes=%d,%d,%d,%d,%d,%d skills=%llu trained=%u specialized=%u start=%u phase=%u transport=%u"),
			NextCreationRequest, static_cast<uint64>(Bytes.size()), UTF8_TO_TCHAR(Choice->Name.c_str()),
			Choice->Heritage, Choice->Gender, Choice->Template, Choice->Slot, Choice->ClassId,
			Choice->Attributes[0], Choice->Attributes[1], Choice->Attributes[2], Choice->Attributes[3],
			Choice->Attributes[4], Choice->Attributes[5], static_cast<uint64>(Choice->Skills.size()),
			Trained, Specialized, Choice->StartingArea, static_cast<uint32>(Phase), static_cast<uint32>(State));
		if (Bytes.empty() || !Send(4, std::move(Bytes)))
		{
			UE_LOG(LogAcNativeCreation, Warning, TEXT("Native create could not encode or send request=%u"), NextCreationRequest);
			FinishCharacterCreation(FNativeCreationResult::EState::Indeterminate,
				TEXT("Creation was not confirmed. Reconnect to check your characters before trying again."));
			return true;
		}
		CharacterCreationDeadline = Now + 30.0;
	}
	else if (CharacterCreationDeadline && Now >= CharacterCreationDeadline)
	{
		UE_LOG(LogAcNativeCreation, Warning, TEXT("Native create response deadline expired request=%u"), NextCreationRequest);
		FinishCharacterCreation(FNativeCreationResult::EState::Indeterminate,
			TEXT("Creation was not confirmed. Reconnect to check your characters before trying again."));
	}
	return true;
}

void FAcNativeSessionWorker::ObserveCharacterCreation(const uint8* Data, size_t Size)
{
	AcCore::FCharacterCreateResponse Response;
	if (!AcCore::DecodeCharacterCreateResponse(Data, Size, Response))
	{
		UE_LOG(LogAcNativeCreation, Warning, TEXT("Native F643 response could not decode: bytes=%llu"),
			static_cast<uint64>(Size));
		return;
	}
	FScopeLock Lock(&UpdateMutex);
	UE_LOG(LogAcNativeCreation, Log, TEXT("Native F643 response creation_request=%u restoration_request=%u result=%u character=0x%08X bytes=%llu phase=%u creation_state=%u restoration_state=%u"),
		Update.Creation.RequestId, Update.Restoration.RequestId, Response.Result, Response.Character ? Response.Character->CharacterId : 0u,
		static_cast<uint64>(Size), static_cast<uint32>(Phase), static_cast<uint32>(Update.Creation.State),
		static_cast<uint32>(Update.Restoration.State));
	if (Phase != EAcNativeSessionPhase::CharacterList || ObserveCharacterRestoreLocked(Response))
	{
		return;
	}
	if (Update.Creation.State != FNativeCreationResult::EState::Pending &&
		Update.Creation.State != FNativeCreationResult::EState::Indeterminate)
	{
		return;
	}
	CharacterCreationDeadline = 0;
	Update.Creation.ServerResult = Response.Result;
	if (Response.Character && Response.Character->CharacterId)
	{
		const AcCore::FCharacterIdentity& Identity = *Response.Character;
		FAcNativeCharacter* Character = Update.Characters.FindByPredicate([&](const FAcNativeCharacter& Entry)
		{
			return Entry.Id == Identity.CharacterId;
		});
		if (!Character)
		{
			Character = &Update.Characters.AddDefaulted_GetRef();
			UnlistedCreatedCharacters.Add(Identity.CharacterId);
		}
		*Character = {Identity.CharacterId, AcDecodeNativeWireText(Identity.Name), Identity.SecondsGreyedOut, false};
		Update.Creation.State = FNativeCreationResult::EState::Succeeded;
		Update.Creation.CharacterId = Identity.CharacterId;
		Update.Creation.Message = TEXT("Character created.");
	}
	else
	{
		Update.Creation.State = FNativeCreationResult::EState::Rejected;
		Update.Creation.Message = CharacterCreationFailureText(Response.Result);
	}
	++Update.Revision;
}

void FAcNativeSessionWorker::PublishRoster(const AcCore::FCharacterList& List)
{
	// Login may accept a differently cased spelling. Subsequent character requests use
	// the account identity returned by this connection, as opposed to the typed login.
	AccountBytes = List.AccountName;
	TArray<FAcNativeCharacter> Characters;
	const auto Append = [&Characters](const std::vector<AcCore::FCharacterIdentity>& Entries, bool bDeleted)
	{
		for (const AcCore::FCharacterIdentity& Entry : Entries)
		{
			Characters.Add({Entry.CharacterId, AcDecodeNativeWireText(Entry.Name), Entry.SecondsGreyedOut, bDeleted});
		}
	};
	Append(List.ActiveCharacters, false);
	Append(List.DeletedCharacters, true);
	bUsingTurbineChat.store(List.UseTurbineChat != 0);
	Phase = EAcNativeSessionPhase::CharacterList;
	ApplicationDeadline = TNumericLimits<double>::Max();
	// The release rehearsal's player-path smoke reads this to see a logout reach character select (#7371).
	UE_LOG(LogAcNativeSession, Log, TEXT("Native character list: %d characters, logoff confirmed=%s"),
		Characters.Num(), bLogoffConfirmed ? TEXT("yes") : TEXT("no"));
	{
		FScopeLock Lock(&UpdateMutex);
		Update.Characters = MoveTemp(Characters);
		for (const FAcNativeCharacter& Character : Update.Characters)
		{
			UnlistedCreatedCharacters.Remove(Character.Id);
		}
		Update.AllowedCharacters = List.WireAllowedCharacters == MAX_uint32 ? 20u :
			List.WireAllowedCharacters <= MAX_int32 ? List.WireAllowedCharacters : 0u;
		Update.bHasThroneOfDestiny = List.WireHasThroneOfDestiny != 0;
		Update.Phase = Phase;
		Update.bLogoffConfirmed = bLogoffConfirmed;
		SettleClassicGdlDeletionLocked();
		++Update.Revision;
	}
	Startup.FinishLogin(true, Phase, State, Error);
}
