// Engine-free. Implements re/wire/communication-events.md.
#include "AcCore/AcCommunicationEvents.h"

#include "AcCore/AcByteReader.h"
#include "AcPackedText.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace AcCore
{
	static bool ReadSpeechPrefix(FByteReader& Reader, FSpeech& OutSpeech)
	{
		return ReadPackedText(Reader, OutSpeech.Text) &&
			ReadPackedText(Reader, OutSpeech.SpeakerName) &&
			Reader.ReadU32(OutSpeech.SpeakerId);
	}

	static bool ReadChannelStrings(FByteReader& Reader, std::vector<std::string>& OutStrings)
	{
		constexpr size_t MinimumPackedTextSize = 4;
		constexpr uint32_t MaximumSignedCount = 0x7FFFFFFFu;
		uint32_t Count = 0;
		if (!Reader.ReadU32(Count) || Count > MaximumSignedCount ||
			Count > Reader.GetRemaining() / MinimumPackedTextSize)
		{
			return false;
		}
		OutStrings.reserve(Count);
		for (uint32_t Index = 0; Index < Count; ++Index)
		{
			if (!ReadPackedText(Reader, OutStrings.emplace_back()))
			{
				return false;
			}
		}
		return true;
	}

	static bool ReadSquelchInfo(FByteReader& Reader, FSquelchInfo& OutInfo)
	{
		constexpr size_t MinimumSuffixSize = 8;
		uint32_t Count = 0;
		if (!Reader.ReadU32(Count) || Reader.GetRemaining() < MinimumSuffixSize ||
			Count > (Reader.GetRemaining() - MinimumSuffixSize) / sizeof(uint32_t))
		{
			return false;
		}
		OutInfo.ChatTypeMaskWords.resize(Count);
		for (uint32_t& Word : OutInfo.ChatTypeMaskWords)
		{
			if (!Reader.ReadU32(Word))
			{
				return false;
			}
		}
		return ReadPackedText(Reader, OutInfo.Name) && Reader.ReadU32(OutInfo.WireZoneFlag);
	}

	static bool ReadSquelchHashHeader(FByteReader& Reader, size_t MinimumEntrySize,
		uint16_t& OutCount, uint16_t& OutBucketCount)
	{
		return Reader.ReadU16(OutCount) && Reader.ReadU16(OutBucketCount) &&
			(OutCount == 0 || OutBucketCount != 0) && OutCount <= Reader.GetRemaining() / MinimumEntrySize;
	}

	static bool ReadSquelchDatabase(FByteReader& Reader, FSquelchDatabase& OutDatabase)
	{
		uint16_t AccountCount = 0;
		if (!ReadSquelchHashHeader(Reader, 8, AccountCount, OutDatabase.WireAccountBucketCount))
		{
			return false;
		}
		OutDatabase.Accounts.reserve(AccountCount);
		for (uint16_t Index = 0; Index < AccountCount; ++Index)
		{
			FAccountSquelch& Entry = OutDatabase.Accounts.emplace_back();
			if (!ReadPackedText(Reader, Entry.Name) || !Reader.ReadU32(Entry.WireValue))
			{
				return false;
			}
		}

		uint16_t CharacterCount = 0;
		if (!ReadSquelchHashHeader(Reader, 16, CharacterCount, OutDatabase.WireCharacterBucketCount))
		{
			return false;
		}
		for (uint16_t Index = 0; Index < CharacterCount; ++Index)
		{
			uint32_t CharacterId = 0;
			FSquelchInfo Info{};
			if (!Reader.ReadU32(CharacterId) || !ReadSquelchInfo(Reader, Info) ||
				!OutDatabase.Characters.emplace(CharacterId, std::move(Info)).second)
			{
				return false;
			}
		}
		return ReadSquelchInfo(Reader, OutDatabase.Global);
	}

	static bool ReadCommunicationPayload(FByteReader& Reader, FCommunicationEvent& OutEvent)
	{
		switch (OutEvent.Type)
		{
		case ECommunicationEventType::HearSpeech:
		{
			FSpeech& Speech = OutEvent.Payload.emplace<FSpeech>();
			return ReadSpeechPrefix(Reader, Speech) && Reader.ReadU32(Speech.ChatType);
		}
		case ECommunicationEventType::HearRangedSpeech:
		{
			FRangedSpeech& Ranged = OutEvent.Payload.emplace<FRangedSpeech>();
			return ReadSpeechPrefix(Reader, Ranged.Speech) &&
				Reader.ReadF32(Ranged.Range) && Reader.ReadU32(Ranged.Speech.ChatType);
		}
		case ECommunicationEventType::HearDirectSpeech:
		{
			FDirectSpeech& Tell = OutEvent.Payload.emplace<FDirectSpeech>();
			return ReadSpeechPrefix(Reader, Tell.Speech) &&
				Reader.ReadU32(Tell.TargetId) && Reader.ReadU32(Tell.Speech.ChatType) &&
				Reader.ReadU32(Tell.SecretFlags);
		}
		case ECommunicationEventType::ChannelBroadcast:
		{
			FChannelBroadcast& Broadcast = OutEvent.Payload.emplace<FChannelBroadcast>();
			return Reader.ReadU32(Broadcast.ChannelId) &&
				ReadPackedText(Reader, Broadcast.SpeakerName) && ReadPackedText(Reader, Broadcast.Text);
		}
		case ECommunicationEventType::ChannelList:
		case ECommunicationEventType::ChannelIndex:
			return ReadChannelStrings(Reader, OutEvent.Payload.emplace<std::vector<std::string>>());
		case ECommunicationEventType::SetSquelchDatabase:
			return ReadSquelchDatabase(Reader, OutEvent.Payload.emplace<FSquelchDatabase>());
		case ECommunicationEventType::ChatRoomTracker:
		{
			// See re/wire/first-light-messages.md.
			FChatRoomTracker& Rooms = OutEvent.Payload.emplace<FChatRoomTracker>();
			return Reader.ReadU32(Rooms.AllegianceRoomId) && Reader.ReadU32(Rooms.GeneralRoomId) &&
				Reader.ReadU32(Rooms.TradeRoomId) && Reader.ReadU32(Rooms.LookingForGroupRoomId) &&
				Reader.ReadU32(Rooms.RoleplayRoomId) && Reader.ReadU32(Rooms.OlthoiRoomId) &&
				Reader.ReadU32(Rooms.SocietyRoomId) && Reader.ReadU32(Rooms.CelestialHandRoomId) &&
				Reader.ReadU32(Rooms.EldrytchWebRoomId) && Reader.ReadU32(Rooms.RadiantBloodRoomId);
		}

		case ECommunicationEventType::HearEmote:
		case ECommunicationEventType::HearSoulEmote:
		{
			FEmote& Emote = OutEvent.Payload.emplace<FEmote>();
			return Reader.ReadU32(Emote.SpeakerId) &&
				ReadPackedText(Reader, Emote.SpeakerName) && ReadPackedText(Reader, Emote.Text);
		}
		case ECommunicationEventType::PopUpString:
		case ECommunicationEventType::TransientString:
		case ECommunicationEventType::TransientStringAlias:
		case ECommunicationEventType::PopUpStringAlias:
			return ReadPackedText(Reader, OutEvent.Payload.emplace<std::string>());
		case ECommunicationEventType::QueryAgeResponse:
		{
			FCharacterAge& Age = OutEvent.Payload.emplace<FCharacterAge>();
			return ReadPackedText(Reader, Age.Subject) && ReadPackedText(Reader, Age.Duration);
		}
		case ECommunicationEventType::PortalStormBrewing:
		case ECommunicationEventType::PortalStormImminent:
			return Reader.ReadF32(OutEvent.Payload.emplace<FPortalStormNotice>().Level);
		case ECommunicationEventType::PortalStorm:
		case ECommunicationEventType::PortalStormSubsided:
			OutEvent.Payload.emplace<FPortalStormNotice>();
			return true;

		case ECommunicationEventType::WeenieError:
		case ECommunicationEventType::WeenieErrorWithString:
		{
			FCommunicationError& Error = OutEvent.Payload.emplace<FCommunicationError>();
			return Reader.ReadU32(Error.ErrorCode) &&
				(OutEvent.Type == ECommunicationEventType::WeenieError || ReadPackedText(Reader, Error.Text));
		}
		default:
			return false;
		}
	}

	bool DecodeCommunicationEvent(const uint8_t* Message, size_t Size, FCommunicationEvent& OutEvent)
	{
		OutEvent = {};
		FByteReader Header(Message, Size);
		uint32_t Type = 0;
		if (!Header.ReadU32(Type))
		{
			return false;
		}

		FCommunicationEvent Decoded{};
		size_t TypeOffset = 0;
		if (Type == GameEventMessageType)
		{
			FGameEventEnvelope& Envelope = Decoded.Envelope.emplace();
			if (!DecodeGameEventEnvelope(Message, Size, Envelope))
			{
				return false;
			}
			Type = Envelope.EventType;
			TypeOffset = 3u * sizeof(uint32_t);
		}
		Decoded.Type = static_cast<ECommunicationEventType>(Type);
		if (Decoded.Type == ECommunicationEventType::TextboxString)
		{
			if (!DecodeTextboxString(Message + TypeOffset, Size - TypeOffset, Decoded.Payload.emplace<FTextboxString>()))
			{
				return false;
			}
		}
		else
		{
			const size_t PayloadOffset = TypeOffset + sizeof(Type);
			FByteReader Reader(Message + PayloadOffset, Size - PayloadOffset);
			if (!ReadCommunicationPayload(Reader, Decoded))
			{
				return false;
			}
		}
		OutEvent = std::move(Decoded);
		return true;
	}

	static std::vector<uint8_t> StartCommunicationAction(uint32_t Sequence, uint32_t ActionType)
	{
		std::vector<uint8_t> Bytes;
		AppendPackedValue(Bytes, GameActionMessageType);
		AppendPackedValue(Bytes, Sequence);
		AppendPackedValue(Bytes, ActionType);
		return Bytes;
	}

	static std::vector<uint8_t> EncodeWordAction(uint32_t Sequence, uint32_t ActionType, uint32_t Value)
	{
		std::vector<uint8_t> Bytes = StartCommunicationAction(Sequence, ActionType);
		AppendPackedValue(Bytes, Value);
		return Bytes;
	}

	static std::vector<uint8_t> EncodeTextAction(uint32_t Sequence, uint32_t ActionType, std::string_view Text)
	{
		std::vector<uint8_t> Bytes = StartCommunicationAction(Sequence, ActionType);
		if (!AppendPackedText(Bytes, Text))
		{
			return {};
		}
		return Bytes;
	}

	std::vector<uint8_t> EncodeTalk(uint32_t Sequence, std::string_view Text)
	{
		return EncodeTextAction(Sequence, 0x0015u, Text);
	}

	std::vector<uint8_t> EncodeCharacterTimeQuery(uint32_t Sequence, ECharacterTimeQuery Query)
	{
		return EncodeWordAction(Sequence, static_cast<uint32_t>(Query), 0);
	}

	std::vector<uint8_t> EncodeTalkDirect(uint32_t Sequence, std::string_view Text, uint32_t TargetId)
	{
		std::vector<uint8_t> Bytes = StartCommunicationAction(Sequence, 0x0032u);
		if (!AppendPackedText(Bytes, Text))
		{
			return {};
		}
		AppendPackedValue(Bytes, TargetId);
		return Bytes;
	}

	std::vector<uint8_t> EncodeTalkDirectByName(uint32_t Sequence, std::string_view Text, std::string_view TargetName)
	{
		std::vector<uint8_t> Bytes = StartCommunicationAction(Sequence, 0x005Du);
		if (!AppendPackedText(Bytes, Text) || !AppendPackedText(Bytes, TargetName))
		{
			return {};
		}
		return Bytes;
	}

	std::vector<uint8_t> EncodeAddToChannel(uint32_t Sequence, uint32_t ChannelId)
	{
		return EncodeWordAction(Sequence, 0x0145u, ChannelId);
	}

	std::vector<uint8_t> EncodeRemoveFromChannel(uint32_t Sequence, uint32_t ChannelId)
	{
		return EncodeWordAction(Sequence, 0x0146u, ChannelId);
	}

	std::vector<uint8_t> EncodeChannelBroadcast(uint32_t Sequence, uint32_t ChannelId, std::string_view Text)
	{
		std::vector<uint8_t> Bytes = EncodeWordAction(Sequence, 0x0147u, ChannelId);
		if (!AppendPackedText(Bytes, Text))
		{
			return {};
		}
		return Bytes;
	}

	std::vector<uint8_t> EncodeChannelList(uint32_t Sequence, uint32_t ChannelId)
	{
		return EncodeWordAction(Sequence, 0x0148u, ChannelId);
	}

	std::vector<uint8_t> EncodeChannelIndex(uint32_t Sequence)
	{
		return StartCommunicationAction(Sequence, 0x0149u);
	}

	std::vector<uint8_t> EncodeCorpsePermissionAction(uint32_t Sequence, ECorpsePermissionAction Action,
		std::string_view PlayerName)
	{
		const uint32_t Opcode = static_cast<uint32_t>(Action);
		switch (Action)
		{
		case ECorpsePermissionAction::ClearConsent:
		case ECorpsePermissionAction::DisplayConsent:
			return StartCommunicationAction(Sequence, Opcode);
		case ECorpsePermissionAction::RemoveConsent:
		case ECorpsePermissionAction::GrantPermit:
		case ECorpsePermissionAction::RevokePermit:
			return PlayerName.empty() ? std::vector<uint8_t>{} : EncodeTextAction(Sequence, Opcode, PlayerName);
		}
		return {};
	}

	std::vector<uint8_t> EncodeEmote(uint32_t Sequence, std::string_view Text)
	{
		return EncodeTextAction(Sequence, 0x01DFu, Text);
	}

	std::vector<uint8_t> EncodeSoulEmote(uint32_t Sequence, std::string_view Text)
	{
		return EncodeTextAction(Sequence, 0x01E1u, Text);
	}

	std::vector<uint8_t> EncodeSetAfkMode(uint32_t Sequence, uint32_t Mode)
	{
		return EncodeWordAction(Sequence, 0x000Fu, Mode);
	}

	std::vector<uint8_t> EncodeSetAfkMessage(uint32_t Sequence, std::string_view Text)
	{
		return EncodeTextAction(Sequence, 0x0010u, Text);
	}

	std::vector<uint8_t> EncodeModifyCharacterSquelch(uint32_t Sequence, uint32_t Add,
		uint32_t TargetId, std::string_view TargetName, uint32_t ChatType)
	{
		std::vector<uint8_t> Bytes = EncodeWordAction(Sequence, 0x0058u, Add);
		AppendPackedValue(Bytes, TargetId);
		if (!AppendPackedText(Bytes, TargetName))
		{
			return {};
		}
		AppendPackedValue(Bytes, ChatType);
		return Bytes;
	}

	std::vector<uint8_t> EncodeModifyAccountSquelch(uint32_t Sequence, uint32_t Add, std::string_view TargetName)
	{
		std::vector<uint8_t> Bytes = EncodeWordAction(Sequence, 0x0059u, Add);
		if (!AppendPackedText(Bytes, TargetName))
		{
			return {};
		}
		return Bytes;
	}

	std::vector<uint8_t> EncodeModifyGlobalSquelch(uint32_t Sequence, uint32_t Add, uint32_t ChatType)
	{
		std::vector<uint8_t> Bytes = EncodeWordAction(Sequence, 0x005Bu, Add);
		AppendPackedValue(Bytes, ChatType);
		return Bytes;
	}

	FAfkCommand ParseAfkCommand(std::string_view Arguments)
	{
		constexpr size_t MaxMessage = 192;
		const auto IsSpace = [](char Character) { return Character == ' '; };
		const auto Trim = [&IsSpace](std::string_view Text)
		{
			while (!Text.empty() && IsSpace(Text.front()))
			{
				Text.remove_prefix(1);
			}
			while (!Text.empty() && IsSpace(Text.back()))
			{
				Text.remove_suffix(1);
			}
			return Text;
		};
		const auto EqualsIgnoreCase = [](std::string_view A, std::string_view B)
		{
			return A.size() == B.size() && std::equal(A.begin(), A.end(), B.begin(), [](char X, char Y)
			{
				return std::tolower(static_cast<unsigned char>(X)) == std::tolower(static_cast<unsigned char>(Y));
			});
		};
		Arguments = Trim(Arguments);
		const size_t FirstEnd = Arguments.find(' ');
		const std::string_view First = Arguments.substr(0, FirstEnd);
		FAfkCommand Command;
		if (First.empty() || EqualsIgnoreCase(First, "on"))
		{
			Command.Kind = EAfkCommand::On;
		}
		else if (EqualsIgnoreCase(First, "off"))
		{
			Command.Kind = EAfkCommand::Off;
		}
		else if (EqualsIgnoreCase(First, "msg"))
		{
			Command.Kind = EAfkCommand::Message;
			// Retail joins the remaining words with single spaces before it trims.
			std::string_view Rest = FirstEnd == std::string_view::npos ? std::string_view{} : Arguments.substr(FirstEnd);
			bool bWord = false;
			for (const char Character : Rest)
			{
				if (IsSpace(Character))
				{
					bWord = false;
					continue;
				}
				if (!bWord && !Command.Message.empty())
				{
					Command.Message.push_back(' ');
				}
				bWord = true;
				Command.Message.push_back(Character);
			}
			if (!Command.Message.empty())
			{
				Command.Message.resize(std::min(Command.Message.size(), MaxMessage));
				if (Command.Message.find('\n') == std::string::npos)
				{
					Command.Message.push_back('\n');
				}
			}
		}
		return Command;
	}
}
