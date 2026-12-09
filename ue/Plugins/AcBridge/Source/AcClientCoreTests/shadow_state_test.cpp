#include "AcCore/AcShadowState.h"
#include "AcCore/AcInventoryGameplay.h"

#include <cassert>
#include <initializer_list>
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

	static void TestPrivateQuality()
	{
		std::vector<uint8_t> Wire;
		AppendWords(Wire, {0xF7B0, 0x50001234, 1, 0x02CD});
		Wire.push_back(0xFE);
		AppendWords(Wire, {0x10203040, 0xFFFFFFF9});
		FPrivateQualityUpdate Update{};
		for (size_t Size = 0; Size < Wire.size(); ++Size)
		{
			Update.Key = 1;
			assert(!DecodePrivateQualityUpdate(Wire.data(), Size, Update));
			assert(Update.Key == 0);
		}
		Wire.push_back(0xFF);
		assert(DecodePrivateQualityUpdate(Wire.data(), Wire.size(), Update));
		assert(Update.Type == EPrivateQualityType::Integer);
		assert(Update.Timestamp == 0xFE);
		assert(Update.Key == 0x10203040);
		assert(std::get<int32_t>(Update.Value) == -7);
		Wire[12] = 0;
		assert(!DecodePrivateQualityUpdate(Wire.data(), Wire.size(), Update));

		constexpr uint32_t Player = 0x50001234;
		FShadowState State;
		FInboundMessage Message{};
		Wire.clear();
		AppendWords(Wire, {0xF7B0, Player, 1, 0x0013, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		assert(State.Consume(Wire.data(), Wire.size(), Message) == EInboundDecode::Decoded);
		const auto ApplyDelta = [&](uint32_t Opcode, uint8_t Stamp, uint32_t Key, uint32_t Value)
		{
			Wire.clear();
			AppendWords(Wire, {Opcode});
			Wire.push_back(Stamp);
			AppendWords(Wire, {Key, Value});
			assert(State.Consume(Wire.data(), Wire.size(), Message) == EInboundDecode::Decoded);
		};
		// #5779: a private boolean (the AFK quality 110) reaches the player's qualities.
		ApplyDelta(0x02D1, 1, 110, 1);
		assert(State.GetQualities()->Properties.WireBooleans.Entries.at(110) == 1);
		ApplyDelta(0x02D1, 2, 110, 0);
		assert(State.GetQualities()->Properties.WireBooleans.Entries.at(110) == 0);
		ApplyDelta(0x02D1, 1, 110, 1); // An older stamp is ignored.
		assert(State.GetQualities()->Properties.WireBooleans.Entries.at(110) == 0);
		ApplyDelta(0x02E9, 1, 2, 14);
		ApplyDelta(0x02E9, 1, 1, 25);
		assert(State.GetQualities()->Attributes.Vitals[0].CurrentValue == 14);
		assert(State.GetQualities()->Attributes.Vitals[0].Attribute.InitialLevel == 25);

		const auto& Skills = State.GetQualities()->Skills.Entries;
		ApplyDelta(0x02E1, 8, 10, 2);
		ApplyDelta(0x02DF, 8, 10, 25);
		assert(Skills.at(10).AdvancementClass == 2 && Skills.at(10).WireRanks == 25);
		ApplyDelta(0x02DF, 7, 10, 19);
		assert(Skills.at(10).WireRanks == 25);

		ApplyDelta(0x02DF, 255, 11, 20);
		ApplyDelta(0x02DF, 0, 11, 21);
		assert(Skills.at(11).WireRanks == 21);
		ApplyDelta(0x02DF, 128, 11, 22);
		assert(Skills.at(11).WireRanks == 21);

		ApplyDelta(0x02DF, 128, 12, 30);
		ApplyDelta(0x02DF, 0, 12, 31);
		assert(Skills.at(12).WireRanks == 31);
	}

	static void ConsumePhysics(FShadowState& State, std::initializer_list<uint32_t> Words,
		const FShadowState::FMessageObserver& Observe = {})
	{
		std::vector<uint8_t> Wire;
		AppendWords(Wire, Words);
		FInboundMessage Message{};
		assert(State.Consume(Wire.data(), Wire.size(), Message, 0.0, Observe) == EInboundDecode::Decoded);
	}

	static void CreatePlaced(FShadowState& State, uint32_t Id, uint16_t Instance,
		const FShadowState::FMessageObserver& Observe = {}, uint32_t Cell = 0xAABB0001)
	{
		ConsumePhysics(State, {CreateObjectMessageType, Id, 0x11,
			PhysicsDescFlags::HasPosition | PhysicsDescFlags::HasSetup, 0,
			Cell, 0, 0, 0, 0x3F800000, 0, 0, 0, 0x02000001,
			1, 0, 0, 0, Instance, 0, 0, 1, 0x10, 0}, Observe);
	}

	static void TestLandblockVisibility()
	{
		constexpr uint32_t Player = 0x50000001;
		constexpr uint32_t OldCreature = 0x80000001;
		constexpr uint32_t Pack = 0x80000002;
		constexpr uint32_t Packed = 0x80000003;
		constexpr uint32_t Wielded = 0x80000004;
		constexpr uint32_t Chest = 0x80000005;
		constexpr uint32_t ChestItem = 0x80000006;
		constexpr uint32_t TradeItem = 0x80000007;
		constexpr uint32_t Attached = 0x80000008;
		constexpr uint32_t Destination = 0x80000009;
		constexpr uint32_t PlayerParent = 0x8000000A;
		constexpr uint32_t PlayerChild = 0x8000000B;
		constexpr uint32_t Holtburg = 0xA9B40019;
		constexpr uint32_t Shoushi = 0xDA550019;
		constexpr uint32_t ShoushiCorner = 0xD5500001;
		FShadowState State;
		ConsumePhysics(State, {CreatePlayerMessageType, Player});
		for (const uint32_t Id :
			{Player, OldCreature, Pack, Packed, Wielded, Chest, ChestItem, TradeItem, PlayerParent, PlayerChild})
		{
			CreatePlaced(State, Id, 1, {}, Holtburg);
		}
		CreatePlaced(State, Destination, 1, {}, ShoushiCorner);
		ConsumePhysics(State, {CreateObjectMessageType, Attached, 0x11, PhysicsDescFlags::HasParent, 0,
			OldCreature, 1, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		ConsumePhysics(State, {0xF7B0, Player, 1, 0x0022, Pack, Player, 0, 1});
		ConsumePhysics(State, {0xF7B0, Player, 2, 0x0022, Packed, Pack, 0, 0});
		ConsumePhysics(State, {0xF7B0, Player, 3, 0x0023, Wielded, 0x00100000});
		ConsumePhysics(State, {0xF7B0, Player, 4, 0x0022, ChestItem, Chest, 0, 0});
		ConsumePhysics(State, {0xF7B0, Player, 5, 0x01FD, Player, OldCreature, 0, 0});
		ConsumePhysics(State, {0xF7B0, Player, 6, 0x0200, TradeItem, 2, 0, 0});
		ConsumePhysics(State, {ParentEventMessageType, PlayerParent, Player, 9, 0x65, 1 | (4u << 16)});
		ConsumePhysics(State, {ParentEventMessageType, Player, PlayerChild, 9, 0x65, 1 | (4u << 16)});
		assert(State.GetTrade().PartnerItems.count(TradeItem));

		const auto Away = State.UpdateObjectVisibility(Shoushi, Chest, 1.0);
		assert((Away.Departed == std::vector<uint32_t>{OldCreature, Attached}));
		assert(Away.Expired.empty());
		for (const uint32_t Id :
			{Player, Pack, Packed, Wielded, Chest, ChestItem, TradeItem, Destination, PlayerParent, PlayerChild})
		{
			assert(!State.GetObjects().at(Id).VisibilityExpiry);
		}
		const auto Back = State.UpdateObjectVisibility(Holtburg, Chest, 24.0);
		assert((Back.Returned == std::vector<uint32_t>{OldCreature, Attached}));
		assert(Back.Expired.empty());

		State.UpdateObjectVisibility(Shoushi, Chest, 25.0);
		bool bServerDeleted = false;
		ConsumePhysics(State, {DeleteObjectMessageType, Attached, 1},
			[&](const FInboundMessage& Message) { bServerDeleted = Message.DeletedObject.has_value(); });
		assert(bServerDeleted);
		assert((State.UpdateObjectVisibility(Shoushi, Chest, 50.0).Expired == std::vector<uint32_t>{OldCreature}));
		assert(!State.GetObjects().count(OldCreature) && !State.GetObjects().count(Attached));
		// A late ACE delete after local expiry must not delete a same-stamp create on return.
		ConsumePhysics(State, {DeleteObjectMessageType, OldCreature, 1});
		CreatePlaced(State, OldCreature, 1, {}, Holtburg);
		assert(State.GetObjects().count(OldCreature));
		assert(State.IsItemOwned(Packed) && State.IsItemOwned(Wielded));
		assert((State.UpdateObjectVisibility(Shoushi, 0, 51.0).Departed ==
			std::vector<uint32_t>{OldCreature, Chest, ChestItem}));
	}

	static void TestDeferredPickup()
	{
		constexpr uint32_t Item = 0x80000001;
		for (bool bCreateFirst : {false, true})
		{
			FShadowState State;
			std::vector<uint32_t> Dispatched;
			const auto Observe = [&](const FInboundMessage& Event)
			{
				Dispatched.push_back(Event.Type.Opcode);
				if (Event.Type.Opcode == PickupEventMessageType)
				{
					assert(!(State.GetObjects().at(Item).Description.Physics.Flags & PhysicsDescFlags::HasPosition));
				}
			};
			if (bCreateFirst)
			{
				CreatePlaced(State, Item, 7, Observe);
			}
			ConsumePhysics(State, {PickupEventMessageType, Item, 7 | (5u << 16)}, Observe);
			// The equal-stamp position may not undo pickup, including when both events wait.
			ConsumePhysics(State, {UpdatePositionMessageType, Item, 0x78, 0xAABB0002,
				0, 0, 0, 7 | (5u << 16), 0}, Observe);
			if (!bCreateFirst)
			{
				assert(Dispatched.empty() && State.GetObjects().empty());
				CreatePlaced(State, Item, 7, Observe);
			}
			assert((Dispatched == std::vector<uint32_t>{CreateObjectMessageType, PickupEventMessageType,
				UpdatePositionMessageType}));
			const FShadowObject& Placed = State.GetObjects().at(Item);
			assert(!(Placed.Description.Physics.Flags & PhysicsDescFlags::HasPosition));
			assert(Placed.PositionSource.Opcode == PickupEventMessageType);
		}
	}

	static void TestDeferredParent()
	{
		constexpr uint32_t Parent = 0x80000002;
		constexpr uint32_t Child = 0x80000003;
		for (bool bParentFirst : {false, true})
		{
			FShadowState State;
			size_t Attachments = 0;
			const auto Observe = [&](const FInboundMessage& Event)
			{
				if (Event.Type.Opcode == ParentEventMessageType)
				{
					assert(State.GetObjects().at(Child).Description.Physics.Parent.ObjectId == Parent);
					++Attachments;
				}
			};
			ConsumePhysics(State, {ParentEventMessageType, Parent, Child, 9, 0x65, 12 | (4u << 16)}, Observe);
			CreatePlaced(State, bParentFirst ? Parent : Child, bParentFirst ? 12 : 3, Observe);
			assert(Attachments == 0);
			CreatePlaced(State, bParentFirst ? Child : Parent, bParentFirst ? 3 : 12, Observe);
			assert(Attachments == 1);
			const FPhysicsDesc& Physics = State.GetObjects().at(Child).Description.Physics;
			assert(Physics.Parent.ObjectId == Parent && Physics.Parent.LocationId == 9);
			assert(Physics.AnimationFrameId == 0x65 && Physics.Timestamps[0] == 4);
		}

		FShadowState State;
		ConsumePhysics(State, {ParentEventMessageType, Parent, Child, 9, 0x65, 12 | (4u << 16)});
		ConsumePhysics(State, {PickupEventMessageType, Child, 3 | (4u << 16)});
		CreatePlaced(State, Parent, 12); // Moves the attachment behind the child's pending pickup.
		CreatePlaced(State, Child, 3);
		const FShadowObject& PickedUp = State.GetObjects().at(Child);
		assert(PickedUp.PositionSource.Opcode == PickupEventMessageType);
		assert(!PickedUp.Description.Physics.Parent.ObjectId);
	}

	static void TestHiddenParentDrawsChildren()
	{
		// GDLE enters a player hidden with its wielded items NoDraw; retail's set_hidden shows them with the player.
		constexpr uint32_t Parent = 0x50000001;
		constexpr uint32_t Child = 0x80000003;
		constexpr uint32_t Other = 0x80000004;
		constexpr uint32_t NoDraw = 0x20;
		FShadowState State;
		CreatePlaced(State, Parent, 12);
		CreatePlaced(State, Child, 3);
		CreatePlaced(State, Other, 5);
		const auto StateOf = [&State](uint32_t Id) { return State.GetObjects().at(Id).Description.Physics.State; };
		ConsumePhysics(State, {SetStateMessageType, Other, NoDraw, 5 | (1u << 16)});
		ConsumePhysics(State, {SetStateMessageType, Parent, 0x4000, 12 | (1u << 16)});
		ConsumePhysics(State, {ParentEventMessageType, Parent, Child, 1, 1, 12 | (4u << 16)});
		assert((StateOf(Child) & NoDraw) != 0); // Taken by a hidden wielder.
		ConsumePhysics(State, {SetStateMessageType, Parent, 0x400, 12 | (2u << 16)});
		assert((StateOf(Child) & NoDraw) == 0); // Shown with it.
		assert((StateOf(Other) & NoDraw) != 0); // Not a child.
		ConsumePhysics(State, {SetStateMessageType, Parent, 0x4400, 12 | (3u << 16)});
		assert((StateOf(Child) & NoDraw) != 0);
		ConsumePhysics(State, {SetStateMessageType, Parent, 0x4408, 12 | (4u << 16)});
		assert((StateOf(Child) & NoDraw) != 0); // A change that leaves Hidden alone leaves the children alone.
		ConsumePhysics(State, {PickupEventMessageType, Child, 3 | (5u << 16)});
		assert((StateOf(Child) & NoDraw) == 0); // Retail's unset_parent: leaving a hidden parent shows it again.
	}

	static void TestDeferredPhysicsInstances()
	{
		constexpr uint32_t Item = 0x80000001;
		FShadowState State;
		CreatePlaced(State, Item, 0xFFFF);
		ConsumePhysics(State, {SetStateMessageType, Item, 0x14, 0 | (2u << 16)});
		assert(State.GetObjects().at(Item).Description.Physics.State == 0);
		CreatePlaced(State, Item, 0); // The wrapped instance is newer.
		assert(State.GetObjects().at(Item).Description.Physics.State == 0x14);
		ConsumePhysics(State, {SetStateMessageType, Item, 0x40, 0xFFFF | (3u << 16)});
		assert(State.GetObjects().at(Item).Description.Physics.State == 0x14);

		ConsumePhysics(State, {PickupEventMessageType, Item, 1 | (5u << 16)});
		CreatePlaced(State, Item, 2); // Bypasses instance 1 and discards its queued event.
		assert(State.GetObjects().at(Item).Description.Physics.Flags & PhysicsDescFlags::HasPosition);
		ConsumePhysics(State, {PickupEventMessageType, Item, 3 | (5u << 16)});
		State.Reset();
		CreatePlaced(State, Item, 3);
		assert(State.GetObjects().at(Item).Description.Physics.Flags & PhysicsDescFlags::HasPosition);
	}

	static void TestDeferredPhysicsHalfRange()
	{
		constexpr uint32_t Item = 0x80000001;
		constexpr uint16_t Lower = 0x0010;
		constexpr uint16_t Upper = 0x8010;
		FShadowState State;
		CreatePlaced(State, Item, Upper);
		ConsumePhysics(State, {SetStateMessageType, Item, 0x14, Lower | (2u << 16)});
		assert(State.GetObjects().at(Item).Description.Physics.State == 0);
		CreatePlaced(State, Item, Lower); // At half range, the smaller stamp is newer.
		assert(State.GetObjects().at(Item).Description.Physics.State == 0x14);

		ConsumePhysics(State, {SetStateMessageType, Item, 0x40, Upper | (3u << 16)});
		CreatePlaced(State, Item, Upper);
		const FPhysicsDesc& Current = State.GetObjects().at(Item).Description.Physics;
		assert(Current.Timestamps[8] == Lower && Current.State == 0x14);

		// Reach Upper through an intermediate stamp to verify its old event was discarded.
		CreatePlaced(State, Item, Upper - 1);
		CreatePlaced(State, Item, Upper);
		const FPhysicsDesc& Advanced = State.GetObjects().at(Item).Description.Physics;
		assert(Advanced.Timestamps[8] == Upper && Advanced.State == 0);
	}

	static void TestRadarEnvironment()
	{
		FShadowState State;
		FInboundMessage Message{};
		const auto Apply = [&](uint32_t Mode)
		{
			std::vector<uint8_t> Wire;
			AppendWords(Wire, {0xEA60, Mode});
			assert(State.Consume(Wire.data(), Wire.size(), Message) == EInboundDecode::Decoded);
		};
		assert(!State.IsRadarBlankedByEnvironment());
		Apply(5);
		assert(!State.IsRadarBlankedByEnvironment());
		Apply(6);
		assert(State.IsRadarBlankedByEnvironment());
		Apply(0x65); // Ambient sound leaves the active fog mode in place.
		assert(State.IsRadarBlankedByEnvironment());
		std::vector<uint8_t> Truncated;
		AppendWords(Truncated, {0xEA60});
		assert(State.Consume(Truncated.data(), Truncated.size(), Message) == EInboundDecode::Malformed);
		assert(State.IsRadarBlankedByEnvironment());
		Apply(0);
		assert(!State.IsRadarBlankedByEnvironment());
		Apply(6);
		Apply(5);
		assert(!State.IsRadarBlankedByEnvironment());
		Apply(6);
		State.Reset();
		assert(!State.IsRadarBlankedByEnvironment());
	}

	static void TestFriendsProjection()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Friend = 0x50004321;
		FShadowState State;
		FInboundMessage Message{};
		const auto Apply = [&](std::initializer_list<uint32_t> Body)
		{
			std::vector<uint8_t> Wire;
			AppendWords(Wire, {0xF7B0, Player, 1, 0x21});
			AppendWords(Wire, Body);
			assert(State.Consume(Wire.data(), Wire.size(), Message) == EInboundDecode::Decoded);
		};

		// The one-row deltas carry an empty packed name and no relation ids.
		Apply({1, Friend, 1, 0, 0, 0, 0, 1});
		assert(!State.GetFriends());
		Apply({0, 0});
		assert(State.GetFriends()->empty());
		Apply({1, Friend, 1, 0, 0, 0, 0, 1});
		assert(State.GetFriends()->count(Friend) == 1);
		Apply({1, Friend, 0, 0, 0, 0, 0, 4});
		assert(State.GetFriends()->count(Friend) == 1);
		Apply({1, Friend, 0, 0, 0, 0, 0, 2});
		assert(State.GetFriends()->empty());

		// The packed names are "+A" and "A". A name change in the display
		// leaves the stored list's name in place for a subsequent removal.
		Apply({1, Friend, 1, 0, 0x412B0002, 0, 0, 1});
		Apply({1, Friend, 0, 0, 0x00410001, 0, 0, 4});
		Apply({1, Friend, 0, 0, 0x00410001, 0, 0, 2});
		assert(State.GetFriends()->count(Friend) == 1);
		Apply({1, Friend, 0, 0, 0x412B0002, 0, 0, 2});
		assert(State.GetFriends()->empty());
		State.Reset();
		assert(!State.GetFriends());
	}

	static void TestTitleUpdates()
	{
		constexpr uint32_t Player = 0x50001234;
		FShadowState State;
		FInboundMessage Message{};
		uint32_t Sequence = 0;
		const auto Event = [&](uint32_t Type, std::initializer_list<uint32_t> Body)
		{
			std::vector<uint8_t> Wire;
			AppendWords(Wire, {0xF7B0, Player, ++Sequence, Type});
			AppendWords(Wire, Body);
			return Wire;
		};
		const auto Apply = [&](const std::vector<uint8_t>& Wire)
		{
			assert(State.Consume(Wire.data(), Wire.size(), Message) == EInboundDecode::Decoded);
		};
		const auto CheckSource = [](FInboundMessageType Source, uint32_t EventType)
		{
			assert(Source.Opcode == 0xF7B0 && Source.Event == EventType);
		};

		Apply(Event(0x002B, {11, 1}));
		assert(!State.GetTitles());

		Apply(Event(0x0029, {1, 10, 1, 10}));
		Apply(Event(0x002B, {11, 0}));
		assert((State.GetTitles()->TitleIds == std::vector<uint32_t>{11, 10}));
		assert(State.GetTitles()->DisplayTitleId == 10);
		CheckSource(State.GetTitleCountSource(), 0x002B);
		CheckSource(State.GetTitleSource(11), 0x002B);
		CheckSource(State.GetTitleSource(10), 0x0029);
		CheckSource(State.GetDisplayTitleSource(), 0x0029);

		// Selecting an already earned title only changes the displayed title.
		Apply(Event(0x0029, {1, 10, 2, 11, 10}));
		Apply(Event(0x002B, {11, 0x80000000u}));
		assert((State.GetTitles()->TitleIds == std::vector<uint32_t>{11, 10}));
		assert(State.GetTitles()->DisplayTitleId == 11);
		assert(State.GetTitles()->WireVersion == 1);
		CheckSource(State.GetTitleCountSource(), 0x0029);
		CheckSource(State.GetTitleSource(11), 0x0029);
		CheckSource(State.GetDisplayTitleSource(), 0x002B);

		const auto Truncated = Event(0x002B, {12});
		assert(State.Consume(Truncated.data(), Truncated.size(), Message) == EInboundDecode::Malformed);
		assert((State.GetTitles()->TitleIds == std::vector<uint32_t>{11, 10}));
		assert(State.GetTitles()->DisplayTitleId == 11);

		Apply(Event(0x0029, {2, 10, 1, 10}));
		assert(State.GetTitles()->WireVersion == 2 && State.GetTitles()->DisplayTitleId == 10);
		assert(State.GetTitles()->TitleIds == std::vector<uint32_t>{10});
		CheckSource(State.GetDisplayTitleSource(), 0x0029);
	}

	static void TestHouseRestrictionUpdates()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Marker = 0x7900001E;
		FShadowState State;
		ConsumePhysics(State, {0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		CreatePlaced(State, Player, 1);
		uint32_t Order = 2;
		const auto Apply = [&](uint32_t Target, uint8_t Stamp, uint32_t Guest)
		{
			std::vector<uint8_t> Wire;
			AppendWords(Wire, {0xF7B0, Player, Order++, 0x0248});
			Wire.push_back(Stamp);
			AppendWords(Wire, {Target, 0x10000001u, 0, 0, 0x01000001u, Guest, 0});
			FInboundMessage Message{};
			assert(State.Consume(Wire.data(), Wire.size(), Message) == EInboundDecode::Decoded);
		};

		Apply(Marker, 1, Player);
		Apply(Player, 1, Player);
		assert(State.GetObjects().count(Marker) == 0);
		assert(!State.GetObjects().at(Player).Description.Weenie.Restrictions);
		CreatePlaced(State, Marker, 1);
		const auto Guest = [&]() -> const std::optional<FRestrictionDatabase>&
		{
			return State.GetObjects().at(Marker).Description.Weenie.Restrictions;
		};
		Apply(Marker, 255, Player);
		assert(!Guest());
		Apply(Marker, 1, Player);
		assert(Guest() && Guest()->Entries.at(0).ObjectId == Player);
		Apply(Marker, 0, Player + 1);
		assert(Guest()->Entries.at(0).ObjectId == Player);
		Apply(Marker, 1, Player + 1);
		assert(Guest()->Entries.at(0).ObjectId == Player + 1);
		CreatePlaced(State, Marker, 2);
		Apply(Marker, 0, Player + 2);
		assert(Guest() && Guest()->Entries.at(0).ObjectId == Player + 2);
	}

	static void TestInventoryPlacementDecisions()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Pack = 0x80001000;
		constexpr uint32_t Item = 0x80002000;
		constexpr uint32_t Creature = 0x80003000;
		constexpr uint32_t GroundItem = 0x80004000;
		constexpr uint32_t LinkedDoor = 0x80005000;
		constexpr uint32_t OrdinaryDoor = 0x80006000;
		constexpr uint32_t WeaponSlot = 1u << 20;
		FShadowState State;
		FInboundMessage Message;
		const auto Apply = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};

		Apply({0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		assert(PlanInventoryAction(State, {EInventoryIntent::Use, Player}, 0).Refusal == EInventoryRefusal::MissingObject);
		// CreateObject with empty appearance and physics. The player has one item
		// slot, one pack slot and useability 1.
		Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x16, 0, 0, 0x10, 8, 0x00010101, 0});
		Apply({0xF745, Pack, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x200, 1, 0x01});
		Apply({0xF745, Item, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 1, 0, WeaponSlot});
		Apply({0xF745, Creature, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x10, 0, 0, 0x10, 0x14, 1});
		Apply({0xF745, LinkedDoor, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x10, 0, 0, 0, 0x1004, 1});
		Apply({0xF745, OrdinaryDoor, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x10, 0, 0, 0, 0x1004, 0x20});
		Apply({0xF7B0, Player, 2, 0x22, Pack, Player, 0, 1});

		const FInventoryDecision SelfUse = PlanInventoryAction(State, {EInventoryIntent::Use, Player}, 0);
		assert(SelfUse.Refusal == EInventoryRefusal::None && SelfUse.LocalAction == EInventoryLocalAction::NoOp);
		assert(SelfUse.Type == EInventoryActionType::None);
		assert(PlanInventoryAction(State, {EInventoryIntent::UseOnTarget, Player, Creature}, 0).Refusal ==
			EInventoryRefusal::InvalidItem);
		assert(PlanInventoryAction(State, {EInventoryIntent::Use, Creature}, 0).Refusal == EInventoryRefusal::InvalidItem);
		const FInventoryDecision LinkedUse = PlanInventoryAction(State, {EInventoryIntent::Use, LinkedDoor}, 0);
		assert(LinkedUse.Refusal == EInventoryRefusal::DoorNotOperable && LinkedUse.Type == EInventoryActionType::None);
		const FInventoryDecision OrdinaryUse = PlanInventoryAction(State, {EInventoryIntent::Use, OrdinaryDoor}, 0);
		assert(OrdinaryUse.Refusal == EInventoryRefusal::None && OrdinaryUse.Type == EInventoryActionType::Use);

		const FInventoryDecision PickUp = PlanInventoryAction(State, {EInventoryIntent::Use, Item}, 0);
		assert(PickUp.Type == EInventoryActionType::PutInContainer);
		assert(std::get<FPutInContainer>(PickUp.Payload).ContainerId == Player);
		assert(State.GetItems().find(Item) == State.GetItems().end() || State.GetItems().at(Item).ParentId == 0);
		// A pick-up goes to the side pack the inventory window has open (unless Main Pack Preferred cleared it).
		FInventoryIntent IntoOpenPack{EInventoryIntent::Use, Item};
		IntoOpenPack.OpenPackId = Pack;
		assert(std::get<FPutInContainer>(PlanInventoryAction(State, IntoOpenPack, 0).Payload).ContainerId == Pack);
		IntoOpenPack.Kind = EInventoryIntent::PickUp;
		assert(std::get<FPutInContainer>(PlanInventoryAction(State, IntoOpenPack, 0).Payload).ContainerId == Pack);
		IntoOpenPack.OpenPackId = Creature;
		assert(std::get<FPutInContainer>(PlanInventoryAction(State, IntoOpenPack, 0).Payload).ContainerId == Player);
		assert(PlanInventoryAction(State, {EInventoryIntent::PickUp, Creature}, 0).Refusal == EInventoryRefusal::InvalidItem);
		assert(PlanInventoryAction(State, {EInventoryIntent::Drop, Item, 0, 0, 0, 1}, 0).Refusal == EInventoryRefusal::InvalidItem);

		Apply({0xF7B0, Player, 3, 0x22, Item, Player, 0, 0});
		IntoOpenPack.OpenPackId = Pack;
		const FInventoryDecision AlreadyInBackpack = PlanInventoryAction(State, IntoOpenPack, 0);
		assert(AlreadyInBackpack.Refusal == EInventoryRefusal::None);
		assert(AlreadyInBackpack.LocalAction == EInventoryLocalAction::NoOp);
		assert(AlreadyInBackpack.Type == EInventoryActionType::None);
		const FInventoryDecision Move = PlanInventoryAction(State, {EInventoryIntent::Move, Item, 0, Pack}, 0);
		assert(Move.Type == EInventoryActionType::PutInContainer && std::get<FPutInContainer>(Move.Payload).ContainerId == Pack);
		Apply({0xF7B0, Player, 4, 0x22, Item, Pack, 0, 0});
		const FInventoryDecision AlreadyInOpenPack = PlanInventoryAction(State, IntoOpenPack, 0);
		assert(AlreadyInOpenPack.Refusal == EInventoryRefusal::None);
		assert(AlreadyInOpenPack.Type == EInventoryActionType::None &&
			AlreadyInOpenPack.LocalAction == EInventoryLocalAction::NoOp);
		assert(State.GetItems().at(Item).ParentId == Pack);
		const FInventoryDecision ExplicitReturn = PlanInventoryAction(State, {EInventoryIntent::Move, Item, 0, Player}, 0);
		assert(ExplicitReturn.Type == EInventoryActionType::PutInContainer &&
			std::get<FPutInContainer>(ExplicitReturn.Payload).ContainerId == Player);
		Apply({0xF7B0, Player, 5, 0x22, Item, Player, 0, 0});
		// A new container description supplies the parent with no inventory slot metadata.
		Apply({0x24, Pack});
		Apply({0xF745, Pack, 0x11, 0, 0, 0, 0, 0, 0, 0, 2u | (1u << 14), 0, 0, 0x200, 1,
			(Player << 8) | 1u, Player >> 24});
		assert(!State.GetItems().at(Pack).IsPackSlot.has_value());
		Apply({0xF745, GroundItem, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0});
		const FInventoryDecision SidePack = PlanInventoryAction(State, {EInventoryIntent::PickUp, GroundItem}, 0);
		assert(SidePack.Type == EInventoryActionType::PutInContainer &&
			std::get<FPutInContainer>(SidePack.Payload).ContainerId == Pack);
		assert(PlanInventoryAction(State, {EInventoryIntent::Move, Pack, 0, Pack}, 0).Type == EInventoryActionType::None);
		assert(PlanInventoryAction(State, {EInventoryIntent::Wield, Item, 0, 0, 1}, 0).Type == EInventoryActionType::None);
		const FInventoryDecision Wield = PlanInventoryAction(State, {EInventoryIntent::Wield, Item}, 0);
		assert(Wield.Type == EInventoryActionType::GetAndWield && std::get<FWieldItem>(Wield.Payload).LocationMask == WeaponSlot);
		std::vector<uint8_t> Stack;
		AppendWords(Stack, {0x197});
		Stack.push_back(1);
		AppendWords(Stack, {Item, 20, 20});
		assert(State.Consume(Stack.data(), Stack.size(), Message) == EInboundDecode::Decoded);
		const FInventoryDecision Partial =
			PlanInventoryAction(State, {EInventoryIntent::WieldSlot, Item, 0, 0, WeaponSlot, 7}, 0);
		assert(Partial.Type == EInventoryActionType::SplitToWield);
		const FSplitToWield& Split = std::get<FSplitToWield>(Partial.Payload);
		assert(Split.Wield.ItemId == Item && Split.Wield.LocationMask == WeaponSlot && Split.Amount == 7);
		const FInventoryDecision UseToWield =
			PlanInventoryAction(State, {EInventoryIntent::Use, Item, 0, 0, 0, 7}, 0);
		assert(UseToWield.Type == EInventoryActionType::SplitToWield);
		const FSplitToWield& UseSplit = std::get<FSplitToWield>(UseToWield.Payload);
		assert(UseSplit.Wield.ItemId == Item && UseSplit.Wield.LocationMask == WeaponSlot && UseSplit.Amount == 7);
		assert(PlanInventoryAction(State, {EInventoryIntent::Wield, Item, 0, 0, 0, 20}, 0).Type ==
			EInventoryActionType::GetAndWield);
		assert(PlanInventoryAction(State, {EInventoryIntent::Wield, Item, 0, 0, 0, 21}, 0).Refusal ==
			EInventoryRefusal::InvalidQuantity);
		Apply({0xF7B0, Player, 4, 0x23, Item, WeaponSlot});
		assert(PlanInventoryAction(State, {EInventoryIntent::Use, Item, 0, 0, 0, 7}, 0).Type ==
			EInventoryActionType::PutInContainer);
		const FInventoryDecision Stow = PlanInventoryAction(State, {EInventoryIntent::PickUp, Item}, 0);
		assert(Stow.Refusal == EInventoryRefusal::None && Stow.Type == EInventoryActionType::PutInContainer);
		const FPutInContainer& Put = std::get<FPutInContainer>(Stow.Payload);
		assert(Put.ItemId == Item && Put.ContainerId == Player && Put.Slot == 0);
		Stack.clear();
		AppendWords(Stack, {0x197});
		Stack.push_back(2);
		AppendWords(Stack, {Item, 2, 27});
		assert(State.Consume(Stack.data(), Stack.size(), Message) == EInboundDecode::Decoded);
		assert(State.GetItems().at(Item).StackSize == 2u && State.GetObjects().at(Item).Description.Weenie.Value == 27u);
		Apply({0x24, Item});
		assert(State.GetItems().at(Item).ParentId == 0);

		// A focus has no storage and occupies a side pack slot, even though the player is its direct parent.
		constexpr uint32_t Focus = 0x80007000;
		Apply({0xF745, Focus, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x200, 0});
		Apply({0xF7B0, Player, 5, 0x22, Focus, Player, 0, 1});
		const FInventoryDecision FocusPickup = PlanInventoryAction(State, {EInventoryIntent::PickUp, Focus}, 0);
		assert(FocusPickup.Refusal == EInventoryRefusal::InvalidItem);
		assert(FocusPickup.LocalAction == EInventoryLocalAction::None);
	}

	static void TestPickUpOwnedStack()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Pack = 0x80001000;
		constexpr uint32_t MainStack = 0x80001001;
		constexpr uint32_t Fragment = 0x80001002;
		FShadowState State;
		FInboundMessage Message{};
		const auto Apply = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};
		Apply({0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 6, 0, 0, 0x10, 8, 0x0101});
		Apply({0xF745, Pack, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x200, 1, 0x01});
		constexpr uint32_t StackFields = (1u << 12) | (1u << 13);
		constexpr uint32_t WcidAndIcon = 300; // The packed weenie class followed by an empty icon id.
		Apply({0xF745, MainStack, 0x11, 0, 0, 0, 0, 0, 0, 0, StackFields, 0, WcidAndIcon, 1, 0, 212u | (250u << 16)});
		Apply({0xF745, Fragment, 0x11, 0, 0, 0, 0, 0, 0, 0, StackFields, 0, WcidAndIcon, 1, 0, 38u | (250u << 16)});
		Apply({0xF7B0, Player, 2, 0x22, Pack, Player, 0, 1});
		Apply({0xF7B0, Player, 3, 0x22, MainStack, Player, 0, 0});
		for (const EInventoryIntent Kind : {EInventoryIntent::Use, EInventoryIntent::PickUp})
		{
			const FInventoryDecision GroundMerge = PlanInventoryAction(State, {Kind, Fragment}, 0);
			assert(GroundMerge.Refusal == EInventoryRefusal::None && GroundMerge.Type == EInventoryActionType::MergeStacks);
			const FStackMerge& GroundStacks = std::get<FStackMerge>(GroundMerge.Payload);
			assert(GroundStacks.SourceId == Fragment && GroundStacks.DestinationId == MainStack && GroundStacks.Amount == 38);
		}
		FInventoryIntent GroundDrop{EInventoryIntent::MergeFromGround, Fragment, MainStack, 0, 0, 7};
		const FInventoryDecision GroundDropDecision = PlanInventoryAction(State, GroundDrop, 0);
		assert(GroundDropDecision.Type == EInventoryActionType::MergeStacks);
		const FStackMerge& GroundDropMerge = std::get<FStackMerge>(GroundDropDecision.Payload);
		assert(GroundDropMerge.SourceId == Fragment && GroundDropMerge.DestinationId == MainStack && GroundDropMerge.Amount == 7);
		GroundDrop.Quantity = 39;
		assert(PlanInventoryAction(State, GroundDrop, 0).Refusal == EInventoryRefusal::InvalidQuantity);
		GroundDrop.Quantity = 7;
		Apply({0xF7B0, Player, 4, 0x22, Fragment, Pack, 0, 0});
		assert(PlanInventoryAction(State, GroundDrop, 0).Refusal == EInventoryRefusal::InvalidTarget);
		FInventoryIntent PickUp{EInventoryIntent::PickUp, Fragment};
		PickUp.OpenPackId = Pack;
		const FInventoryDecision Merge = PlanInventoryAction(State, PickUp, 0);
		assert(Merge.Type == EInventoryActionType::MergeStacks);
		const FStackMerge& Stacks = std::get<FStackMerge>(Merge.Payload);
		assert(Stacks.SourceId == Fragment && Stacks.DestinationId == MainStack && Stacks.Amount == 38);
		assert(State.GetItems().at(Fragment).ParentId == Pack);

		Apply({0xF7B0, Player, 5, 0x22, Fragment, Player, 1, 0});
		const FInventoryDecision CarriedMerge = PlanInventoryAction(State, PickUp, 0);
		assert(CarriedMerge.Refusal == EInventoryRefusal::None && CarriedMerge.Type == EInventoryActionType::MergeStacks);
		const FStackMerge& CarriedStacks = std::get<FStackMerge>(CarriedMerge.Payload);
		assert(CarriedStacks.SourceId == Fragment && CarriedStacks.DestinationId == MainStack && CarriedStacks.Amount == 38);

		Apply({0x24, MainStack});
		const FInventoryDecision AlreadyInBackpack = PlanInventoryAction(State, PickUp, 0);
		assert(AlreadyInBackpack.Refusal == EInventoryRefusal::None);
		assert(AlreadyInBackpack.Type == EInventoryActionType::None && AlreadyInBackpack.LocalAction == EInventoryLocalAction::NoOp);

		Apply({0xF7B0, Player, 6, 0x22, Fragment, Pack, 0, 0});
		const FInventoryDecision Move = PlanInventoryAction(State, PickUp, 0);
		assert(Move.Type == EInventoryActionType::PutInContainer);
		assert(std::get<FPutInContainer>(Move.Payload).ContainerId == Player);

		constexpr uint32_t Single = 0x80001003;
		Apply({0xF745, Single, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 365, 1, 0});
		Apply({0xF7B0, Player, 7, 0x22, MainStack, Player, 0, 0});
		Apply({0xF7B0, Player, 8, 0x22, Single, Player, 1, 0});
		FInventoryIntent PickUpSingle{EInventoryIntent::PickUp, Single};
		PickUpSingle.OpenPackId = Pack;
		const FInventoryDecision MoveFirst = PlanInventoryAction(State, PickUpSingle, 0);
		assert(MoveFirst.Type == EInventoryActionType::PutInContainer);
		const FPutInContainer& FirstSlot = std::get<FPutInContainer>(MoveFirst.Payload);
		assert(FirstSlot.ItemId == Single && FirstSlot.ContainerId == Player && FirstSlot.Slot == 0);
		Apply({0xF7B0, Player, 9, 0x22, Single, Player, 0, 0});
		assert(PlanInventoryAction(State, PickUpSingle, 0).LocalAction == EInventoryLocalAction::NoOp);
		Apply({0xF7B0, Player, 10, 0x22, Single, Pack, 1, 0});
		assert(PlanInventoryAction(State, PickUpSingle, 0).LocalAction == EInventoryLocalAction::NoOp);

		constexpr uint32_t OtherPack = 0x80001004;
		Apply({0xF745, OtherPack, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x200, 1, 0x01});
		Apply({0xF7B0, Player, 11, 0x22, OtherPack, Player, 1, 1});
		Apply({0x24, Fragment});
		Apply({0xF7B0, Player, 12, 0x22, MainStack, Pack, 0, 0});
		for (const EInventoryIntent Kind : {EInventoryIntent::Use, EInventoryIntent::PickUp})
		{
			FInventoryIntent GroundPickup{Kind, Fragment};
			GroundPickup.OpenPackId = OtherPack;
			const FInventoryDecision IntoOtherStack = PlanInventoryAction(State, GroundPickup, 0);
			assert(IntoOtherStack.Type == EInventoryActionType::MergeStacks);
			const FStackMerge& IntoOtherPack = std::get<FStackMerge>(IntoOtherStack.Payload);
			assert(IntoOtherPack.SourceId == Fragment && IntoOtherPack.DestinationId == MainStack && IntoOtherPack.Amount == 38);
		}

		constexpr uint32_t OpenPackStack = 0x80001005;
		Apply({0xF745, OpenPackStack, 0x11, 0, 0, 0, 0, 0, 0, 0, StackFields, 0, WcidAndIcon, 1, 0, 3u | (250u << 16)});
		Apply({0xF7B0, Player, 13, 0x22, OpenPackStack, OtherPack, 0, 0});
		for (const EInventoryIntent Kind : {EInventoryIntent::Use, EInventoryIntent::PickUp})
		{
			FInventoryIntent GroundPickup{Kind, Fragment};
			GroundPickup.OpenPackId = OtherPack;
			const FInventoryDecision Decision = PlanInventoryAction(State, GroundPickup, 0);
			assert(Decision.Type == EInventoryActionType::MergeStacks);
			const FStackMerge& PreferredStack = std::get<FStackMerge>(Decision.Payload);
			assert(PreferredStack.SourceId == Fragment && PreferredStack.DestinationId == MainStack && PreferredStack.Amount == 38);
		}
		Apply({0xF7B0, Player, 14, 0x22, MainStack, Player, 0, 0});
		FInventoryIntent GroundPickup{EInventoryIntent::Use, Fragment};
		GroundPickup.OpenPackId = OtherPack;
		const FInventoryDecision IntoMainStack = PlanInventoryAction(State, GroundPickup, 0);
		assert(IntoMainStack.Type == EInventoryActionType::MergeStacks);
		assert(std::get<FStackMerge>(IntoMainStack.Payload).DestinationId == MainStack);
	}

	static void TestExternalStackPlacement()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Root = 0x80001100;
		constexpr uint32_t Pack = 0x80001101;
		constexpr uint32_t Source = 0x80001102;
		constexpr uint32_t MainStack = 0x80001103;
		constexpr uint32_t SideStack = 0x80001104;
		FShadowState State;
		FInboundMessage Message{};
		const auto Apply = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};
		Apply({0xF7B0, Player, 1, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 6, 0, 0, 0x10, 8, 0x0104});
		for (uint32_t Container : {Root, Pack})
		{
			Apply({0xF745, Container, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x200, 1, 4});
		}
		constexpr uint32_t StackFields = (1u << 12) | (1u << 13);
		for (uint32_t Stack : {Source, MainStack, SideStack})
		{
			Apply({0xF745, Stack, 0x11, 0, 0, 0, 0, 0, 0, 0, StackFields, 0, 273, 1, 0,
				5000u | (25000u << 16)});
		}
		Apply({0xF7B0, Player, 2, 0x22, Pack, Player, 0, 1});
		Apply({0xF7B0, Player, 3, 0x22, MainStack, Player, 0, 0});
		Apply({0xF7B0, Player, 4, 0x22, SideStack, Pack, 0, 0});
		Apply({0xF7B0, Player, 5, 0x196, Root, 1, Source, 0});
		FInventoryIntent Partial{EInventoryIntent::SplitToContainer, Source, 0, Player, 1, 7};
		const FInventoryDecision Merge = PlanInventoryAction(State, Partial, Root);
		assert(Merge.Type == EInventoryActionType::MergeStacks);
		const FStackMerge& Stacks = std::get<FStackMerge>(Merge.Payload);
		assert(Stacks.SourceId == Source && Stacks.DestinationId == MainStack && Stacks.Amount == 7);
		assert(State.GetItems().at(Source).ParentId == Root);
		assert(State.GetItems().at(MainStack).StackSize.value_or(5000) == 5000);
		const FInventoryDecision Whole = PlanInventoryAction(State, {EInventoryIntent::Move, Source, 0, Player}, Root);
		assert(Whole.Type == EInventoryActionType::MergeStacks && std::get<FStackMerge>(Whole.Payload).Amount == 5000);
		const FInventoryDecision Pickup = PlanInventoryAction(State, {EInventoryIntent::PickUp, Source}, Root);
		assert(Pickup.Type == EInventoryActionType::MergeStacks && std::get<FStackMerge>(Pickup.Payload).Amount == 5000);
		const FInventoryDecision Use = PlanInventoryAction(State, {EInventoryIntent::Use, Source, 0, 0, 0, 7}, Root);
		assert(Use.Type == EInventoryActionType::MergeStacks && std::get<FStackMerge>(Use.Payload).Amount == 5000);
		FInventoryIntent UseIntoPack{EInventoryIntent::Use, Source};
		UseIntoPack.OpenPackId = Pack;
		assert(std::get<FStackMerge>(PlanInventoryAction(State, UseIntoPack, Root).Payload).DestinationId == SideStack);
		// A merge does not need an empty item place in the main pack.
		Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 6, 0, 0, 0x10, 8, 0x0101});
		assert(PlanInventoryAction(State, {EInventoryIntent::PickUp, Source}, Root).Type == EInventoryActionType::MergeStacks);
		Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 6, 0, 0, 0x10, 8, 0x0104});
		Partial.DestinationId = Pack;
		const FInventoryDecision IntoPack = PlanInventoryAction(State, Partial, Root);
		assert(IntoPack.Type == EInventoryActionType::MergeStacks &&
			std::get<FStackMerge>(IntoPack.Payload).DestinationId == SideStack);
		assert(PlanInventoryAction(State, Partial, 0).Refusal == EInventoryRefusal::InvalidItem);
		Partial.Quantity = 5001;
		assert(PlanInventoryAction(State, Partial, Root).Refusal == EInventoryRefusal::InvalidQuantity);
		Partial.Quantity = 7;
		Partial.DestinationId = Player;
		Apply({0x24, MainStack});
		const FInventoryDecision SidePickup = PlanInventoryAction(State, {EInventoryIntent::PickUp, Source}, Root);
		assert(SidePickup.Type == EInventoryActionType::MergeStacks);
		const FStackMerge& SideMerge = std::get<FStackMerge>(SidePickup.Payload);
		assert(SideMerge.SourceId == Source && SideMerge.DestinationId == SideStack && SideMerge.Amount == 5000);
		assert(PlanInventoryAction(State, {EInventoryIntent::PickUp, Source}, 0).Refusal == EInventoryRefusal::InvalidItem);
		const FInventoryDecision Split = PlanInventoryAction(State, Partial, Root);
		assert(Split.Type == EInventoryActionType::SplitToContainer);
		const FSplitToContainer& Fragment = std::get<FSplitToContainer>(Split.Payload);
		assert(Fragment.Amount == 7 && Fragment.Placement.ContainerId == Player);
		Partial.Quantity = 5000;
		assert(PlanInventoryAction(State, Partial, Root).Type == EInventoryActionType::PutInContainer);
	}

	static void TestWeaponReadyReplacement()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t OldItem = 0x80000001;
		constexpr uint32_t NewItem = 0x80000002;
		// Bow -> caster, caster -> melee, melee -> bow use distinct bits but
		// share retail's weapon-ready slot.
		const uint32_t Locations[] = {0x00400000, 0x01000000, 0x00100000, 0x00400000};
		for (size_t Index = 0; Index < 3; ++Index)
		{
			FShadowState State;
			FInboundMessage Message;
			uint32_t Sequence = 0;
			const auto Apply = [&](std::initializer_list<uint32_t> Words)
			{
				std::vector<uint8_t> Bytes;
				AppendWords(Bytes, Words);
				assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
			};
			Apply({0xF7B0, Player, ++Sequence, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
			Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x10, 8, 16});
			Apply({0xF745, OldItem, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 1, 0, Locations[Index]});
			Apply({0xF745, NewItem, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 1, 0, Locations[Index + 1]});
			Apply({0xF7B0, Player, ++Sequence, 0x22, OldItem, Player, 0, 0});
			Apply({0xF7B0, Player, ++Sequence, 0x22, NewItem, Player, 1, 0});
			Apply({0xF7B0, Player, ++Sequence, 0x23, OldItem, Locations[Index]});
			for (EInventoryIntent Kind : {EInventoryIntent::Use, EInventoryIntent::Wield, EInventoryIntent::WieldSlot})
			{
				const FInventoryDecision First = PlanInventoryAction(State,
					{Kind, NewItem, 0, 0, Locations[Index + 1]}, 0);
				assert(First.Refusal == EInventoryRefusal::None && First.Type == EInventoryActionType::PutInContainer);
				const FPutInContainer& Stow = std::get<FPutInContainer>(First.Payload);
				assert(Stow.ItemId == OldItem && Stow.ContainerId == Player);
				assert(State.GetItems().at(OldItem).bWielded); // Planning does not predict a move.
			}
			Apply({0xF7B0, Player, ++Sequence, 0x22, OldItem, Player, 0, 0});
			const FInventoryDecision Next = PlanInventoryAction(State, {EInventoryIntent::Wield, NewItem}, 0);
			assert(Next.Type == EInventoryActionType::GetAndWield);
			assert(std::get<FWieldItem>(Next.Payload).ItemId == NewItem);
			assert(std::get<FWieldItem>(Next.Payload).LocationMask == Locations[Index + 1]);
			Apply({0x24, NewItem});
			assert(PlanInventoryAction(State, {EInventoryIntent::Wield, NewItem}, 0).Refusal != EInventoryRefusal::None);
		}
	}

	static void TestPairedJewellery()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Bracelet = 0x80000001;
		constexpr uint32_t SecondBracelet = 0x80000002;
		constexpr uint32_t Ring = 0x80000003;
		constexpr uint32_t SecondRing = 0x80000004;
		constexpr uint32_t ThirdBracelet = 0x80000005;
		constexpr uint32_t LeftWrist = 0x00010000;
		constexpr uint32_t RightWrist = 0x00020000;
		constexpr uint32_t LeftFinger = 0x00040000;
		constexpr uint32_t RightFinger = 0x00080000;
		FShadowState State;
		FInboundMessage Message;
		uint32_t Sequence = 0;
		const auto Apply = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};
		const auto Carry = [&](uint32_t Id, uint32_t Locations)
		{
			Apply({0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, 0, 0x14000, 0, 0, 8, 0, Player, Locations});
		};
		const auto ExpectWield = [&](FInventoryIntent Intent, uint32_t Location)
		{
			const FInventoryDecision Decision = PlanInventoryAction(State, Intent, 0);
			assert(Decision.Refusal == EInventoryRefusal::None && Decision.Type == EInventoryActionType::GetAndWield);
			std::vector<uint8_t> Expected;
			AppendWords(Expected, {0xF7B1, 1, 0x001A, Intent.ItemId, Location});
			assert(EncodeInventoryAction(1, Decision.Type, Decision.Payload) == Expected);
		};
		Apply({0xF7B0, Player, ++Sequence, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x10, 8, 16});
		Carry(Bracelet, LeftWrist | RightWrist);
		Carry(SecondBracelet, LeftWrist | RightWrist);
		Carry(Ring, LeftFinger | RightFinger);
		Carry(SecondRing, LeftFinger | RightFinger);
		Carry(ThirdBracelet, LeftWrist | RightWrist);
		ExpectWield({EInventoryIntent::WieldSlot, Bracelet, 0, 0, LeftWrist}, LeftWrist);
		ExpectWield({EInventoryIntent::Use, Bracelet}, RightWrist);
		ExpectWield({EInventoryIntent::Wield, Ring}, RightFinger);
		Apply({0xF7B0, Player, ++Sequence, 0x23, Bracelet, RightWrist});
		ExpectWield({EInventoryIntent::Use, SecondBracelet}, LeftWrist);
		assert(State.GetItems().at(Bracelet).WieldLocation == RightWrist);
		Apply({0xF7B0, Player, ++Sequence, 0x23, Ring, RightFinger});
		ExpectWield({EInventoryIntent::Use, SecondRing}, LeftFinger);
		assert(State.GetItems().at(Ring).WieldLocation == RightFinger);

		Apply({0xF7B0, Player, ++Sequence, 0x23, Bracelet, LeftWrist});
		const FInventoryDecision Swap = PlanInventoryAction(State,
			{EInventoryIntent::WieldSlot, SecondBracelet, 0, 0, LeftWrist}, 0);
		assert(Swap.Type == EInventoryActionType::PutInContainer && Swap.bChooseWieldSlotAfterStow);
		const FPutInContainer& Stow = std::get<FPutInContainer>(Swap.Payload);
		assert(Stow.ItemId == Bracelet && Stow.ContainerId == Player && Stow.Slot == 0);
		assert(State.GetItems().at(Bracelet).WieldLocation == LeftWrist);
		Apply({0xF7B0, Player, ++Sequence, 0x22, Bracelet, Player, 0, 0});
		ExpectWield({EInventoryIntent::Wield, SecondBracelet}, RightWrist);
		Apply({0xF7B0, Player, ++Sequence, 0x23, SecondBracelet, RightWrist});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Bracelet, LeftWrist});
		const FInventoryDecision Full = PlanInventoryAction(State, {EInventoryIntent::Use, ThirdBracelet}, 0);
		assert(Full.Type == EInventoryActionType::None && Full.Refusal == EInventoryRefusal::JewellerySlotsOccupied);
		assert(State.GetItems().at(Bracelet).WieldLocation == LeftWrist &&
			State.GetItems().at(SecondBracelet).WieldLocation == RightWrist);
	}

	static void TestClothingCoverage()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Doublet = 0x80000001;
		constexpr uint32_t Shirt = 0x80000002;
		constexpr uint32_t Pants = 0x80000003;
		constexpr uint32_t Pauldrons = 0x80000004;
		constexpr uint32_t Hauberk = 0x80000005;
		constexpr uint32_t Abdomen = 0x04;
		constexpr uint32_t ShirtLocations = 0x1E;
		constexpr uint32_t PantsLocations = 0xC4;
		constexpr uint32_t PauldronsLocation = 0x0800;
		constexpr uint32_t HauberkLocations = 0x1E00;
		FShadowState State;
		FInboundMessage Message;
		uint32_t Sequence = 0;
		const auto Apply = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};
		const auto Carry = [&](uint32_t Id, uint32_t ItemType, uint32_t Locations, uint32_t Priority)
		{
			constexpr uint32_t PlacementFields = (1u << 14) | (1u << 16) | (1u << 18);
			Apply({0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, 0, PlacementFields, 0, 0,
				ItemType, 0, Player, Locations, Priority});
		};
		Apply({0xF7B0, Player, ++Sequence, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		Carry(Doublet, 4, 0x06, 0x08);
		Carry(Shirt, 4, ShirtLocations, 0x08);
		Carry(Pants, 4, PantsLocations, 0x16);
		Carry(Pauldrons, 2, PauldronsLocation, 0x0800);
		Carry(Hauberk, 2, HauberkLocations, 0x3C00);
		Apply({0xF7B0, Player, ++Sequence, 0x23, Doublet, 0x06});
		const FInventoryDecision RefusedShirt = PlanInventoryAction(State, {EInventoryIntent::Use, Shirt}, 0);
		assert(RefusedShirt.Type == EInventoryActionType::None);
		assert(RefusedShirt.Refusal == EInventoryRefusal::ClothingOverlap && RefusedShirt.BlockingItemId == Doublet);
		assert(State.GetItems().at(Doublet).bWielded && !State.GetItems().at(Shirt).bWielded);

		const FInventoryDecision WearPants = PlanInventoryAction(State,
			{EInventoryIntent::WieldSlot, Pants, 0, 0, Abdomen}, 0);
		assert(WearPants.Type == EInventoryActionType::GetAndWield);
		assert(std::get<FWieldItem>(WearPants.Payload).LocationMask == PantsLocations);
		Apply({0xF7B0, Player, ++Sequence, 0x23, Pants, PantsLocations});
		assert(State.GetItems().at(Doublet).WieldLocation & Abdomen);
		assert(State.GetItems().at(Pants).WieldLocation & Abdomen);

		Apply({0xF7B0, Player, ++Sequence, 0x23, Pauldrons, PauldronsLocation});
		const FInventoryDecision RefusedHauberk = PlanInventoryAction(State, {EInventoryIntent::Use, Hauberk}, 0);
		assert(RefusedHauberk.Refusal == EInventoryRefusal::ClothingOverlap &&
			RefusedHauberk.BlockingItemId == Pauldrons);
		const FInventoryDecision ShoulderDrop = PlanInventoryAction(State,
			{EInventoryIntent::WieldSlot, Hauberk, 0, 0, PauldronsLocation}, 0);
		assert(ShoulderDrop.Type == EInventoryActionType::None &&
			ShoulderDrop.Refusal == EInventoryRefusal::ClothingOverlap && ShoulderDrop.BlockingItemId == Pauldrons);
		Apply({0xF7B0, Player, ++Sequence, 0x22, Pauldrons, Player, 0, 0});
		const FInventoryDecision WearHauberk = PlanInventoryAction(State, {EInventoryIntent::Use, Hauberk}, 0);
		assert(WearHauberk.Type == EInventoryActionType::GetAndWield);
		assert(std::get<FWieldItem>(WearHauberk.Payload).LocationMask == HauberkLocations);
		Apply({0xF7B0, Player, ++Sequence, 0x23, Hauberk, HauberkLocations});
		assert(State.GetItems().at(Hauberk).WieldLocation == HauberkLocations);
	}

	static void TestOccupiedEquipmentDrop()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Worn = 0x80000001;
		constexpr uint32_t Incoming = 0x80000002;
		constexpr uint32_t Launcher = 0x80000003;
		constexpr uint32_t Quarrels = 0x80000004;
		constexpr uint32_t AmmoSlot = 0x00800000;
		constexpr uint32_t MissileSlot = 0x00400000;
		FShadowState State;
		FInboundMessage Message{};
		uint32_t Sequence = 0;
		const auto Apply = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};
		const auto Enter = [&]()
		{
			State.Reset();
			Apply({0xF7B0, Player, ++Sequence, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
			Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x10, 8, 16});
		};
		for (uint32_t Slot : {0x00008000u, 0x04000000u, 0x10000000u})
		{
			Enter();
			for (uint32_t Id : {Worn, Incoming})
			{
				Apply({0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 8, 0, Slot});
			}
			Apply({0xF7B0, Player, ++Sequence, 0x23, Worn, Slot});
			Apply({0xF7B0, Player, ++Sequence, 0x22, Incoming, Player, 1, 0});
			const FInventoryIntent Drop{EInventoryIntent::WieldSlot, Incoming, 0, 0, Slot};
			const FInventoryDecision Stow = PlanInventoryAction(State, Drop, 0);
			assert(Stow.Type == EInventoryActionType::PutInContainer && Stow.bAnnounceWieldStow &&
				!Stow.bChooseWieldSlotAfterStow);
			const FPutInContainer& Move = std::get<FPutInContainer>(Stow.Payload);
			assert(Move.ItemId == Worn && Move.ContainerId == Player && Move.Slot == 0);
			assert(State.GetItems().at(Worn).WieldLocation == Slot);
			Apply({0xF7B0, Player, ++Sequence, 0x22, Worn, Player, 0, 0});
			const FInventoryDecision Wield = PlanInventoryAction(State, Drop, 0);
			assert(Wield.Type == EInventoryActionType::GetAndWield);
			const FWieldItem& Item = std::get<FWieldItem>(Wield.Payload);
			assert(Item.ItemId == Incoming && Item.LocationMask == Slot);
		}

		Enter();
		constexpr uint32_t StackFields = (1u << 8) | (1u << 12) | (1u << 13) | (1u << 16);
		const auto DescribeAmmo = [&](uint32_t Id, uint32_t Class, uint32_t Type, uint32_t Count)
		{
			Apply({0xF745, Id, 0x11, 0, 0, 0, 0, 0, 0, 0, StackFields, 0, Class, 0x100, 0,
				Type | (Count << 16), 250u | (AmmoSlot << 16), AmmoSlot >> 16});
		};
		DescribeAmmo(Worn, 123, 1, 47);
		DescribeAmmo(Incoming, 123, 1, 7);
		DescribeAmmo(Quarrels, 124, 2, 12);
		constexpr uint32_t LauncherFields = (1u << 8) | (1u << 9) | (1u << 16);
		Apply({0xF745, Launcher, 0x11, 0, 0, 0, 0, 0, 0, 0, LauncherFields, 0, 0, 0x100, 0,
			1u | (2u << 16), MissileSlot >> 8});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Launcher, MissileSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Worn, AmmoSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x22, Incoming, Player, 1, 0});
		Apply({0xF7B0, Player, ++Sequence, 0x22, Quarrels, Player, 2, 0});
		const FInventoryDecision Merge = PlanInventoryAction(State, {EInventoryIntent::WieldSlot, Incoming, 0, 0, AmmoSlot}, 0);
		assert(Merge.Type == EInventoryActionType::MergeStacks);
		const FStackMerge& Stacks = std::get<FStackMerge>(Merge.Payload);
		assert(Stacks.SourceId == Incoming && Stacks.DestinationId == Worn && Stacks.Amount == 7);
		const FInventoryDecision Mismatch = PlanInventoryAction(State, {EInventoryIntent::WieldSlot, Quarrels, 0, 0, AmmoSlot}, 0);
		assert(Mismatch.Type == EInventoryActionType::None &&
			Mismatch.Refusal == EInventoryRefusal::AmmoIncompatibleWithLauncher && Mismatch.BlockingItemId == Launcher);
		assert(State.GetItems().at(Worn).WieldLocation == AmmoSlot && !State.GetItems().at(Incoming).bWielded);
	}

	static void TestOffHandSlotPlacement()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t MainDagger = 0x80000001;
		constexpr uint32_t OffHandDagger = 0x80000002;
		constexpr uint32_t Shield = 0x80000003;
		constexpr uint32_t Ammo = 0x80000004;
		constexpr uint32_t Axe = 0x80000005;
		constexpr uint32_t MeleeSlot = 0x00100000;
		constexpr uint32_t OffHandSlot = 0x00200000;
		constexpr uint32_t AmmoSlot = 0x00800000;
		constexpr uint32_t TwoHandedSlot = 0x02000000;
		FShadowState State;
		FInboundMessage Message;
		uint32_t Sequence = 0;
		const auto Apply = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};
		Apply({0xF7B0, Player, ++Sequence, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x10, 8, 16});
		Apply({0xF745, MainDagger, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 1, 0, MeleeSlot});
		Apply({0xF745, OffHandDagger, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 1, 0, MeleeSlot});
		Apply({0xF745, Shield, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 2, 0, OffHandSlot});
		Apply({0xF745, Ammo, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 0x100, 0, AmmoSlot});
		Apply({0xF745, Axe, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 1, 0, TwoHandedSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x23, MainDagger, MeleeSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Shield, OffHandSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Ammo, AmmoSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x22, OffHandDagger, Player, 1, 0});

		const FInventoryIntent EquipDagger{EInventoryIntent::WieldSlot, OffHandDagger, 0, 0, OffHandSlot};
		const FInventoryDecision StowShield = PlanInventoryAction(State, EquipDagger, 0);
		assert(StowShield.Type == EInventoryActionType::PutInContainer);
		assert(std::get<FPutInContainer>(StowShield.Payload).ItemId == Shield);
		assert(State.GetItems().at(Shield).bWielded);
		Apply({0xF7B0, Player, ++Sequence, 0x22, Shield, Player, 0, 0});
		const FInventoryDecision WieldDagger = PlanInventoryAction(State, EquipDagger, 0);
		assert(WieldDagger.Type == EInventoryActionType::GetAndWield);
		assert(std::get<FWieldItem>(WieldDagger.Payload).LocationMask == OffHandSlot);
		Apply({0xF7B0, Player, ++Sequence, 0x23, OffHandDagger, OffHandSlot});
		const FInventoryDecision WieldShield = PlanInventoryAction(State,
			{EInventoryIntent::WieldSlot, Shield, 0, 0, OffHandSlot}, 0);
		assert(WieldShield.Type == EInventoryActionType::PutInContainer);
		assert(std::get<FPutInContainer>(WieldShield.Payload).ItemId == OffHandDagger);
		assert(State.GetItems().at(MainDagger).WieldLocation == MeleeSlot);
		assert(State.GetItems().at(Ammo).WieldLocation == AmmoSlot);
		const FInventoryDecision Incompatible = PlanInventoryAction(State,
			{EInventoryIntent::WieldSlot, Ammo, 0, 0, OffHandSlot}, 0);
		assert(Incompatible.Refusal == EInventoryRefusal::InvalidDestination);

		Apply({0xF7B0, Player, ++Sequence, 0x22, MainDagger, Player, 0, 0});
		Apply({0xF7B0, Player, ++Sequence, 0x22, OffHandDagger, Player, 1, 0});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Axe, TwoHandedSlot});
		for (uint32_t Item : {OffHandDagger, Shield})
		{
			const FInventoryDecision Blocked = PlanInventoryAction(State,
				{EInventoryIntent::WieldSlot, Item, 0, 0, OffHandSlot}, 0);
			assert(Blocked.Refusal == EInventoryRefusal::OffHandBlockedByReadyWeapon);
			assert(Blocked.Type == EInventoryActionType::None);
		}
		assert(State.GetItems().at(Axe).WieldLocation == TwoHandedSlot);

		constexpr uint32_t FlexibleDagger = 0x80000006;
		Apply({0xF745, FlexibleDagger, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 1, 0, MeleeSlot | OffHandSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x22, FlexibleDagger, Player, 3, 0});
		const FInventoryIntent AutoWield{EInventoryIntent::Wield, FlexibleDagger};
		const FInventoryDecision StowAxe = PlanInventoryAction(State, AutoWield, 0);
		assert(StowAxe.Type == EInventoryActionType::PutInContainer);
		assert(std::get<FPutInContainer>(StowAxe.Payload).ItemId == Axe);
		Apply({0xF7B0, Player, ++Sequence, 0x22, Axe, Player, 2, 0});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Shield, OffHandSlot});
		const FInventoryDecision WieldMainHand = PlanInventoryAction(State, AutoWield, 0);
		assert(WieldMainHand.Type == EInventoryActionType::GetAndWield);
		assert(std::get<FWieldItem>(WieldMainHand.Payload).LocationMask == MeleeSlot);
		assert(State.GetItems().at(Shield).WieldLocation == OffHandSlot);
	}

	static void TestTwoHandedWeaponReplacement()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Dagger = 0x80000001;
		constexpr uint32_t Shield = 0x80000002;
		constexpr uint32_t Axe = 0x80000003;
		constexpr uint32_t Ammo = 0x80000004;
		constexpr uint32_t MeleeSlot = 0x00100000;
		constexpr uint32_t ShieldSlot = 0x00200000;
		constexpr uint32_t TwoHandedSlot = 0x02000000;
		constexpr uint32_t AmmoSlot = 0x00800000;
		FShadowState State;
		FInboundMessage Message;
		uint32_t Sequence = 0;
		const auto Apply = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};
		Apply({0xF7B0, Player, ++Sequence, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x10, 8, 16});
		Apply({0xF745, Dagger, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 1, 0, MeleeSlot});
		Apply({0xF745, Shield, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 2, 0, ShieldSlot});
		Apply({0xF745, Axe, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 1, 0, TwoHandedSlot});
		Apply({0xF745, Ammo, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 0x100, 0, AmmoSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x22, Axe, Player, 0, 0});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Dagger, MeleeSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Shield, ShieldSlot});
		Apply({0xF7B0, Player, ++Sequence, 0x23, Ammo, AmmoSlot});

		const FInventoryDecision First = PlanInventoryAction(State, {EInventoryIntent::Use, Axe}, 0);
		assert(First.Type == EInventoryActionType::PutInContainer);
		assert(std::get<FPutInContainer>(First.Payload).ItemId == Dagger);
		Apply({0xF7B0, Player, ++Sequence, 0x22, Dagger, Player, 0, 0});
		const FInventoryDecision Second = PlanInventoryAction(State, {EInventoryIntent::Wield, Axe}, 0);
		assert(Second.Type == EInventoryActionType::PutInContainer);
		const FPutInContainer& ShieldMove = std::get<FPutInContainer>(Second.Payload);
		assert(ShieldMove.ItemId == Shield && ShieldMove.ContainerId == Player);
		assert(State.GetItems().at(Shield).bWielded);
		Apply({0xF7B0, Player, ++Sequence, 0x22, Shield, Player, 0, 0});
		const FInventoryDecision Final = PlanInventoryAction(State, {EInventoryIntent::Wield, Axe}, 0);
		assert(Final.Type == EInventoryActionType::GetAndWield);
		assert(std::get<FWieldItem>(Final.Payload).LocationMask == TwoHandedSlot);
		assert(State.GetItems().at(Ammo).bWielded);
	}

	static void TestLauncherShieldReplacement()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Ammo = 0x80000001;
		constexpr uint32_t Shield = 0x80000002;
		constexpr uint32_t Launcher = 0x80000003;
		constexpr uint32_t ShieldSlot = 0x00200000;
		constexpr uint32_t MissileSlot = 0x00400000;
		constexpr uint32_t AmmoSlot = 0x00800000;
		constexpr uint32_t AmmoAndCombatUseMask = (1u << 16) | (1u << 9) | (1u << 8);
		for (uint32_t AmmoType : {0u, 1u, 2u, 4u})
		{
			FShadowState State;
			FInboundMessage Message;
			uint32_t Sequence = 0;
			const auto Apply = [&](std::initializer_list<uint32_t> Words)
			{
				std::vector<uint8_t> Bytes;
				AppendWords(Bytes, Words);
				assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
			};
			Apply({0xF7B0, Player, ++Sequence, 0x13, 0, 1, 0, Player, 0, 0, 0, 0, 0});
			Apply({0xF745, Player, 0x11, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0x10, 8, 16});
			Apply({0xF745, Shield, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 16, 0, 0, 2, 0, ShieldSlot});
			// AmmoType (u16) and CombatUse (u8) precede the unaligned u32 location.
			Apply({0xF745, Launcher, 0x11, 0, 0, 0, 0, 0, 0, 0, AmmoAndCombatUseMask, 0, 0, 0x100, 0,
				AmmoType | (2u << 16), MissileSlot >> 8});
			const uint32_t ReadiedAmmoType = AmmoType == 1 ? 2 : AmmoType;
			Apply({0xF745, Ammo, 0x11, 0, 0, 0, 0, 0, 0, 0, AmmoAndCombatUseMask, 0, 0, 0x100, 0,
				ReadiedAmmoType, AmmoSlot >> 8});
			Apply({0xF7B0, Player, ++Sequence, 0x22, Shield, Player, 1, 0});
			Apply({0xF7B0, Player, ++Sequence, 0x23, Launcher, MissileSlot});
			Apply({0xF7B0, Player, ++Sequence, 0x23, Ammo, AmmoSlot});
			for (EInventoryIntent Kind : {EInventoryIntent::Use, EInventoryIntent::Wield, EInventoryIntent::WieldSlot})
			{
				const FInventoryDecision Blocked = PlanInventoryAction(State, {Kind, Shield, 0, 0, ShieldSlot}, 0);
				if (AmmoType == 0)
				{
					assert(Blocked.Type == EInventoryActionType::GetAndWield);
				}
				else
				{
					assert(Blocked.Type == EInventoryActionType::None);
					assert(Blocked.Refusal == EInventoryRefusal::OffHandBlockedByReadyWeapon);
					assert(FindEquippedWeaponBlockingOffHand(State) == Launcher);
				}
			}
			assert(State.GetItems().at(Launcher).bWielded && State.GetItems().at(Ammo).bWielded);
			if (AmmoType == 0)
			{
				continue;
			}

			Apply({0xF7B0, Player, ++Sequence, 0x22, Launcher, Player, 0, 0});
			Apply({0xF7B0, Player, ++Sequence, 0x23, Shield, ShieldSlot});
			const FInventoryDecision Stow = PlanInventoryAction(State, {EInventoryIntent::Wield, Launcher}, 0);
			assert(Stow.Type == EInventoryActionType::PutInContainer);
			assert(std::get<FPutInContainer>(Stow.Payload).ItemId == Shield);
			Apply({0xF7B0, Player, ++Sequence, 0x22, Shield, Player, 1, 0});
			if (ReadiedAmmoType != AmmoType)
			{
				const FInventoryDecision StowAmmo = PlanInventoryAction(State, {EInventoryIntent::Wield, Launcher}, 0);
				assert(StowAmmo.Type == EInventoryActionType::PutInContainer);
				assert(std::get<FPutInContainer>(StowAmmo.Payload).ItemId == Ammo);
				Apply({0xF7B0, Player, ++Sequence, 0x22, Ammo, Player, 2, 0});
			}
			const FInventoryDecision Wield = PlanInventoryAction(State, {EInventoryIntent::Wield, Launcher}, 0);
			assert(Wield.Type == EInventoryActionType::GetAndWield);
			assert(State.GetItems().at(Ammo).bWielded == (ReadiedAmmoType == AmmoType));
		}
	}

	static void TestPurgePreservesNewCooldownAndVitae()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Cooldown = 0x8001;
		constexpr uint32_t Vitae = 666;
		constexpr uint32_t Ordinary = 42;
		FShadowState State;
		FInboundMessage Message{};
		uint32_t Sequence = 0;
		const auto Apply = [&](uint32_t Type, std::initializer_list<uint32_t> Body)
		{
			std::vector<uint8_t> Wire;
			AppendWords(Wire, {0xF7B0, Player, ++Sequence, Type});
			AppendWords(Wire, Body);
			assert(State.Consume(Wire.data(), Wire.size(), Message) == EInboundDecode::Decoded);
		};
		const auto Update = [&](uint32_t Id, uint32_t ModifierType)
		{
			// Version 0 record, with a 30-second duration and no spell set id.
			Apply(0x02C2, {Id, 0, 1, 0, 0, 0, 0x403E0000, Player, 0, 0, 0, 0, ModifierType, 0, 0});
		};

		Apply(0x0013, {0, 1, 0, Player, 0, 0, 0, 0, 0});
		Update(Cooldown, 0x01000000);
		Update(Vitae, 0x00804000);
		Update(Ordinary, 0x00004000);
		assert(State.GetEnchantments().size() == 3);
		Apply(0x02C6, {});
		assert(State.GetEnchantments().count(Cooldown) == 1);
		assert(State.GetEnchantments().count(Vitae) == 1);
		assert(State.GetEnchantments().count(Ordinary) == 0);
		assert(State.IsCooldownOrVitae(Cooldown));
		assert(State.IsCooldownOrVitae(Vitae));
	}

	static void TestKeepsPlayerOptionsAndWorldName()
	{
		// Retail's automatic UI layout file is named for the world and the character, and its windows read the
		// player module's options (re/wire/ui-layout-state.md).
		FShadowState State;
		FInboundMessage Message{};
		std::vector<uint8_t> World;
		AppendWords(World, {0xF7E1, 0x1234, 0});
		World.insert(World.end(), {0xFF, 0xFF, 5, 0, 0, 0, 'W', 'o', 'r', 'l', 'd', 0});
		assert(State.Consume(World.data(), World.size(), Message) == EInboundDecode::Decoded);
		assert(State.GetWorldName() == "World" && !State.GetPlayerOptions());

		std::vector<uint8_t> Description;
		AppendWords(Description, {0xF7B0, 0x50001234, 1, 0x0013, 0, 1, 0, 0x50001234, 0, 0, 0, 0, 0});
		assert(State.Consume(Description.data(), Description.size(), Message) == EInboundDecode::Decoded);
		assert(State.GetPlayerOptions() && State.GetPlayerOptions()->SecondaryOptions == 0x02948700u);
		// A fellowship invitation (type 4) stays open with the server's words until its ConfirmationDone; another
		// context's done leaves it.
		std::vector<uint8_t> Request;
		AppendWords(Request, {0xF7B0, 0x50001234, 2, 0x0274, 4, 77});
		Request.insert(Request.end(), {2, 0, 'H', 'i'});
		assert(State.Consume(Request.data(), Request.size(), Message) == EInboundDecode::Decoded);
		const FShadowConfirmation* Open = State.FindConfirmation(4);
		assert(Open && Open->Context == 77 && Open->Prompt == "Hi" && !State.FindConfirmation(1));
		std::vector<uint8_t> OtherDone;
		AppendWords(OtherDone, {0xF7B0, 0x50001234, 3, 0x0276, 4, 76});
		OtherDone.insert(OtherDone.end(), {0, 0, 0, 0});
		const EInboundDecode OtherResult = State.Consume(OtherDone.data(), OtherDone.size(), Message);
		assert(OtherResult == EInboundDecode::Decoded && State.FindConfirmation(4));
		std::vector<uint8_t> Done;
		AppendWords(Done, {0xF7B0, 0x50001234, 4, 0x0276, 4, 77});
		Done.insert(Done.end(), {0, 0, 0, 0});
		assert(State.Consume(Done.data(), Done.size(), Message) == EInboundDecode::Decoded && !State.FindConfirmation(4));

		// Another character, or a reset within the session, drops the module but keeps the login's world.
		State.Reset();
		assert(!State.GetPlayerOptions() && State.GetWorldName() == "World");
	}

	static void TestPrivateVitalCurrentKeys()
	{
		// Recorded GDLE 0x02E7 PrivateUpdateAttribute2nd frames: GDLE sends keys 2/4/6 (current Health/Stamina/Mana)
		// for live vital updates, damage, regen, death and respawn instead of 0x02E9 PrivateUpdateAttribute2ndLevel.
		constexpr uint32_t Player = 0x50000005;
		FShadowState State;
		FInboundMessage Message{};
		std::vector<uint8_t> Description;
		AppendWords(Description, {0xF7B0, Player, 1, 0x0013, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		assert(State.Consume(Description.data(), Description.size(), Message) == EInboundDecode::Decoded);

		const auto FeedRaw = [&](std::initializer_list<uint8_t> Raw)
		{
			const std::vector<uint8_t> Bytes(Raw);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};

		// key=2 (CurrentHealth=475000, seq=1), key=4 (CurrentStamina=950000, seq=1), key=6 (CurrentMana=950000, seq=1).
		FeedRaw({0xe7, 0x02, 0x00, 0x00, 0x01, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
			0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x78, 0x3f, 0x07, 0x00});
		FeedRaw({0xe7, 0x02, 0x00, 0x00, 0x01, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
			0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xf0, 0x7e, 0x0e, 0x00});
		FeedRaw({0xe7, 0x02, 0x00, 0x00, 0x01, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
			0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xf0, 0x7e, 0x0e, 0x00});
		const FPlayerDescriptionAttributes& Attributes = State.GetQualities()->Attributes;
		assert(Attributes.Vitals[0].CurrentValue == 475000);
		assert(Attributes.Vitals[1].CurrentValue == 950000);
		assert(Attributes.Vitals[2].CurrentValue == 950000);
		assert((Attributes.WireMask & 0x1C0u) == 0x1C0u);

		// RaiseVital sends key=1 (seq=1, ranks=3, init=5, xp=500, cur=475000); its sequence is independent from key=2 (seq=1).
		FeedRaw({0xe7, 0x02, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,
			0x05, 0x00, 0x00, 0x00, 0xf4, 0x01, 0x00, 0x00, 0x78, 0x3f, 0x07, 0x00});
		assert(Attributes.Vitals[0].Attribute.Ranks == 3);
		assert(Attributes.Vitals[0].Attribute.InitialLevel == 5);
		assert(Attributes.Vitals[0].Attribute.PointsSpent == 500);
		assert(Attributes.Vitals[0].CurrentValue == 475000);

		// Recorded GDLE death (key=2, seq=2, cur=0) carries zeroed attribute fields; even keys update only CurrentValue
		// so Ranks, InitialLevel and PointsSpent remain intact for maximum vital calculation.
		FeedRaw({0xe7, 0x02, 0x00, 0x00, 0x02, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
			0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
		assert(Attributes.Vitals[0].CurrentValue == 0);
		assert(Attributes.Vitals[0].Attribute.Ranks == 3);
		assert(Attributes.Vitals[0].Attribute.InitialLevel == 5);
		assert(Attributes.Vitals[0].Attribute.PointsSpent == 500);

		// Regen tick sends key=2 (seq=3, ranks=3, init=0, xp=500, cur=475003) and still preserves InitialLevel.
		FeedRaw({0xe7, 0x02, 0x00, 0x00, 0x03, 0x02, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,
			0x00, 0x00, 0x00, 0x00, 0xf4, 0x01, 0x00, 0x00, 0x7b, 0x3f, 0x07, 0x00});
		assert(Attributes.Vitals[0].CurrentValue == 475003);
		assert(Attributes.Vitals[0].Attribute.Ranks == 3);
		assert(Attributes.Vitals[0].Attribute.InitialLevel == 5);
		assert(Attributes.Vitals[0].Attribute.PointsSpent == 500);

		// A stale key=2 (seq=1) is ignored after seq=3.
		FeedRaw({0xe7, 0x02, 0x00, 0x00, 0x01, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
			0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
		assert(Attributes.Vitals[0].CurrentValue == 475003);
	}

	static void TestTradeContainerUpdateWithoutPutInContainer()
	{
		// Recorded GDLE Secure Trade completion: GDLE transfers the received item with 0x02DA UpdateInstanceID
		// (Key=2 ContainerId) + PickupEvent, without sending 0xF7B0/0x0022 PutInContainer.
		constexpr uint32_t Player = 0x50000005;
		constexpr uint32_t Partner = 0x50000007;
		constexpr uint32_t GivenItem = 0x80001AF9;
		constexpr uint32_t ReceivedItem = 0x80001B04;
		constexpr uint32_t SlottedItem = 0x80001EDA;
		constexpr uint32_t WieldedItem = 0x80001EDB;
		FShadowState State;
		FInboundMessage Message{};
		const auto ApplyWords = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Bytes;
			AppendWords(Bytes, Words);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};
		const auto FeedRaw = [&](std::initializer_list<uint8_t> Raw)
		{
			const std::vector<uint8_t> Bytes(Raw);
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		};

		ApplyWords({0xF7B0, Player, 1, 0x0013, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		assert(!State.SetLocalTradeAccepted(true)); // No trade open yet.

		// Player carries GivenItem; Partner carries ReceivedItem (created during AddToTrade with Container=Partner).
		ApplyWords({0xF745, GivenItem, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 14, 0, 0, 8, 0, Player});
		ApplyWords({0xF745, ReceivedItem, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 14, 0, 0, 8, 0, Partner});
		assert(State.IsItemOwned(GivenItem));
		assert(!State.IsItemOwned(ReceivedItem));

		// Recorded GDLE RegisterTrade + AddToTrade (both sides).
		FeedRaw({0xb0, 0xf7, 0x00, 0x00, 0x05, 0x00, 0x00, 0x50, 0x0a, 0x00, 0x00, 0x00, 0xfd, 0x01, 0x00, 0x00,
			0x05, 0x00, 0x00, 0x50, 0x07, 0x00, 0x00, 0x50, 0xc9, 0x69, 0xb5, 0x5d, 0x4e, 0xa6, 0xc9, 0x41});
		FeedRaw({0xb0, 0xf7, 0x00, 0x00, 0x05, 0x00, 0x00, 0x50, 0x10, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00,
			0xf9, 0x1a, 0x00, 0x80, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
		FeedRaw({0xb0, 0xf7, 0x00, 0x00, 0x05, 0x00, 0x00, 0x50, 0x11, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00,
			0x04, 0x1b, 0x00, 0x80, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
		assert(State.SetLocalTradeAccepted(true) && State.GetTrade().bAccepted);
		assert(State.SetLocalTradeAccepted(false) && !State.GetTrade().bAccepted);
		assert(State.SetLocalTradeAccepted(true) && State.GetTrade().bAccepted);

		// Recorded GDLE trade completion: Pickup(Given) + RemoveItem(Given) + 0x02DA(Received->Player) + Pickup(Received) + 0x529 + ResetTrade.
		FeedRaw({0x4a, 0xf7, 0x00, 0x00, 0xf9, 0x1a, 0x00, 0x80, 0x01, 0x00, 0x01, 0x00});
		FeedRaw({0xb0, 0xf7, 0x00, 0x00, 0x05, 0x00, 0x00, 0x50, 0x12, 0x00, 0x00, 0x00, 0x24, 0x00, 0x00, 0x00,
			0xf9, 0x1a, 0x00, 0x80});
		FeedRaw({0xda, 0x02, 0x00, 0x00, 0x01, 0x04, 0x1b, 0x00, 0x80, 0x02, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x50});
		FeedRaw({0x4a, 0xf7, 0x00, 0x00, 0x04, 0x1b, 0x00, 0x80, 0x01, 0x00, 0x01, 0x00});
		FeedRaw({0xb0, 0xf7, 0x00, 0x00, 0x05, 0x00, 0x00, 0x50, 0x13, 0x00, 0x00, 0x00, 0x8a, 0x02, 0x00, 0x00,
			0x29, 0x05, 0x00, 0x00});
		FeedRaw({0xb0, 0xf7, 0x00, 0x00, 0x05, 0x00, 0x00, 0x50, 0x14, 0x00, 0x00, 0x00, 0x05, 0x02, 0x00, 0x00,
			0x05, 0x00, 0x00, 0x50});
		assert(!State.IsItemOwned(GivenItem));
		assert(State.IsItemOwned(ReceivedItem));
		assert(State.GetItems().at(ReceivedItem).ParentId == Player && !State.GetItems().at(ReceivedItem).bWielded);
		assert(State.GetObjects().at(ReceivedItem).Description.Weenie.ContainerId == Player);
		assert(State.GetTrade().SelfItems.empty() && State.GetTrade().PartnerItems.empty() && !State.GetTrade().bAccepted);

		// Recorded GDLE CloseTrade prevents further local acceptance writes.
		FeedRaw({0xb0, 0xf7, 0x00, 0x00, 0x05, 0x00, 0x00, 0x50, 0x15, 0x00, 0x00, 0x00, 0xff, 0x01, 0x00, 0x00,
			0x51, 0x00, 0x00, 0x00});
		assert(!State.SetLocalTradeAccepted(true));

		// When PutInContainer already placed an item in Player, a follow-up 0x02DA keeps its slot, pack flag and source.
		ApplyWords({0xF7B0, Player, 0x16, 0x0022, SlottedItem, Player, 3, 0});
		FeedRaw({0xda, 0x02, 0x00, 0x00, 0x01, 0xda, 0x1e, 0x00, 0x80, 0x02, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x50});
		const FShadowItem& Slotted = State.GetItems().at(SlottedItem);
		assert(Slotted.ParentId == Player && Slotted.InventoryOrdinal == 3u && Slotted.IsPackSlot == false &&
			Slotted.Source.Event == 0x0022u);

		// Clearing ContainerId (Value=0) or a self-parent cycle does not unwield an equipped item.
		ApplyWords({0xF7B0, Player, 0x17, 0x0023, WieldedItem, 0x00100000});
		FeedRaw({0xda, 0x02, 0x00, 0x00, 0x02, 0xdb, 0x1e, 0x00, 0x80, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00});
		FeedRaw({0xda, 0x02, 0x00, 0x00, 0x03, 0xdb, 0x1e, 0x00, 0x80, 0x02, 0x00, 0x00, 0x00, 0xdb, 0x1e, 0x00, 0x80});
		const FShadowItem& Wielded = State.GetItems().at(WieldedItem);
		assert(Wielded.ParentId == Player && Wielded.bWielded && Wielded.WieldLocation == 0x00100000u);
	}
}

int main()
{
	AcCore::Tests::TestPrivateQuality();
	AcCore::Tests::TestLandblockVisibility();
	AcCore::Tests::TestDeferredPickup();
	AcCore::Tests::TestDeferredParent();
	AcCore::Tests::TestHiddenParentDrawsChildren();
	AcCore::Tests::TestDeferredPhysicsInstances();
	AcCore::Tests::TestDeferredPhysicsHalfRange();
	AcCore::Tests::TestRadarEnvironment();
	AcCore::Tests::TestFriendsProjection();
	AcCore::Tests::TestTitleUpdates();
	AcCore::Tests::TestHouseRestrictionUpdates();
	AcCore::Tests::TestInventoryPlacementDecisions();
	AcCore::Tests::TestPickUpOwnedStack();
	AcCore::Tests::TestExternalStackPlacement();
	AcCore::Tests::TestWeaponReadyReplacement();
	AcCore::Tests::TestOffHandSlotPlacement();
	AcCore::Tests::TestPairedJewellery();
	AcCore::Tests::TestClothingCoverage();
	AcCore::Tests::TestOccupiedEquipmentDrop();
	AcCore::Tests::TestTwoHandedWeaponReplacement();
	AcCore::Tests::TestLauncherShieldReplacement();
	AcCore::Tests::TestPurgePreservesNewCooldownAndVitae();
	AcCore::Tests::TestKeepsPlayerOptionsAndWorldName();
	AcCore::Tests::TestPrivateVitalCurrentKeys();
	AcCore::Tests::TestTradeContainerUpdateWithoutPutInContainer();
}
