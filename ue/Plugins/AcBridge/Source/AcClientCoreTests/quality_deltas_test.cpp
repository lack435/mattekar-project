#include "AcCore/AcShadowState.h"
#include "AcCore/AcCrafting.h"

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

	static std::vector<uint8_t> QualityMessage(uint32_t Opcode, uint8_t Stamp, std::initializer_list<uint32_t> Body)
	{
		std::vector<uint8_t> Wire;
		AppendWords(Wire, {Opcode});
		Wire.push_back(Stamp);
		AppendWords(Wire, Body);
		return Wire;
	}

	static std::vector<uint8_t> StringMessage(uint8_t Stamp, uint32_t Target, uint32_t Key,
		std::initializer_list<uint32_t> Text)
	{
		auto Wire = QualityMessage(0x02D6, Stamp, {Target, Key});
		Wire.insert(Wire.end(), {0xAB, 0xCD, 0xEF});
		AppendWords(Wire, Text);
		return Wire;
	}

	static void TestWire()
	{
		constexpr uint32_t Target = 0x80001234;
		constexpr uint32_t Key = 0x12345678;
		const auto Integer = QualityMessage(0x02CE, 0xFE, {Target, Key, 0xFFFFFFD6});
		const auto LongInteger = QualityMessage(0x02D0, 0xFE, {Target, Key, 0xFFFFFFFF, 0xFFFFFFFE});
		const auto PrivateInstance = QualityMessage(0x02D9, 0xFE, {Key, 0});
		const auto PublicInstance = QualityMessage(0x02DA, 0xFE, {Target, Key, 0x81234567});
		const auto Position = QualityMessage(0x02DB, 0xFE,
			{Key, 0xA9B40021, 0x3FA00000, 0xC0200000, 0x40700000, 0x3F000000, 0xBF000000, 0x3F000000, 0xBF000000});
		for (const auto* Bytes : {&Integer, &LongInteger, &PrivateInstance, &PublicInstance, &Position})
		{
			FQualityDelta Delta{};
			for (size_t Length = 0; Length < Bytes->size(); ++Length)
			{
				assert(DecodeQualityDelta(Bytes->data(), Bytes->size(), Delta));
				assert(!DecodeQualityDelta(Bytes->data(), Length, Delta));
				assert(Delta.Type == EQualityDeltaType::None && !Delta.ObjectId && !Delta.Envelope && Delta.Key == 0 &&
					Delta.Timestamp == 0 && std::holds_alternative<std::monostate>(Delta.Value));
			}
			std::vector<uint8_t> Trailing(*Bytes);
			Trailing.push_back(0x99);
			FInboundMessage Inbound{};
			assert(DecodeInboundMessage(Trailing.data(), Trailing.size(), Inbound) == EInboundDecode::Decoded);
			Delta = std::get<FQualityDelta>(Inbound.Payload);
			assert(Delta.Key == Key && Delta.Timestamp == 0xFE);
			assert(Inbound.ObjectId == Delta.ObjectId.value_or(0));
			if (Bytes == &Integer)
			{
				assert(Delta.Type == EQualityDeltaType::PublicInteger && Delta.ObjectId == Target);
				assert(std::get<int32_t>(Delta.Value) == -42);
			}
			else if (Bytes == &LongInteger)
			{
				assert(Delta.Type == EQualityDeltaType::PublicLongInteger && Delta.ObjectId == Target);
				assert(std::get<int64_t>(Delta.Value) == -0x100000001LL);
			}
			else if (Bytes == &PrivateInstance)
			{
				assert(Delta.Type == EQualityDeltaType::PrivateInstanceId && !Delta.ObjectId);
				assert(std::get<uint32_t>(Delta.Value) == 0);
			}
			else if (Bytes == &PublicInstance)
			{
				assert(Delta.Type == EQualityDeltaType::PublicInstanceId && Delta.ObjectId == Target);
				assert(std::get<uint32_t>(Delta.Value) == 0x81234567u);
			}
			else
			{
				assert(Delta.Type == EQualityDeltaType::PrivatePosition && !Delta.ObjectId);
				const FObjectPosition& Value = std::get<FObjectPosition>(Delta.Value);
				assert(Value.CellId == 0xA9B40021u);
				assert(Value.Origin.X == 1.25f && Value.Origin.Y == -2.5f && Value.Origin.Z == 3.75f);
				assert(Value.Rotation.W == 0.5f && Value.Rotation.X == -0.5f &&
					Value.Rotation.Y == 0.5f && Value.Rotation.Z == -0.5f);
			}
			Trailing[0] = 0;
			assert(!DecodeQualityDelta(Trailing.data(), Trailing.size(), Delta));
			assert(Delta.Type == EQualityDeltaType::None && !Delta.ObjectId);
		}

		std::vector<uint8_t> Ordered;
		AppendWords(Ordered, {0xF7B0, 0x50001234, 0x76543210});
		Ordered.insert(Ordered.end(), PublicInstance.begin(), PublicInstance.end());
		FQualityDelta Delta{};
		for (size_t Length = 0; Length < Ordered.size(); ++Length)
		{
			assert(DecodeQualityDelta(Ordered.data(), Ordered.size(), Delta));
			assert(!DecodeQualityDelta(Ordered.data(), Length, Delta));
			assert(!Delta.Envelope && !Delta.ObjectId);
		}
		FInboundMessage Inbound{};
		assert(DecodeInboundMessage(Ordered.data(), Ordered.size(), Inbound) == EInboundDecode::Decoded);
		Delta = std::get<FQualityDelta>(Inbound.Payload);
		assert(Delta.Envelope && Delta.Envelope->ObjectId == 0x50001234u &&
			Delta.Envelope->Sequence == 0x76543210u && Delta.Envelope->EventType == 0x02DA);
		assert(Inbound.ObjectId == Target);
	}

	static void TestModel()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Item = 0x80005678;
		constexpr uint32_t Key = 2;
		FShadowState State;
		FInboundMessage Message{};
		const auto Consume = [&](const std::vector<uint8_t>& Wire)
		{
			assert(State.Consume(Wire.data(), Wire.size(), Message) == EInboundDecode::Decoded);
		};
		const auto ConsumeWords = [&](std::initializer_list<uint32_t> Words)
		{
			std::vector<uint8_t> Wire;
			AppendWords(Wire, Words);
			Consume(Wire);
		};
		const auto Create = [&](uint32_t Instance)
		{
			// Minimal ObjDesc, PhysicsDesc (instance in final timestamp), and PublicWeenieDesc.
			ConsumeWords({0xF745, Item, 0x11, 0, 0, 0, 0, 0, 0, Instance, 0, 0, 0, 0, 0});
		};
		Consume(QualityMessage(0x02D9, 100, {Key, Item}));
		assert(!State.GetQualities() && State.GetObjects().empty());
		ConsumeWords({0xF7B0, Player, 1, 0x0013, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		Consume(QualityMessage(0x02DA, 100, {Item, Key, Player}));
		assert(State.GetObjects().empty());
		Create(1);

		// A filled stone must refill its target instead of asking to destroy it again.
		const FPublicWeenieDesc& StoneDescription = State.GetObjects().at(Item).Description.Weenie;
		FPublicWeenieDesc Ring{};
		Ring.ItemType = 0x8;
		Ring.Name.Text = "Ring";
		const auto PlanStoneUse = [&]()
		{
			// Supply the stone's fixed use metadata around the public description under test.
			FPublicWeenieDesc Stone = StoneDescription;
			Stone.ItemType = 0x00080000;
			Stone.Useability = 0x00080008;
			Stone.TargetType = 0x8;
			return PlanCraftTarget(Player, {Item, &Stone, true}, {Item + 1, &Ring, true}, false);
		};
		assert(std::holds_alternative<FLocalCraftConfirmation>(PlanStoneUse()));
		Consume(QualityMessage(0x02CE, 255, {Item, 18, 9}));
		assert(StoneDescription.Effects == 9);
		assert(State.FindObjectQualityDeltas(Item)->Integers.Entries.at(18) == 9);
		const FUseWithTarget Refill = std::get<FUseWithTarget>(PlanStoneUse());
		assert(Refill.ToolId == Item && Refill.TargetId == Item + 1);
		Consume(QualityMessage(0x02CE, 0, {Item, 18, 0}));
		Consume(QualityMessage(0x02CE, 255, {Item, 18, 1})); // Old filled state cannot resurrect the charge.
		assert(StoneDescription.Effects == 0);
		assert(State.FindObjectQualityDeltas(Item)->Integers.Entries.at(18) == 0);
		assert(std::holds_alternative<FLocalCraftConfirmation>(PlanStoneUse()));

		// Healing kits report their remaining uses through the object's public Structure quality.
		Consume(QualityMessage(0x02CE, 1, {Item, 92, 20}));
		Consume(QualityMessage(0x02CE, 2, {Item, 92, 19}));
		Consume(QualityMessage(0x02CE, 1, {Item, 92, 20}));
		assert(StoneDescription.Structure == 19);
		Consume(QualityMessage(0x02CE, 3, {Item, 92, 0}));
		assert(StoneDescription.Structure == 0);

		// The rest of what retail copies onto the public description (#9637).
		const auto PublicInteger = [&](uint32_t Quality, uint32_t Value)
		{
			Consume(QualityMessage(0x02CE, 1, {Item, Quality, Value}));
		};
		PublicInteger(1, 0x100);
		PublicInteger(4, 0x400);
		PublicInteger(6, 24);
		PublicInteger(7, 3);
		PublicInteger(9, 0x200000);
		PublicInteger(11, 100);
		PublicInteger(16, 0x20);
		PublicInteger(19, 750);
		PublicInteger(50, 2);
		PublicInteger(51, 3);
		PublicInteger(91, 30);
		PublicInteger(95, 6);
		PublicInteger(133, 4);
		PublicInteger(151, 2);
		PublicInteger(152, 0x80);
		assert(StoneDescription.ItemType == 0x100 && StoneDescription.Priority == 0x400);
		assert(StoneDescription.ItemCapacity == 24 && StoneDescription.ContainerCapacity == 3);
		assert(StoneDescription.ValidLocations == 0x200000 && StoneDescription.MaxStackSize == 100);
		assert(StoneDescription.Useability == 0x20 && StoneDescription.Value == 750);
		assert(StoneDescription.AmmoType == 2 && StoneDescription.CombatUse == 3 && StoneDescription.MaxStructure == 30);
		assert(StoneDescription.RadarBlipColor == 6 && StoneDescription.RadarBehavior == 4);
		assert(StoneDescription.HookType == 2 && StoneDescription.HookItemTypes == 0x80);
		Consume(QualityMessage(0x02CE, 0, {Item, 19, 9})); // An older value is not taken.
		assert(StoneDescription.Value == 750);
		Consume(QualityMessage(0x01D2, 2, {Item, 19})); // A removal leaves the description alone, as in retail.
		assert(StoneDescription.Value == 750);

		// A player's killer status sets one of three flags and leaves the others alone.
		constexpr uint32_t KillerFlags = 0x2200020;
		const uint32_t OtherFlags = StoneDescription.DescriptionFlags & ~KillerFlags;
		const std::pair<uint32_t, uint32_t> Statuses[]{{4, 0x20}, {0x40, 0x2000000}, {0x20, 0x200000}, {2, 0}};
		for (const auto& [Status, Flag] : Statuses)
		{
			PublicInteger(134, Status);
			assert(StoneDescription.DescriptionFlags == (OtherFlags | Flag));
		}

		Consume(QualityMessage(0x02D8, 1, {Item, 8, 0x06001234}));
		Consume(QualityMessage(0x02D8, 1, {Item, 50, 0x06001235}));
		Consume(QualityMessage(0x02D8, 1, {Item, 52, 0x06001236}));
		assert(StoneDescription.IconId == 0x06001234 && StoneDescription.IconOverlayId == 0x06001235 &&
			StoneDescription.IconUnderlayId == 0x06001236);
		Consume(QualityMessage(0x02DA, 1, {Item, 26, 0x50000010}));
		Consume(QualityMessage(0x02DA, 1, {Item, 32, 0x50000011}));
		Consume(QualityMessage(0x02DA, 1, {Item, 44, 0x50000012}));
		assert(StoneDescription.MonarchId == 0x50000010 && StoneDescription.HouseOwnerId == 0x50000011 &&
			StoneDescription.PetOwnerId == 0x50000012);

		Consume(QualityMessage(0x02D2, 1, {Player, Key, 0xFFFFFFFE}));
		Consume(QualityMessage(0x02D2, 0, {Player, Key, 0}));
		assert(State.GetQualities()->Properties.WireBooleans.Entries.at(Key) == -2);
		assert(State.GetQualitySource(EPrivateQualityType::Boolean, Key).Opcode == 0x02D2);
		Consume(QualityMessage(0x02D2, 1, {Player, Key, 0}));
		Consume(QualityMessage(0x02D2, 5, {Item, Key, 1}));
		assert(State.GetQualities()->Properties.WireBooleans.Entries.at(Key) == 0);
		assert(State.FindObjectQualityDeltas(Item)->WireBooleans.Entries.at(Key) == 1);

		struct FBooleanFlag
		{
			uint32_t Key = 0;
			uint32_t Mask = 0;
		};
		const FBooleanFlag Flags[]{{1, 4}, {3, 1}, {22, 2}, {24, 0x80}, {25, 1u << 22}, {26, 0x40}};
		for (const FBooleanFlag& Flag : Flags)
		{
			const uint32_t Set = Flag.Key == 3 ? 0u : 1u;
			Consume(QualityMessage(0x02D2, 5, {Item, Flag.Key, Set}));
			assert((State.GetObjects().at(Item).Description.Weenie.DescriptionFlags & Flag.Mask) != 0);
			Consume(QualityMessage(0x02D2, 4, {Item, Flag.Key, 1u - Set}));
			assert((State.GetObjects().at(Item).Description.Weenie.DescriptionFlags & Flag.Mask) != 0);
			Consume(QualityMessage(0x02D2, 6, {Item, Flag.Key, 1u - Set}));
			assert((State.GetObjects().at(Item).Description.Weenie.DescriptionFlags & Flag.Mask) == 0);
		}

		Consume(StringMessage(255, Item, Key, {0x6C450004, 0x0000616C}));
		assert(State.FindObjectQualityDeltas(Item)->Strings.Entries.at(Key).Text == "Ella");
		Consume(StringMessage(0, Item, Key, {0}));
		Consume(StringMessage(255, Item, Key, {0x6C450004, 0x0000616C}));
		assert(State.FindObjectQualityDeltas(Item)->Strings.Entries.at(Key).Text.empty());
		// A cottage purchase sent key 1 before the marker id. Retail sees target 1 and ignores it.
		Consume(StringMessage(1, 1, Item, {0x6C450004, 0x0000616C}));
		assert(Message.ObjectId == 1 && std::get<FQualityDelta>(Message.Payload).Key == Item);
		assert(State.FindObjectQualityDeltas(Item)->Strings.Entries.count(1) == 0);
		assert(!State.GetQualities()->Properties.Strings.Entries.count(Key));

		std::vector<uint8_t> Ordered;
		AppendWords(Ordered, {0xF7B0, Item, 81});
		const std::vector<uint8_t> PrivateInstance = QualityMessage(0x02D9, 255, {Key, Item});
		Ordered.insert(Ordered.end(), PrivateInstance.begin(), PrivateInstance.end());
		Consume(Ordered);
		assert(State.GetQualities()->Properties.InstanceIds.Entries.at(Key) == Item);
		assert(!State.FindObjectQualityDeltas(Item)->InstanceIds.Entries.count(Key));
		Consume(QualityMessage(0x02DA, 0, {Player, Key, 0}));
		Consume(QualityMessage(0x02D9, 255, {Key, Item}));
		const FPlayerDescriptionProperties& PlayerProperties = State.GetQualities()->Properties;
		assert(PlayerProperties.InstanceIds.Entries.at(Key) == 0);
		assert(State.GetQualitySource(EPrivateQualityType::InstanceId, Key).Opcode == 0x02DA);
		Consume(QualityMessage(0x02D9, 0, {Key, Item})); // Equal stamps dispatch again.
		assert(PlayerProperties.InstanceIds.Entries.at(Key) == Item);
		assert(State.GetQualitySource(EPrivateQualityType::InstanceId, Key).Opcode == 0x02D9);

		Consume(QualityMessage(0x02CD, 5, {Key, 41}));
		Consume(QualityMessage(0x02CE, 4, {Player, Key, 42}));
		assert(PlayerProperties.Integers.Entries.at(Key) == 41);
		Consume(QualityMessage(0x02CE, 6, {Player, Key, 43}));
		assert(PlayerProperties.Integers.Entries.at(Key) == 43);

		constexpr uint32_t AvailableLuminance = 6;
		constexpr uint32_t MaximumLuminance = 7;
		Consume(QualityMessage(0x02D0, 0, {Player, MaximumLuminance, 1250000, 0}));
		Consume(QualityMessage(0x02CF, 0, {AvailableLuminance, 36000, 0}));
		assert(PlayerProperties.LongIntegers.Entries.at(MaximumLuminance) == 1250000);
		assert(PlayerProperties.LongIntegers.Entries.at(AvailableLuminance) == 36000);
		Consume(QualityMessage(0x02CF, 255, {MaximumLuminance, 0, 0})); // Older than the public update.
		assert(PlayerProperties.LongIntegers.Entries.at(MaximumLuminance) == 1250000);
		assert(State.GetQualitySource(EPrivateQualityType::LongInteger, MaximumLuminance).Opcode == 0x02D0);
		Consume(QualityMessage(0x02CF, 1, {MaximumLuminance, 2000000, 0}));
		Consume(QualityMessage(0x02D0, 0, {Player, MaximumLuminance, 0, 0})); // Older than the private update.
		Consume(QualityMessage(0x02D0, 1, {Item, MaximumLuminance, 123, 0}));
		assert(PlayerProperties.LongIntegers.Entries.at(MaximumLuminance) == 2000000);
		assert(State.GetQualitySource(EPrivateQualityType::LongInteger, MaximumLuminance).Opcode == 0x02CF);
		assert(State.FindObjectQualityDeltas(Item)->LongIntegers.Entries.at(MaximumLuminance) == 123);

		Consume(QualityMessage(0x02CE, 128, {Item, Key, 1}));
		Consume(QualityMessage(0x02CE, 0, {Item, Key, 2}));
		Consume(QualityMessage(0x02CE, 128, {Item, Key, 3})); // Only the smaller byte wins at 128 apart.
		Consume(QualityMessage(0x02DA, 90, {Item, Key, Player}));
		assert(State.FindObjectQualityDeltas(Item)->Integers.Entries.at(Key) == 2);
		assert(State.FindObjectQualityDeltas(Item)->InstanceIds.Entries.at(Key) == Player);
		ConsumeWords({0xF7B0, Player, 2, 0x0197, 5, Item, 10, 0});
		Consume(QualityMessage(0x02CE, 4, {Item, 12, 11}));
		assert(!State.FindObjectQualityDeltas(Item)->Integers.Entries.count(12));
		Consume(QualityMessage(0x02CE, 6, {Item, 12, 11}));
		Consume(QualityMessage(0x0197, 5, {Item, 20, 0}));
		assert(State.FindObjectQualityDeltas(Item)->Integers.Entries.at(12) == 11);
		assert(State.GetItems().at(Item).StackSize == 11u);
		assert(State.GetItems().at(Item).StackSource.Opcode == 0x02CE);
		ConsumeWords({0xF7B0, Player, 4, 0x0197, 7, Item, 12, 0});
		assert(State.GetItems().at(Item).StackSize == 12u);
		assert(State.GetItems().at(Item).StackSource.Event == 0x0197);
		assert(State.FindObjectQualityDeltas(Item)->Integers.Entries.at(12) == 11);

		Consume(QualityMessage(0x02DB, 4, {Key, 0xA9B40021, 0, 0, 0, 0x3F800000, 0, 0, 0}));
		Consume(QualityMessage(0x02DB, 3, {Key, 0xA9B40022, 0, 0, 0, 0x3F800000, 0, 0, 0}));
		assert(PlayerProperties.Positions.Entries.at(Key).CellId == 0xA9B40021u);

		Create(1);
		assert(State.FindObjectQualityDeltas(Item)->Integers.Entries.at(Key) == 2);
		Create(2);
		assert(!State.FindObjectQualityDeltas(Item));
		Consume(QualityMessage(0x02DA, 89, {Item, Key, 0}));
		assert(State.FindObjectQualityDeltas(Item)->InstanceIds.Entries.at(Key) == 0);
		ConsumeWords({0xF747, Item, 2});
		assert(!State.FindObjectQualityDeltas(Item));
	}

	static void TestBooleanAndStringWire()
	{
		constexpr uint32_t Target = 0x80001234;
		constexpr uint32_t Key = 0x12345678;
		const auto Boolean = QualityMessage(0x02D2, 0xFE, {Target, Key, 0xFFFFFFFE});
		const auto Empty = StringMessage(0xFE, Target, Key, {0x73610000});
		auto String = QualityMessage(0x02D6, 0xFE, {Target, Key});
		String.insert(String.end(), {0xAB, 0xCD, 0xEF, 0xFF, 0xFF, 4, 0, 0, 0, 'x', 0, 'y', 0, 0x59, 0x5A});
		auto Ordered = std::vector<uint8_t>{};
		AppendWords(Ordered, {0xF7B0, 0x50001234, 0x76543210});
		Ordered.insert(Ordered.end(), String.begin(), String.end());
		for (const auto* Bytes : std::initializer_list<const std::vector<uint8_t>*>{&Boolean, &Empty, &String, &Ordered})
		{
			FQualityDelta Delta{};
			for (size_t Length = 0; Length < Bytes->size(); ++Length)
			{
				assert(DecodeQualityDelta(Bytes->data(), Bytes->size(), Delta));
				assert(!DecodeQualityDelta(Bytes->data(), Length, Delta));
				assert(Delta.Type == EQualityDeltaType::None && !Delta.ObjectId && !Delta.Envelope);
				assert(std::holds_alternative<std::monostate>(Delta.Value));
			}
			auto Trailing = *Bytes;
			Trailing.push_back(0x42);
			FInboundMessage Inbound{};
			assert(DecodeInboundMessage(Trailing.data(), Trailing.size(), Inbound) == EInboundDecode::Decoded);
			Delta = std::get<FQualityDelta>(Inbound.Payload);
			assert(Delta.Timestamp == 0xFE && Delta.ObjectId == Target && Delta.Key == Key);
			assert(Inbound.ObjectId == Target && Delta.Envelope.has_value() == (Bytes == &Ordered));
			if (Bytes == &Boolean)
			{
				assert(Delta.Type == EQualityDeltaType::PublicBoolean && std::get<int32_t>(Delta.Value) == -2);
			}
			else
			{
				assert(Delta.Type == EQualityDeltaType::PublicString);
				const auto& Text = std::get<FPackedName>(Delta.Value);
				assert(Text.bWireHadTrailingNull == (Bytes != &Empty));
				assert(Text.Text == (Bytes == &Empty ? std::string{} : std::string("x\0y", 3)));
			}
		}
	}
}

namespace AcCore::Tests
{
	// #5817: the remaining update variants and the removals reach the player's qualities and other objects' deltas.
	static void TestVariantsAndRemovals()
	{
		constexpr uint32_t Player = 0x50001234;
		constexpr uint32_t Target = 0x80004321;
		FShadowState State;
		FInboundMessage Message{};
		const auto Consume = [&](const std::vector<uint8_t>& Wire)
		{
			assert(State.Consume(Wire.data(), Wire.size(), Message) == EInboundDecode::Decoded);
		};
		std::vector<uint8_t> Wire;
		AppendWords(Wire, {0xF7B0, Player, 1, 0x0013, 0, 1, 0, Player, 0, 0, 0, 0, 0});
		Consume(Wire);
		Wire.clear();
		AppendWords(Wire, {0xF745, Target, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x10});
		Consume(Wire);
		const auto WithDouble = [](std::vector<uint8_t> Bytes, double Value)
		{
			const uint8_t* Raw = reinterpret_cast<const uint8_t*>(&Value);
			Bytes.insert(Bytes.end(), Raw, Raw + sizeof(Value));
			return Bytes;
		};
		const FPlayerDescriptionProperties& Mine = State.GetQualities()->Properties;

		Consume(WithDouble(QualityMessage(0x02D3, 5, {5}), 2.5));
		assert(Mine.Floats.Entries.at(5) == 2.5);
		Consume(WithDouble(QualityMessage(0x02D4, 1, {Target, 7}), -1.25));
		assert(State.FindObjectQualityDeltas(Target)->Floats.Entries.at(7) == -1.25);
		Consume(QualityMessage(0x02D7, 1, {3, 0x06001234}));
		assert(Mine.DataIds.Entries.at(3) == 0x06001234u);
		Consume(QualityMessage(0x02D8, 1, {Target, 4, 0x06004321}));
		assert(State.FindObjectQualityDeltas(Target)->DataIds.Entries.at(4) == 0x06004321u);
		std::vector<uint8_t> PrivateString = QualityMessage(0x02D5, 1, {9});
		PrivateString.insert(PrivateString.end(), {0, 0, 0});
		AppendWords(PrivateString, {0x69480002});
		Consume(PrivateString);
		assert(Mine.Strings.Entries.at(9).Text == "Hi");
		Consume(QualityMessage(0x02DC, 1, {Target, 2, 0xA9B40021, 0, 0, 0, 0x3F800000, 0, 0, 0}));
		assert(State.FindObjectQualityDeltas(Target)->Positions.Entries.at(2).CellId == 0xA9B40021u);

		// Removals erase the key, under the kind's stamps; an older removal is ignored.
		Consume(QualityMessage(0x01D5, 4, {5}));
		assert(Mine.Floats.Entries.at(5) == 2.5);
		Consume(QualityMessage(0x01D5, 6, {5}));
		assert(!Mine.Floats.Entries.count(5));
		Consume(QualityMessage(0x02D1, 1, {110, 1}));
		assert(Mine.WireBooleans.Entries.at(110) == 1);
		Consume(QualityMessage(0x01D3, 2, {110}));
		assert(!Mine.WireBooleans.Entries.count(110));
		// Removing the stack size (integer 12) also drops the item's cached count.
		Consume(QualityMessage(0x02CE, 1, {Target, 12, 5}));
		assert(State.GetItems().at(Target).StackSize == 5u);
		Consume(QualityMessage(0x01D2, 2, {Target, 12}));
		assert(!State.GetItems().at(Target).StackSize.has_value());
		Consume(QualityMessage(0x02CE, 1, {Target, 25, 7}));
		Consume(QualityMessage(0x01D2, 2, {Target, 25}));
		assert(!State.FindObjectQualityDeltas(Target)->Integers.Entries.count(25));
		Consume(QualityMessage(0x02CF, 1, {30, 9, 0}));
		Consume(QualityMessage(0x02B8, 2, {30}));
		assert(!Mine.LongIntegers.Entries.count(30));
		Consume(QualityMessage(0x01DB, 1, {11}));
		Consume(QualityMessage(0x01DE, 2, {Target, 2}));
		assert(!State.FindObjectQualityDeltas(Target)->Positions.Entries.count(2));
	}
}

int main()
{
	AcCore::Tests::TestVariantsAndRemovals();
	AcCore::Tests::TestWire();
	AcCore::Tests::TestBooleanAndStringWire();
	AcCore::Tests::TestModel();
}
