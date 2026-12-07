#include "AcCore/AcHousingEvents.h"

#include "AcCore/AcByteReader.h"
#include "AcPackableList.h"
#include "AcPackedText.h"
#include "AcPublicWeenieDescReader.h"

#include <algorithm>
#include <cstdlib>
#include <unordered_set>
#include <utility>

namespace AcCore
{
	static bool ReadHousePayment(FByteReader& Reader, FHousePayment& OutPayment)
	{
		return Reader.ReadI32(OutPayment.Required) && Reader.ReadI32(OutPayment.Paid) &&
			Reader.ReadU32(OutPayment.WeenieClassId) &&
			ReadPackedText(Reader, OutPayment.SingularName) &&
			ReadPackedText(Reader, OutPayment.PluralName);
	}

	static bool ReadHousePaymentList(FByteReader& Reader, std::vector<FHousePayment>& OutPayments)
	{
		// Three words and two four-byte empty packed strings.
		return ReadPackableList(Reader, 20u, ReadHousePayment, OutPayments);
	}

	static bool ReadHouseProfile(FByteReader& Reader, FHouseProfile& OutProfile)
	{
		Reader.ReadU32(OutProfile.MarkerId);
		Reader.ReadU32(OutProfile.PropertyId);
		Reader.ReadU32(OutProfile.OwnerId);
		Reader.ReadU32(OutProfile.Bitmask);
		Reader.ReadI32(OutProfile.MinimumLevel);
		Reader.ReadI32(OutProfile.MaximumLevel);
		Reader.ReadI32(OutProfile.MinimumAllegianceRank);
		Reader.ReadI32(OutProfile.MaximumAllegianceRank);
		Reader.ReadI32(OutProfile.MaintenanceFree);
		Reader.ReadU32(OutProfile.HouseType);
		return ReadPackedText(Reader, OutProfile.OwnerName) &&
			ReadHousePaymentList(Reader, OutProfile.Purchase) &&
			ReadHousePaymentList(Reader, OutProfile.Rent);
	}

	static bool ReadHouseData(FByteReader& Reader, FHouseData& OutData)
	{
		Reader.ReadI32(OutData.PurchaseTime);
		Reader.ReadI32(OutData.RentTime);
		Reader.ReadU32(OutData.HouseType);
		Reader.ReadI32(OutData.MaintenanceFree);
		return ReadHousePaymentList(Reader, OutData.Purchase) &&
			ReadHousePaymentList(Reader, OutData.Rent) &&
			ReadObjectPosition(Reader, OutData.Position);
	}

	static bool ReadHouseGuests(FByteReader& Reader, FHouseAccessRestrictions& OutAccess)
	{
		uint16_t Count = 0;
		if (!Reader.ReadU16(Count) || !Reader.ReadU16(OutAccess.WireBucketCount) ||
			(OutAccess.WireBucketCount == 0 && Count != 0) || Count > Reader.GetRemaining() / 12u)
		{
			return false;
		}

		std::unordered_set<uint32_t> GuestIds;
		OutAccess.Guests.reserve(Count);
		for (uint16_t Index = 0; Index < Count; ++Index)
		{
			FHouseGuest& Guest = OutAccess.Guests.emplace_back();
			if (!Reader.ReadU32(Guest.ObjectId) || !Reader.ReadI32(Guest.StoragePermission) ||
				!ReadPackedText(Reader, Guest.Name) || !GuestIds.insert(Guest.ObjectId).second)
			{
				return false;
			}
		}
		return true;
	}

	static bool ReadHouseAccess(FByteReader& Reader, FHouseAccessRestrictions& OutAccess)
	{
		Reader.ReadU32(OutAccess.WireHeader);
		const bool bVersioned = (OutAccess.WireHeader >> 16u) != 0;
		if (bVersioned)
		{
			Reader.ReadU32(OutAccess.Bitmask);
			Reader.ReadU32(OutAccess.MonarchId);
		}
		else
		{
			OutAccess.Bitmask = OutAccess.WireHeader != 0 ? 1u : 0u;
		}
		if (!ReadHouseGuests(Reader, OutAccess))
		{
			return false;
		}
		if (OutAccess.WireHeader >= 0x10000002u)
		{
			uint32_t Count = 0;
			if (!Reader.ReadU32(Count) || Count > Reader.GetRemaining() / sizeof(uint32_t))
			{
				return false;
			}
			OutAccess.RoommateIds.resize(Count);
			for (uint32_t& Id : OutAccess.RoommateIds)
			{
				Reader.ReadU32(Id);
			}
		}
		return !bVersioned || Reader.AlignToFour();
	}

	static bool ReadHouseCell(FByteReader& Reader, uint32_t& OutCell)
	{
		return Reader.ReadU32(OutCell);
	}

	static bool ReadAvailableHouses(FByteReader& Reader, FAvailableHouses& OutHouses)
	{
		uint32_t HouseType = 0;
		if (!Reader.ReadU32(HouseType) ||
			!ReadPackableList(Reader, sizeof(uint32_t), ReadHouseCell, OutHouses.Cells) ||
			!Reader.ReadI32(OutHouses.Total))
		{
			return false;
		}
		OutHouses.HouseType = static_cast<EAvailableHouseType>(HouseType);
		return true;
	}

	static bool ReadHousingPayload(FByteReader& Reader, FHousingEvent& OutEvent)
	{
		switch (OutEvent.Type)
		{
		case EHousingEventType::HouseProfile:
			return ReadHouseProfile(Reader, OutEvent.Payload.emplace<FHouseProfile>());
		case EHousingEventType::HouseData:
			return ReadHouseData(Reader, OutEvent.Payload.emplace<FHouseData>());
		case EHousingEventType::HouseStatus:
			return Reader.ReadU32(OutEvent.Payload.emplace<FHouseStatus>().WireStatus);
		case EHousingEventType::UpdateRentTime:
			return Reader.ReadI32(OutEvent.Payload.emplace<FHouseRentTime>().RentTime);
		case EHousingEventType::UpdateRentPayment:
			return ReadHousePaymentList(Reader, OutEvent.Payload.emplace<FHouseRentPayment>().Rent);
		case EHousingEventType::UpdateRestrictions:
		{
			FHouseObjectRestrictions& Update = OutEvent.Payload.emplace<FHouseObjectRestrictions>();
			return Reader.ReadU8(Update.Timestamp) && Reader.ReadU32(Update.ObjectId) &&
				ReadRestrictions(Reader, Update.Restrictions);
		}
		case EHousingEventType::UpdateHouseAccessRestrictions:
			return ReadHouseAccess(Reader, OutEvent.Payload.emplace<FHouseAccessRestrictions>());
		case EHousingEventType::HouseTransaction:
			return Reader.ReadU32(OutEvent.Payload.emplace<FHouseTransaction>().WireTransaction);
		case EHousingEventType::AvailableHouses:
			return ReadAvailableHouses(Reader, OutEvent.Payload.emplace<FAvailableHouses>());
		default:
			return false;
		}
	}

	bool DecodeHousingEvent(const uint8_t* Message, size_t Size, FHousingEvent& OutEvent)
	{
		OutEvent = {};
		FHousingEvent Event{};
		if (!DecodeGameEventEnvelope(Message, Size, Event.Envelope))
		{
			return false;
		}

		constexpr size_t PayloadOffset = 16u;
		FByteReader Reader(Message + PayloadOffset, Size - PayloadOffset);
		Event.Type = static_cast<EHousingEventType>(Event.Envelope.EventType);
		if (!ReadHousingPayload(Reader, Event))
		{
			return false;
		}
		OutEvent = std::move(Event);
		return true;
	}

	static void AppendHouseCoordinate(std::string& Text, int32_t GlobalCell, char Positive, char Negative)
	{
		constexpr int32_t CoordinateOrigin = 1024;
		const int32_t Tenths = std::abs(GlobalCell - CoordinateOrigin + 5);
		Text += std::to_string(Tenths / 10);
		Text += '.';
		Text += static_cast<char>('0' + Tenths % 10);
		Text += GlobalCell < CoordinateOrigin ? Negative : Positive;
	}

	std::string FormatAvailableHouses(const FAvailableHouses& Houses)
	{
		const char* Type = "houses";
		switch (Houses.HouseType)
		{
		case EAvailableHouseType::Cottage: Type = "cottages"; break;
		case EAvailableHouseType::Villa: Type = "villas"; break;
		case EAvailableHouseType::Mansion: Type = "mansions"; break;
		case EAvailableHouseType::Apartment: Type = "apartments"; break;
		}
		std::string Text = "There are " + std::to_string(Houses.Total) + " " + Type + " available.";
		if (Houses.HouseType == EAvailableHouseType::Apartment)
		{
			return Text;
		}

		constexpr size_t MaxLocations = 400;
		const size_t Count = std::min(MaxLocations, Houses.Cells.size());
		for (size_t Index = 0; Index < Count; ++Index)
		{
			const uint32_t CellId = Houses.Cells[Index];
			const uint32_t IndexInBlock = CellId & 0xFFFFu;
			if (!IndexInBlock || IndexInBlock > 64u)
			{
				continue;
			}
			const int32_t EastCell = ((CellId >> 24u) & 0xFFu) * 8u + (IndexInBlock - 1u) / 8u;
			const int32_t NorthCell = ((CellId >> 16u) & 0xFFu) * 8u + (IndexInBlock - 1u) % 8u;
			Text += "\n     ";
			AppendHouseCoordinate(Text, NorthCell, 'N', 'S');
			Text += ", ";
			AppendHouseCoordinate(Text, EastCell, 'E', 'W');
		}
		if (Houses.Total > static_cast<int32_t>(MaxLocations))
		{
			Text += "\nShowing up to 400 locations.";
		}
		return Text;
	}
}
