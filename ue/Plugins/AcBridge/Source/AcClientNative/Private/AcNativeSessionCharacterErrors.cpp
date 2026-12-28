#include "AcNativeSessionWorker.h"

#include "AcCore/AcCharacterGenerationDat.h"
#include "AcCore/AcDatContainer.h"
#include "AcCore/AcUiStrings.h"
#include "Containers/StringConv.h"
#include "Logging/LogMacros.h"
#include "Misc/ScopeLock.h"

#include <filesystem>

DEFINE_LOG_CATEGORY_STATIC(LogAcNativeCharacterErrors, Log, All);

FString FAcNativeSessionWorker::ReadLocalizedCharacterMessage(uint32 TableKey, const char* Token,
	const FString& Fallback) const
{
	// Read the player's localized message, never a copied retail string payload.
	AcCore::FDatContainer Portal;
	AcCore::FDatContainer Language;
	const std::filesystem::path Directory(*DatDirectory);
	std::vector<uint8_t> Bytes;
	AcCore::FUiEnumIdMap Master;
	AcCore::FUiEnumIdMap Tables;
	if (!Portal.Open(Directory / "client_portal.dat") ||
		!Language.Open(Directory / "client_local_English.dat") ||
		!Portal.ReadBytes(0x25000000u, Bytes) ||
		!AcCore::FUiEnumIdMap::Decode(Bytes.data(), Bytes.size(), Master) ||
		!Portal.ReadBytes(Master.FindId(4), Bytes) ||
		!AcCore::FUiEnumIdMap::Decode(Bytes.data(), Bytes.size(), Tables))
	{
		return Fallback;
	}
	uint32 TableId = Tables.FindId(TableKey);
	const uint32 RowId = AcCore::HashUiStringToken(Token);
	for (uint32 Depth = 0; TableId && Depth < 8; ++Depth)
	{
		AcCore::FUiStringTable Table;
		if (!Language.ReadBytes(TableId, Bytes) ||
			!AcCore::FUiStringTable::Decode(Bytes.data(), Bytes.size(), Table))
		{
			break;
		}
		const AcCore::FUiStringRow* Row = Table.FindRow(RowId);
		if (!Row)
		{
			break;
		}
		if (Row->RedirectTable)
		{
			TableId = Row->RedirectTable;
			continue;
		}
		const std::u16string Text = AcCore::RenderUiString(*Row);
		if (!Text.empty())
		{
			const FUTF16ToTCHAR Converted(reinterpret_cast<const UTF16CHAR*>(Text.data()), static_cast<int32>(Text.size()));
			return FString(Converted.Length(), Converted.Get());
		}
		break;
	}
	return Fallback;
}

FString FAcNativeSessionWorker::AddAccountInUseAdvice(FString Reason)
{
	// The reason is the player's DAT text, which may or may not end its sentence.
	Reason.TrimEndInline();
	if (!Reason.EndsWith(TEXT(".")) && !Reason.EndsWith(TEXT("!")))
	{
		Reason += TEXT(".");
	}
	return Reason + TEXT(" If you just quit, wait a few seconds, then press Play again.");
}

FString FAcNativeSessionWorker::CharacterLoginFailureText(uint32 Result, bool bWasPlaying) const
{
	if (Result == AcCore::CharacterErrorCharacterInWorld)
	{
		// The usual cause is a login right after quitting, so say what to do (#9456).
		return TEXT("Your character is still leaving the world. Wait a few seconds, then press Play again.");
	}
	// gmUIFlow::RecvNotice_CharacterError (0x47ABC0), installed-client jump table. Every token is in the one string
	// table (0x47ABD2); the other value retail keeps beside each is the screen it goes to, not a table.
	constexpr uint32 MessageTable = 0x10000002;
	static constexpr const char* Messages[] = {
		"ID_CHAR_ERROR_LOGON",
		nullptr,
		"ID_CHAR_ERROR_ACCOUNT_LOGON",
		"ID_CHAR_ERROR_SERVER_CRASH",
		"ID_CHAR_ERROR_LOGOFF",
		"ID_CHAR_ERROR_DELETE",
		nullptr,
		"ID_CHAR_ERROR_SERVER_CRASH",
		"ID_CHAR_ERROR_ACCOUNT_INVALID",
		"ID_CHAR_ERROR_ACCOUNT_DOESNT_EXIST",
		"ID_CHAR_ERROR_ENTER_GAME_GENERIC",
		"ID_CHAR_ERROR_ENTER_GAME_STRESS_ACCOUNT",
		"ID_CHAR_ERROR_ENTER_GAME_CHARACTER_IN_WORLD",
		"ID_CHAR_ERROR_ENTER_GAME_PLAYER_ACCOUNT_MISSING",
		"ID_CHAR_ERROR_ENTER_GAME_CHARACTER_NOT_OWNED",
		"ID_CHAR_ERROR_ENTER_GAME_CHARACTER_IN_WORLD_SERVER",
		"ID_CHAR_ERROR_ENTER_GAME_OLD_CHARACTER",
		"ID_CHAR_ERROR_ENTER_GAME_CORRUPT_CHARACTER",
		"ID_CHAR_ERROR_ENTER_GAME_START_SERVER_DOWN",
		"ID_CHAR_ERROR_ENTER_GAME_COULDNT_PLACE_CHARACTER",
		"ID_CHAR_ERROR_LOGON_SERVER_FULL",
		nullptr,
		"ID_CHAR_ERROR_ENTER_GAME_CHARACTER_LOCKED",
		"ID_CHAR_ERROR_SUBSCRIPTION_EXPIRED"
	};
	const FString Fallback = Result == AcCore::CharacterErrorAccountInUse
		? TEXT("This account is already logged in. Close its other session and try again.")
		: bWasPlaying ? FString::Printf(TEXT("The server gave error %u."), Result)
		: FString::Printf(TEXT("The server refused the character login (error %u)."), Result);
	if (!Result || Result > UE_ARRAY_COUNT(Messages) || !Messages[Result - 1])
	{
		return Fallback;
	}
	FString Text = ReadLocalizedCharacterMessage(MessageTable, Messages[Result - 1], Fallback).TrimStartAndEnd();
	if (Text.StartsWith(TEXT("ID_"), ESearchCase::CaseSensitive))
	{
		Text = Fallback; // The end-of-retail DATs hold another row's token as the text of error 11.
	}
	// Repeated presses keep this refusal going, so say that waiting is what helps (#9464).
	return Result == AcCore::CharacterErrorAccountInUse && !bWasPlaying ? AddAccountInUseAdvice(Text) : Text;
}

void FAcNativeSessionWorker::ObserveCharacterLoginError(const uint8* Data, size_t Size, bool bLoggingOff)
{
	AcCore::FCharacterError CharacterError;
	if ((Phase != EAcNativeSessionPhase::InWorld || bLoggingOff) &&
		AcCore::DecodeCharacterError(Data, Size, CharacterError))
	{
		UE_LOG(LogAcNativeCharacterErrors, Log, TEXT("Native character error %u"), CharacterError.Error);
		FString Text = CharacterLoginFailureText(CharacterError.Error);
		{
			FScopeLock Lock(&UpdateMutex);
			Update.ErrorText = MoveTemp(Text);
		}
		if (Phase == EAcNativeSessionPhase::Entering && !WorldState.GetPlayerId())
		{
			// The server refused the entry before it sent the player, so there is no logoff of ours to wait for (#9456).
			PlayerId = 0;
		}
		BeginClose(EAcNativeSessionError::Character);
	}
}
