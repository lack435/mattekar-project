#include "AcCore/AcLoginMessages.h"

#include "AcCore/AcByteReader.h"
#include "AcCore/AcGameEnvelopes.h"
#include "AcPackedText.h"
#include <cstring>

#include <utility>

namespace AcCore
{
	static bool ReadExpectedType(FByteReader& Reader, uint32_t ExpectedType)
	{
		uint32_t Type = 0;
		return Reader.ReadU32(Type) && Type == ExpectedType;
	}

	static bool ReadCharacterIdentity(FByteReader& Reader, FCharacterIdentity& OutCharacter)
	{
		return Reader.ReadU32(OutCharacter.CharacterId) &&
			ReadPackedText(Reader, OutCharacter.Name) &&
			Reader.ReadU32(OutCharacter.SecondsGreyedOut);
	}

	static bool ReadCharacterIdentities(FByteReader& Reader, std::vector<FCharacterIdentity>& OutCharacters)
	{
		constexpr size_t MinimumCharacterBytes = 12;
		constexpr uint32_t MaximumSignedCount = 0x7FFFFFFFu;
		uint32_t Count = 0;
		if (!Reader.ReadU32(Count) || Count > MaximumSignedCount ||
			Count > Reader.GetRemaining() / MinimumCharacterBytes)
		{
			return false;
		}
		OutCharacters.reserve(Count);
		for (uint32_t Index = 0; Index < Count; ++Index)
		{
			if (!ReadCharacterIdentity(Reader, OutCharacters.emplace_back()))
			{
				return false;
			}
		}
		return true;
	}

	static bool ReadIdList(FByteReader& Reader, std::vector<uint32_t>& OutIds)
	{
		uint32_t Count = 0;
		if (!Reader.ReadU32(Count) || Count > Reader.GetRemaining() / sizeof(uint32_t))
		{
			return false;
		}
		OutIds.resize(Count);
		for (uint32_t& Id : OutIds)
		{
			Reader.ReadU32(Id);
		}
		return true;
	}

	static bool ReadFriends(FByteReader& Reader, std::vector<FFriendData>& OutFriends)
	{
		constexpr size_t MinimumFriendBytes = 24;
		uint32_t Count = 0;
		if (!Reader.ReadU32(Count) || Count > Reader.GetRemaining() / MinimumFriendBytes)
		{
			return false;
		}
		OutFriends.reserve(Count);
		for (uint32_t Index = 0; Index < Count; ++Index)
		{
			FFriendData& Friend = OutFriends.emplace_back();
			if (!Reader.ReadU32(Friend.CharacterId) ||
				!Reader.ReadU32(Friend.Online) ||
				!Reader.ReadU32(Friend.AppearOffline) ||
				!ReadPackedText(Reader, Friend.Name) ||
				!ReadIdList(Reader, Friend.FriendIds) ||
				!ReadIdList(Reader, Friend.FriendOfIds))
			{
				return false;
			}
		}
		return true;
	}

	bool DecodeCharacterList(const uint8_t* Message, size_t Size, FCharacterList& OutMessage)
	{
		FByteReader Reader(Message, Size);
		FCharacterList Decoded{};
		if (!ReadExpectedType(Reader, CharacterListMessageType) ||
			!Reader.ReadU32(Decoded.Status) ||
			!ReadCharacterIdentities(Reader, Decoded.ActiveCharacters) ||
			!ReadCharacterIdentities(Reader, Decoded.DeletedCharacters) ||
			!Reader.ReadU32(Decoded.WireAllowedCharacters) ||
			!ReadPackedText(Reader, Decoded.AccountName) ||
			!Reader.ReadU32(Decoded.UseTurbineChat) ||
			!Reader.ReadU32(Decoded.WireHasThroneOfDestiny))
		{
			OutMessage = {};
			return false;
		}
		OutMessage = std::move(Decoded);
		return true;
	}

	bool DecodeCharacterError(const uint8_t* Message, size_t Size, FCharacterError& OutMessage)
	{
		FByteReader Reader(Message, Size);
		if (!ReadExpectedType(Reader, CharacterErrorMessageType) || !Reader.ReadU32(OutMessage.Error))
		{
			OutMessage = {};
			return false;
		}
		return true;
	}

	bool DecodeCharacterCreateResponse(const uint8_t* Message, size_t Size, FCharacterCreateResponse& OutMessage)
	{
		constexpr uint32_t VerificationSucceeded = 1;
		FByteReader Reader(Message, Size);
		FCharacterCreateResponse Decoded{};
		if (!ReadExpectedType(Reader, CharacterCreateResponseMessageType) ||
			!Reader.ReadU32(Decoded.Result) ||
			(Decoded.Result == VerificationSucceeded && !ReadCharacterIdentity(Reader, Decoded.Character.emplace())))
		{
			OutMessage = {};
			return false;
		}
		OutMessage = std::move(Decoded);
		return true;
	}

	bool DecodeCharacterLogoffResponse(const uint8_t* Message, size_t Size)
	{
		FByteReader Reader(Message, Size);
		return ReadExpectedType(Reader, CharacterLogoffMessageType);
	}

	bool DecodeCharacterDeleteResponse(const uint8_t* Message, size_t Size)
	{
		FByteReader Reader(Message, Size);
		return ReadExpectedType(Reader, CharacterDeleteResponseMessageType);
	}

	std::vector<uint8_t> EncodeCharacterDelete(std::string_view Account, int32_t ActiveSlot)
	{
		if (ActiveSlot < 0)
		{
			return {};
		}
		std::vector<uint8_t> Bytes;
		AppendPackedValue(Bytes, CharacterDeleteResponseMessageType);
		if (!AppendPackedText(Bytes, Account))
		{
			return {};
		}
		AppendPackedValue(Bytes, ActiveSlot);
		return Bytes;
	}

	std::vector<uint8_t> EncodeCharacterRestore(uint32_t CharacterId)
	{
		if (!CharacterId)
		{
			return {};
		}
		std::vector<uint8_t> Bytes;
		AppendPackedValue(Bytes, CharacterRestoreMessageType);
		AppendPackedValue(Bytes, CharacterId);
		AppendPackedText(Bytes, {});
		AppendPackedText(Bytes, {});
		return Bytes;
	}

	bool DecodeEnterWorldRequest(const uint8_t* Message, size_t Size)
	{
		FByteReader Reader(Message, Size);
		return ReadExpectedType(Reader, EnterWorldRequestMessageType);
	}

	bool DecodeEnterGameServerReady(const uint8_t* Message, size_t Size)
	{
		FByteReader Reader(Message, Size);
		return ReadExpectedType(Reader, EnterGameServerReadyMessageType);
	}

	bool DecodeEnterWorld(const uint8_t* Message, size_t Size, FEnterWorld& OutMessage)
	{
		FByteReader Reader(Message, Size);
		if (!ReadExpectedType(Reader, EnterWorldMessageType) ||
			!Reader.ReadU32(OutMessage.CharacterId) ||
			!ReadPackedText(Reader, OutMessage.AccountName))
		{
			OutMessage = {};
			return false;
		}
		return true;
	}

	bool DecodeWorldInfo(const uint8_t* Message, size_t Size, FWorldInfo& OutMessage)
	{
		FByteReader Reader(Message, Size);
		if (!ReadExpectedType(Reader, WorldInfoMessageType) ||
			!Reader.ReadU32(OutMessage.WireWordAtOffset4) ||
			!Reader.ReadU32(OutMessage.WireWordAtOffset8) ||
			!ReadPackedText(Reader, OutMessage.WorldName))
		{
			OutMessage = {};
			return false;
		}
		return true;
	}

	bool DecodeTextboxString(const uint8_t* Message, size_t Size, FTextboxString& OutMessage)
	{
		FByteReader Reader(Message, Size);
		if (!ReadExpectedType(Reader, TextboxStringMessageType) ||
			!ReadPackedText(Reader, OutMessage.Text) ||
			!Reader.ReadU32(OutMessage.ChatType))
		{
			OutMessage = {};
			return false;
		}
		return true;
	}

	bool DecodeLegacyLoginString(const uint8_t* Message, size_t Size, std::string& OutText)
	{
		FByteReader Reader(Message, Size);
		if (!ReadExpectedType(Reader, LegacyLoginStringMessageType) || !ReadPackedText(Reader, OutText))
		{
			OutText.clear();
			return false;
		}
		return true;
	}

	bool DecodeFriendsUpdate(const uint8_t* Message, size_t Size, FFriendsUpdate& OutMessage)
	{
		FByteReader Reader(Message, Size);
		FFriendsUpdate Decoded{};
		uint32_t Type = 0;
		Reader.ReadU32(Type);
		if (Type == GameEventMessageType)
		{
			FGameEventEnvelope& Envelope = Decoded.Envelope.emplace();
			Reader.ReadU32(Envelope.ObjectId);
			Reader.ReadU32(Envelope.Sequence);
			Reader.ReadU32(Envelope.EventType);
			Type = Envelope.EventType;
		}
		if (Type != FriendsUpdateEventType ||
			!ReadFriends(Reader, Decoded.Friends) ||
			!Reader.ReadU32(Decoded.UpdateType))
		{
			OutMessage = {};
			return false;
		}
		OutMessage = std::move(Decoded);
		return true;
	}

	bool DecodeLoginComplete(const uint8_t* Message, size_t Size, FLoginComplete& OutMessage)
	{
		FGameActionEnvelope Envelope{};
		if (!DecodeGameActionEnvelope(Message, Size, Envelope) || Envelope.ActionType != LoginCompleteActionType)
		{
			OutMessage = {};
			return false;
		}
		OutMessage.Sequence = Envelope.Sequence;
		return true;
	}

	std::vector<uint8_t> EncodeLoginComplete(const FLoginComplete& Message)
	{
		const uint32_t Words[]{GameActionMessageType, Message.Sequence, LoginCompleteActionType};
		std::vector<uint8_t> Bytes(sizeof(Words));
		std::memcpy(Bytes.data(), Words, sizeof(Words));
		return Bytes;
	}
}
