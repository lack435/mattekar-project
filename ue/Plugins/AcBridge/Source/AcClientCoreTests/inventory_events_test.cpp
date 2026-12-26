#include "AcCore/AcShadowState.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <variant>
#include <vector>

using AcCore::DecodeInventoryAction;
using AcCore::DecodeInventoryEvent;
using AcCore::EncodeInventoryAction;
using AcCore::EInventoryActionType;
using AcCore::EInventoryEventType;
using AcCore::FContainerContents;
using AcCore::FCreateTinkeringTool;
using AcCore::FGiveItem;
using AcCore::FInventoryAction;
using AcCore::FInventoryError;
using AcCore::FInventoryEvent;
using AcCore::FItemProfile;
using AcCore::FPutInContainer;
using AcCore::FPutInContainerEvent;
using AcCore::FSalvageResult;
using AcCore::FSplitToContainer;
using AcCore::FSplitToGround;
using AcCore::FSplitToWield;
using AcCore::FStackMerge;
using AcCore::FStackSizeUpdate;
using AcCore::FTradeAddAction;
using AcCore::FTradeItem;
using AcCore::FTradeItemAdded;
using AcCore::FTradeRegistration;
using AcCore::FTradeSnapshot;
using AcCore::FUseWithTarget;
using AcCore::FVendorInfo;
using AcCore::FVendorOrder;
using AcCore::FWieldItem;

using FBytes = std::vector<uint8_t>;

static void AppendWords(FBytes& OutBytes, std::initializer_list<uint32_t> Words)
{
	for (const uint32_t Word : Words)
	{
		for (uint32_t Shift = 0; Shift < 32u; Shift += 8u)
		{
			OutBytes.push_back(static_cast<uint8_t>(Word >> Shift));
		}
	}
}

static FBytes Words(std::initializer_list<uint32_t> Values)
{
	FBytes Bytes;
	AppendWords(Bytes, Values);
	return Bytes;
}

static void Append(FBytes& OutBytes, const FBytes& Bytes)
{
	OutBytes.insert(OutBytes.end(), Bytes.begin(), Bytes.end());
}

static FBytes EventBytes(uint32_t Type, const FBytes& Payload)
{
	FBytes Bytes = Words({0xF7B0, 0x50001234, 0x11223344, Type});
	Append(Bytes, Payload);
	return Bytes;
}

static FBytes ActionBytes(uint32_t Type, const FBytes& Payload)
{
	FBytes Bytes = Words({0xF7B1, 0x56677889, Type});
	Append(Bytes, Payload);
	return Bytes;
}

template<typename PayloadType>
static PayloadType CheckEvent(uint32_t Type, const FBytes& Payload)
{
	FBytes Bytes = EventBytes(Type, Payload);
	FInventoryEvent Result{};
	assert(DecodeInventoryEvent(Bytes.data(), Bytes.size(), Result));
	assert(Result.Type == static_cast<EInventoryEventType>(Type));
	assert(Result.Envelope.ObjectId == 0x50001234 && Result.Envelope.Sequence == 0x11223344);
	assert(Result.Envelope.EventType == Type);
	for (size_t Size = 0; Size < Bytes.size(); ++Size)
	{
		FInventoryEvent Failed = Result;
		assert(!DecodeInventoryEvent(Bytes.data(), Size, Failed));
		assert(Failed.Type == EInventoryEventType::None && Failed.Envelope.ObjectId == 0);
		assert(Failed.Envelope.Sequence == 0 && Failed.Envelope.EventType == 0);
		assert(std::holds_alternative<std::monostate>(Failed.Payload));
	}
	Bytes.push_back(0xAB);
	assert(DecodeInventoryEvent(Bytes.data(), Bytes.size(), Result));
	return std::get<PayloadType>(Result.Payload);
}

template<typename PayloadType>
static PayloadType CheckAction(uint32_t Type, const FBytes& Payload, bool bCheckEncoder = false)
{
	FBytes Bytes = ActionBytes(Type, Payload);
	FInventoryAction Result{};
	assert(DecodeInventoryAction(Bytes.data(), Bytes.size(), Result));
	assert(Result.Type == static_cast<EInventoryActionType>(Type));
	assert(Result.Envelope.Sequence == 0x56677889 && Result.Envelope.ActionType == Type);
	if (bCheckEncoder)
	{
		assert(EncodeInventoryAction(Result.Envelope.Sequence, Result.Type, Result.Payload) == Bytes);
	}
	for (size_t Size = 0; Size < Bytes.size(); ++Size)
	{
		FInventoryAction Failed = Result;
		assert(!DecodeInventoryAction(Bytes.data(), Size, Failed));
		assert(Failed.Type == EInventoryActionType::None && Failed.Envelope.Sequence == 0);
		assert(Failed.Envelope.ActionType == 0 && std::holds_alternative<std::monostate>(Failed.Payload));
	}
	Bytes.push_back(0xAB);
	assert(DecodeInventoryAction(Bytes.data(), Bytes.size(), Result));
	return std::get<PayloadType>(Result.Payload);
}

static void CheckBareInventory()
{
	const uint32_t Player = 0x50001234u;
	const uint32_t Item = 0x81234567u;
	FBytes Stack = Words({0x0197});
	Stack.push_back(0xFE);
	AppendWords(Stack, {Item, 9730, 403});
	const FBytes Remove = Words({0x0024, Item});
	for (const FBytes* Bytes : std::initializer_list<const FBytes*>{&Stack, &Remove})
	{
		for (size_t Size = 0; Size < Bytes->size(); ++Size)
		{
			FInventoryEvent Event{};
			assert(DecodeInventoryEvent(Bytes->data(), Bytes->size(), Event));
			assert(!DecodeInventoryEvent(Bytes->data(), Size, Event));
			assert(Event.Type == EInventoryEventType::None && Event.Envelope.EventType == 0);
			assert(std::holds_alternative<std::monostate>(Event.Payload));
		}
	}

	AcCore::FShadowState Shadow;
	AcCore::FInboundMessage Inbound{};
	const auto Consume = [&](const FBytes& Bytes)
	{
		assert(Shadow.Consume(Bytes.data(), Bytes.size(), Inbound) == AcCore::EInboundDecode::Decoded);
	};
	// Public description includes value 1000 and a 10,000-unit current and maximum stack.
	Consume(Words({0xF745, Item, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x3008, 0, 0, 0, 0, 1000, 0x27102710}));
	Consume(EventBytes(0x22, Words({Item, Player, 1, 0})));
	Stack.push_back(0xAB);
	Consume(Stack);
	assert(Inbound.Type.Opcode == 0x0197 && Inbound.Type.Event == 0);
	const auto& StackEvent = std::get<FInventoryEvent>(Inbound.Payload);
	assert(StackEvent.Envelope.ObjectId == 0 && StackEvent.Envelope.Sequence == 0 && StackEvent.Envelope.EventType == 0);
	const auto& Update = std::get<FStackSizeUpdate>(StackEvent.Payload);
	assert(Update.Timestamp == 0xFE && Update.WireTimestampWord == 0xFE);
	assert(Update.ItemId == Item && Update.StackSize == 9730 && Update.Value == 403);
	assert(Shadow.GetItems().at(Item).ParentId == Player);
	assert(Shadow.GetItems().at(Item).StackSize == 9730u);
	assert(Shadow.GetItems().at(Item).StackSource.Opcode == 0x0197);
	assert(Shadow.GetObjects().at(Item).Description.Weenie.Value == 403);
	FBytes TooLarge = Words({0x0197});
	TooLarge.push_back(0xFF);
	AppendWords(TooLarge, {Item, 10001, 500});
	Consume(TooLarge);
	assert(Shadow.GetItems().at(Item).StackSize == 9730u);
	assert(Shadow.GetObjects().at(Item).Description.Weenie.Value == 403);
	Consume(EventBytes(0x197, Words({0xFD, Item, 9999, 4})));
	assert(Shadow.GetItems().at(Item).StackSize == 9730u);

	FBytes RemoveWithTail = Remove;
	RemoveWithTail.push_back(0xAB);
	Consume(RemoveWithTail);
	assert(Inbound.Type.Opcode == 0x0024 && Inbound.Type.Event == 0);
	const auto& RemoveEvent = std::get<FInventoryEvent>(Inbound.Payload);
	assert(RemoveEvent.Envelope.EventType == 0 && std::get<uint32_t>(RemoveEvent.Payload) == Item);
	assert(Shadow.GetItems().at(Item).ParentId == 0);
	assert(Shadow.GetItems().at(Item).Source.Opcode == 0x0024);

	// Burden (flag 0x200000) follows the stack: 100 units weigh 500, so 37 weigh 185 and 60 weigh 300.
	const uint32_t Arrows = Item + 1;
	Consume(Words({0xF745, Arrows, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x203008, 0, 0, 0, 0, 1000, 0x00FA0064, 500}));
	assert(Shadow.GetObjects().at(Arrows).Description.Weenie.Burden == 500);
	Consume(EventBytes(0x197, Words({1, Arrows, 37, 370})));
	assert(Shadow.GetObjects().at(Arrows).Description.Weenie.Burden == 185);
	Consume(EventBytes(0x197, Words({2, Arrows, 60, 600})));
	assert(Shadow.GetObjects().at(Arrows).Description.Weenie.Burden == 300);

	const FBytes Unrelated = Words({0x22, Item, Player, 0, 0});
	FInventoryEvent Event{};
	assert(!DecodeInventoryEvent(Unrelated.data(), Unrelated.size(), Event));
}

static void CheckInventoryEvents()
{
	const FPutInContainerEvent Put = CheckEvent<FPutInContainerEvent>(0x22, Words({11, 12, 0xFFFFFFFE, 5}));
	assert(Put.Placement.ItemId == 11 && Put.Placement.ContainerId == 12);
	assert(Put.Placement.Slot == -2 && Put.ContainerProperties == 5);

	const FWieldItem Wield = CheckEvent<FWieldItem>(0x23, Words({13, 0x4000}));
	assert(Wield.ItemId == 13 && Wield.LocationMask == 0x4000);
	assert(CheckEvent<uint32_t>(0x24, Words({14})) == 14);
	assert(CheckEvent<uint32_t>(0x52, Words({15})) == 15);
	const FInventoryError Failure = CheckEvent<FInventoryError>(0xA0, Words({16, 0x43E}));
	assert(Failure.ItemId == 16 && Failure.ErrorCode == 0x43E);

	const FContainerContents Contents = CheckEvent<FContainerContents>(0x196, Words({17, 2, 18, 0, 19, 1}));
	assert(Contents.ContainerId == 17 && Contents.Items.size() == 2);
	assert(Contents.Items[0].ObjectId == 18 && Contents.Items[0].ContainerProperties == 0);
	assert(Contents.Items[1].ObjectId == 19 && Contents.Items[1].ContainerProperties == 1);
	assert(CheckEvent<FContainerContents>(0x196, Words({17, 0xFFFFFFFF})).Items.empty());

	const FStackSizeUpdate Stack = CheckEvent<FStackSizeUpdate>(0x197, Words({0xDEADBEAB, 20, 21, 22}));
	assert(Stack.Timestamp == 0xAB && Stack.WireTimestampWord == 0xDEADBEAB);
	assert(Stack.ItemId == 20 && Stack.StackSize == 21 && Stack.Value == 22);
	assert(CheckEvent<uint32_t>(0x19A, Words({23})) == 23);
	assert(CheckEvent<uint32_t>(0x1C7, Words({0xABC})) == 0xABC);
	assert(CheckEvent<uint32_t>(0x1C7, Words({0})) == 0);

	const FSalvageResult Salvage = CheckEvent<FSalvageResult>(0x2B4,
		Words({24, 2, 25, 26, 1, 27, 0, 0x40454000, 28, 0xFFFFFFFD}));
	assert(Salvage.SkillId == 24 && Salvage.UnsalvageableItems == std::vector<uint32_t>({25, 26}));
	assert(Salvage.Materials.size() == 1 && Salvage.Materials[0].Material == 27);
	assert(Salvage.Materials[0].Workmanship == 42.5 && Salvage.Materials[0].Units == 28);
	assert(Salvage.AugmentationBonus == -3);
	const FSalvageResult EmptySalvage = CheckEvent<FSalvageResult>(0x2B4, Words({24, 0xFFFFFFFF, 0x80000000, 7}));
	assert(EmptySalvage.UnsalvageableItems.empty() && EmptySalvage.Materials.empty() &&
		EmptySalvage.AugmentationBonus == 7);
}

static void CheckVendor()
{
	// Full old mask exercises all optional widths, the plural name, a versioned restriction
	// table, and record alignment. Retail discards this description after reading it.
	FBytes OldDescription = Words({0xFFFFFFFF, 0x006F0001, 0x00100009, 0x80, 0, 0x00730001});
	OldDescription.insert(OldDescription.end(), 68, 0x22);
	AppendWords(OldDescription, {0x10000002, 1, 2, 0x01000001, 3, 4});
	OldDescription.insert(OldDescription.end(), 16, 0x33);

	FBytes Info = Words({40, 0x1234, 0xFFFFFFFE, 550, 0xFFFFFFFF, 0x3FC00000, 0x3E800000,
		0x06001234, 500, 0x6F430005, 0xA5006E69, 4});
	AppendWords(Info, {0xFFFFFFFF, 41, 0x08, 0x00610001, 0x00440037, 0x212, 0, 100});
	AppendWords(Info, {0x01800000, 42});
	Append(Info, OldDescription);
	AppendWords(Info, {0x427FFFFF, 43, 0x00000002, 44});

	const FVendorInfo Vendor = CheckEvent<FVendorInfo>(0x62, Info);
	assert(Vendor.VendorId == 40 && Vendor.ItemTypes == 0x1234);
	assert(Vendor.MinimumValue == -2 && Vendor.MaximumValue == 550 && Vendor.MagicItemPolicy == -1);
	assert(Vendor.BuyPriceMultiplier == 1.5f && Vendor.SellPriceMultiplier == 0.25f);
	assert(Vendor.CurrencyDataId == 0x06001234 && Vendor.CurrencyCount == 500 && Vendor.CurrencyName == "Coin");
	assert(Vendor.Items.size() == 4);
	const FItemProfile& Modern = Vendor.Items[0];
	assert(Modern.ItemId == 41 && Modern.Amount == -1 && Modern.WireDescriptionTag == 0xFF);
	assert(Modern.Description && Modern.Description->Name.Text == "a" && Modern.Description->WeenieClassId == 0x37);
	assert(Modern.Description->IconId == 0x06000044 && Modern.Description->ItemType == 0x212);
	assert(Modern.Description->Value == 100 && Modern.WireLegacyDescription.empty());
	const FItemProfile& Old = Vendor.Items[1];
	assert(Old.ItemId == 42 && Old.Amount == -8388608 && Old.WireDescriptionTag == 1);
	assert(!Old.Description && Old.WireLegacyDescription == OldDescription);
	const FItemProfile& Other = Vendor.Items[2];
	assert(Other.ItemId == 43 && Other.Amount == 8388607 && Other.WireDescriptionTag == 0x42);
	assert(!Other.Description && Other.WireLegacyDescription.empty());
	assert(Vendor.Items[3].ItemId == 44 && Vendor.Items[3].Amount == 2);

	// Extended narrow-string length and a negative list count.
	const FVendorInfo Extended = CheckEvent<FVendorInfo>(0x62,
		Words({40, 0, 0, 0, 0, 0, 0, 0, 0, 0x0003FFFF, 0x69430000, 0xA5A5A574, 0xFFFFFFFF}));
	assert(Extended.CurrencyName == "Cit" && Extended.Items.empty());

	const FVendorOrder Buy = CheckAction<FVendorOrder>(0x5F,
		Words({40, 2, 0x00FFFFFF, 41, 5, 42, 0x06001234}));
	assert(Buy.VendorId == 40 && Buy.CurrencyDataId == 0x06001234u && Buy.Items.size() == 2);
	assert(Buy.Items[0].ItemId == 41 && Buy.Items[0].Amount == -1);
	assert(Buy.Items[1].ItemId == 42 && Buy.Items[1].Amount == 5);
	const FVendorOrder Sell = CheckAction<FVendorOrder>(0x60, Words({40, 1, 2, 43}));
	assert(Sell.VendorId == 40 && !Sell.CurrencyDataId && Sell.Items.size() == 1);
	assert(Sell.Items[0].ItemId == 43 && Sell.Items[0].Amount == 2);
}

static void CheckTrade()
{
	const FTradeRegistration Registered = CheckEvent<FTradeRegistration>(0x1FD, Words({50, 51, 0, 0xBFF80000}));
	assert(Registered.InitiatorId == 50 && Registered.PartnerId == 51 && Registered.Stamp == -1.5);
	assert(CheckEvent<uint32_t>(0x1FE, Words({52})) == 52);
	assert(CheckEvent<uint32_t>(0x1FF, Words({53})) == 53);
	const FTradeItemAdded Added = CheckEvent<FTradeItemAdded>(0x200, Words({54, 2, 4}));
	assert(Added.Item.ItemId == 54 && Added.Item.Side == 2 && Added.Slot == 4);
	const FTradeItem Removed = CheckEvent<FTradeItem>(0x201, Words({55, 1}));
	assert(Removed.ItemId == 55 && Removed.Side == 1);
	assert(CheckEvent<uint32_t>(0x202, Words({56})) == 56);
	assert(CheckEvent<uint32_t>(0x203, Words({57})) == 57);
	assert(CheckEvent<uint32_t>(0x205, Words({58})) == 58);
	const FInventoryError Failure = CheckEvent<FInventoryError>(0x207, Words({59, 0x44}));
	assert(Failure.ItemId == 59 && Failure.ErrorCode == 0x44);
	CheckEvent<std::monostate>(0x208, {});

	assert(CheckAction<uint32_t>(0x1F6, Words({60})) == 60);
	CheckAction<std::monostate>(0x1F7, {});
	const FTradeAddAction Add = CheckAction<FTradeAddAction>(0x1F8, Words({61, 4}));
	assert(Add.ItemId == 61 && Add.Slot == 4);
	const FTradeSnapshot Accept = CheckAction<FTradeSnapshot>(0x1FA,
		Words({62, 0, 0x400C0000, 2, 0xFFFFFFFF, 1, 0x80000000, 1, 63, 0, 1, 64, 7}));
	assert(Accept.PartnerId == 62 && Accept.Stamp == 3.5 && Accept.Status == 2);
	assert(Accept.WireInitiator == -1 && Accept.WireAccepted == 1 && Accept.WirePartnerAccepted == INT32_MIN);
	assert(Accept.SelfItems.size() == 1 && Accept.SelfItems[0].ObjectId == 63 &&
		Accept.SelfItems[0].ContainerProperties == 0);
	assert(Accept.PartnerItems.size() == 1 && Accept.PartnerItems[0].ObjectId == 64 &&
		Accept.PartnerItems[0].ContainerProperties == 7);
	CheckAction<std::monostate>(0x1FB, {});
	CheckAction<std::monostate>(0x204, {});
}

static void CheckInventoryActions()
{
	const FPutInContainer Put = CheckAction<FPutInContainer>(0x19, Words({70, 71, 0xFFFFFFFC}), true);
	assert(Put.ItemId == 70 && Put.ContainerId == 71 && Put.Slot == -4);
	const FWieldItem Wield = CheckAction<FWieldItem>(0x1A, Words({72, 0x8000}), true);
	assert(Wield.ItemId == 72 && Wield.LocationMask == 0x8000);
	assert(CheckAction<uint32_t>(0x1B, Words({73}), true) == 73);
	const FUseWithTarget Use = CheckAction<FUseWithTarget>(0x35, Words({74, 75}), true);
	assert(Use.ToolId == 74 && Use.TargetId == 75);
	assert(CheckAction<uint32_t>(0x36, Words({76}), true) == 76);
	const FStackMerge Merge = CheckAction<FStackMerge>(0x54, Words({77, 78, 0xFFFFFFFE}), true);
	assert(Merge.SourceId == 77 && Merge.DestinationId == 78 && Merge.Amount == -2);
	const FSplitToContainer Split = CheckAction<FSplitToContainer>(0x55, Words({79, 80, 3, 5}), true);
	assert(Split.Placement.ItemId == 79 && Split.Placement.ContainerId == 80 &&
		Split.Placement.Slot == 3 && Split.Amount == 5);
	const FSplitToGround Ground = CheckAction<FSplitToGround>(0x56, Words({81, 6}), true);
	assert(Ground.SourceId == 81 && Ground.Amount == 6);
	const FGiveItem Give = CheckAction<FGiveItem>(0xCD, Words({82, 83, 7}), true);
	assert(Give.RecipientId == 82 && Give.ItemId == 83 && Give.Amount == 7);
	assert(CheckAction<uint32_t>(0x195, Words({84}), true) == 84);
	const FSplitToWield WieldSplit = CheckAction<FSplitToWield>(0x19B, Words({85, 0x10000, 8}), true);
	assert(WieldSplit.Wield.ItemId == 85 && WieldSplit.Wield.LocationMask == 0x10000 && WieldSplit.Amount == 8);
	const FCreateTinkeringTool Tool = CheckAction<FCreateTinkeringTool>(0x27D, Words({86, 2, 87, 88}));
	assert(Tool.ToolId == 86 && Tool.Items == std::vector<uint32_t>({87, 88}));
	assert(EncodeInventoryAction(1, EInventoryActionType::Give, uint32_t{83}).empty());
}

static void CheckInvalidTypesAndCounts()
{
	const FBytes UnknownEvent = EventBytes(0x206, {});
	const FBytes UnknownAction = ActionBytes(0x1F9, {});
	const FBytes ImpossibleCount = EventBytes(0x196, Words({17, 0x7FFFFFFF, 18, 0}));
	FInventoryEvent Event{};
	Event.Type = EInventoryEventType::ViewContents;
	Event.Payload = uint32_t{2};
	assert(!DecodeInventoryEvent(UnknownEvent.data(), UnknownEvent.size(), Event));
	assert(Event.Type == EInventoryEventType::None && std::holds_alternative<std::monostate>(Event.Payload));
	assert(!DecodeInventoryEvent(ImpossibleCount.data(), ImpossibleCount.size(), Event));
	assert(!DecodeInventoryEvent(UnknownAction.data(), UnknownAction.size(), Event));
	FInventoryAction Action{};
	Action.Type = EInventoryActionType::AcceptTrade;
	Action.Payload = uint32_t{2};
	assert(!DecodeInventoryAction(UnknownAction.data(), UnknownAction.size(), Action));
	assert(Action.Type == EInventoryActionType::None && std::holds_alternative<std::monostate>(Action.Payload));
	assert(!DecodeInventoryAction(UnknownEvent.data(), UnknownEvent.size(), Action));
}

int main()
{
	CheckBareInventory();
	CheckInventoryEvents();
	CheckVendor();
	CheckTrade();
	CheckInventoryActions();
	CheckInvalidTypesAndCounts();
	return 0;
}
