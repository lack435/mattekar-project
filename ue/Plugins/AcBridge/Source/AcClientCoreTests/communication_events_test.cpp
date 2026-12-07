#include "AcCore/AcCommunicationEvents.h"

#include <cassert>
#include <initializer_list>

namespace AcCore::Tests
{
	static void AppendWords(std::vector<uint8_t>& OutBytes, std::initializer_list<uint32_t> Words)
	{
		for (const uint32_t Word : Words)
		{
			for (uint32_t Shift = 0; Shift < 32; Shift += 8)
			{
				OutBytes.push_back(static_cast<uint8_t>(Word >> Shift));
			}
		}
	}

	static std::vector<uint8_t> Words(std::initializer_list<uint32_t> Values)
	{
		std::vector<uint8_t> Bytes;
		AppendWords(Bytes, Values);
		return Bytes;
	}

	static bool IsReset(const FCommunicationEvent& Event)
	{
		return Event.Type == ECommunicationEventType::None && !Event.Envelope &&
			std::holds_alternative<std::monostate>(Event.Payload);
	}

	template<typename CheckPayloadType>
	static void CheckEvent(const std::vector<uint8_t>& Bare, ECommunicationEventType Type,
		const CheckPayloadType& CheckPayload)
	{
		constexpr uint32_t ObjectId = 0x50000123;
		constexpr uint32_t Sequence = 0x01020304;
		for (const bool bWrapped : {false, true})
		{
			std::vector<uint8_t> Bytes;
			if (bWrapped)
			{
				AppendWords(Bytes, {0xF7B0, ObjectId, Sequence});
			}
			const size_t TypeOffset = Bytes.size();
			Bytes.insert(Bytes.end(), Bare.begin(), Bare.end());

			FCommunicationEvent Event{};
			assert(DecodeCommunicationEvent(Bytes.data(), Bytes.size(), Event));
			assert(Event.Type == Type);
			assert(Event.Envelope.has_value() == bWrapped);
			if (bWrapped)
			{
				assert(Event.Envelope->ObjectId == ObjectId);
				assert(Event.Envelope->Sequence == Sequence);
				assert(Event.Envelope->EventType == static_cast<uint32_t>(Type));
			}
			CheckPayload(Event.Payload);

			const FCommunicationEvent Valid = Event;
			for (size_t Length = 0; Length < Bytes.size(); ++Length)
			{
				Event = Valid;
				assert(!DecodeCommunicationEvent(Bytes.data(), Length, Event));
				assert(IsReset(Event));
			}

			Bytes.push_back(0xA5);
			assert(DecodeCommunicationEvent(Bytes.data(), Bytes.size(), Event));
			assert(Event.Type == Type);
			CheckPayload(Event.Payload);
			Bytes[TypeOffset] = 0xFE;
			assert(!DecodeCommunicationEvent(Bytes.data(), Bytes.size(), Event));
			assert(IsReset(Event));
		}
	}

	static void TestSpeech()
	{
		std::vector<uint8_t> Bytes = Words({0x02BB});
		Bytes.insert(Bytes.end(), {5, 0, 'h', 0xE9, 0, 'i', 0, 0xAB, 3, 0, 'O', '&', '&', 0xCD, 0, 0});
		AppendWords(Bytes, {0x50000456, 2});
		CheckEvent(Bytes, ECommunicationEventType::HearSpeech, [](const FCommunicationPayload& Payload)
		{
			const FSpeech& Speech = std::get<FSpeech>(Payload);
			assert(Speech.Text == std::string("h\xE9\0i", 4));
			assert(Speech.SpeakerName == "O&&");
			assert(Speech.SpeakerId == 0x50000456 && Speech.ChatType == 2);
		});

		Bytes = Words({0x02BC});
		Bytes.insert(Bytes.end(), {2, 0, 'h', 'i', 1, 0, 'N', 0});
		AppendWords(Bytes, {0x50000456, 0x41480000, 7});
		CheckEvent(Bytes, ECommunicationEventType::HearRangedSpeech, [](const FCommunicationPayload& Payload)
		{
			const FRangedSpeech& Ranged = std::get<FRangedSpeech>(Payload);
			assert(Ranged.Speech.Text == "hi" && Ranged.Speech.SpeakerName == "N");
			assert(Ranged.Speech.SpeakerId == 0x50000456 && Ranged.Speech.ChatType == 7);
			assert(Ranged.Range == 12.5f);
		});

		Bytes = Words({0x02BD});
		Bytes.insert(Bytes.end(), {2, 0, 'h', 'i', 4, 0, '^', 'A', '&', '^', 0, 0});
		AppendWords(Bytes, {0x50000456, 0x50000789, 3, 0x80000001});
		CheckEvent(Bytes, ECommunicationEventType::HearDirectSpeech, [](const FCommunicationPayload& Payload)
		{
			const FDirectSpeech& Tell = std::get<FDirectSpeech>(Payload);
			assert(Tell.Speech.Text == "hi" && Tell.Speech.SpeakerName == "^A&^");
			assert(Tell.Speech.SpeakerId == 0x50000456 && Tell.Speech.ChatType == 3);
			assert(Tell.TargetId == 0x50000789 && Tell.SecretFlags == 0x80000001u);
		});
	}

	static void TestChannels()
	{
		std::vector<uint8_t> Bytes = Words({0x0147, 0x800});
		Bytes.insert(Bytes.end(), {1, 0, 'N', 0, 2, 0, 'h', 'i'});
		CheckEvent(Bytes, ECommunicationEventType::ChannelBroadcast, [](const FCommunicationPayload& Payload)
		{
			const FChannelBroadcast& Broadcast = std::get<FChannelBroadcast>(Payload);
			assert(Broadcast.ChannelId == 0x800 && Broadcast.SpeakerName == "N" && Broadcast.Text == "hi");
		});

		Bytes = Words({0x0147, 0x800});
		Bytes.insert(Bytes.end(), {0, 0, 0xAB, 0xCD, 2, 0, 'h', 'i'});
		CheckEvent(Bytes, ECommunicationEventType::ChannelBroadcast, [](const FCommunicationPayload& Payload)
		{
			const FChannelBroadcast& Broadcast = std::get<FChannelBroadcast>(Payload);
			assert(Broadcast.ChannelId == 0x800 && Broadcast.SpeakerName.empty() && Broadcast.Text == "hi");
		});

		Bytes = Words({0x0148, 2});
		Bytes.insert(Bytes.end(), {1, 0, 'A', 0, 2, 0, 'B', 'b'});
		CheckEvent(Bytes, ECommunicationEventType::ChannelList, [](const FCommunicationPayload& Payload)
		{
			assert(std::get<std::vector<std::string>>(Payload) == (std::vector<std::string>{"A", "Bb"}));
		});
		CheckEvent(Words({0x0149, 0}), ECommunicationEventType::ChannelIndex, [](const FCommunicationPayload& Payload)
		{
			assert(std::get<std::vector<std::string>>(Payload).empty());
		});

		for (const uint32_t BadCount : {0x7FFFFFFFu, 0x80000000u})
		{
			Bytes = Words({0x0149, BadCount});
			FCommunicationEvent Event{};
			assert(!DecodeCommunicationEvent(Bytes.data(), Bytes.size(), Event));
			assert(IsReset(Event));
		}
	}

	static void TestEmotes()
	{
		std::vector<uint8_t> Bytes = Words({0x01E0, 0x50000456});
		Bytes.insert(Bytes.end(), {2, 0, 'N', '&', 4, 0, 't', 'e', 'x', 't', 0, 0});
		CheckEvent(Bytes, ECommunicationEventType::HearEmote, [](const FCommunicationPayload& Payload)
		{
			const FEmote& Emote = std::get<FEmote>(Payload);
			assert(Emote.SpeakerId == 0x50000456 && Emote.SpeakerName == "N&" && Emote.Text == "text");
		});

		Bytes[0] = 0xE2;
		CheckEvent(Bytes, ECommunicationEventType::HearSoulEmote, [](const FCommunicationPayload& Payload)
		{
			const FEmote& Emote = std::get<FEmote>(Payload);
			assert(Emote.SpeakerId == 0x50000456 && Emote.SpeakerName == "N&" && Emote.Text == "text");
		});
	}

	static void TestTextNotices()
	{
		for (const ECommunicationEventType Type : {ECommunicationEventType::TransientStringAlias,
			ECommunicationEventType::PopUpStringAlias})
		{
			std::vector<uint8_t> Alias = Words({static_cast<uint32_t>(Type)});
			Alias.insert(Alias.end(), {2, 0, 'o', 'k'});
			CheckEvent(Alias, Type, [](const FCommunicationPayload& Payload)
			{
				assert(std::get<std::string>(Payload) == "ok");
			});
		}
		for (const ECommunicationEventType Type : {ECommunicationEventType::PortalStormBrewing,
			ECommunicationEventType::PortalStormImminent})
		{
			CheckEvent(Words({static_cast<uint32_t>(Type), 0x3F000000}), Type,
				[](const FCommunicationPayload& Payload) { assert(std::get<FPortalStormNotice>(Payload).Level == 0.5f); });
		}
		for (const ECommunicationEventType Type : {ECommunicationEventType::PortalStorm,
			ECommunicationEventType::PortalStormSubsided})
		{
			CheckEvent(Words({static_cast<uint32_t>(Type)}), Type,
				[](const FCommunicationPayload& Payload) { assert(std::get<FPortalStormNotice>(Payload).Level == 0.0f); });
		}
		std::vector<uint8_t> Age = Words({0x01C3});
		Age.insert(Age.end(), {1, 0, 0, 0, 2, 0, '1', 'h'});
		CheckEvent(Age, ECommunicationEventType::QueryAgeResponse, [](const FCommunicationPayload& Payload)
		{
			const FCharacterAge& Notice = std::get<FCharacterAge>(Payload);
			assert(Notice.Subject.empty() && Notice.Duration == "1h");
		});
		Age = Words({0x01C3});
		Age.insert(Age.end(), {1, 0, 'X', 0, 2, 0, '2', 'h'});
		CheckEvent(Age, ECommunicationEventType::QueryAgeResponse, [](const FCommunicationPayload& Payload)
		{
			const FCharacterAge& Notice = std::get<FCharacterAge>(Payload);
			assert(Notice.Subject == "X" && Notice.Duration == "2h");
		});
		assert(EncodeCharacterTimeQuery(9, ECharacterTimeQuery::Age) == Words({0xF7B1, 9, 0x01C2, 0}));
		assert(EncodeCharacterTimeQuery(10, ECharacterTimeQuery::Birth) == Words({0xF7B1, 10, 0x01C4, 0}));

		std::vector<uint8_t> Bytes = Words({0xF7E0});
		Bytes.insert(Bytes.end(), {2, 0, 'h', 'i'});
		AppendWords(Bytes, {0x1A});
		CheckEvent(Bytes, ECommunicationEventType::TextboxString, [](const FCommunicationPayload& Payload)
		{
			const FTextboxString& Notice = std::get<FTextboxString>(Payload);
			assert(Notice.Text == "hi" && Notice.ChatType == 0x1A);
		});

		Bytes = Words({0x02EB});
		Bytes.insert(Bytes.end(), {1, 0, 0, 0xAB});
		CheckEvent(Bytes, ECommunicationEventType::TransientString, [](const FCommunicationPayload& Payload)
		{
			assert(std::get<std::string>(Payload).empty());
		});

		Bytes = Words({0x0004});
		Bytes.insert(Bytes.end(), {0xFF, 0xFF, 3, 0, 0, 0, 'A', 0, 0, 0xCD, 0, 0});
		CheckEvent(Bytes, ECommunicationEventType::PopUpString, [](const FCommunicationPayload& Payload)
		{
			assert(std::get<std::string>(Payload) == std::string("A\0", 2));
		});

		Bytes = Words({0x028A, 0x586});
		CheckEvent(Bytes, ECommunicationEventType::WeenieError, [](const FCommunicationPayload& Payload)
		{
			const FCommunicationError& Error = std::get<FCommunicationError>(Payload);
			assert(Error.ErrorCode == 0x586 && Error.Text.empty());
		});

		Bytes = Words({0x028B, 0x4FF});
		Bytes.insert(Bytes.end(), {1, 0, 'N', 0});
		CheckEvent(Bytes, ECommunicationEventType::WeenieErrorWithString, [](const FCommunicationPayload& Payload)
		{
			const FCommunicationError& Error = std::get<FCommunicationError>(Payload);
			assert(Error.ErrorCode == 0x4FF && Error.Text == "N");
		});
	}

	static void TestSquelchDatabase()
	{
		const std::vector<uint8_t> Empty = Words({0x01F4, 0, 0, 0, 0, 0});
		CheckEvent(Empty, ECommunicationEventType::SetSquelchDatabase, [](const FCommunicationPayload& Payload)
		{
			const FSquelchDatabase& Database = std::get<FSquelchDatabase>(Payload);
			assert(Database.Accounts.empty() && Database.Characters.empty());
			assert(Database.Global.ChatTypeMaskWords.empty() && Database.Global.Name.empty());
		});

		std::vector<uint8_t> Bytes = Words({0x01F4, 0x00800002});
		Bytes.insert(Bytes.end(), {3, 0, 'A', 'd', 'a', 0xAB, 0, 0});
		AppendWords(Bytes, {0xDEADBEEF});
		Bytes.insert(Bytes.end(), {3, 0, 'A', 'd', 'a', 0, 0, 0});
		AppendWords(Bytes, {9, 0x00110001, 0x50000456, 2, 8, 0x80000000});
		Bytes.insert(Bytes.end(), {4, 0, 'B', 'e', 'n', 0, 0xAB, 0xCD});
		AppendWords(Bytes, {3, 1, 0x20000, 0, 0});
		CheckEvent(Bytes, ECommunicationEventType::SetSquelchDatabase, [](const FCommunicationPayload& Payload)
		{
			const FSquelchDatabase& Database = std::get<FSquelchDatabase>(Payload);
			assert(Database.WireAccountBucketCount == 128 && Database.WireCharacterBucketCount == 17);
			assert(Database.Accounts.size() == 2 && Database.Characters.size() == 1);
			assert(Database.Accounts[0].Name == "Ada" && Database.Accounts[0].WireValue == 0xDEADBEEF);
			assert(Database.Accounts[1].Name == "Ada" && Database.Accounts[1].WireValue == 9);
			const FSquelchInfo& Character = Database.Characters.at(0x50000456);
			assert(Character.Name == "Ben" && Character.WireZoneFlag == 3);
			assert(Character.ChatTypeMaskWords == (std::vector<uint32_t>{8, 0x80000000}));
			assert(Database.Global.ChatTypeMaskWords == std::vector<uint32_t>{0x20000});
		});

		FCommunicationEvent Event{};
		assert(DecodeCommunicationEvent(Bytes.data(), Bytes.size(), Event));
		Bytes[6] = 0;
		assert(!DecodeCommunicationEvent(Bytes.data(), Bytes.size(), Event) && IsReset(Event));
		const std::vector<uint8_t> OversizedMask = Words({0x01F4, 0, 0, 0x40000000, 0, 0});
		assert(!DecodeCommunicationEvent(OversizedMask.data(), OversizedMask.size(), Event) && IsReset(Event));

		const std::vector<uint8_t> DuplicateCharacter = Words({
			0x01F4, 0, 0x00800002,
			0x50000456, 0, 0, 0, 0x50000456, 0, 0, 0,
			0, 0, 0});
		assert(!DecodeCommunicationEvent(DuplicateCharacter.data(), DuplicateCharacter.size(), Event) && IsReset(Event));
	}

	static void TestDeferredActions()
	{
		constexpr uint32_t Sequence = 0x01020304;
		std::vector<uint8_t> Expected = Words({0xF7B1, Sequence, 0x01DF});
		Expected.insert(Expected.end(), {2, 0, 'h', 'i'});
		assert(EncodeEmote(Sequence, "hi") == Expected);
		Expected = Words({0xF7B1, Sequence, 0x01E1, 0});
		assert(EncodeSoulEmote(Sequence, {}) == Expected);
		assert(EncodeSetAfkMode(Sequence, 1) == Words({0xF7B1, Sequence, 0x000F, 1}));
		assert(EncodeSetAfkMode(Sequence, 0) == Words({0xF7B1, Sequence, 0x000F, 0}));
		Expected = Words({0xF7B1, Sequence, 0x0010});
		Expected.insert(Expected.end(), {3, 0, '%', 's', 0xE9, 0, 0, 0});
		assert(EncodeSetAfkMessage(Sequence, "%s\xE9") == Expected);

		Expected = Words({0xF7B1, Sequence, 0x0058, 0, 0x50000456});
		Expected.insert(Expected.end(), {3, 0, 'A', 'd', 'a', 0, 0, 0});
		AppendWords(Expected, {12});
		assert(EncodeModifyCharacterSquelch(Sequence, 0, 0x50000456, "Ada", 12) == Expected);
		Expected = Words({0xF7B1, Sequence, 0x0059, 1});
		Expected.insert(Expected.end(), {3, 0, 'A', 'd', 'a', 0, 0, 0});
		assert(EncodeModifyAccountSquelch(Sequence, 1, "Ada") == Expected);
		assert(EncodeModifyGlobalSquelch(Sequence, 1, 27) == Words({0xF7B1, Sequence, 0x005B, 1, 27}));
	}

	static void TestActions()
	{
		constexpr uint32_t Sequence = 0x01020304;
		std::vector<uint8_t> Expected = Words({0xF7B1, Sequence, 0x0015});
		Expected.insert(Expected.end(), {3, 0, 'A', 0, 0xE9, 0, 0, 0});
		assert(EncodeTalk(Sequence, std::string_view("A\0\xE9", 3)) == Expected);

		Expected = Words({0xF7B1, Sequence, 0x0032});
		Expected.insert(Expected.end(), {1, 0, 'x', 0});
		AppendWords(Expected, {0x50000456});
		assert(EncodeTalkDirect(Sequence, "x", 0x50000456) == Expected);

		Expected = Words({0xF7B1, Sequence, 0x005D});
		Expected.insert(Expected.end(), {1, 0, 'x', 0, 3, 0, 'A', 'd', 'a', 0, 0, 0});
		assert(EncodeTalkDirectByName(Sequence, "x", "Ada") == Expected);

		Expected = Words({0xF7B1, Sequence, 0x0147, 0x800});
		Expected.insert(Expected.end(), {0, 0, 0, 0});
		assert(EncodeChannelBroadcast(Sequence, 0x800, {}) == Expected);
		assert(EncodeAddToChannel(Sequence, 0x800) == Words({0xF7B1, Sequence, 0x0145, 0x800}));
		assert(EncodeRemoveFromChannel(Sequence, 0x800) == Words({0xF7B1, Sequence, 0x0146, 0x800}));
		assert(EncodeChannelList(Sequence, 0x800) == Words({0xF7B1, Sequence, 0x0148, 0x800}));
		assert(EncodeChannelIndex(Sequence) == Words({0xF7B1, Sequence, 0x0149}));

		Expected = Words({0xF7B1, Sequence, 0x0015});
		Expected.insert(Expected.end(), {0xFE, 0xFF});
		Expected.insert(Expected.end(), 0xFFFE, 'x');
		assert(EncodeTalk(Sequence, std::string(0xFFFE, 'x')) == Expected);

		Expected = Words({0xF7B1, Sequence, 0x0015});
		Expected.insert(Expected.end(), {0xFF, 0xFF, 0xFF, 0xFF, 0, 0});
		Expected.insert(Expected.end(), 0xFFFF, 'x');
		Expected.insert(Expected.end(), {0, 0, 0});
		assert(EncodeTalk(Sequence, std::string(0xFFFF, 'x')) == Expected);
	}
}

namespace AcCore::Tests
{
	// Retail's @afk arguments (#5779).
	static void TestAfkCommand()
	{
		assert(ParseAfkCommand("").Kind == EAfkCommand::On);
		assert(ParseAfkCommand("  On ").Kind == EAfkCommand::On);
		assert(ParseAfkCommand("OFF").Kind == EAfkCommand::Off);
		assert(ParseAfkCommand("away").Kind == EAfkCommand::Help);
		const FAfkCommand Message = ParseAfkCommand("msg   back   in five ");
		assert(Message.Kind == EAfkCommand::Message && Message.Message == "back in five\n");
		const FAfkCommand Default = ParseAfkCommand("msg");
		assert(Default.Kind == EAfkCommand::Message && Default.Message.empty());
		const FAfkCommand Long = ParseAfkCommand("msg " + std::string(300, 'x'));
		assert(Long.Message.size() == 193 && Long.Message.back() == '\n');
		assert(EncodeSetAfkMode(7, 1) == Words({0xF7B1, 7, 0x000F, 1}));
	}
}

int main()
{
	AcCore::Tests::TestAfkCommand();
	AcCore::Tests::TestSpeech();
	AcCore::Tests::TestChannels();
	AcCore::Tests::TestEmotes();
	AcCore::Tests::TestTextNotices();
	AcCore::Tests::TestActions();
	AcCore::Tests::TestSquelchDatabase();
	AcCore::Tests::TestDeferredActions();
	return 0;
}
