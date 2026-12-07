#include "AcCore/AcDatDownloadMessages.h"
#include "AcCore/AcLoginMessages.h"

#include <cassert>
#include <initializer_list>
#include <string>
#include <vector>

namespace AcCore::Tests
{
	static void AppendWords(std::vector<uint8_t>& Bytes, std::initializer_list<uint32_t> Words)
	{
		for (const uint32_t Word : Words)
		{
			for (uint32_t Shift = 0; Shift < 32; Shift += 8)
			{
				Bytes.push_back(static_cast<uint8_t>(Word >> Shift));
			}
		}
	}

	static std::vector<uint8_t> Words(std::initializer_list<uint32_t> Values)
	{
		std::vector<uint8_t> Bytes;
		AppendWords(Bytes, Values);
		return Bytes;
	}

	template <typename MessageType, typename CheckDecoded, typename CheckReset>
	static void CheckMessage(const std::vector<uint8_t>& Bytes,
		bool (*Decode)(const uint8_t*, size_t, MessageType&),
		CheckDecoded Check, CheckReset IsReset)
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

		std::vector<uint8_t> WithTail = Bytes;
		WithTail.push_back(0xA5);
		assert(Decode(WithTail.data(), WithTail.size(), Decoded));
		assert(Check(Decoded));

		WithTail[0] = 0x42;
		assert(!Decode(WithTail.data(), WithTail.size(), Decoded));
		assert(IsReset(Decoded));
	}

	static void CheckTypeOnly(uint32_t Type, bool (*Decode)(const uint8_t*, size_t))
	{
		std::vector<uint8_t> Bytes = Words({Type});
		assert(Decode(Bytes.data(), Bytes.size()));
		for (size_t Prefix = 0; Prefix < Bytes.size(); ++Prefix)
		{
			assert(!Decode(Bytes.data(), Prefix));
		}
		Bytes.push_back(0xA5);
		assert(Decode(Bytes.data(), Bytes.size()));
		Bytes[0] = 0x42;
		assert(!Decode(Bytes.data(), Bytes.size()));
	}

	static bool IsEmptyCharacterList(const FCharacterList& Value)
	{
		return Value.Status == 0 && Value.ActiveCharacters.empty() && Value.DeletedCharacters.empty() &&
			Value.WireAllowedCharacters == 0 && Value.AccountName.empty() &&
			Value.UseTurbineChat == 0 && Value.WireHasThroneOfDestiny == 0;
	}

	static void TestCharacterList()
	{
		std::vector<uint8_t> Bytes = Words({0xF658, 2, 2, 0x50000123});
		Bytes.insert(Bytes.end(), {2, 0, 'A', 'l'});
		AppendWords(Bytes, {0, 0x50000321});
		Bytes.insert(Bytes.end(), {0, 0, 0xAB, 0xCD});
		AppendWords(Bytes, {19, 1, 0x50000456});
		Bytes.insert(Bytes.end(), {4, 0, 'B', 'e', 'a', 0, 0xAB, 0xCD});
		AppendWords(Bytes, {600, 0xFFFFFFFFu});
		Bytes.insert(Bytes.end(), {4, 0, 't', 'e', 's', 't', 0, 0});
		AppendWords(Bytes, {2, 0});

		CheckMessage(Bytes, DecodeCharacterList,
			[](const FCharacterList& Value)
			{
				return Value.Status == 2 && Value.ActiveCharacters.size() == 2 &&
					Value.ActiveCharacters[0].CharacterId == 0x50000123 &&
					Value.ActiveCharacters[0].Name == "Al" && Value.ActiveCharacters[0].SecondsGreyedOut == 0 &&
					Value.ActiveCharacters[1].CharacterId == 0x50000321 &&
					Value.ActiveCharacters[1].Name.empty() && Value.ActiveCharacters[1].SecondsGreyedOut == 19 &&
					Value.DeletedCharacters.size() == 1 && Value.DeletedCharacters[0].CharacterId == 0x50000456 &&
					Value.DeletedCharacters[0].Name == "Bea" && Value.DeletedCharacters[0].SecondsGreyedOut == 600 &&
					Value.WireAllowedCharacters == 0xFFFFFFFFu && Value.AccountName == "test" &&
					Value.UseTurbineChat == 2 && Value.WireHasThroneOfDestiny == 0;
			}, IsEmptyCharacterList);

		FCharacterList List{};
		Bytes[8] = 0xFF;
		Bytes[11] = 0xFF;
		assert(!DecodeCharacterList(Bytes.data(), Bytes.size(), List));
		assert(IsEmptyCharacterList(List));
	}

	static void TestCharacterResponses()
	{
		CheckMessage(Words({0xF659, 0x18}), DecodeCharacterError,
			[](const FCharacterError& Value) { return Value.Error == 0x18; },
			[](const FCharacterError& Value) { return Value.Error == 0; });

		const auto IsReset = [](const FCharacterCreateResponse& Value) { return Value.Result == 0 && !Value.Character; };
		std::vector<uint8_t> Bytes = Words({0xF643, 1, 0x50000456});
		Bytes.insert(Bytes.end(), {3, 0, 'B', 'e', 'a', 0, 0, 0});
		AppendWords(Bytes, {7});
		CheckMessage(Bytes, DecodeCharacterCreateResponse,
			[](const FCharacterCreateResponse& Value)
			{
				return Value.Result == 1 && Value.Character &&
					Value.Character->CharacterId == 0x50000456 && Value.Character->Name == "Bea" &&
					Value.Character->SecondsGreyedOut == 7;
			}, IsReset);
		CheckMessage(Words({0xF643, 3}), DecodeCharacterCreateResponse,
			[](const FCharacterCreateResponse& Value) { return Value.Result == 3 && !Value.Character; }, IsReset);

		Bytes[4] = 0xFF;
		FCharacterCreateResponse Response{1, FCharacterIdentity{}};
		assert(DecodeCharacterCreateResponse(Bytes.data(), Bytes.size(), Response));
		assert(Response.Result == 0xFF && !Response.Character);

		CheckTypeOnly(0xF653, DecodeCharacterLogoffResponse);
		CheckTypeOnly(0xF655, DecodeCharacterDeleteResponse);
	}

	static void TestCharacterDeleteRequest()
	{
		const std::vector<uint8_t> Expected{0x55, 0xF6, 0, 0, 3, 0, 'b', 'o', 'b', 0, 0, 0, 2, 0, 0, 0};
		assert(EncodeCharacterDelete("bob", 2) == Expected);
		assert(EncodeCharacterDelete("bob", -1).empty());
		const std::vector<uint8_t> Aligned{0x55, 0xF6, 0, 0, 2, 0, 'a', 'b', 0, 0, 0, 0};
		assert(EncodeCharacterDelete("ab", 0) == Aligned);
	}

	static void TestEnterWorld()
	{
		CheckTypeOnly(0xF7C8, DecodeEnterWorldRequest);
		CheckTypeOnly(0xF7DF, DecodeEnterGameServerReady);

		std::vector<uint8_t> Bytes = Words({0xF657, 0x50000123});
		Bytes.insert(Bytes.end(), {3, 0, 'a', 'c', 'c', 0xEE, 0xDD, 0xCC});
		CheckMessage(Bytes, DecodeEnterWorld,
			[](const FEnterWorld& Value) { return Value.CharacterId == 0x50000123 && Value.AccountName == "acc"; },
			[](const FEnterWorld& Value) { return Value.CharacterId == 0 && Value.AccountName.empty(); });

		CheckMessage(Words({0xF7B1, 0x01020304, 0xA1}), DecodeLoginComplete,
			[](const FLoginComplete& Value) { return Value.Sequence == 0x01020304; },
			[](const FLoginComplete& Value) { return Value.Sequence == 0; });
		FLoginComplete Complete{10};
		const std::vector<uint8_t> OtherAction = Words({0xF7B1, 10, 0xA2});
		assert(!DecodeLoginComplete(OtherAction.data(), OtherAction.size(), Complete));
		assert(Complete.Sequence == 0);
	}

	static void TestWorldInfoAndMotd()
	{
		std::vector<uint8_t> Bytes = Words({0xF7E1, 0x1234, 0xFEDCBA98u});
		Bytes.insert(Bytes.end(), {0xFF, 0xFF, 5, 0, 0, 0, 'W', 'o', 'r', 'l', 'd', 0xAC});
		CheckMessage(Bytes, DecodeWorldInfo,
			[](const FWorldInfo& Value)
			{
				return Value.WireWordAtOffset4 == 0x1234 && Value.WireWordAtOffset8 == 0xFEDCBA98u &&
					Value.WorldName == "World";
			},
			[](const FWorldInfo& Value)
			{
				return Value.WireWordAtOffset4 == 0 && Value.WireWordAtOffset8 == 0 && Value.WorldName.empty();
			});

		Bytes = Words({0xF7E0});
		Bytes.insert(Bytes.end(), {5, 0, 'H', 'i', 0, 0xE9, 0, 0xCC});
		AppendWords(Bytes, {4});
		CheckMessage(Bytes, DecodeTextboxString,
			[](const FTextboxString& Value)
			{
				return Value.Text.size() == 4 && Value.Text[0] == 'H' && Value.Text[1] == 'i' &&
					Value.Text[2] == 0 && static_cast<uint8_t>(Value.Text[3]) == 0xE9 && Value.ChatType == 4;
			},
			[](const FTextboxString& Value) { return Value.Text.empty() && Value.ChatType == 0; });

		Bytes = Words({0xF630});
		Bytes.insert(Bytes.end(), {3, 0, 'O', 'l', 'd', 0, 0, 0});
		CheckMessage(Bytes, DecodeLegacyLoginString,
			[](const std::string& Value) { return Value == "Old"; },
			[](const std::string& Value) { return Value.empty(); });

		Bytes = Words({0xF630});
		Bytes.insert(Bytes.end(), {0xFF, 0xFF, 0xFF, 0xFF, 0, 0});
		Bytes.insert(Bytes.end(), 0xFFFFu, 'x');
		Bytes.insert(Bytes.end(), {0, 0, 0});
		std::string LongText;
		assert(DecodeLegacyLoginString(Bytes.data(), Bytes.size(), LongText));
		assert(LongText == std::string(0xFFFFu, 'x'));
		assert(!DecodeLegacyLoginString(Bytes.data(), Bytes.size() - 1, LongText));
		assert(LongText.empty());
	}

	static void TestFriendsUpdate()
	{
		std::vector<uint8_t> Bytes = Words({0xF7B0, 0x50000001, 17, 0x21, 1, 0x50000123, 1, 2});
		Bytes.insert(Bytes.end(), {3, 0, 'B', 'e', 'a', 0, 0, 0});
		AppendWords(Bytes, {2, 0x50000124, 0x50000125, 1, 0x50000126, 1});
		const auto IsReset = [](const FFriendsUpdate& Value)
		{
			return !Value.Envelope && Value.Friends.empty() && Value.UpdateType == 0;
		};
		CheckMessage(Bytes, DecodeFriendsUpdate,
			[](const FFriendsUpdate& Value)
			{
				return Value.Envelope && Value.Envelope->ObjectId == 0x50000001 &&
					Value.Envelope->Sequence == 17 && Value.Envelope->EventType == 0x21 &&
					Value.Friends.size() == 1 && Value.Friends[0].CharacterId == 0x50000123 &&
					Value.Friends[0].Online == 1 && Value.Friends[0].AppearOffline == 2 &&
					Value.Friends[0].Name == "Bea" && Value.Friends[0].FriendIds == std::vector<uint32_t>({0x50000124, 0x50000125}) &&
					Value.Friends[0].FriendOfIds == std::vector<uint32_t>({0x50000126}) && Value.UpdateType == 1;
			}, IsReset);
		CheckMessage(Words({0x21, 0, 3}), DecodeFriendsUpdate,
			[](const FFriendsUpdate& Value)
			{
				return !Value.Envelope && Value.Friends.empty() && Value.UpdateType == 3;
			}, IsReset);

		Bytes[12] = 0x22;
		FFriendsUpdate Update{};
		assert(!DecodeFriendsUpdate(Bytes.data(), Bytes.size(), Update));
		assert(IsReset(Update));
	}

	static void TestDatInterrogation()
	{
		CheckMessage(Words({0xF7E4, 6, 0x01000004, 2}), DecodeDddError,
			[](const FDddError& Value) { return Value.DataType == 6 && Value.DataId == 0x01000004 && Value.Error == 2; },
			[](const FDddError& Value) { return Value.DataType == 0 && Value.DataId == 0 && Value.Error == 0; });
		CheckMessage(Words({0xF7E5, 1, 3, 4, 2, 3, 5}), DecodeDddInterrogation,
			[](const FDddInterrogation& Value)
			{
				return Value.ServerRegion == 1 && Value.NameRuleLanguage == 3 && Value.ProductId == 4 &&
					Value.SupportedLanguages == std::vector<uint32_t>({3, 5});
			},
			[](const FDddInterrogation& Value)
			{
				return Value.ServerRegion == 0 && Value.NameRuleLanguage == 0 && Value.ProductId == 0 &&
					Value.SupportedLanguages.empty();
			});
	}

	static void TestDatInterrogationResponse()
	{
		const std::vector<uint8_t> Bytes = Words({
			0xF7E6, 3,
			1, 0x12345678, 2, 5, 12, 0xFFFFFFFDu, 100, 0x7FFFFFFFu,
			1, 0x9ABCDEF0u, 3, 2, 0xFFFFFFFEu, 42,
			0x87654321u});
		const auto IsReset = [](const FDddInterrogationResponse& Value)
		{
			return Value.ClientLanguage == 0 && Value.InstalledIterations.empty() &&
				Value.WireSecondIterationList.empty() && Value.WireFinalWord == 0;
		};
		CheckMessage(Bytes, DecodeDddInterrogationResponse,
			[](const FDddInterrogationResponse& Value)
			{
				if (Value.ClientLanguage != 3 || Value.InstalledIterations.size() != 1 ||
					Value.WireSecondIterationList.size() != 1 || Value.WireFinalWord != 0x87654321u)
				{
					return false;
				}
				const FDddTaggedIterations& Installed = Value.InstalledIterations[0];
				const FDddTaggedIterations& Second = Value.WireSecondIterationList[0];
				return Installed.DatFileStamp == 0x0000000212345678ull && Installed.Iterations.size() == 3 &&
					Installed.Iterations[0].FirstIteration == 12 && Installed.Iterations[0].Count == 1 &&
					Installed.Iterations[1].FirstIteration == 100 && Installed.Iterations[1].Count == 3 &&
					Installed.Iterations[2].FirstIteration == 0xFFFFFFFFu && Installed.Iterations[2].Count == 1 &&
					Second.DatFileStamp == 0x000000039ABCDEF0ull && Second.Iterations.size() == 1 &&
					Second.Iterations[0].FirstIteration == 42 && Second.Iterations[0].Count == 2;
			}, IsReset);

		const std::vector<uint8_t> MaximumRun = Words({0xF7E6, 3, 1, 1, 2, 100000, 0u - 100000u, 1, 0, 0});
		FDddInterrogationResponse Response{};
		assert(DecodeDddInterrogationResponse(MaximumRun.data(), MaximumRun.size(), Response));
		assert(Response.InstalledIterations.size() == 1 && Response.InstalledIterations[0].Iterations.size() == 1);
		assert(Response.InstalledIterations[0].Iterations[0].Count == 100000 &&
			Response.WireSecondIterationList.empty() && Response.WireFinalWord == 0);

		for (const uint32_t InvalidCount : {2u, 100001u, 0xFFFFFFFFu})
		{
			const std::vector<uint8_t> Invalid = Words({0xF7E6, 3, 1, 1, 2, InvalidCount, 0xFFFFFFFDu, 100, 0, 0});
			assert(!DecodeDddInterrogationResponse(Invalid.data(), Invalid.size(), Response));
			assert(IsReset(Response));
		}
		const std::vector<uint8_t> InvalidRun = Words({0xF7E6, 3, 1, 1, 2, 3, 0x80000000u, 100, 0, 0});
		assert(!DecodeDddInterrogationResponse(InvalidRun.data(), InvalidRun.size(), Response));
		assert(IsReset(Response));
	}

	static void TestDatBeginAndEnd()
	{
		CheckMessage(Words({0xF7E7, 12, 1, 0xFEDCBA98u, 3, 1234, 2, 0x01000040, 0x01000050, 1, 0x01000060}),
			DecodeDddBegin,
			[](const FDddBegin& Value)
			{
				return Value.ExpectedDataBytes == 12 && Value.MissingIterations.size() == 1 &&
					Value.MissingIterations[0].DatFileStamp == 0x00000003FEDCBA98ull &&
					Value.MissingIterations[0].Iteration == 1234 &&
					Value.MissingIterations[0].DownloadIds == std::vector<uint32_t>({0x01000040, 0x01000050}) &&
					Value.MissingIterations[0].PurgeIds == std::vector<uint32_t>({0x01000060});
			},
			[](const FDddBegin& Value) { return Value.ExpectedDataBytes == 0 && Value.MissingIterations.empty(); });
		CheckTypeOnly(0xF7EA, DecodeDddEnd);
		CheckTypeOnly(0xF7EB, DecodeDddStatus);
	}
}

int main()
{
	AcCore::Tests::TestCharacterList();
	AcCore::Tests::TestCharacterResponses();
	AcCore::Tests::TestCharacterDeleteRequest();
	AcCore::Tests::TestEnterWorld();
	AcCore::Tests::TestWorldInfoAndMotd();
	AcCore::Tests::TestFriendsUpdate();
	AcCore::Tests::TestDatInterrogation();
	AcCore::Tests::TestDatInterrogationResponse();
	AcCore::Tests::TestDatBeginAndEnd();
}
