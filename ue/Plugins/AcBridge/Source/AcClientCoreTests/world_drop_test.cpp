#include "AcCore/AcShadowState.h"
#include "AcCore/AcWorldDrop.h"

#include <cassert>
#include <string>
#include <vector>

using AcCore::EWorldDropRoute;

static constexpr uint32_t Player = 0x50001234;
static constexpr uint32_t OtherPlayer = 0x50004321;
static constexpr uint32_t ThirdPlayer = 0x50004322;
static constexpr uint32_t Item = 0x80000050;
static constexpr uint32_t OfferedItem = 0x80000051;
static constexpr uint32_t GroundItem = 0x80000052;
static constexpr uint32_t Chest = 0x7A000001;
static constexpr uint32_t LockedChest = 0x7A000002;
static constexpr uint32_t Vendor = 0x7A000003;
static constexpr uint32_t Pet = 0x7A000004;
static constexpr uint32_t Door = 0x7A000005;
static constexpr uint32_t CreatureType = 0x10;
static constexpr uint32_t Openable = 0x1;
static constexpr uint32_t PlayerFlag = 0x8;
static constexpr uint32_t VendorFlag = 0x200;
static constexpr uint32_t PackContainer = 0x800000;

static void Send(AcCore::FShadowState& World, const std::vector<uint32_t>& Words)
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
}

static void Create(AcCore::FShadowState& World, uint32_t Id, const std::string& Name, uint32_t Type, uint32_t Flags,
	uint32_t StackSize = 0)
{
	std::vector<uint32_t> Words{0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, 0, StackSize ? 0x1000u : 0u};
	std::string Packed{static_cast<char>(Name.size()), '\0'};
	Packed += Name;
	Packed.resize((Packed.size() + 3) & ~size_t{3});
	for (size_t Index = 0; Index < Packed.size(); Index += 4)
	{
		uint32_t Word = 0;
		for (size_t Byte = 0; Byte < 4; ++Byte)
		{
			Word |= static_cast<uint32_t>(static_cast<uint8_t>(Packed[Index + Byte])) << (8 * Byte);
		}
		Words.push_back(Word);
	}
	Words.insert(Words.end(), {0, Type, Flags});
	if (StackSize)
	{
		Words.push_back(StackSize);
	}
	Send(World, Words);
}

int main()
{
	AcCore::FShadowState World;
	Create(World, Player, "Me", CreatureType, PlayerFlag);
	Create(World, OtherPlayer, "Friend", CreatureType, PlayerFlag);
	Create(World, ThirdPlayer, "Stranger", CreatureType, PlayerFlag);
	Create(World, Item, "Arrow", 0x100, 0, 20);
	Create(World, OfferedItem, "Ring", 0x8, 0);
	Create(World, GroundItem, "Gem", 0x800, 0);
	Create(World, Chest, "Chest", 0x200, Openable | PackContainer);
	Create(World, LockedChest, "Vault", 0x200, PackContainer);
	Create(World, Vendor, "Shopkeeper", CreatureType, VendorFlag);
	Create(World, Pet, "Wisp", CreatureType, 0);
	Create(World, Door, "Door", 0x80, Openable);
	Send(World, {0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
	Send(World, {0xF7B0, Player, 2, 0x22, Item, Player, 0, 0});
	Send(World, {0xF7B0, Player, 3, 0x22, OfferedItem, Player, 0, 0});

	AcCore::FWorldDropQuery Query{Item, 0, 20};
	const auto Check = [&](uint32_t Target, EWorldDropRoute Route, const char* Notice = "")
	{
		Query.TargetId = Target;
		const AcCore::FWorldDropDecision Decision = AcCore::PlanWorldDrop(World, Query);
		assert(Decision.Route == Route && Decision.Notice == Notice);
	};

	Check(0, EWorldDropRoute::Ground);
	Check(Player, EWorldDropRoute::OwnPack);
	Check(Door, EWorldDropRoute::Ground);
	Check(GroundItem, EWorldDropRoute::Ground);
	Check(Pet, EWorldDropRoute::Give);
	Check(OtherPlayer, EWorldDropRoute::Give);
	Check(Vendor, EWorldDropRoute::Sell);

	// A container takes the item only while it is the open one; otherwise the item stays, never on the ground.
	Check(LockedChest, EWorldDropRoute::Refused, "The Vault is locked");
	Check(Chest, EWorldDropRoute::Refused, "You must open the Chest first");
	Query.OpenContainerId = LockedChest;
	Check(Chest, EWorldDropRoute::Refused, "You must open the Chest first");
	Query.OpenContainerId = Chest;
	Check(Chest, EWorldDropRoute::Store);

	// In mid-air only the ground is refused.
	Query.bPlayerAirborne = true;
	Check(0, EWorldDropRoute::Refused, "You cannot do that in mid air");
	Check(Door, EWorldDropRoute::Refused, "You cannot do that in mid air");
	Check(Player, EWorldDropRoute::OwnPack);
	Check(Pet, EWorldDropRoute::Give);
	Query.bPlayerAirborne = false;

	Query.Quantity = 5;
	Check(Vendor, EWorldDropRoute::Refused, "You must split the stack before selling it.");
	Check(Pet, EWorldDropRoute::Give);
	Query.Quantity = 20;

	// The option turns a drop on a player into a trade, and touches no one else.
	Query.bTradeOnPlayer = true;
	Check(OtherPlayer, EWorldDropRoute::Trade);
	Check(Pet, EWorldDropRoute::Give);
	Check(Vendor, EWorldDropRoute::Sell);
	Send(World, {0xF7B0, Player, 4, 0x01FD, Player, OtherPlayer, 0, 0x40080000});
	Check(OtherPlayer, EWorldDropRoute::Trade);
	Check(ThirdPlayer, EWorldDropRoute::Refused, "You are already trading with someone else.");
	Query.bTradeOnPlayer = false;
	Check(ThirdPlayer, EWorldDropRoute::Give);

	Send(World, {0xF7B0, Player, 5, 0x0200, OfferedItem, 1, 0});
	Query.ItemId = OfferedItem;
	Query.Quantity = 1;
	Check(0, EWorldDropRoute::Refused, "You are trading the Ring, it cannot be dropped");
	Check(Pet, EWorldDropRoute::Refused, "You are trading the Ring, it cannot be dropped");

	Query.ItemId = GroundItem;
	Check(Pet, EWorldDropRoute::Refused, "You must first pick up the Gem");
	Query.ItemId = 0x80009999;
	Check(0, EWorldDropRoute::Refused);
	return 0;
}
