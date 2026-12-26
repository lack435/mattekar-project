#pragma once

#include "AcCore/AcCoreApi.h"

// Engine-free (ADR 0059 section 2). See re/wire/login-messages.md.
#include "AcCore/AcGameEnvelopes.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace AcCore
{
	constexpr uint32_t LegacyLoginStringMessageType = 0xF630u;
	constexpr uint32_t CharacterCreateResponseMessageType = 0xF643u;
	constexpr uint32_t CharacterLogoffMessageType = 0xF653u;
	constexpr uint32_t CharacterDeleteResponseMessageType = 0xF655u;
	constexpr uint32_t EnterWorldMessageType = 0xF657u;
	constexpr uint32_t CharacterListMessageType = 0xF658u;
	constexpr uint32_t CharacterErrorMessageType = 0xF659u;
	constexpr uint32_t EnterWorldRequestMessageType = 0xF7C8u;
	constexpr uint32_t CharacterRestoreMessageType = 0xF7D9u;
	constexpr uint32_t EnterGameServerReadyMessageType = 0xF7DFu;
	constexpr uint32_t TextboxStringMessageType = 0xF7E0u;
	constexpr uint32_t WorldInfoMessageType = 0xF7E1u;
	constexpr uint32_t FriendsUpdateEventType = 0x21u;
	constexpr uint32_t LoginCompleteActionType = 0xA1u;
	constexpr uint32_t CharacterErrorAccountInUse = 1u;
	constexpr uint32_t CharacterErrorServerCrash = 4u;
	constexpr uint32_t CharacterErrorCharacterInWorld = 13u;

	/**
	 * Whether retail leaves for its disconnected screen on this error, in the world too. The other errors it shows
	 * return to the character list (re/wire/login-messages.md); 2, 7 and 22 show nothing.
	 */
	constexpr bool DoesCharacterErrorEndSession(uint32_t Error)
	{
		return Error == CharacterErrorAccountInUse || Error == 3u || Error == CharacterErrorServerCrash
			|| (Error >= 8u && Error <= 10u) || Error == 14u || Error == 21u || Error == 24u;
	}

	struct FCharacterIdentity
	{
		uint32_t CharacterId = 0;
		std::string Name;
		uint32_t SecondsGreyedOut = 0;
	};

	struct FCharacterList
	{
		uint32_t Status = 0;
		std::vector<FCharacterIdentity> ActiveCharacters;
		std::vector<FCharacterIdentity> DeletedCharacters;
		uint32_t WireAllowedCharacters = 0; // Raw signed word, including the -1 sentinel.
		std::string AccountName;
		uint32_t UseTurbineChat = 0;
		uint32_t WireHasThroneOfDestiny = 0;
	};

	struct FCharacterError
	{
		uint32_t Error = 0;
	};

	struct FCharacterCreateResponse
	{
		uint32_t Result = 0;
		std::optional<FCharacterIdentity> Character;
	};

	struct FEnterWorld
	{
		uint32_t CharacterId = 0;
		std::string AccountName;
	};

	struct FWorldInfo
	{
		uint32_t WireWordAtOffset4 = 0;
		uint32_t WireWordAtOffset8 = 0;
		std::string WorldName;
	};

	struct FTextboxString
	{
		std::string Text;
		uint32_t ChatType = 0;
	};

	struct FFriendData
	{
		uint32_t CharacterId = 0;
		uint32_t Online = 0;
		uint32_t AppearOffline = 0;
		std::string Name;
		std::vector<uint32_t> FriendIds;
		std::vector<uint32_t> FriendOfIds;
	};

	struct FFriendsUpdate
	{
		std::optional<FGameEventEnvelope> Envelope;
		std::vector<FFriendData> Friends;
		uint32_t UpdateType = 0;
	};

	struct FLoginComplete
	{
		uint32_t Sequence = 0;
	};

	/** Decode a complete message. Wrong types and truncation reset the output. Trailing bytes are ignored. */
	AC_CORE_API bool DecodeCharacterList(const uint8_t* Message, size_t Size, FCharacterList& OutMessage);
	AC_CORE_API bool DecodeCharacterError(const uint8_t* Message, size_t Size, FCharacterError& OutMessage);
	AC_CORE_API bool DecodeCharacterCreateResponse(const uint8_t* Message, size_t Size, FCharacterCreateResponse& OutMessage);
	/** Server confirmation. The outbound request adds the player's ID. */
	AC_CORE_API bool DecodeCharacterLogoffResponse(const uint8_t* Message, size_t Size);
	/** Server-to-client acknowledgment. The client-to-server delete request shares this opcode. */
	AC_CORE_API bool DecodeCharacterDeleteResponse(const uint8_t* Message, size_t Size);
	AC_CORE_API std::vector<uint8_t> EncodeCharacterDelete(std::string_view Account, int32_t ActiveSlot);
	AC_CORE_API std::vector<uint8_t> EncodeCharacterRestore(uint32_t CharacterId);
	bool DecodeEnterWorldRequest(const uint8_t* Message, size_t Size);
	AC_CORE_API bool DecodeEnterGameServerReady(const uint8_t* Message, size_t Size);
	bool DecodeEnterWorld(const uint8_t* Message, size_t Size, FEnterWorld& OutMessage);
	bool DecodeWorldInfo(const uint8_t* Message, size_t Size, FWorldInfo& OutMessage);
	bool DecodeTextboxString(const uint8_t* Message, size_t Size, FTextboxString& OutMessage);
	bool DecodeLegacyLoginString(const uint8_t* Message, size_t Size, std::string& OutText);
	bool DecodeFriendsUpdate(const uint8_t* Message, size_t Size, FFriendsUpdate& OutMessage);
	bool DecodeLoginComplete(const uint8_t* Message, size_t Size, FLoginComplete& OutMessage);
	AC_CORE_API std::vector<uint8_t> EncodeLoginComplete(const FLoginComplete& Message);
}
