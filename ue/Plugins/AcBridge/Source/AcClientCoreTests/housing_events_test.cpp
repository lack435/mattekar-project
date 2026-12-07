#include "AcCore/AcHousingEvents.h"
#include "AcCore/AcHousingActions.h"
#include "AcCore/AcInboundMessages.h"

#include <algorithm>
#include <cassert>
#include <initializer_list>
#include <string_view>

using AcCore::DecodeHousingEvent;
using AcCore::EHousingEventType;
using AcCore::FHousingEvent;
using FBytes = std::vector<uint8_t>;

static void AppendWords(FBytes& Bytes, std::initializer_list<uint32_t> Words)
{
	for (const uint32_t Word : Words)
	{
		for (unsigned Shift = 0; Shift != 32; Shift += 8)
		{
			Bytes.push_back(static_cast<uint8_t>(Word >> Shift));
		}
	}
}

static FBytes Event(EHousingEventType Type, std::initializer_list<uint32_t> Words = {})
{
	FBytes Bytes;
	AppendWords(Bytes, {0xF7B0u, 0x50000020u, 19u, static_cast<uint32_t>(Type)});
	AppendWords(Bytes, Words);
	return Bytes;
}

static void AppendText(FBytes& Bytes, std::string_view Text, bool bExtended = false)
{
	if (bExtended)
	{
		Bytes.insert(Bytes.end(), {0xFF, 0xFF});
		AppendWords(Bytes, {static_cast<uint32_t>(Text.size())});
	}
	else
	{
		Bytes.insert(Bytes.end(), {static_cast<uint8_t>(Text.size()), 0});
	}
	Bytes.insert(Bytes.end(), Text.begin(), Text.end());
	while (Bytes.size() % 4 != 0)
	{
		Bytes.push_back(0xED);
	}
}

static void AppendPayments(FBytes& Bytes)
{
	AppendWords(Bytes, {2, 400, 13, 273});
	AppendText(Bytes, "note");
	AppendText(Bytes, "notes");
	AppendWords(Bytes, {2, 0, 7});
	AppendText(Bytes, "token");
	AppendText(Bytes, "");
}

static void CheckCleared(const FHousingEvent& Value)
{
	assert(Value.Type == EHousingEventType::None && Value.Envelope.EventType == 0);
	assert(std::holds_alternative<std::monostate>(Value.Payload));
}

static FHousingEvent CheckEvent(FBytes Bytes, EHousingEventType Type)
{
	FHousingEvent Value{};
	const size_t CompleteSize = Bytes.size();
	assert(DecodeHousingEvent(Bytes.data(), CompleteSize, Value));
	for (size_t Size = 0; Size < CompleteSize; ++Size)
	{
		FHousingEvent Truncated = Value;
		assert(!DecodeHousingEvent(Bytes.data(), Size, Truncated));
		CheckCleared(Truncated);
	}
	Bytes.push_back(0xC1);
	assert(DecodeHousingEvent(Bytes.data(), Bytes.size(), Value));
	assert(Value.Type == Type && Value.Envelope.EventType == static_cast<uint32_t>(Type));
	assert(Value.Envelope.ObjectId == 0x50000020u && Value.Envelope.Sequence == 19u);

	AcCore::FInboundMessage Inbound{};
	assert(AcCore::DecodeInboundMessage(Bytes.data(), Bytes.size(), Inbound) == AcCore::EInboundDecode::Decoded);
	assert(Inbound.Name && Inbound.Type.Event == static_cast<uint32_t>(Type));
	assert(Inbound.ObjectId == Value.Envelope.ObjectId);
	assert(AcCore::DecodeInboundMessage(Bytes.data(), CompleteSize - 1, Inbound) == AcCore::EInboundDecode::Malformed);
	return Value;
}

static void CheckPayments(const std::vector<AcCore::FHousePayment>& Payments)
{
	assert(Payments.size() == 2);
	assert(Payments[0].Required == 400 && Payments[0].Paid == 13 && Payments[0].WeenieClassId == 273);
	assert(Payments[0].SingularName == "note" && Payments[0].PluralName == "notes");
	assert(Payments[1].Required == 2 && Payments[1].Paid == 0 && Payments[1].WeenieClassId == 7);
	assert(Payments[1].SingularName == "token" && Payments[1].PluralName.empty());
}

static void CheckOwnership()
{
	const auto NoHouse = CheckEvent(Event(EHousingEventType::HouseStatus, {0}), EHousingEventType::HouseStatus);
	assert(std::get<AcCore::FHouseStatus>(NoHouse.Payload).WireStatus == 0);
	const auto Status = CheckEvent(Event(EHousingEventType::HouseStatus, {0x87654321u}), EHousingEventType::HouseStatus);
	assert(std::get<AcCore::FHouseStatus>(Status.Payload).WireStatus == 0x87654321u);
	const auto Transaction = CheckEvent(Event(EHousingEventType::HouseTransaction, {41}), EHousingEventType::HouseTransaction);
	assert(std::get<AcCore::FHouseTransaction>(Transaction.Payload).WireTransaction == 41u);

	FBytes Bytes = Event(EHousingEventType::HouseData, {21, 0xFFFFFF00u, 4, 0xFFFFFFFDu, 0});
	AppendPayments(Bytes);
	AppendWords(Bytes, {0xABCD0102u, 0x3F800000u, 0xC0000000u, 0x40400000u,
		0x3F000000u, 0xBF000000u, 0x3F000000u, 0xBF000000u});
	const auto Owned = CheckEvent(Bytes, EHousingEventType::HouseData);
	const auto& Data = std::get<AcCore::FHouseData>(Owned.Payload);
	assert(Data.PurchaseTime == 21 && Data.RentTime == -256 && Data.HouseType == 4u);
	assert(Data.MaintenanceFree == -3 && Data.Purchase.empty());
	CheckPayments(Data.Rent);
	assert(Data.Position.CellId == 0xABCD0102u);
	assert(Data.Position.Origin.X == 1.0f && Data.Position.Origin.Y == -2.0f && Data.Position.Origin.Z == 3.0f);
	assert(Data.Position.Rotation.W == 0.5f && Data.Position.Rotation.X == -0.5f &&
		Data.Position.Rotation.Y == 0.5f && Data.Position.Rotation.Z == -0.5f);
}

static void CheckProfileAndRent()
{
	FBytes Bytes = Event(EHousingEventType::HouseProfile,
		{1, 2, 3, 5, 7, 0xFFFFFFFFu, 11, 13, 17, 19});
	AppendText(Bytes, std::string_view("Owner\0", 6), true);
	AppendPayments(Bytes);
	AppendWords(Bytes, {0xFFFFFFFFu});
	const auto ProfileEvent = CheckEvent(Bytes, EHousingEventType::HouseProfile);
	const auto& Profile = std::get<AcCore::FHouseProfile>(ProfileEvent.Payload);
	assert(Profile.MarkerId == 1 && Profile.PropertyId == 2 && Profile.OwnerId == 3 && Profile.Bitmask == 5);
	assert(Profile.MinimumLevel == 7 && Profile.MaximumLevel == -1 && Profile.MinimumAllegianceRank == 11 &&
		Profile.MaximumAllegianceRank == 13 && Profile.MaintenanceFree == 17 && Profile.HouseType == 19);
	assert(Profile.OwnerName == "Owner" && Profile.Rent.empty());
	CheckPayments(Profile.Purchase);

	const auto RentTime = CheckEvent(Event(EHousingEventType::UpdateRentTime, {0xFFFFFFFFu}), EHousingEventType::UpdateRentTime);
	assert(std::get<AcCore::FHouseRentTime>(RentTime.Payload).RentTime == -1);
	Bytes = Event(EHousingEventType::UpdateRentPayment);
	AppendPayments(Bytes);
	const auto RentPayment = CheckEvent(Bytes, EHousingEventType::UpdateRentPayment);
	CheckPayments(std::get<AcCore::FHouseRentPayment>(RentPayment.Payload).Rent);
}

static void CheckAccess()
{
	const auto Type = EHousingEventType::UpdateHouseAccessRestrictions;
	FBytes Bytes = Event(Type, {0x10000002u, 0x80000007u, 31, 0x00800002u, 41, 0xFFFFFFFFu});
	AppendText(Bytes, "Guest");
	const size_t SecondGuestOffset = Bytes.size();
	AppendWords(Bytes, {42, 0});
	AppendText(Bytes, "Other");
	AppendWords(Bytes, {2, 71, 72});
	const auto AccessEvent = CheckEvent(Bytes, Type);
	const auto& Access = std::get<AcCore::FHouseAccessRestrictions>(AccessEvent.Payload);
	assert(Access.WireHeader == 0x10000002u && Access.WireBucketCount == 128);
	assert(Access.Bitmask == 0x80000007u && Access.MonarchId == 31);
	assert(Access.Guests.size() == 2 && Access.Guests[0].ObjectId == 41 &&
		Access.Guests[0].StoragePermission == -1 && Access.Guests[0].Name == "Guest");
	assert(Access.Guests[1].ObjectId == 42 && Access.Guests[1].StoragePermission == 0 &&
		Access.Guests[1].Name == "Other");
	assert((Access.RoommateIds == std::vector<uint32_t>{71, 72}));

	const auto Old = CheckEvent(Event(Type, {7, 0}), Type);
	const auto& OldAccess = std::get<AcCore::FHouseAccessRestrictions>(Old.Payload);
	assert(OldAccess.WireHeader == 7 && OldAccess.Bitmask == 1 && OldAccess.MonarchId == 0 &&
		OldAccess.WireBucketCount == 0 && OldAccess.Guests.empty() && OldAccess.RoommateIds.empty());
	const auto BeforeRoommates = CheckEvent(Event(Type, {0x10000001u, 4, 33, 0}), Type);
	const auto& Before = std::get<AcCore::FHouseAccessRestrictions>(BeforeRoommates.Payload);
	assert(Before.RoommateIds.empty() && Before.Bitmask == 4 && Before.MonarchId == 33);

	FHousingEvent Invalid = AccessEvent;
	Bytes[SecondGuestOffset] = 41;
	assert(!DecodeHousingEvent(Bytes.data(), Bytes.size(), Invalid));
	CheckCleared(Invalid);
	Bytes = Event(Type, {0, 1, 42, 0, 0});
	assert(!DecodeHousingEvent(Bytes.data(), Bytes.size(), Invalid));
}

static void CheckObjectRestrictions()
{
	const auto Type = EHousingEventType::UpdateRestrictions;
	FBytes Bytes = Event(Type);
	Bytes.push_back(0x93);
	AppendWords(Bytes, {0x76543210u, 0x10000001u, 6, 81, 0x01000001u, 82, 1});
	const auto Update = CheckEvent(Bytes, Type);
	const auto& Object = std::get<AcCore::FHouseObjectRestrictions>(Update.Payload);
	assert(Object.Timestamp == 0x93 && Object.ObjectId == 0x76543210u);
	assert(Object.Restrictions.WireHeader == 0x10000001u && Object.Restrictions.WireBucketSelector == 1);
	assert(Object.Restrictions.Bitmask == 6 && Object.Restrictions.MonarchId == 81);
	assert(Object.Restrictions.Entries.size() == 1 && Object.Restrictions.Entries[0].ObjectId == 82 &&
		Object.Restrictions.Entries[0].Value == 1);
	assert(Object.Restrictions.WireEntries.size() == 1);

	FHousingEvent Unrelated = Update;
	Bytes[0] = 0xB1;
	assert(!DecodeHousingEvent(Bytes.data(), Bytes.size(), Unrelated));
	CheckCleared(Unrelated);
	Bytes = Event(EHousingEventType::None, {0});
	assert(!DecodeHousingEvent(Bytes.data(), Bytes.size(), Unrelated));
	CheckCleared(Unrelated);
}

static void CheckAvailableHouses()
{
	constexpr auto Type = EHousingEventType::AvailableHouses;
	const auto EventWithCells = CheckEvent(Event(Type, {1, 2, 0x50890002u, 0x91340009u, 501}), Type);
	const AcCore::FAvailableHouses& Cottages = std::get<AcCore::FAvailableHouses>(EventWithCells.Payload);
	assert(Cottages.HouseType == AcCore::EAvailableHouseType::Cottage && Cottages.Total == 501);
	assert((Cottages.Cells == std::vector<uint32_t>{0x50890002u, 0x91340009u}));
	assert(AcCore::FormatAvailableHouses(Cottages) ==
		"There are 501 cottages available.\n     7.8N, 37.9W\n     60.3S, 14.2E\nShowing up to 400 locations.");

	const auto Empty = CheckEvent(Event(Type, {2, 0xFFFFFFFFu, 0}), Type);
	assert(AcCore::FormatAvailableHouses(std::get<AcCore::FAvailableHouses>(Empty.Payload)) ==
		"There are 0 villas available.");
	const auto Interior = CheckEvent(Event(Type, {4, 1, 0x92120102u, 23}), Type);
	assert(AcCore::FormatAvailableHouses(std::get<AcCore::FAvailableHouses>(Interior.Payload)) ==
		"There are 23 apartments available.");

	AcCore::FAvailableHouses Large = Cottages;
	Large.Cells.resize(401, 0x50890002u);
	const std::string Display = AcCore::FormatAvailableHouses(Large);
	assert(std::count(Display.begin(), Display.end(), '\n') == 401);

	const auto Request = AcCore::EncodeListAvailableHouses(19, AcCore::EAvailableHouseType::Apartment);
	const FBytes Expected{0xB1, 0xF7, 0, 0, 19, 0, 0, 0, 0x70, 2, 0, 0, 4, 0, 0, 0};
	assert(std::equal(Request.begin(), Request.end(), Expected.begin(), Expected.end()));
	AcCore::FHousingAction Decoded;
	assert(AcCore::DecodeHousingAction(Request.data(), Request.size(), Decoded));
	assert(Decoded.AvailableHouseType == AcCore::EAvailableHouseType::Apartment);
}

int main()
{
	CheckOwnership();
	CheckProfileAndRent();
	CheckAccess();
	CheckObjectRestrictions();
	CheckAvailableHouses();
}
