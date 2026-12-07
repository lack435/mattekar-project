#include "AcCore/AcCommunicationEvents.h"
#include "AcCore/AcPhysicsMessages.h"
#include "AcCore/AcQualityMessages.h"
#include "AcCore/AcSocialEvents.h"

#include <cassert>
#include <initializer_list>
#include <vector>

namespace AcCore::Tests
{
	static std::vector<uint8_t> Words(std::initializer_list<uint32_t> Values)
	{
		std::vector<uint8_t> Bytes;
		for (uint32_t Value : Values)
		{
			for (uint32_t Shift = 0; Shift < 32; Shift += 8)
			{
				Bytes.push_back(static_cast<uint8_t>(Value >> Shift));
			}
		}
		return Bytes;
	}

	template<typename MessageType, typename CheckDecoded, typename CheckReset>
	static void CheckMessage(std::vector<uint8_t> Bytes,
		bool (*Decode)(const uint8_t*, size_t, MessageType&), CheckDecoded Check, CheckReset IsReset,
		size_t TypeOffset = 0)
	{
		MessageType Decoded{};
		assert(Decode(Bytes.data(), Bytes.size(), Decoded));
		assert(Check(Decoded));
		const MessageType Valid = Decoded;
		for (size_t Prefix = 0; Prefix < Bytes.size(); ++Prefix)
		{
			Decoded = Valid;
			assert(!Decode(Bytes.data(), Prefix, Decoded));
			assert(IsReset(Decoded));
		}
		Bytes.push_back(0xAB);
		assert(Decode(Bytes.data(), Bytes.size(), Decoded));
		assert(Check(Decoded));
		Bytes[TypeOffset] = 0xFF;
		assert(!Decode(Bytes.data(), Bytes.size(), Decoded));
		assert(IsReset(Decoded));
	}

	static bool HasExpectedEnvelope(const std::optional<FGameEventEnvelope>& Envelope, uint32_t Type)
	{
		return Envelope && Envelope->ObjectId == 0x50000001 && Envelope->Sequence == 17 &&
			Envelope->EventType == Type;
	}

	static void TestCreatePlayer()
	{
		CheckMessage(Words({0xF746, 0x50000001}), DecodeCreatePlayer,
			[](const FCreatePlayer& Value) { return Value.PlayerId == 0x50000001; },
			[](const FCreatePlayer& Value) { return Value.PlayerId == 0; });
	}

	static void TestPrivateUpdateInt()
	{
		auto Bytes = Words({0x02CD});
		Bytes.insert(Bytes.end(), {0xFF, 0x78, 0x56, 0x34, 0x12, 0xFD, 0xFF, 0xFF, 0xFF});
		const auto HasFields = [](const FPrivateUpdateInt& Value)
		{
			return Value.UpdateSequence == 0xFF && Value.QualityKey == 0x12345678 && Value.Value == -3;
		};
		const auto IsReset = [](const FPrivateUpdateInt& Value)
		{
			return !Value.Envelope && Value.UpdateSequence == 0 && Value.QualityKey == 0 && Value.Value == 0;
		};
		CheckMessage(Bytes, DecodePrivateUpdateInt,
			[&](const FPrivateUpdateInt& Value) { return !Value.Envelope && HasFields(Value); }, IsReset);

		auto Ordered = Words({0xF7B0, 0x50000001, 17});
		Ordered.insert(Ordered.end(), Bytes.begin(), Bytes.end());
		CheckMessage(Ordered, DecodePrivateUpdateInt, [&](const FPrivateUpdateInt& Value)
		{
			return HasExpectedEnvelope(Value.Envelope, 0x02CD) && HasFields(Value);
		}, IsReset, 12);
	}

	static void TestCharacterTitleTable()
	{
		const auto IsReset = [](const FCharacterTitleTable& Value)
		{
			return !Value.Envelope && Value.WireVersion == 0 && Value.DisplayTitleId == 0 && Value.TitleIds.empty();
		};
		auto Ordered = Words({0xF7B0, 0x50000001, 17, 0x0029, 99, 42, 3, 9, 0, 9});
		CheckMessage(Ordered, DecodeCharacterTitleTable, [](const FCharacterTitleTable& Value)
		{
			return HasExpectedEnvelope(Value.Envelope, 0x0029) && Value.WireVersion == 99 &&
				Value.DisplayTitleId == 42 && Value.TitleIds == std::vector<uint32_t>{9, 0, 9};
		}, IsReset, 12);
		CheckMessage(Words({0x0029, 1, 0, 0}), DecodeCharacterTitleTable,
			[](const FCharacterTitleTable& Value)
			{
				return !Value.Envelope && Value.WireVersion == 1 && Value.DisplayTitleId == 0 && Value.TitleIds.empty();
			}, IsReset);

		FCharacterTitleTable Table{};
		assert(DecodeCharacterTitleTable(Ordered.data(), Ordered.size(), Table));
		const auto Oversized = Words({0x0029, 1, 42, 0xFFFFFFFFu, 0});
		assert(!DecodeCharacterTitleTable(Oversized.data(), Oversized.size(), Table));
		assert(IsReset(Table));
	}

	static void TestAddOrSetCharacterTitle()
	{
		const auto IsReset = [](const FAddOrSetCharacterTitle& Value)
		{
			return !Value.Envelope && Value.TitleId == 0 && Value.DisplayFlag == 0;
		};
		for (const uint32_t DisplayFlag : {0u, 1u, 0x80000000u})
		{
			CheckMessage(Words({0x002B, 11, DisplayFlag}), DecodeAddOrSetCharacterTitle,
				[DisplayFlag](const FAddOrSetCharacterTitle& Value)
				{
					return !Value.Envelope && Value.TitleId == 11 && Value.DisplayFlag == DisplayFlag;
				}, IsReset);
			CheckMessage(Words({0xF7B0, 0x50000001, 17, 0x002B, 11, DisplayFlag}), DecodeAddOrSetCharacterTitle,
				[DisplayFlag](const FAddOrSetCharacterTitle& Value)
				{
					return HasExpectedEnvelope(Value.Envelope, 0x002B) &&
						Value.TitleId == 11 && Value.DisplayFlag == DisplayFlag;
				}, IsReset, 12);
		}
	}

	static void TestChatRoomTracker()
	{
		const auto HasFields = [](const FCommunicationEvent& Value)
		{
			const FChatRoomTracker* Rooms = std::get_if<FChatRoomTracker>(&Value.Payload);
			return Value.Type == ECommunicationEventType::ChatRoomTracker && Rooms &&
				Rooms->AllegianceRoomId == 0 && Rooms->GeneralRoomId == 2 && Rooms->TradeRoomId == 3 &&
				Rooms->LookingForGroupRoomId == 4 && Rooms->RoleplayRoomId == 5 && Rooms->OlthoiRoomId == 6 &&
				Rooms->SocietyRoomId == 7 && Rooms->CelestialHandRoomId == 8 && Rooms->EldrytchWebRoomId == 9 &&
				Rooms->RadiantBloodRoomId == 10;
		};
		const auto IsReset = [](const FCommunicationEvent& Value)
		{
			return !Value.Envelope && Value.Type == ECommunicationEventType::None &&
				std::holds_alternative<std::monostate>(Value.Payload);
		};
		const auto Bare = Words({0x0295, 0, 2, 3, 4, 5, 6, 7, 8, 9, 10});
		CheckMessage(Bare, DecodeCommunicationEvent,
			[&](const FCommunicationEvent& Value) { return !Value.Envelope && HasFields(Value); }, IsReset);

		auto Ordered = Words({0xF7B0, 0x50000001, 17});
		Ordered.insert(Ordered.end(), Bare.begin(), Bare.end());
		CheckMessage(Ordered, DecodeCommunicationEvent, [&](const FCommunicationEvent& Value)
		{
			return HasExpectedEnvelope(Value.Envelope, 0x0295) && HasFields(Value);
		}, IsReset, 12);
	}
}

int main()
{
	AcCore::Tests::TestCreatePlayer();
	AcCore::Tests::TestPrivateUpdateInt();
	AcCore::Tests::TestCharacterTitleTable();
	AcCore::Tests::TestAddOrSetCharacterTitle();
	AcCore::Tests::TestChatRoomTracker();
}
