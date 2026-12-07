#include "AcCore/AcHousingActions.h"

#include "AcPackedText.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <limits>
#include <utility>

namespace AcCore
{
	enum class EHousingBody
	{
		Unknown,
		Empty,
		Value,
		Name,
		NameAndValue,
		Marker,
		HouseType,
		Payment
	};

	static EHousingBody HousingBody(EHousingActionType Type)
	{
		switch (Type)
		{
		case EHousingActionType::QueryHouse:
		case EHousingActionType::AbandonHouse:
		case EHousingActionType::RequestFullGuestList:
		case EHousingActionType::RemoveAllGuests:
		case EHousingActionType::RemoveAllStorage:
		case EHousingActionType::AddAllStorage:
		case EHousingActionType::BootAll:
		case EHousingActionType::RecallHouse:
		case EHousingActionType::RecallMansion:
			return EHousingBody::Empty;
		case EHousingActionType::SetOpenHouseStatus:
		case EHousingActionType::SetHooksVisible:
		case EHousingActionType::SetAllegianceGuest:
		case EHousingActionType::SetAllegianceStorage:
			return EHousingBody::Value;
		case EHousingActionType::AddGuest:
		case EHousingActionType::RemoveGuest:
		case EHousingActionType::BootGuest:
			return EHousingBody::Name;
		case EHousingActionType::SetGuestStorage:
			return EHousingBody::NameAndValue;
		case EHousingActionType::QueryLord:
			return EHousingBody::Marker;
		case EHousingActionType::ListAvailableHouses:
			return EHousingBody::HouseType;
		case EHousingActionType::BuyHouse:
		case EHousingActionType::RentHouse:
			return EHousingBody::Payment;
		}
		return EHousingBody::Unknown;
	}

	static bool EqualsNoCase(std::string_view Left, std::string_view Right)
	{
		return Left.size() == Right.size() && std::equal(Left.begin(), Left.end(), Right.begin(),
			[](char A, char B) { return std::tolower(static_cast<unsigned char>(A)) == std::tolower(static_cast<unsigned char>(B)); });
	}

	static FHouseCommand ParseHouseAccessCommand(std::string_view Arguments, bool bStorage)
	{
		std::vector<std::string_view> Words;
		size_t Position = 0;
		while (Position < Arguments.size())
		{
			const size_t Start = Arguments.find_first_not_of(' ', Position);
			if (Start == std::string_view::npos)
			{
				break;
			}
			const size_t End = std::min(Arguments.find(' ', Start), Arguments.size());
			Words.push_back(Arguments.substr(Start, End - Start));
			Position = End;
		}
		FHouseCommand Command;
		const std::string_view Verb = Words.empty() ? std::string_view{} : Words.front();
		const bool bAdd = EqualsNoCase(Verb, "add");
		if (bAdd || EqualsNoCase(Verb, "remove"))
		{
			// JoinArgsAsName: the rest of the words, one space apart.
			for (size_t Index = 1; Index < Words.size(); ++Index)
			{
				Command.Name.append(Index > 1 ? " " : "").append(Words[Index]);
			}
			if (Command.Name.empty())
			{
				Command.Notice = bStorage ? EHouseCommandNotice::NameRequired : EHouseCommandNotice::GuestNameRequired;
			}
			else if (bStorage && EqualsNoCase(Command.Name, "-all"))
			{
				Command.Type = bAdd ? EHousingActionType::AddAllStorage : EHousingActionType::RemoveAllStorage;
				Command.Name.clear();
			}
			else if (bStorage)
			{
				Command.Type = EHousingActionType::SetGuestStorage;
				Command.Value = bAdd ? 1 : 0;
			}
			else
			{
				Command.Type = bAdd ? EHousingActionType::AddGuest : EHousingActionType::RemoveGuest;
			}
		}
		else if (EqualsNoCase(Verb, "remove_all"))
		{
			Command.Type = bStorage ? EHousingActionType::RemoveAllStorage : EHousingActionType::RemoveAllGuests;
		}
		else if (EqualsNoCase(Verb, "list") || EqualsNoCase(Verb, "show"))
		{
			Command.Type = EHousingActionType::RequestFullGuestList;
		}
		else if (EqualsNoCase(Verb, "add_allegiance") || EqualsNoCase(Verb, "remove_allegiance"))
		{
			Command.Type = bStorage ? EHousingActionType::SetAllegianceStorage : EHousingActionType::SetAllegianceGuest;
			Command.Value = EqualsNoCase(Verb, "add_allegiance") ? 1 : 0;
		}
		else
		{
			Command.Notice = EHouseCommandNotice::Usage;
		}
		return Command;
	}

	FHouseCommand ParseHouseStorageCommand(std::string_view Arguments)
	{
		return ParseHouseAccessCommand(Arguments, true);
	}

	FHouseCommand ParseHouseGuestCommand(std::string_view Arguments)
	{
		return ParseHouseAccessCommand(Arguments, false);
	}

	bool DecodeHousingAction(const uint8_t* Message, size_t Size, FHousingAction& OutAction)
	{
		OutAction = {};
		FHousingAction Action{};
		if (!DecodeGameActionEnvelope(Message, Size, Action.Envelope))
		{
			return false;
		}

		constexpr size_t PayloadOffset = 12;
		FByteReader Reader(Message + PayloadOffset, Size - PayloadOffset);
		const EHousingBody Body = HousingBody(static_cast<EHousingActionType>(Action.Envelope.ActionType));
		if ((Body == EHousingBody::Name || Body == EHousingBody::NameAndValue) &&
			!ReadPackedText(Reader, Action.Name))
		{
			return false;
		}
		switch (Body)
		{
		case EHousingBody::Empty:
		case EHousingBody::Name:
			break;
		case EHousingBody::Value:
		case EHousingBody::NameAndValue:
			Reader.ReadI32(Action.Value);
			break;
		case EHousingBody::Marker:
			Reader.ReadU32(Action.MarkerId);
			break;
		case EHousingBody::HouseType:
		{
			uint32_t HouseType = 0;
			Reader.ReadU32(HouseType);
			Action.AvailableHouseType = static_cast<EAvailableHouseType>(HouseType);
			break;
		}
		case EHousingBody::Payment:
		{
			uint32_t Count = 0;
			if (!Reader.ReadU32(Action.MarkerId) || !Reader.ReadU32(Count) ||
				Count > Reader.GetRemaining() / sizeof(uint32_t))
			{
				return false;
			}
			Action.PaymentItems.resize(Count);
			for (uint32_t& Id : Action.PaymentItems)
			{
				Reader.ReadU32(Id);
			}
			break;
		}
		default:
			return false;
		}

		if (Reader.HasFailed())
		{
			return false;
		}
		OutAction = std::move(Action);
		return true;
	}

	template <typename... PayloadWordTypes>
	static std::array<uint8_t, 12 + 4 * sizeof...(PayloadWordTypes)> EncodeHousingAction(
		uint32_t Sequence, EHousingActionType Type, PayloadWordTypes... PayloadWords)
	{
		const uint32_t Words[] = {GameActionMessageType, Sequence, static_cast<uint32_t>(Type),
			static_cast<uint32_t>(PayloadWords)...};
		std::array<uint8_t, sizeof(Words)> Message{};
		std::memcpy(Message.data(), Words, sizeof(Words));
		return Message;
	}

	std::array<uint8_t, 12> EncodeQueryHouse(uint32_t Sequence)
	{
		return EncodeHousingAction(Sequence, EHousingActionType::QueryHouse);
	}

	std::array<uint8_t, 12> EncodeAbandonHouse(uint32_t Sequence)
	{
		return EncodeHousingAction(Sequence, EHousingActionType::AbandonHouse);
	}

	std::array<uint8_t, 16> EncodeSetOpenHouseStatus(uint32_t Sequence, int32_t OpenStatus)
	{
		return EncodeHousingAction(Sequence, EHousingActionType::SetOpenHouseStatus, OpenStatus);
	}

	std::array<uint8_t, 12> EncodeRequestFullGuestList(uint32_t Sequence)
	{
		return EncodeHousingAction(Sequence, EHousingActionType::RequestFullGuestList);
	}

	std::array<uint8_t, 16> EncodeQueryLord(uint32_t Sequence, uint32_t MarkerId)
	{
		return EncodeHousingAction(Sequence, EHousingActionType::QueryLord, MarkerId);
	}

	std::array<uint8_t, 16> EncodeListAvailableHouses(uint32_t Sequence, EAvailableHouseType HouseType)
	{
		return EncodeHousingAction(Sequence, EHousingActionType::ListAvailableHouses, HouseType);
	}

	std::vector<uint8_t> EncodeHousingManagement(uint32_t Sequence, EHousingActionType Type,
		int32_t Value, std::string_view Name)
	{
		const EHousingBody Body = HousingBody(Type);
		if (Body == EHousingBody::Unknown || Body == EHousingBody::Marker ||
			Body == EHousingBody::HouseType || Body == EHousingBody::Payment)
		{
			return {};
		}
		const std::array<uint8_t, 12> Header = EncodeHousingAction(Sequence, Type);
		std::vector<uint8_t> Message(Header.begin(), Header.end());
		if ((Body == EHousingBody::Name || Body == EHousingBody::NameAndValue) && !AppendPackedText(Message, Name))
		{
			return {};
		}
		if (Body == EHousingBody::Value || Body == EHousingBody::NameAndValue)
		{
			AppendPackedValue(Message, Value);
		}
		return Message;
	}

	std::vector<uint8_t> EncodeHousePayment(uint32_t Sequence, EHousingActionType Type,
		uint32_t MarkerId, const uint32_t* Items, uint32_t Count)
	{
		constexpr size_t HeaderSize = 5 * sizeof(uint32_t);
		if ((Type != EHousingActionType::BuyHouse && Type != EHousingActionType::RentHouse) ||
			(Count && !Items) || Count > (std::numeric_limits<size_t>::max() - HeaderSize) / sizeof(uint32_t))
		{
			return {};
		}
		const size_t ItemBytes = static_cast<size_t>(Count) * sizeof(uint32_t);
		const auto Header = EncodeHousingAction(Sequence, Type, MarkerId, Count);
		std::vector<uint8_t> Message(Header.size() + ItemBytes);
		std::memcpy(Message.data(), Header.data(), Header.size());
		if (ItemBytes)
		{
			std::memcpy(Message.data() + Header.size(), Items, ItemBytes);
		}
		return Message;
	}
}
