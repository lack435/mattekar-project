#include "AcNativeApproachRange.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcShadowState.h"
#include "Misc/AutomationTest.h"

#include <bit>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeApproachRangeTest,
	"Mattekar.NativeCore.Gameplay.ApproachRange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #6481: an approach-bound window (the vendor, an open container, a trade) is checked once a second from its opening and
// closes once, at the first check that finds the player out of range or the object gone (re/wire/approach-bound-windows.md).
bool FAcNativeApproachRangeTest::RunTest(const FString&)
{
	constexpr uint32 Player = 0x50001234u;
	constexpr uint32 Vendor = 0x7A000010u;
	constexpr uint32 OtherVendor = 0x7A000011u;
	constexpr uint32 Cell = 0xA9B4001Fu;
	constexpr double Range = 3.0;
	AcCore::FShadowState World;
	AcCore::FInboundMessage Message;
	const auto Apply = [&](const TArray<uint32>& Words)
	{
		TestTrue(TEXT("the fixture decodes"), World.Consume(reinterpret_cast<const uint8*>(Words.GetData()),
			Words.Num() * sizeof(uint32), Message, 0.0, [](const AcCore::FInboundMessage&) {}) ==
			AcCore::EInboundDecode::Decoded);
	};
	const auto Place = [&](uint32 Id, float East)
	{
		Apply({AcCore::CreateObjectMessageType, Id, 0x11,
			AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup, 0,
			Cell, std::bit_cast<uint32>(East), 0, 0, 0x3F800000u, 0, 0, 0, 0x02000001,
			0, 0, 0, 0, 1, (1u << 20) | (1u << 23), 0, 1, 0x10, 0, 0});
	};
	Apply({AcCore::CreatePlayerMessageType, Player});
	Place(Player, 100.0f);
	Place(Vendor, 102.0f);
	Place(OtherVendor, 150.0f);

	AcCore::FPlayerMovement Movement;
	AcCore::FPlayerMovementSnapshot Snapshot{};
	Snapshot.ObjectId = Player;
	Snapshot.Position.CellId = Cell;
	const auto StandAt = [&Snapshot](float East) { Snapshot.Position.Origin.X = East; };
	FAcNativeApproachRange Watch;
	const auto Left = [&](uint32 Id, double Now) { return Watch.HasLeft(Id, Range, World, Movement, Snapshot, Now); };

	StandAt(100.0f);
	TestFalse(TEXT("opening the window starts the watch"), Left(Vendor, 10.0));
	StandAt(120.0f);
	TestFalse(TEXT("the first check waits a second from the opening"), Left(Vendor, 10.5));
	StandAt(101.0f);
	TestFalse(TEXT("within range at the check, the window stays"), Left(Vendor, 11.0));
	StandAt(104.9f);
	TestFalse(TEXT("2.9 m away is within the 3 m range"), Left(Vendor, 12.0));
	StandAt(105.5f);
	TestFalse(TEXT("out of range between checks waits for the next one"), Left(Vendor, 12.5));
	TestTrue(TEXT("the next check closes the window"), Left(Vendor, 13.0));
	TestFalse(TEXT("it closes once"), Left(Vendor, 14.0) || Left(Vendor, 15.0));

	TestFalse(TEXT("no window watches nothing"), Left(0u, 16.0) || Left(0u, 20.0));
	StandAt(150.0f);
	TestFalse(TEXT("another window starts over"), Left(OtherVendor, 21.0));
	TestFalse(TEXT("and is checked a second later"), Left(OtherVendor, 22.0));
	Apply({AcCore::DeleteObjectMessageType, OtherVendor, 1});
	TestFalse(TEXT("the fixture's object is deleted"), World.GetObjects().contains(OtherVendor));
	TestTrue(TEXT("its object gone, the next check closes it"), Left(OtherVendor, 23.0));
	TestEqual(TEXT("an unknown object has no use radius"), AcNativeUseRadius(World, OtherVendor), 0.0);
	return true;
}

#endif
