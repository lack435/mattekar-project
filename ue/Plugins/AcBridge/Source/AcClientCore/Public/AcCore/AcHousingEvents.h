#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcCreateObject.h"
#include "AcCore/AcGameEnvelopes.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace AcCore
{
	enum class EHousingEventType : uint32_t
	{
		None = 0,
		HouseProfile = 0x021D,
		HouseData = 0x0225,
		HouseStatus = 0x0226,
		UpdateRentTime = 0x0227,
		UpdateRentPayment = 0x0228,
		UpdateRestrictions = 0x0248,
		UpdateHouseAccessRestrictions = 0x0257,
		HouseTransaction = 0x0259,
		AvailableHouses = 0x0271,
	};

	enum class EAvailableHouseType : uint32_t
	{
		Cottage = 1,
		Villa = 2,
		Mansion = 3,
		Apartment = 4,
	};

	struct FHousePayment
	{
		int32_t Required = 0;
		int32_t Paid = 0;
		uint32_t WeenieClassId = 0;
		std::string SingularName;
		std::string PluralName;
	};

	struct FHouseProfile
	{
		uint32_t MarkerId = 0;
		uint32_t PropertyId = 0;
		uint32_t OwnerId = 0;
		uint32_t Bitmask = 0;
		int32_t MinimumLevel = 0;
		int32_t MaximumLevel = 0;
		int32_t MinimumAllegianceRank = 0;
		int32_t MaximumAllegianceRank = 0;
		int32_t MaintenanceFree = 0;
		uint32_t HouseType = 0;
		std::string OwnerName;
		std::vector<FHousePayment> Purchase;
		std::vector<FHousePayment> Rent;
	};

	struct FHouseData
	{
		int32_t PurchaseTime = 0;
		int32_t RentTime = 0;
		uint32_t HouseType = 0;
		int32_t MaintenanceFree = 0;
		std::vector<FHousePayment> Purchase;
		std::vector<FHousePayment> Rent;
		FObjectPosition Position{};
	};

	// An explicit no-house reply. No update is represented by the absence of an event.
	struct FHouseStatus
	{
		uint32_t WireStatus = 0;
	};

	struct FHouseRentTime
	{
		int32_t RentTime = 0;
	};

	struct FHouseRentPayment
	{
		std::vector<FHousePayment> Rent;
	};

	struct FHouseObjectRestrictions
	{
		uint8_t Timestamp = 0;
		uint32_t ObjectId = 0;
		FRestrictionDatabase Restrictions;
	};

	struct FHouseGuest
	{
		uint32_t ObjectId = 0;
		int32_t StoragePermission = 0;
		std::string Name;
	};

	struct FHouseAccessRestrictions
	{
		uint32_t WireHeader = 0;
		uint16_t WireBucketCount = 0;
		uint32_t Bitmask = 0;
		uint32_t MonarchId = 0;
		std::vector<FHouseGuest> Guests;
		std::vector<uint32_t> RoommateIds;
	};

	struct FHouseTransaction
	{
		uint32_t WireTransaction = 0;
	};

	struct FAvailableHouses
	{
		EAvailableHouseType HouseType{};
		std::vector<uint32_t> Cells;
		int32_t Total = 0;
	};

	using FHousingEventPayload = std::variant<std::monostate, FHouseProfile, FHouseData,
		FHouseStatus, FHouseRentTime, FHouseRentPayment, FHouseObjectRestrictions,
		FHouseAccessRestrictions, FHouseTransaction, FAvailableHouses>;

	struct FHousingEvent
	{
		FGameEventEnvelope Envelope{};
		EHousingEventType Type = EHousingEventType::None;
		FHousingEventPayload Payload{};
	};

	// See re/wire/housing-events.md. Wrong types and malformed or truncated events clear the
	// output. Bytes following a complete event are ignored.
	bool DecodeHousingEvent(const uint8_t* Message, size_t Size, FHousingEvent& OutEvent);

	AC_CORE_API std::string FormatAvailableHouses(const FAvailableHouses& Houses);
}
