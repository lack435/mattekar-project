#include "AcCore/AcShadowState.h"
#include "AcCore/AcDerivedQualities.h"
#include "AcCore/AcInventoryGameplay.h"
#include "AcCore/AcSmartBoxFrame.h"
#include "ShadowStateEquipmentTests.h"

#include <cassert>
#include <initializer_list>
#include <utility>
#include <vector>

namespace AcCore::Tests
{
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
		assert(Skills.at(10).AdvancementClass == 2 && Skills.at(10).WireInitialLevel == 25 && Skills.at(10).WireRanks == 0);
		ApplyDelta(0x02DF, 7, 10, 19);
		assert(Skills.at(10).WireInitialLevel == 25);

		ApplyDelta(0x02DF, 255, 11, 20);
		ApplyDelta(0x02DF, 0, 11, 21);
		assert(Skills.at(11).WireInitialLevel == 21);
		ApplyDelta(0x02DF, 128, 11, 22);
		assert(Skills.at(11).WireInitialLevel == 21);

		ApplyDelta(0x02DF, 128, 12, 30);
		ApplyDelta(0x02DF, 0, 12, 31);
		assert(Skills.at(12).WireInitialLevel == 31);
	}

	// #9038: a level update sets the initial level and leaves the invested ranks and experience, and each public
	// twin reaches the player's stats but never another object's.
	static void TestStatLevelUpdates()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Creature = 0x80000001;
		FShadowState State;
		FInboundMessage Message{};
		uint8_t Stamp = 0;
		const auto Apply = [&](uint32_t Opcode, std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Wire;
			AppendWords(Wire, {Opcode});
			Wire.push_back(++Stamp);
			AppendWords(Wire, Words);
			assert(State.Consume(Wire.data(), Wire.size() - 1, Message) == EInboundDecode::Malformed);
			assert(State.Consume(Wire.data(), Wire.size(), Message) == EInboundDecode::Decoded);
		};
		std::vector<uint8_t> Login;
		AppendWords(Login, {0xF7B0, Player, 1, 0x0013, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		assert(State.Consume(Login.data(), Login.size(), Message) == EInboundDecode::Decoded);
		const FPlayerDescriptionAttributes& Attributes = State.GetQualities()->Attributes;
		const auto& Skills = State.GetQualities()->Skills.Entries;
		FQualityTables Tables{};
		Tables.Skills[6] = {1, {0, 0, 0, 1, 0, 0}};
		Tables.TrainedExperience = {0, 10, 20, 50};
		const auto GetSkill = [&]
		{
			return FDerivedQualities(*State.GetQualities(), State.GetEnchantmentRegistry(), Tables).GetSkill(6, true);
		};

		// Version 1, 2 ranks, trained, 20 experience, initial level 5.
		Apply(0x02DD, {6, 0x00010002, 2, 20, 5, 0, 0, 0});
		assert(GetSkill() == 7u);
		Apply(0x02DF, {6, 70000});
		assert(GetSkill() == 70002u);
		assert(Skills.at(6).WireRanks == 2 && Skills.at(6).WireExperienceSpent == 20);
		// Version 0: the start of 10 is experience, so the skill keeps its one rank under the new level.
		Apply(0x02DD, {6, 0, 2, 0, 10, 0, 0, 0});
		assert(GetSkill() == 1u);
		Apply(0x02DF, {6, 30});
		assert(GetSkill() == 31u);

		Apply(0x02E5, {3, 80});
		assert(Attributes.Attributes[2].InitialLevel == 80 && Attributes.Attributes[2].Ranks == 0);
		assert(Attributes.WireMask & (1u << 2));
		Apply(0x02E3, {1, 4, 60, 900});
		Apply(0x02E5, {1, 100});
		assert(Attributes.Attributes[0].InitialLevel == 100 && Attributes.Attributes[0].Ranks == 4 &&
			Attributes.Attributes[0].PointsSpent == 900);

		for (const uint32_t Target : {Player, Creature})
		{
			const uint32_t Extra = Target == Player ? 0u : 1000u;
			Apply(0x02DE, {Target, 7, 0x00010003, 2, 40 + Extra, 5, 0, 0, 0});
			assert(Message.ObjectId == Target);
			Apply(0x02E0, {Target, 7, 12 + Extra});
			Apply(0x02E2, {Target, 7, 3 + Extra});
			Apply(0x02E4, {Target, 2, 6 + Extra, 50, 700});
			Apply(0x02E6, {Target, 2, 55 + Extra});
			Apply(0x02E8, {Target, 3, 8 + Extra, 9, 300, 40});
			Apply(0x02EA, {Target, 4, 33 + Extra});
			assert(Skills.at(7).WireRanks == 3 && Skills.at(7).WireExperienceSpent == 40);
			assert(Skills.at(7).WireInitialLevel == 12 && Skills.at(7).AdvancementClass == 3);
			assert(Attributes.Attributes[1].Ranks == 6 && Attributes.Attributes[1].InitialLevel == 55);
			assert(Attributes.Vitals[1].Attribute.Ranks == 8 && Attributes.Vitals[1].CurrentValue == 33);
		}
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
		constexpr uint32_t TwoAway = 0x8000000C;
		constexpr uint32_t Holtburg = 0xA9B40019;
		constexpr uint32_t Shoushi = 0xDA550019;
		// The server tracks the player's landblock and its eight neighbours; one further out it forgets (#8244).
		constexpr uint32_t ShoushiNeighbour = 0xD9540001;
		constexpr uint32_t ShoushiTwoAway = 0xD8560001;
		FShadowState State;
		ConsumePhysics(State, {CreatePlayerMessageType, Player});
		for (const uint32_t Id :
			{Player, OldCreature, Pack, Packed, Wielded, Chest, ChestItem, TradeItem, PlayerParent, PlayerChild})
		{
			CreatePlaced(State, Id, 1, {}, Holtburg);
		}
		CreatePlaced(State, Destination, 1, {}, ShoushiNeighbour);
		CreatePlaced(State, TwoAway, 1, {}, ShoushiTwoAway);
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
		assert((Away.Departed == std::vector<uint32_t>{OldCreature, Attached, TwoAway}));
		assert(Away.Expired.empty());
		for (const uint32_t Id :
			{Player, Pack, Packed, Wielded, Chest, ChestItem, TradeItem, Destination, PlayerParent, PlayerChild})
		{
			assert(!State.GetObjects().at(Id).VisibilityExpiry);
		}
		const auto Back = State.UpdateObjectVisibility(Holtburg, Chest, 24.0);
		assert((Back.Returned == std::vector<uint32_t>{OldCreature, Attached}));
		assert((Back.Departed == std::vector<uint32_t>{Destination}));
		assert(Back.Expired.empty());

		State.UpdateObjectVisibility(Shoushi, Chest, 25.0);
		bool bServerDeleted = false;
		ConsumePhysics(State, {DeleteObjectMessageType, Attached, 1},
			[&](const FInboundMessage& Message) { bServerDeleted = Message.DeletedObject.has_value(); });
		assert(bServerDeleted);
		// TwoAway, two landblocks out the whole time, is forgotten with them: the server stopped tracking it and sends
		// no delete when it decays, so a corpse there would otherwise ghost (#8244).
		// ACE can still know it until the heartbeat after its own 25 s, and would not send it again, so keep it past that.
		assert(State.UpdateObjectVisibility(Shoushi, Chest, 31.0).Expired.empty());
		assert((State.UpdateObjectVisibility(Shoushi, Chest, 32.0).Expired == std::vector<uint32_t>{TwoAway}));
		assert(!State.GetObjects().count(TwoAway) && State.GetObjects().count(Destination));
		assert((State.UpdateObjectVisibility(Shoushi, Chest, 56.0).Expired == std::vector<uint32_t>{OldCreature}));
		assert(!State.GetObjects().count(OldCreature) && !State.GetObjects().count(Attached));
		// A late ACE delete after local expiry must not delete a same-stamp create on return.
		ConsumePhysics(State, {DeleteObjectMessageType, OldCreature, 1});
		CreatePlaced(State, OldCreature, 1, {}, Holtburg);
		assert(State.GetObjects().count(OldCreature));
		assert(State.IsItemOwned(Packed) && State.IsItemOwned(Wielded));
		assert((State.UpdateObjectVisibility(Shoushi, 0, 57.0).Departed ==
			std::vector<uint32_t>{OldCreature, Chest, ChestItem}));
	}

	// #8244: a corpse left in a dungeon room the player no longer sees is forgotten, as ACE sends no delete for it.
	static void TestEnclosedCellVisibility()
	{
		constexpr uint32_t Player = 0x50000001;
		constexpr uint32_t Near = 0x80000002;
		constexpr uint32_t Far = 0x80000003;
		constexpr uint32_t OtherBlock = 0x80000004;
		constexpr uint32_t Outdoor = 0x80000005;
		constexpr uint32_t Hall = 0x00A40162;
		constexpr uint32_t Room = 0x00A40200;
		FShadowState State;
		ConsumePhysics(State, {CreatePlayerMessageType, Player});
		CreatePlaced(State, Player, 1, {}, Hall);
		CreatePlaced(State, Near, 1, {}, 0x00A40163);
		CreatePlaced(State, Far, 1, {}, Room);
		CreatePlaced(State, OtherBlock, 1, {}, 0x00A50105);
		CreatePlaced(State, Outdoor, 1, {}, 0x00A40020);
		const std::vector<uint16_t> HallSees{0x0163};
		const std::vector<uint16_t> RoomSees{0x0162};

		assert((State.UpdateObjectVisibility(Hall, 0, 1.0, &HallSees).Departed ==
			std::vector<uint32_t>{Far, OtherBlock}));
		// A cell that sees outside keeps the landblock radius alone.
		assert((State.UpdateObjectVisibility(Hall, 0, 2.0).Returned == std::vector<uint32_t>{Far, OtherBlock}));
		State.UpdateObjectVisibility(Hall, 0, 3.0, &HallSees);
		const auto Entered = State.UpdateObjectVisibility(Room, 0, 10.0, &RoomSees);
		assert((Entered.Returned == std::vector<uint32_t>{Far}));
		assert((Entered.Departed == std::vector<uint32_t>{Near}));
		State.UpdateObjectVisibility(Hall, 0, 11.0, &HallSees);
		assert(State.UpdateObjectVisibility(Hall, 0, 33.0, &HallSees).Expired.empty());
		const auto Expired = State.UpdateObjectVisibility(Hall, 0, 34.0, &HallSees);
		assert((Expired.Expired == std::vector<uint32_t>{OtherBlock}));
		assert((State.UpdateObjectVisibility(Hall, 0, 42.0, &HallSees).Expired == std::vector<uint32_t>{Far}));
		assert(!State.GetObjects().count(Far) && !State.GetObjects().count(OtherBlock));
		assert(State.GetObjects().count(Near) && State.GetObjects().count(Outdoor));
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

	static void TestDeathTakesHeldItemOffTheArm()
	{
		// GDLE's death puts a held shield in the corpse with PutInContainer only; the corpse isn't known yet.
		constexpr uint32_t Player = 0x50000001;
		constexpr uint32_t Corpse = 0x80000009;
		constexpr uint32_t Shield = 0x80000003;
		constexpr uint32_t Weapon = 0x80000004;
		FShadowState State;
		const auto ParentOf = [&State](uint32_t Id)
		{
			return State.GetObjects().at(Id).Description.Physics.Parent.ObjectId;
		};
		ConsumePhysics(State, {0xF7B0, Player, 1, 0x0013, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		CreatePlaced(State, Player, 12);
		CreatePlaced(State, Shield, 3);
		CreatePlaced(State, Weapon, 3);
		ConsumePhysics(State, {ParentEventMessageType, Player, Shield, 3, 1, 12 | (4u << 16)});
		ConsumePhysics(State, {ParentEventMessageType, Player, Weapon, 1, 1, 12 | (4u << 16)});
		assert(ParentOf(Shield) == Player && ParentOf(Weapon) == Player);
		ConsumePhysics(State, {0xF7B0, Player, 2, 0x0022, Weapon, Player, 0, 0});
		assert(ParentOf(Weapon) == Player); // Into the player's own pack: its PickupEvent takes it off.
		ConsumePhysics(State, {0xF7B0, Player, 3, 0x0022, Shield, Corpse, 0, 0});
		assert(!ParentOf(Shield) && !State.IsItemOwned(Shield));
		assert((State.GetObjects().at(Shield).Description.Physics.Flags & PhysicsDescFlags::HasPosition) == 0);
		// Taken back and wielded again.
		ConsumePhysics(State, {0xF7B0, Player, 4, 0x0022, Shield, Player, 0, 0});
		ConsumePhysics(State, {ParentEventMessageType, Player, Shield, 3, 1, 12 | (6u << 16)});
		assert(ParentOf(Shield) == Player);
	}

	static void TestKnownItemKeepsItsState()
	{
		// #10343: GDLE leaves NoDraw on the item a player held at login, and says so again each time it is wielded, with
		// no later state stamp. Retail's HandleCreateObject takes a known object's state only with a later stamp.
		constexpr uint32_t Player = 0x50000001;
		constexpr uint32_t Weapon = 0x80000003;
		constexpr uint32_t Hidden = 0x4000;
		constexpr uint32_t NoDraw = 0x20;
		FShadowState State;
		const auto StateOf = [&State](uint32_t Id) { return State.GetObjects().at(Id).Description.Physics.State; };
		const auto ParentOf = [&]() { return State.GetObjects().at(Weapon).Description.Physics.Parent.ObjectId; };
		const auto DescribeWeapon = [&](uint32_t Parent, uint32_t PositionStamp, uint32_t StateStamp, uint32_t Bits)
		{
			if (Parent)
			{
				ConsumePhysics(State, {CreateObjectMessageType, Weapon, 0x11, PhysicsDescFlags::HasParent, Bits,
					Parent, 1, PositionStamp, StateStamp, 0, 0, 3, 0, 0, 1, 0x10, 0});
			}
			else
			{
				ConsumePhysics(State, {CreateObjectMessageType, Weapon, 0x11, 0, Bits,
					PositionStamp, StateStamp, 0, 0, 3, 0, 0, 1, 0x10, 0});
			}
		};
		CreatePlaced(State, Player, 12);
		ConsumePhysics(State, {SetStateMessageType, Player, Hidden, 12 | (1u << 16)});
		DescribeWeapon(Player, 1, 0, NoDraw);
		assert((StateOf(Weapon) & NoDraw) != 0); // Held by a player who is entering.
		ConsumePhysics(State, {SetStateMessageType, Player, 0, 12 | (2u << 16)});
		assert((StateOf(Weapon) & NoDraw) == 0);

		for (uint32_t Stamp = 2; Stamp < 10; Stamp += 2)
		{
			ConsumePhysics(State, {PickupEventMessageType, Weapon, 3 | (Stamp << 16)});
			assert(!ParentOf());
			DescribeWeapon(Player, Stamp, 0, NoDraw);
			ConsumePhysics(State, {ParentEventMessageType, Player, Weapon, 1, 1, 12 | ((Stamp + 1) << 16)});
			assert(ParentOf() == Player && (StateOf(Weapon) & NoDraw) == 0); // Drawn at every change.
		}
		DescribeWeapon(Player, 9, 1, NoDraw);
		assert((StateOf(Weapon) & NoDraw) != 0); // A later stamp is news.
		DescribeWeapon(Player, 9, 0, 0);
		assert((StateOf(Weapon) & NoDraw) != 0); // An earlier one is not.

		// Put away while the player is hidden, by a description alone: retail's unset_parent shows it again.
		ConsumePhysics(State, {SetStateMessageType, Player, Hidden, 12 | (3u << 16)});
		DescribeWeapon(0, 10, 1, NoDraw);
		assert(!ParentOf() && (StateOf(Weapon) & NoDraw) == 0);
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

		// Worked off vitae is told like any expired spell; a cooldown is not.
		const auto Expire = [&](uint32_t Id)
		{
			std::vector<uint8_t> Wire;
			AppendWords(Wire, {0xF7B0, Player, ++Sequence, 0x02C3, Id});
			AcCore::FInboundDispatchObservation Observation;
			assert(State.Consume(Wire.data(), Wire.size(), Message, 0.0, {}, &Observation) == EInboundDecode::Decoded);
			return Observation.ExpiredSpellId;
		};
		assert(Expire(Cooldown) == 0);
		assert(Expire(Vitae) == Vitae);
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

	// #10233: messages as a session takes them in: the SmartBox queue waits for the physics frame, the UI queue does not
	// unless it arrives behind it.
	class FQueuedWorld final
	{
	public:
		static constexpr uint32_t Player = 0x50000005;
		static constexpr uint32_t Item = 0x8000B5B9;
		static constexpr uint16_t Ui = 9;
		static constexpr uint16_t SmartBox = 10;

		FQueuedWorld()
		{
			Receive(Ui, {0xF7B0, Player, 1, 0x0013, 0, 1, 0, Player, 0, 0, 0, 0, 0});
			Receive(SmartBox, DescribeItem(0xF745));
			RunFrame();
			assert(State.IsItemOwned(Item));
		}

		static std::vector<uint32_t> DescribeItem(uint32_t Opcode)
		{
			return {Opcode, Item, 0x11, 0, 0, 0, 0, 0, 0, 0, 1u << 14, 0, 0, 8, 0, Player};
		}

		void Receive(uint16_t Queue, const std::vector<uint32_t>& Words)
		{
			if (Frames.MustWait(Queue, bRunsFrames))
			{
				Frames.Admit(Words);
			}
			else
			{
				Apply(Words);
			}
		}

		void RunFrame()
		{
			Now += 1.0;
			assert(Frames.Pump(Now, [](bool) {}, [this](const std::vector<uint32_t>& Words) { Apply(Words); }));
		}

		void Release()
		{
			Frames.Release([this](const std::vector<uint32_t>& Words) { Apply(Words); });
		}

		bool Owns() const { return State.IsItemOwned(Item); }

		std::vector<uint32_t> Handled; // Opcodes.
		std::vector<std::vector<uint32_t>> ArrivesDuringNext; // UI messages that come in while the next one is handled.
		bool bRunsFrames = true;

	private:
		void Apply(const std::vector<uint32_t>& Words)
		{
			Handled.push_back(Words[0]);
			for (const std::vector<uint32_t>& Arriving : std::exchange(ArrivesDuringNext, {}))
			{
				Receive(Ui, Arriving);
			}
			std::vector<uint8_t> Bytes;
			for (const uint32_t Word : Words)
			{
				AppendWords(Bytes, {Word});
			}
			FInboundMessage Message{};
			assert(State.Consume(Bytes.data(), Bytes.size(), Message) == EInboundDecode::Decoded);
		}

		FShadowState State;
		TNativeSmartBoxFrames<std::vector<uint32_t>> Frames;
		double Now = 0.0;
	};

	static void TestRemovalBehindUpdate()
	{
		using FWorld = FQueuedWorld;
		const std::vector<uint32_t> Update = FWorld::DescribeItem(0xF7DB);
		const std::vector<uint32_t> Remove{0x0024, FWorld::Item};
		const std::vector<uint32_t> PutInPack{0xF7B0, FWorld::Player, 2, 0x0022, FWorld::Item, FWorld::Player, 0, 0};

		// A failed imbue as Classic Dereth sends it: the item's update, then its removal.
		FWorld World;
		World.Receive(FWorld::SmartBox, Update);
		World.Receive(FWorld::Ui, Remove);
		assert(World.Owns());
		World.RunFrame();
		assert(!World.Owns());

		// The server puts the item back with a new create or a put in container.
		World.Receive(FWorld::SmartBox, FWorld::DescribeItem(0xF745));
		World.RunFrame();
		assert(World.Owns());
		World.Receive(FWorld::Ui, Remove);
		assert(!World.Owns()); // Nothing waits, so it is handled at once.
		World.Receive(FWorld::Ui, PutInPack);
		assert(World.Owns());

		// The other way round the update has the last word, as in retail across frames.
		World.Receive(FWorld::Ui, Remove);
		World.Receive(FWorld::SmartBox, Update);
		World.RunFrame();
		assert(World.Owns());
	}

	static void TestUiQueueKeepsItsOrder()
	{
		using FWorld = FQueuedWorld;
		const std::vector<uint32_t> Update = FWorld::DescribeItem(0xF7DB);
		const std::vector<uint32_t> Remove{0x0024, FWorld::Item};
		const std::vector<uint32_t> Health{0xF7B0, FWorld::Player, 2, 0x01C0, FWorld::Item, 0x3F800000};

		// One that arrives while the waiting ones are handled does not pass them.
		FWorld World;
		World.Handled.clear();
		World.Receive(FWorld::SmartBox, Update);
		World.Receive(FWorld::Ui, Remove);
		World.ArrivesDuringNext = {Health};
		World.RunFrame();
		assert((World.Handled == std::vector<uint32_t>{0xF7DB, 0x0024}));
		World.RunFrame();
		assert((World.Handled == std::vector<uint32_t>{0xF7DB, 0x0024, 0xF7B0}));

		// A session that runs no more frames handles what waited and holds nothing after it.
		World.Handled.clear();
		World.Receive(FWorld::SmartBox, Update);
		World.Receive(FWorld::Ui, Remove);
		World.bRunsFrames = false;
		World.Release();
		World.Receive(FWorld::SmartBox, Update);
		World.Receive(FWorld::Ui, Health);
		assert((World.Handled == std::vector<uint32_t>{0xF7DB, 0x0024, 0xF7DB, 0xF7B0}));
	}
}

int main()
{
	AcCore::Tests::TestPrivateQuality();
	AcCore::Tests::TestStatLevelUpdates();
	AcCore::Tests::TestLandblockVisibility();
	AcCore::Tests::TestEnclosedCellVisibility();
	AcCore::Tests::TestDeferredPickup();
	AcCore::Tests::TestDeferredParent();
	AcCore::Tests::TestHiddenParentDrawsChildren();
	AcCore::Tests::TestDeathTakesHeldItemOffTheArm();
	AcCore::Tests::TestKnownItemKeepsItsState();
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
	AcCore::Tests::TestTetheredWeaponUse();
	AcCore::Tests::TestPairedJewellery();
	AcCore::Tests::TestClothingCoverage();
	AcCore::Tests::TestOccupiedEquipmentDrop();
	AcCore::Tests::TestTwoHandedWeaponReplacement();
	AcCore::Tests::TestLauncherShieldReplacement();
	AcCore::Tests::TestPurgePreservesNewCooldownAndVitae();
	AcCore::Tests::TestKeepsPlayerOptionsAndWorldName();
	AcCore::Tests::TestPrivateVitalCurrentKeys();
	AcCore::Tests::TestTradeContainerUpdateWithoutPutInContainer();
	AcCore::Tests::TestRemovalBehindUpdate();
	AcCore::Tests::TestUiQueueKeepsItsOrder();
}
