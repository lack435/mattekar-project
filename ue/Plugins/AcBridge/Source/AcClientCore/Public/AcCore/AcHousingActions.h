#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcGameEnvelopes.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace AcCore
{
	enum class EAvailableHouseType : uint32_t;

	enum class EHousingActionType : uint32_t
	{
		BuyHouse = 0x021C,
		QueryHouse = 0x021E,
		AbandonHouse = 0x021F,
		RentHouse = 0x0221,
		AddGuest = 0x0245,
		RemoveGuest = 0x0246,
		SetOpenHouseStatus = 0x0247,
		SetGuestStorage = 0x0249,
		BootGuest = 0x024A,
		RemoveAllStorage = 0x024C,
		RequestFullGuestList = 0x024D,
		QueryLord = 0x0258,
		AddAllStorage = 0x025C,
		RemoveAllGuests = 0x025E,
		BootAll = 0x025F,
		RecallHouse = 0x0262,
		SetHooksVisible = 0x0266,
		SetAllegianceGuest = 0x0267,
		SetAllegianceStorage = 0x0268,
		ListAvailableHouses = 0x0270,
		RecallMansion = 0x0278,
	};

	struct FHousingAction
	{
		FGameActionEnvelope Envelope{};
		int32_t Value = 0; // Status, visibility or permission.
		uint32_t MarkerId = 0; // QueryLord, BuyHouse and RentHouse.
		std::vector<uint32_t> PaymentItems;
		std::string Name;
		EAvailableHouseType AvailableHouseType{};
	};

	// Retail's local reply to a malformed `@house` command (chat type 0x1A); nothing is sent.
	enum class EHouseCommandNotice : uint8_t
	{
		None,
		Usage, // "Please see @help House for more information on how to use this command"
		NameRequired, // "Please specify an actual name."
		GuestNameRequired,
	};

	// The action one stock `@house` subcommand sends, or its local notice.
	struct FHouseCommand
	{
		EHousingActionType Type{};
		int32_t Value = 0; // Permission or status.
		std::string Name;
		EHouseCommandNotice Notice = EHouseCommandNotice::None;
	};

	// The words after `@house storage` (re/wire/housing-actions.md, "Stock house commands").
	AC_CORE_API FHouseCommand ParseHouseStorageCommand(std::string_view Arguments);
	AC_CORE_API FHouseCommand ParseHouseGuestCommand(std::string_view Arguments);

	// Wrong types and truncated messages clear the output. Trailing bytes are ignored.
	bool DecodeHousingAction(const uint8_t* Message, size_t Size, FHousingAction& OutAction);

	// Complete GameAction messages with a caller-supplied UI sequence. See re/wire/housing-actions.md.
	AC_CORE_API std::array<uint8_t, 12> EncodeQueryHouse(uint32_t Sequence);
	AC_CORE_API std::array<uint8_t, 12> EncodeAbandonHouse(uint32_t Sequence);
	std::array<uint8_t, 16> EncodeSetOpenHouseStatus(uint32_t Sequence, int32_t OpenStatus);
	AC_CORE_API std::array<uint8_t, 12> EncodeRequestFullGuestList(uint32_t Sequence);
	AC_CORE_API std::array<uint8_t, 16> EncodeQueryLord(uint32_t Sequence, uint32_t MarkerId);
	AC_CORE_API std::array<uint8_t, 16> EncodeListAvailableHouses(uint32_t Sequence, EAvailableHouseType HouseType);
	AC_CORE_API std::vector<uint8_t> EncodeHousePayment(uint32_t Sequence, EHousingActionType Type,
		uint32_t MarkerId, const uint32_t* Items, uint32_t Count);
	AC_CORE_API std::vector<uint8_t> EncodeHousingManagement(uint32_t Sequence, EHousingActionType Type,
		int32_t Value = 0, std::string_view Name = {});
}
