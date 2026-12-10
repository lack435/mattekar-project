#include "AcCore/AcVendorTradeGameplay.h"
#include "AcCore/AcShadowState.h"

#include <cassert>
#include <initializer_list>

static AcCore::FInboundMessage ApplyMessage(AcCore::FShadowState& World, std::initializer_list<uint32_t> Words)
{
	std::vector<uint8_t> Bytes;
	for (const uint32_t Word : Words)
	{
		for (uint32_t Shift = 0; Shift < 32; Shift += 8)
		{
			Bytes.push_back(static_cast<uint8_t>(Word >> Shift));
		}
	}
	AcCore::FInboundMessage Message;
	assert(World.Consume(Bytes.data(), Bytes.size(), Message) == AcCore::EInboundDecode::Decoded);
	return Message;
}

static void CheckTradeOffer()
{
	constexpr uint32_t Player = 0x50001234;
	constexpr uint32_t Partner = 0x50004321;
	constexpr uint32_t FirstItem = 0x80000072;
	constexpr uint32_t SecondItem = 0x80000041;
	constexpr uint32_t Pack = 0x80000050;
	constexpr uint32_t PackItem = 0x80000051;
	AcCore::FShadowState World;
	const auto Apply = [&World](std::initializer_list<uint32_t> Words)
	{
		return std::get<AcCore::FInventoryEvent>(ApplyMessage(World, Words).Payload);
	};
	using AcCore::ETradeIntent;
	using AcCore::ETradeRefusal;
	ApplyMessage(World, {0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 8});
	ApplyMessage(World, {0xF745, Partner, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 8});
	ApplyMessage(World, {0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
	assert(AcCore::PlanTradeAction(World, ETradeIntent::Open, Partner, 0, 4).Refusal == ETradeRefusal::None);
	assert(AcCore::PlanTradeAction(World, ETradeIntent::Open, Player, 0, 4).Refusal == ETradeRefusal::BadTarget);
	const auto Registered = Apply({0xF7B0, Player, 2, 0x01FD, Player, Partner, 0, 0x40080000});
	assert(AcCore::MatchTradeActionReply(World, ETradeIntent::Open, Partner, 0, Registered) == ETradeRefusal::None);
	const uint32_t Generation = World.GetTrade().Generation;
	assert(AcCore::PlanTradeAction(World, ETradeIntent::Accept, 0, Generation - 1, 4).Refusal == ETradeRefusal::Stale);
	ApplyMessage(World, {0xF745, Pack, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x200, 0});
	ApplyMessage(World, {0xF745, PackItem, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0});
	Apply({0xF7B0, Player, 3, 0x22, Pack, Player, 0, 1});
	Apply({0xF7B0, Player, 4, 0x22, PackItem, Pack, 0, 0});
	assert(AcCore::PlanTradeAction(World, ETradeIntent::Add, Pack, Generation, 4).Refusal == ETradeRefusal::ContainerNotEmpty);
	Apply({0xF7B0, Player, 5, 0x22, PackItem, Player, 0, 0});
	const auto AddPack = AcCore::PlanTradeAction(World, ETradeIntent::Add, Pack, Generation, 4);
	assert(std::get<AcCore::FTradeAddAction>(AddPack.Payload).Slot == 0);
	const auto PartnerAdded = Apply({0xF7B0, Player, 6, 0x0200, FirstItem, 2, 0});
	assert(!AcCore::MatchTradeActionReply(World, ETradeIntent::Add, Pack, Generation, PartnerAdded));
	Apply({0xF7B0, Player, 7, 0x0200, SecondItem, 2, 1});
	const auto Added = Apply({0xF7B0, Player, 8, 0x0200, Pack, 1, 0});
	assert(AcCore::MatchTradeActionReply(World, ETradeIntent::Add, Pack, Generation, Added) == ETradeRefusal::None);
	const auto AddItem = AcCore::PlanTradeAction(World, ETradeIntent::Add, PackItem, Generation, 4);
	assert(std::get<AcCore::FTradeAddAction>(AddItem.Payload).Slot == 1);
	const auto PartnerAccepted = Apply({0xF7B0, Player, 9, 0x0202, Partner});
	assert(!AcCore::MatchTradeActionReply(World, ETradeIntent::Accept, 0, Generation, PartnerAccepted));
	const auto Accept = AcCore::PlanTradeAction(World, ETradeIntent::Accept, 0, Generation, 4);
	const auto& Offer = std::get<AcCore::FTradeSnapshot>(Accept.Payload);
	assert(Offer.PartnerId == Partner && Offer.Stamp == 3.0 && Offer.WirePartnerAccepted == 1);
	assert(Offer.PartnerItems.at(0).ObjectId == FirstItem && Offer.PartnerItems.at(1).ObjectId == SecondItem);
	assert(Offer.SelfItems.at(0).ObjectId == Pack);
	const auto Failed = Apply({0xF7B0, Player, 10, 0x0207, PackItem, 42});
	assert(AcCore::MatchTradeActionReply(World, ETradeIntent::Add, PackItem, Generation, Failed) == ETradeRefusal::ServerRejected);
	assert(!AcCore::MatchTradeActionReply(World, ETradeIntent::Add, Pack, Generation, Failed));
	assert(!World.GetTrade().bPartnerAccepted);
	Apply({0xF7B0, Player, 11, 0x0201, FirstItem, 2});
	const auto AfterRemoval = AcCore::PlanTradeAction(World, ETradeIntent::Accept, 0, Generation, 4);
	assert(std::get<AcCore::FTradeSnapshot>(AfterRemoval.Payload).PartnerItems.at(0).ObjectId == SecondItem);

	Apply({0xF7B0, Player, 12, 0x0202, Player});
	Apply({0xF7B0, Player, 13, 0x0202, Partner});
	const auto Cleared = Apply({0xF7B0, Player, 14, 0x0208});
	assert(AcCore::MatchTradeActionReply(World, ETradeIntent::Accept, 0, Generation, Cleared) == ETradeRefusal::ServerRejected);
	assert(World.GetTrade().SelfItems.empty() && World.GetTrade().PartnerItems.empty());
	assert(!World.GetTrade().bAccepted && !World.GetTrade().bPartnerAccepted);
	assert(World.GetTrade().Generation == Generation && World.GetTrade().PartnerId == Partner);
	assert(AcCore::PlanTradeAction(World, ETradeIntent::Accept, 0, Generation, 4).Refusal == ETradeRefusal::EmptyOffer);

	const auto ReofferPack = AcCore::PlanTradeAction(World, ETradeIntent::Add, Pack, Generation, 4);
	assert(std::get<AcCore::FTradeAddAction>(ReofferPack.Payload).Slot == 0);
	Apply({0xF7B0, Player, 15, 0x0200, Pack, 1, 0});
	Apply({0xF7B0, Player, 16, 0x0200, SecondItem, 2, 0});
	const auto Retried = AcCore::PlanTradeAction(World, ETradeIntent::Accept, 0, Generation, 4);
	const auto& RetriedOffer = std::get<AcCore::FTradeSnapshot>(Retried.Payload);
	assert(RetriedOffer.SelfItems.at(0).ObjectId == Pack && RetriedOffer.PartnerItems.at(0).ObjectId == SecondItem);
}

static void CheckLiveVendorCurrency()
{
	constexpr uint32_t Player = 0x50001234;
	constexpr uint32_t Bag = 0x80000001;
	constexpr uint32_t FirstToken = 0x80000002;
	constexpr uint32_t SecondToken = 0x80000003;
	constexpr uint32_t UnownedToken = 0x80000004;
	constexpr uint32_t TokenClass = 12345;
	AcCore::FShadowState World;
	ApplyMessage(World, {0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
	ApplyMessage(World, {0xF745, Bag, 0x11, 0, 0, 0, 0, 0, 0, 0, 8, 0, 166, 0x200, 0, 0});
	ApplyMessage(World, {0xF7B0, Player, 2, 0x22, Bag, Player, 0, 0});
	const auto CreateToken = [&World, TokenClass](uint32_t Id, uint32_t Count)
	{
		ApplyMessage(World, {0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x3008, 0,
			TokenClass, 1, 0, Count, (10u << 16) | Count});
	};
	CreateToken(FirstToken, 3);
	CreateToken(SecondToken, 2);
	CreateToken(UnownedToken, 9);
	ApplyMessage(World, {0xF7B0, Player, 3, 0x22, FirstToken, Player, 0, 0});
	ApplyMessage(World, {0xF7B0, Player, 4, 0x22, SecondToken, Bag, 0, 0});
	AcCore::FVendorInfo Vendor;
	Vendor.CurrencyDataId = TokenClass;
	Vendor.CurrencyCount = 99; // Last vendor profile predates the inventory changes.
	assert(AcCore::GetVendorCurrency(World, Vendor) == 5);
	ApplyMessage(World, {0xF7B0, Player, 5, 0x197, 1, FirstToken, 1, 1});
	assert(AcCore::GetVendorCurrency(World, Vendor) == 3);
	ApplyMessage(World, {0x0024, SecondToken});
	assert(AcCore::GetVendorCurrency(World, Vendor) == 1);
	ApplyMessage(World, {0xF7B0, Player, 6, 0x22, SecondToken, Bag, 0, 0});
	assert(AcCore::GetVendorCurrency(World, Vendor) == 3);
	ApplyMessage(World, {0x0024, Bag});
	assert(AcCore::GetVendorCurrency(World, Vendor) == 1);
	ApplyMessage(World, {0x0024, FirstToken});
	assert(AcCore::GetVendorCurrency(World, Vendor) == 0);
}

static void CheckPyrealVendorCurrency()
{
	constexpr uint32_t Player = 0x50001234;
	constexpr uint32_t Vendor = 0x70001234;
	constexpr uint32_t Coins = 0x80000001;
	constexpr uint32_t Stock = 0x80000002;
	constexpr uint32_t Price = 20;
	AcCore::FShadowState World;
	ApplyMessage(World, {0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
	ApplyMessage(World, {0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x10, 8, 4});
	ApplyMessage(World, {0xF745, Vendor, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0});
	ApplyMessage(World, {0xF745, Coins, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x3008, 0, 273, 0x40000, 0, 5, (10u << 16) | 5});
	ApplyMessage(World, {0xF7B0, Player, 2, 0x22, Coins, Player, 0, 0});
	ApplyMessage(World, {0xF7B0, Player, 3, 0x62, Vendor, 1, 0, 25000, 1, 0x3F800000, 0x3F800000, 0, 0, 0, 1,
		0xFF000001, Stock, 8, 0, 308, 1, 0, Price});
	assert(World.GetVendor());
	const AcCore::FVendorInfo& Shop = *World.GetVendor();
	AcCore::FVendorOrder Order;
	Order.VendorId = Vendor;
	Order.CurrencyDataId = 0;
	Order.Items.emplace_back().ItemId = Stock;
	Order.Items.back().Amount = 1;
	assert(AcCore::GetVendorCurrency(World, Shop) == 5);
	assert(CheckVendorOrder(World, Order, Price, false) == AcCore::EVendorRefusal::InsufficientCurrency);

	const uint8_t BankBalance[]{0xCD, 0x02, 0, 0, 1, 20, 0, 0, 0, 50, 0, 0, 0};
	AcCore::FInboundMessage Message;
	assert(World.Consume(BankBalance, sizeof(BankBalance), Message) == AcCore::EInboundDecode::Decoded);
	assert(AcCore::GetVendorCurrency(World, Shop) == 50);
	assert(CheckVendorOrder(World, Order, Price, false) == AcCore::EVendorRefusal::None);
	AcCore::FVendorInfo TokenShop;
	TokenShop.CurrencyDataId = 12345;
	assert(AcCore::GetVendorCurrency(World, TokenShop) == 0);

	const uint8_t ZeroBalance[]{0xCD, 0x02, 0, 0, 2, 20, 0, 0, 0, 0, 0, 0, 0};
	assert(World.Consume(ZeroBalance, sizeof(ZeroBalance), Message) == AcCore::EInboundDecode::Decoded);
	assert(AcCore::GetVendorCurrency(World, Shop) == 0);
	assert(CheckVendorOrder(World, Order, Price, false) == AcCore::EVendorRefusal::InsufficientCurrency);
}

static void CheckWieldedVendorSale()
{
	constexpr uint32_t Player = 0x50001234;
	constexpr uint32_t Vendor = 0x70001234;
	constexpr uint32_t Item = 0x80004321;
	constexpr uint32_t AlternateCurrency = 12345;
	AcCore::FShadowState World;
	ApplyMessage(World, {0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
	ApplyMessage(World, {0xF745, Vendor, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0});
	ApplyMessage(World, {0xF745, Item, 0x11, 0, 0, 0, 0, 0, 0, 0, 8, 0, AlternateCurrency, 1, 0, 20});
	AcCore::FVendorInfo AlternateVendor;
	AlternateVendor.CurrencyDataId = AlternateCurrency;
	AlternateVendor.CurrencyCount = 3;
	assert(AcCore::CountOwnedVendorCurrency(World, AlternateCurrency) == 0);
	ApplyMessage(World, {0xF7B0, Player, 2, 0x23, Item, 1u << 20});
	assert(AcCore::CountOwnedVendorCurrency(World, AlternateCurrency) == 1);
	assert(AcCore::GetVendorCurrency(World, AlternateVendor) == 1);
	ApplyMessage(World, {0xF7B0, Player, 3, 0x62, Vendor, 1, 0, 25000, 1, 0x3F800000, 0x3F800000, 0, 0, 0, 0});
	assert(World.GetItems().at(Item).bWielded);
	AcCore::FVendorOrder Sale;
	Sale.VendorId = Vendor;
	Sale.Items.emplace_back().ItemId = Item;
	Sale.Items.back().Amount = 1;
	assert(CheckVendorOrder(World, Sale, 20, true) == AcCore::EVendorRefusal::None);
	Sale.Items.clear();
	assert(CheckVendorOrder(World, Sale, 0, true) == AcCore::EVendorRefusal::QuoteChanged);
	assert(CheckVendorOrder(World, Sale, 0, true, true) == AcCore::EVendorRefusal::None);
	assert(CheckVendorOrder(World, Sale, 20, true, true) == AcCore::EVendorRefusal::QuoteChanged);
	const auto EmptySell = AcCore::EncodeInventoryAction(7u, AcCore::EInventoryActionType::Sell, Sale);
	assert(EmptySell.size() == 20);
	AcCore::FInventoryAction Decoded;
	assert(AcCore::DecodeInventoryAction(EmptySell.data(), EmptySell.size(), Decoded));
	assert(std::get<AcCore::FVendorOrder>(Decoded.Payload).Items.empty());
	Sale.CurrencyDataId = 0; // Retail's default pyreal word is present even for an empty buy.
	assert(CheckVendorOrder(World, Sale, 0, false, true) == AcCore::EVendorRefusal::None);
	const auto EmptyBuy = AcCore::EncodeInventoryAction(8u, AcCore::EInventoryActionType::Buy, Sale);
	assert(EmptyBuy.size() == 24);
	assert(AcCore::DecodeInventoryAction(EmptyBuy.data(), EmptyBuy.size(), Decoded));
	assert(std::get<AcCore::FVendorOrder>(Decoded.Payload).CurrencyDataId == 0u);
	Sale.CurrencyDataId = 99;
	assert(CheckVendorOrder(World, Sale, 0, false, true) == AcCore::EVendorRefusal::QuoteChanged);
	Sale.CurrencyDataId = 0;
	Sale.Items.emplace_back().ItemId = Item;
	Sale.Items.back().Amount = 0;
	assert(AcCore::EncodeInventoryAction(9u, AcCore::EInventoryActionType::Buy, Sale).empty());
	Sale.Items.clear();
	Sale.VendorId = Vendor + 1;
	assert(CheckVendorOrder(World, Sale, 0, true, true) == AcCore::EVendorRefusal::Closed);
}

static void CheckDecalTradeAdd()
{
	constexpr uint32_t Player = 0x50001234;
	constexpr uint32_t Partner = 0x50004321;
	constexpr uint32_t Stack = 0x80000011;
	constexpr uint32_t Pack = 0x80000012;
	constexpr uint32_t Foreign = 0x80000013;
	AcCore::FShadowState World;
	ApplyMessage(World, {0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
	ApplyMessage(World, {0xF745, Stack, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x3008, 0, 258, 0x20, 0, 42, 0x00640006});
	ApplyMessage(World, {0xF7B0, Player, 2, 0x22, Stack, Player, 0, 0});
	const AcCore::FTradeDecision Closed = AcCore::PlanDecalTradeAdd(World, Stack);
	assert(Closed.Refusal == AcCore::ETradeRefusal::None);
	const auto Bytes = AcCore::EncodeInventoryAction(3, Closed.Type, Closed.Payload);
	AcCore::FInventoryAction Decoded;
	assert(Bytes.size() == 20 && AcCore::DecodeInventoryAction(Bytes.data(), Bytes.size(), Decoded));
	assert(Decoded.Type == AcCore::EInventoryActionType::AddToTrade);
	const auto& Raw = std::get<AcCore::FTradeAddAction>(Decoded.Payload);
	assert(Raw.ItemId == Stack && Raw.Slot == 0);
	assert(World.GetTrade().SelfItems.empty()); // Sending never predicts the server's offer.
	ApplyMessage(World, {0xF7B0, Player, 3, 0x01FD, Player, Partner, 0, 0x40080000});
	const uint32_t Generation = World.GetTrade().Generation;
	ApplyMessage(World, {0xF7B0, Player, 4, 0x0200, Stack, 1, 0});
	ApplyMessage(World, {0xF7B0, Player, 4, 0x0202, Player});
	ApplyMessage(World, {0xF7B0, Player, 4, 0x0202, Partner});
	assert(World.GetTrade().bAccepted && World.GetTrade().bPartnerAccepted);
	ApplyMessage(World, {0xF7B0, Player, 4, 0x0200, Stack, 1, 0});
	assert(World.GetTrade().SelfItems.size() == 1 && World.GetTrade().SelfItems.at(Stack) == 0);
	assert(!World.GetTrade().bAccepted && !World.GetTrade().bPartnerAccepted);
	assert(AcCore::PlanDecalTradeAdd(World, Stack).Refusal == AcCore::ETradeRefusal::None);
	assert(AcCore::PlanTradeAction(World, AcCore::ETradeIntent::Add, Stack, Generation, 4).Refusal ==
		AcCore::ETradeRefusal::AlreadyAdded);
	ApplyMessage(World, {0xF745, Pack, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 166, 0x200, 0});
	ApplyMessage(World, {0xF7B0, Player, 5, 0x22, Pack, Player, 0, 1});
	const auto Second = AcCore::PlanDecalTradeAdd(World, Pack);
	assert(Second.Refusal == AcCore::ETradeRefusal::None && std::get<AcCore::FTradeAddAction>(Second.Payload).Slot == 0);
	const auto Ordinary = AcCore::PlanTradeAction(World, AcCore::ETradeIntent::Add, Pack, Generation, 4);
	assert(Ordinary.Refusal == AcCore::ETradeRefusal::None && std::get<AcCore::FTradeAddAction>(Ordinary.Payload).Slot == 1);
	assert(AcCore::PlanDecalTradeAdd(World, 99).Refusal == AcCore::ETradeRefusal::BadTarget);
	ApplyMessage(World, {0xF745, Foreign, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 258, 0x20, 0});
	assert(AcCore::PlanDecalTradeAdd(World, Foreign).Refusal == AcCore::ETradeRefusal::NotCarried);
	ApplyMessage(World, {0xF7B0, Player, 6, 0x22, Stack, Pack, 0, 0});
	assert(AcCore::PlanDecalTradeAdd(World, Pack).Refusal == AcCore::ETradeRefusal::ContainerNotEmpty);
}

static void CheckDecalTradeOperations()
{
	constexpr uint32_t Player = 0x50001234;
	constexpr uint32_t Partner = 0x50004321;
	constexpr uint32_t Item = 0x80000011;
	using AcCore::ETradeIntent;
	using AcCore::ETradeRefusal;
	using AcCore::EInventoryActionType;
	AcCore::FShadowState World;
	assert(AcCore::PlanDecalTradeOperation(World, ETradeIntent::Accept).Refusal == ETradeRefusal::Unavailable);
	ApplyMessage(World, {0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
	const auto Closed = AcCore::PlanDecalTradeOperation(World, ETradeIntent::Accept);
	assert(Closed.Refusal == ETradeRefusal::None && Closed.Type == EInventoryActionType::AcceptTrade);
	const auto ClosedBytes = AcCore::EncodeInventoryAction(2, Closed.Type, Closed.Payload);
	AcCore::FInventoryAction Decoded;
	assert(ClosedBytes.size() == 48 && AcCore::DecodeInventoryAction(ClosedBytes.data(), ClosedBytes.size(), Decoded));
	const auto& ClosedSnapshot = std::get<AcCore::FTradeSnapshot>(Decoded.Payload);
	assert(ClosedSnapshot.PartnerId == 0 && ClosedSnapshot.Stamp == -1.0 && ClosedSnapshot.Status == 0);
	assert(ClosedSnapshot.WireInitiator == 0 && ClosedSnapshot.WireAccepted == 1 && ClosedSnapshot.WirePartnerAccepted == 0);
	assert(ClosedSnapshot.SelfItems.empty() && ClosedSnapshot.PartnerItems.empty());
	assert(!World.GetTrade().bAccepted);
	assert(AcCore::PlanTradeAction(World, ETradeIntent::Accept, 0, 0, 4).Refusal == ETradeRefusal::NotTrading);
	ApplyMessage(World, {0xF7B0, Player, 2, 0x01FD, Player, Partner, 0, 0x40080000});
	const uint32_t Generation = World.GetTrade().Generation;
	const auto Empty = AcCore::PlanDecalTradeOperation(World, ETradeIntent::Accept);
	assert(AcCore::EncodeInventoryAction(3, Empty.Type, Empty.Payload).size() == 48);
	assert(AcCore::PlanTradeAction(World, ETradeIntent::Accept, 0, Generation, 4).Refusal == ETradeRefusal::EmptyOffer);
	ApplyMessage(World, {0xF7B0, Player, 3, 0x0200, Item, 1, 0});
	const auto Offered = AcCore::PlanDecalTradeOperation(World, ETradeIntent::Accept);
	const auto Bytes = AcCore::EncodeInventoryAction(4, Offered.Type, Offered.Payload);
	assert(Bytes.size() == 56 && AcCore::DecodeInventoryAction(Bytes.data(), Bytes.size(), Decoded));
	const auto& Snapshot = std::get<AcCore::FTradeSnapshot>(Decoded.Payload);
	assert(Snapshot.PartnerId == Partner && Snapshot.Stamp == 3.0 && Snapshot.Status == 2);
	assert(Snapshot.WireInitiator == 1 && Snapshot.WireAccepted == 1 && Snapshot.WirePartnerAccepted == 0);
	assert(Snapshot.SelfItems.size() == 1 && Snapshot.SelfItems.front().ObjectId == Item && Snapshot.PartnerItems.empty());
	assert(!World.GetTrade().bAccepted); // The request never predicts the server's acceptance.
	for (const auto Intent : {ETradeIntent::Decline, ETradeIntent::Reset, ETradeIntent::Close})
	{
		const auto Action = AcCore::PlanDecalTradeOperation(World, Intent);
		const auto ActionBytes = AcCore::EncodeInventoryAction(5, Action.Type, Action.Payload);
		assert(Action.Refusal == ETradeRefusal::None && ActionBytes.size() == 12);
		assert(AcCore::DecodeInventoryAction(ActionBytes.data(), ActionBytes.size(), Decoded) && Decoded.Type == Action.Type);
	}
	assert(World.GetTrade().SelfItems.size() == 1);
	assert(AcCore::PlanDecalTradeOperation(World, ETradeIntent::Add).Refusal == ETradeRefusal::UnknownOperation);
}

int main()
{
	CheckDecalTradeOperations();
	CheckDecalTradeAdd();
	CheckTradeOffer();
	CheckLiveVendorCurrency();
	CheckPyrealVendorCurrency();
	CheckWieldedVendorSale();
	AcCore::FVendorInfo Vendor;
	Vendor.VendorId = 10021;
	Vendor.ItemTypes = 1;
	Vendor.MaximumValue = 25000;
	Vendor.BuyPriceMultiplier = 0.7f;
	Vendor.SellPriceMultiplier = 1.15f;
	AcCore::FPublicWeenieDesc Item;
	Item.ItemType = 1;
	Item.Value = 20;
	assert(AcCore::QuoteVendorItem(Vendor, Item, 10, 2, false) == 5);
	assert(AcCore::QuoteVendorItem(Vendor, Item, 10, 10, true) == 14);
	using AcCore::EVendorSellAcceptance;
	Vendor.MinimumValue = 1;
	assert(AcCore::CheckVendorSellAcceptance(Vendor, Item, 0) == EVendorSellAcceptance::NoValue);
	Vendor.MinimumValue = 3;
	assert(AcCore::CheckVendorSellAcceptance(Vendor, Item, 2) == EVendorSellAcceptance::BelowMinimum);
	assert(AcCore::CheckVendorSellAcceptance(Vendor, Item, 25001) == EVendorSellAcceptance::AboveMaximum);
	Vendor.MinimumValue = 0;
	Item.DescriptionFlags = 1u << 24;
	assert(AcCore::CheckVendorSellAcceptance(Vendor, Item, 2) == EVendorSellAcceptance::Retained);
	assert(AcCore::QuoteVendorItem(Vendor, Item, 10, 10, true) == 0);

	using AcCore::EInventoryActionType;
	AcCore::FVendorOrder Order;
	Order.VendorId = Vendor.VendorId;
	Order.CurrencyDataId = 273;
	Order.Items.emplace_back().ItemId = 77;
	Order.Items.back().Amount = 2;
	const auto Buy = AcCore::EncodeInventoryAction(5u, EInventoryActionType::Buy, Order);
	assert(Buy.size() == 32);
	AcCore::FInventoryAction Decoded;
	assert(AcCore::DecodeInventoryAction(Buy.data(), Buy.size(), Decoded));
	const auto& DecodedOrder = std::get<AcCore::FVendorOrder>(Decoded.Payload);
	assert(DecodedOrder.CurrencyDataId == 273u);
	assert(DecodedOrder.Items.front().Amount == 2 && DecodedOrder.Items.front().ItemId == 77);
	assert(AcCore::EncodeInventoryAction(6u, EInventoryActionType::Sell, Order).empty());

	AcCore::FTradeSnapshot Trade;
	Trade.PartnerId = 101;
	Trade.Stamp = 1234567.25;
	Trade.Status = 2;
	Trade.WireInitiator = 1;
	Trade.WireAccepted = 1;
	Trade.SelfItems = {{93, 0}, {42, 0}};
	Trade.PartnerItems = {{73, 0}};
	const auto Accept = AcCore::EncodeInventoryAction(7u, EInventoryActionType::AcceptTrade, Trade);
	assert(AcCore::DecodeInventoryAction(Accept.data(), Accept.size(), Decoded));
	const auto& DecodedTrade = std::get<AcCore::FTradeSnapshot>(Decoded.Payload);
	assert(DecodedTrade.Stamp == Trade.Stamp && DecodedTrade.WireAccepted == 1);
	assert(DecodedTrade.SelfItems.at(0).ObjectId == 93 && DecodedTrade.SelfItems.at(1).ObjectId == 42);
	assert(DecodedTrade.PartnerItems.at(0).ObjectId == 73);
}
