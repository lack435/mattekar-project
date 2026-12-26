#include "AcCoreInventoryProjection.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcCore/AcShadowState.h"
#include "Misc/AutomationTest.h"
#include "Templates/UniquePtr.h"
#include "ac_bridge_protocol.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCoreInventoryBurdenProjectionTest,
	"Mattekar.NativeCore.Gameplay.Inventory.BurdenProjection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCoreInventoryBurdenProjectionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// #5403: the native inventory carries the player's burden as retail's InqLoad has it (re/wire/ui-indicators.md):
	// the load (int 5) against Strength x 150, banded under one, under two and at two or more capacities.
	constexpr uint32 Player = 0x50001234;
	constexpr uint32 Strength = 100;
	constexpr uint32 Capacity = Strength * 150u;
	const auto Project = [this](uint32 Weight, AcInventorySnapshot& Out)
	{
		// A PlayerDescription with int 5 (the burden) and Strength alone: initial level 100, no ranks.
		const uint32 Words[] = {0xF7B0, Player, 1, 0x13, 0x01, 1, 1u | (8u << 16), 5, Weight, 0x001, Player, 0x01,
			0, Strength, 0, 0, 0, 0, 0, 0};
		AcCore::FShadowState World;
		AcCore::FInboundMessage Message;
		return TestTrue(TEXT("The player description decodes"),
			World.Consume(reinterpret_cast<const uint8*>(Words), sizeof(Words), Message) == AcCore::EInboundDecode::Decoded)
			&& AcProjectCoreInventory(World, Out);
	};
	TUniquePtr<AcInventorySnapshot> Snapshot = MakeUnique<AcInventorySnapshot>();
	if (!TestTrue(TEXT("A light load projects"), Project(2000, *Snapshot)))
	{
		return false;
	}
	TestEqual(TEXT("The burden is the player's load"), Snapshot->header.current_burden, 2000u);
	TestEqual(TEXT("The capacity is Strength x 150"), Snapshot->header.maximum_burden, Capacity);
	TestEqual(TEXT("Under capacity: unencumbered"), Snapshot->header.encumbrance_state, 0u);
	TestTrue(TEXT("At capacity"), Project(Capacity, *Snapshot));
	TestEqual(TEXT("At capacity: encumbered"), Snapshot->header.encumbrance_state, 1u);
	TestTrue(TEXT("At twice capacity"), Project(2u * Capacity, *Snapshot));
	TestEqual(TEXT("At twice capacity: overloaded"), Snapshot->header.encumbrance_state, 2u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCoreInventoryPairedSlotProjectionTest,
	"Mattekar.NativeCore.Gameplay.Inventory.PairedSlotProjection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCoreInventoryPairedSlotProjectionTest::RunTest(const FString&)
{
	constexpr uint32 Player = 0x50001234u;
	constexpr uint32 Bracelet = 0x80000001u;
	constexpr uint32 LeftWrist = 0x00010000u;
	constexpr uint32 RightWrist = 0x00020000u;
	AcCore::FShadowState World;
	const auto Consume = [&](const std::vector<uint32>& Words)
	{
		AcCore::FInboundMessage Message;
		return World.Consume(reinterpret_cast<const uint8*>(Words.data()), Words.size() * sizeof(uint32),
			Message) == AcCore::EInboundDecode::Decoded;
	};
	if (!TestTrue(TEXT("the player and the carried bracelet decode"),
		Consume({0xF7B0, Player, 1, 0x13, 0x01, 1, 1u | (8u << 16), 5, 0, 0x001, Player, 0x01,
			0, 100, 0, 0, 0, 0, 0, 0}) &&
		Consume({0xF745, Bracelet, 0x11, 0, 0, 0, 0, 0, 0, 1, 0x14000, 0x784F0002, 0x0031000A,
			8, 0, Player, LeftWrist | RightWrist})))
	{
		return false;
	}
	if (!TestTrue(TEXT("the right-wrist reply decodes"), Consume({0xF7B0, Player, 2, 0x0023, Bracelet, RightWrist})))
	{
		return false;
	}

	TUniquePtr<AcInventorySnapshot> Snapshot = MakeUnique<AcInventorySnapshot>();
	if (!TestTrue(TEXT("the confirmed inventory projects"), AcProjectCoreInventory(World, *Snapshot)))
	{
		return false;
	}
	TestEqual(TEXT("one item is worn"), Snapshot->header.equipped_count, 1u);
	for (uint32 Index = 0; Index < Snapshot->header.node_count; ++Index)
	{
		const AcInventoryNode& Node = Snapshot->nodes[Index];
		if (Node.iid == Bracelet)
		{
			TestEqual(TEXT("valid places still include both wrists"), Node.valid_wield_locations, LeftWrist | RightWrist);
			TestEqual(TEXT("only the confirmed wrist is equipped"), Node.current_wield_location, RightWrist);
			return true;
		}
	}
	AddError(TEXT("the confirmed bracelet is absent from the inventory projection"));
	return false;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCoreInventoryAccentedNameTest,
	"Mattekar.NativeCore.Gameplay.Inventory.AccentedNames",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCoreInventoryAccentedNameTest::RunTest(const FString&)
{
	// #9726: names arrive as Windows-1252 and the UI's text fields are UTF-8.
	AcCore::FPublicWeenieDesc Description;
	Description.Name.Text = "Caf\xE9 \x93Rouge\x94";
	AcInventoryNode Node{};
	AcCopyCoreItemMetadata(Description, Node);
	TestTrue(TEXT("the accent and the curly quotes reach the inventory"),
		FString(UTF8_TO_TCHAR(Node.name)) == TEXT("Caf\u00E9 \u201CRouge\u201D"));

	// The last letter that fits whole is the last one shown.
	Description.Name.Text = std::string(sizeof(Node.name), '\xE9');
	Node = {};
	AcCopyCoreItemMetadata(Description, Node);
	TestEqual(TEXT("a long name ends on a whole letter"), FCStringAnsi::Strlen(Node.name),
		static_cast<int32>((sizeof(Node.name) - 1) / 2 * 2));
	return true;
}
#endif
