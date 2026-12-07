#include "AcCore/AcHousingActions.h"

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <vector>

using AcCore::DecodeHousingAction;
using AcCore::EHousingActionType;
using AcCore::EncodeAbandonHouse;
using AcCore::EncodeHousingManagement;
using AcCore::EncodeQueryHouse;
using AcCore::EncodeQueryLord;
using AcCore::EncodeRequestFullGuestList;
using AcCore::EncodeSetOpenHouseStatus;
using AcCore::FHousingAction;

static void AssertCleared(const FHousingAction& Action)
{
	assert(Action.Envelope.Sequence == 0);
	assert(Action.Envelope.ActionType == 0);
	assert(Action.Value == 0);
	assert(Action.MarkerId == 0);
	assert(Action.PaymentItems.empty());
	assert(Action.Name.empty());
}

template <size_t Size>
static void CheckAction(const std::array<uint8_t, Size>& Wire, EHousingActionType Type,
	int32_t Value = 0, uint32_t MarkerId = 0, std::string_view Name = {})
{
	FHousingAction Action{};
	assert(DecodeHousingAction(Wire.data(), Wire.size(), Action));
	assert(Action.Envelope.Sequence == 0x89ABCDEFu);
	assert(Action.Envelope.ActionType == static_cast<uint32_t>(Type));
	assert(Action.Value == Value);
	assert(Action.MarkerId == MarkerId);
	assert(Action.Name == Name);

	for (size_t Prefix = 0; Prefix < Wire.size(); ++Prefix)
	{
		Action = {{1, 2}, 3, 4, {}, "stale"};
		assert(!DecodeHousingAction(Wire.data(), Prefix, Action));
		AssertCleared(Action);
	}
}

int main()
{
	constexpr uint32_t Sequence = 0x89ABCDEFu;
	const std::array<uint8_t, 12> QueryHouse = {
		0xB1, 0xF7, 0, 0, 0xEF, 0xCD, 0xAB, 0x89, 0x1E, 0x02, 0, 0};
	const std::array<uint8_t, 12> AbandonHouse = {
		0xB1, 0xF7, 0, 0, 0xEF, 0xCD, 0xAB, 0x89, 0x1F, 0x02, 0, 0};
	const std::array<uint8_t, 12> GuestList = {
		0xB1, 0xF7, 0, 0, 0xEF, 0xCD, 0xAB, 0x89, 0x4D, 0x02, 0, 0};
	const std::array<uint8_t, 16> OpenStatus = {
		0xB1, 0xF7, 0, 0, 0xEF, 0xCD, 0xAB, 0x89, 0x47, 0x02, 0, 0, 0xFE, 0xFF, 0xFF, 0xFF};
	const std::array<uint8_t, 16> QueryLord = {
		0xB1, 0xF7, 0, 0, 0xEF, 0xCD, 0xAB, 0x89, 0x58, 0x02, 0, 0, 0x78, 0x56, 0x34, 0x92};

	CheckAction(QueryHouse, EHousingActionType::QueryHouse);
	CheckAction(AbandonHouse, EHousingActionType::AbandonHouse);
	CheckAction(GuestList, EHousingActionType::RequestFullGuestList);
	CheckAction(OpenStatus, EHousingActionType::SetOpenHouseStatus, -2);
	CheckAction(QueryLord, EHousingActionType::QueryLord, 0, 0x92345678u);
	assert(EncodeQueryHouse(Sequence) == QueryHouse);
	assert(EncodeAbandonHouse(Sequence) == AbandonHouse);
	assert(EncodeRequestFullGuestList(Sequence) == GuestList);
	assert(EncodeSetOpenHouseStatus(Sequence, -2) == OpenStatus);
	assert(EncodeQueryLord(Sequence, 0x92345678u) == QueryLord);

	const std::array<uint8_t, 12> RecallMansion = {
		0xB1, 0xF7, 0, 0, 0xEF, 0xCD, 0xAB, 0x89, 0x78, 0x02, 0, 0};
	const std::array<uint8_t, 16> HookVisibility = {
		0xB1, 0xF7, 0, 0, 0xEF, 0xCD, 0xAB, 0x89, 0x66, 0x02, 0, 0, 1, 0, 0, 0};
	constexpr std::string_view GuestName = "A\xe9z";
	const std::array<uint8_t, 20> AddGuest = {
		0xB1, 0xF7, 0, 0, 0xEF, 0xCD, 0xAB, 0x89, 0x45, 0x02, 0, 0, 3, 0, 'A', 0xE9, 'z', 0, 0, 0};
	const std::array<uint8_t, 24> GuestStorage = {
		0xB1, 0xF7, 0, 0, 0xEF, 0xCD, 0xAB, 0x89, 0x49, 0x02, 0, 0, 3, 0, 'A', 0xE9, 'z', 0, 0, 0,
		1, 0, 0, 0};
	CheckAction(RecallMansion, EHousingActionType::RecallMansion);
	CheckAction(HookVisibility, EHousingActionType::SetHooksVisible, 1);
	CheckAction(AddGuest, EHousingActionType::AddGuest, 0, 0, GuestName);
	CheckAction(GuestStorage, EHousingActionType::SetGuestStorage, 1, 0, GuestName);
	assert(EncodeHousingManagement(Sequence, EHousingActionType::RecallMansion) ==
		std::vector<uint8_t>(RecallMansion.begin(), RecallMansion.end()));
	assert(EncodeHousingManagement(Sequence, EHousingActionType::SetHooksVisible, 1) ==
		std::vector<uint8_t>(HookVisibility.begin(), HookVisibility.end()));
	assert(EncodeHousingManagement(Sequence, EHousingActionType::AddGuest, 0, GuestName) ==
		std::vector<uint8_t>(AddGuest.begin(), AddGuest.end()));
	assert(EncodeHousingManagement(Sequence, EHousingActionType::SetGuestStorage, 1, GuestName) ==
		std::vector<uint8_t>(GuestStorage.begin(), GuestStorage.end()));
	assert(EncodeHousingManagement(Sequence, EHousingActionType::BuyHouse).empty());

	constexpr uint32_t Marker = 0x79000008u;
	const std::array<uint32_t, 2> Items{0x80001122u, 0x80000033u};
	const std::vector<uint8_t> Buy{
		0xB1, 0xF7, 0, 0, 0xEF, 0xCD, 0xAB, 0x89, 0x1C, 0x02, 0, 0, 8, 0, 0, 0x79,
		2, 0, 0, 0, 0x22, 0x11, 0, 0x80, 0x33, 0, 0, 0x80};
	std::vector<uint8_t> Rent = Buy;
	Rent[8] = 0x21;
	assert(AcCore::EncodeHousePayment(Sequence, EHousingActionType::BuyHouse, Marker, Items.data(), 2) == Buy);
	assert(AcCore::EncodeHousePayment(Sequence, EHousingActionType::RentHouse, Marker, Items.data(), 2) == Rent);
	for (const std::vector<uint8_t>& Wire : {Buy, Rent})
	{
		FHousingAction Payment{};
		assert(DecodeHousingAction(Wire.data(), Wire.size(), Payment));
		assert(Payment.Envelope.Sequence == Sequence && Payment.Envelope.ActionType == 0x200u + Wire[8]);
		assert(Payment.MarkerId == Marker);
		assert(Payment.PaymentItems == std::vector<uint32_t>(Items.begin(), Items.end()));
		for (size_t Prefix = 0; Prefix < Wire.size(); ++Prefix)
		{
			assert(!DecodeHousingAction(Wire.data(), Prefix, Payment));
			AssertCleared(Payment);
		}
	}

	const std::array<uint8_t, 17> WithTrailingByte = {
		0xB1, 0xF7, 0, 0, 0xEF, 0xCD, 0xAB, 0x89, 0x47, 0x02, 0, 0, 1, 0, 0, 0, 0xCC};
	FHousingAction Action = {{1, 2}, 3, 4, {}, "stale"};
	assert(DecodeHousingAction(WithTrailingByte.data(), WithTrailingByte.size(), Action));
	assert(Action.Value == 1);
	assert(Action.MarkerId == 0);

	std::array<uint8_t, 16> WrongType = OpenStatus;
	WrongType[0] = 0xB0;
	assert(!DecodeHousingAction(WrongType.data(), WrongType.size(), Action));
	AssertCleared(Action);

	WrongType = OpenStatus;
	WrongType[8] = 0x48;
	Action = {{1, 2}, 3, 4, {}, "stale"};
	assert(!DecodeHousingAction(WrongType.data(), WrongType.size(), Action));
	AssertCleared(Action);

	// #5904: Add All Named Storage is an empty 12-byte action, as retail's builder writes it.
	const std::vector<uint8_t> AddAll = EncodeHousingManagement(0x89ABCDEFu, EHousingActionType::AddAllStorage);
	assert((AddAll == std::vector<uint8_t>{0xB1, 0xF7, 0, 0, 0xEF, 0xCD, 0xAB, 0x89, 0x5C, 0x02, 0, 0}));
	assert(DecodeHousingAction(AddAll.data(), AddAll.size(), Action) &&
		Action.Envelope.ActionType == 0x025Cu && Action.Name.empty());

	// Stock `@house storage`: the verb without case, the joined name, `-all`, and the two local notices.
	using AcCore::EHouseCommandNotice;
	using AcCore::ParseHouseStorageCommand;
	AcCore::FHouseCommand Command = ParseHouseStorageCommand("ADD -All");
	assert(Command.Type == EHousingActionType::AddAllStorage && Command.Name.empty() &&
		Command.Notice == EHouseCommandNotice::None);
	assert(ParseHouseStorageCommand("remove -all").Type == EHousingActionType::RemoveAllStorage);
	assert(ParseHouseStorageCommand("remove_all").Type == EHousingActionType::RemoveAllStorage);
	Command = ParseHouseStorageCommand(" add  Some   Guest ");
	assert(Command.Type == EHousingActionType::SetGuestStorage && Command.Value == 1 && Command.Name == "Some Guest");
	Command = ParseHouseStorageCommand("remove Guest");
	assert(Command.Type == EHousingActionType::SetGuestStorage && Command.Value == 0 && Command.Name == "Guest");
	assert(ParseHouseStorageCommand("show").Type == EHousingActionType::RequestFullGuestList);
	assert(ParseHouseStorageCommand("List").Type == EHousingActionType::RequestFullGuestList);
	Command = ParseHouseStorageCommand("add_allegiance");
	assert(Command.Type == EHousingActionType::SetAllegianceStorage && Command.Value == 1);
	Command = ParseHouseStorageCommand("remove_allegiance");
	assert(Command.Type == EHousingActionType::SetAllegianceStorage && Command.Value == 0);
	assert(ParseHouseStorageCommand("add").Notice == EHouseCommandNotice::NameRequired);
	assert(ParseHouseStorageCommand("grant x").Notice == EHouseCommandNotice::Usage);
	assert(ParseHouseStorageCommand("").Notice == EHouseCommandNotice::Usage);

	using AcCore::ParseHouseGuestCommand;
	Command = ParseHouseGuestCommand("ADD Some   Guest");
	assert(Command.Type == EHousingActionType::AddGuest && Command.Name == "Some Guest");
	Command = ParseHouseGuestCommand("remove -all");
	assert(Command.Type == EHousingActionType::RemoveGuest && Command.Name == "-all");
	assert(ParseHouseGuestCommand("remove_all").Type == EHousingActionType::RemoveAllGuests);
	assert(ParseHouseGuestCommand("show").Type == EHousingActionType::RequestFullGuestList);
	Command = ParseHouseGuestCommand("add_allegiance");
	assert(Command.Type == EHousingActionType::SetAllegianceGuest && Command.Value == 1);
	Command = ParseHouseGuestCommand("remove_allegiance");
	assert(Command.Type == EHousingActionType::SetAllegianceGuest && Command.Value == 0);
	assert(ParseHouseGuestCommand("remove").Notice == EHouseCommandNotice::GuestNameRequired);
}
