#include "AcNativeWorldFrame.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcDerivedQualities.h"
#include "AcCore/AcPlayerMovement.h"
#include "AcCore/AcRemoteMovement.h"
#include "AcCore/AcShadowState.h"
#include "AcNativeCreatureDeath.h"
#include "AcNativeNearby.h"
#include "AcNativeSessionTypes.h"
#include "AcNativeRadar.h"
#include "AcNativeSelectionIndicator.h"
#include "AcNativeStartupDiagnostics.h"
#include "AcCore/AcPhysicsDat.h"
#include "Containers/Array.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Templates/UniquePtr.h"

#include <bit>
#include <filesystem>

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

static AcCore::EInboundDecode ConsumeWords(AcCore::FShadowState& State, const TArray<uint32>& Words)
{
	AcCore::FInboundMessage Message;
	return State.Consume(reinterpret_cast<const uint8*>(Words.GetData()), Words.Num() * sizeof(uint32), Message);
}

static AcCore::EInboundDecode ConsumePlacedObject(AcCore::FShadowState& State, uint32 Id, uint32 Cell,
	float East = 0.0f, float North = 0.0f, uint32 DescriptionFlags = 0, uint32 RadarFields = 0)
{
	// Empty ObjDesc, PhysicsDesc with position and setup, and minimal PublicWeenieDesc.
	return ConsumeWords(State, {
		AcCore::CreateObjectMessageType, Id, 0x11,
		AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup, 0,
		Cell, std::bit_cast<uint32>(East), std::bit_cast<uint32>(North), 0, 0x3F800000u, 0, 0, 0, 0x02000001,
		0, 0, 0, 0, 1, // PhysicsDesc timestamps and final alignment
		(1u << 20) | (1u << 23), 0, 1, 0x10, DescriptionFlags, RadarFields,
	});
}

// A placed object with its own item type, description flags and useability, optionally a house hook.
static AcCore::EInboundDecode ConsumeWeenieObject(AcCore::FShadowState& State, uint32 Id, uint32 Cell, float East,
	uint32 ItemType, uint32 DescriptionFlags, uint32 Useability, bool bHook = false, uint32 PhysicsState = 0,
	uint16 Instance = 1)
{
	TArray<uint32> Words = {
		AcCore::CreateObjectMessageType, Id, 0x11,
		AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup, PhysicsState,
		Cell, std::bit_cast<uint32>(East), 0, 0, 0x3F800000u, 0, 0, 0, 0x02000001,
		0, 0, 0, 0, Instance, // PhysicsDesc timestamps and final alignment
		(1u << 4) | (bHook ? (1u << 28) | (1u << 29) : 0u), 0, 1, ItemType, DescriptionFlags, Useability,
	};
	if (bHook)
	{
		Words.Append({0x10u, 1u}); // hook item types, then the hook type (u16, aligned)
	}
	return ConsumeWords(State, Words);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLandblockVisibilityTest,
	"Mattekar.NativeCore.WorldPublication.LandblockVisibility",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLandblockVisibilityTest::RunTest(const FString&)
{
	constexpr uint32 Player = 0x50000001;
	constexpr uint32 Holtburg = 0xA9B40019;
	constexpr uint32 Shoushi = 0xDA550019;
	constexpr uint32 HoltburgNpc = 0x80000001;
	constexpr uint32 ShoushiNpc = 0x80000002;
	AcCore::FShadowState State;
	ConsumeWords(State, {AcCore::CreatePlayerMessageType, Player});
	ConsumePlacedObject(State, Player, Holtburg);
	ConsumePlacedObject(State, HoltburgNpc, Holtburg);
	ConsumePlacedObject(State, ShoushiNpc, Shoushi);
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	uint16 TeleportStamp = 0;
	const auto CheckFrame = [&](uint32 Cell, uint32 ExpectedNpc, double Now)
	{
		State.UpdateObjectVisibility(Cell, 0, Now);
		AcCore::FPlayerMovementSnapshot Movement;
		Movement.ObjectId = Player;
		Movement.Position.CellId = Cell;
		TestTrue(TEXT("native world frame publishes"), AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp, &Movement));
		TestEqual(TEXT("only the player and the local NPC publish"), Frame->header.object_count, 2u);
		if (Frame->header.object_count == 2)
		{
			TestEqual(TEXT("the local NPC is the published remote"), Frame->objects[1].object_id, ExpectedNpc);
		}
	};
	CheckFrame(Holtburg, HoltburgNpc, 1.0);
	CheckFrame(Shoushi, ShoushiNpc, 2.0);
	CheckFrame(Holtburg, HoltburgNpc, 3.0);
	CheckFrame(Shoushi, ShoushiNpc, 4.0);
	CheckFrame(Shoushi, ShoushiNpc, 35.0);
	TestFalse(TEXT("the old NPC is forgotten once grace expires"), State.GetObjects().count(HoltburgNpc) != 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCorpseFirstPoseTest,
	"Mattekar.NativeCore.WorldPublication.CorpseFirstPose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCorpseFirstPoseTest::RunTest(const FString& Parameters)
{
	const FString DatDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../dat"));
	if (!FPaths::FileExists(DatDirectory / TEXT("client_portal.dat")) ||
		!FPaths::FileExists(DatDirectory / TEXT("client_cell_1.dat")))
	{
		AddInfo(TEXT("The installed DATs are needed to resolve the corpse's authored pose."));
		return true;
	}
	const std::filesystem::path DatPath(*DatDirectory);
	constexpr uint32 Player = 0x50000001;
	constexpr uint32 Corpse = 0x80000002;
	constexpr uint32 Cell = 0x33D90014;
	constexpr uint32 SanamarNorth = std::bit_cast<uint32>(91.991f);
	constexpr uint32 SanamarHeight = std::bit_cast<uint32>(52.005f);
	constexpr uint32 Identity = std::bit_cast<uint32>(1.0f);
	AcCore::FShadowState World;
	ConsumeWords(World, {AcCore::CreatePlayerMessageType, Player});
	ConsumeWords(World, {
		AcCore::CreateObjectMessageType, Player, 0x11,
		AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup | AcCore::PhysicsDescFlags::HasMotionTable,
		0x400000, Cell, std::bit_cast<uint32>(62.5f), SanamarNorth, SanamarHeight, Identity, 0, 0, 0,
		0x09000001, 0x02000001,
		0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0,
	});
	AcCore::FPlayerMovement Local;
	AcCore::FRemoteMovement Remote;
	if (!TestTrue(TEXT("installed movement data opens"), Local.Open(DatPath) && Remote.Open(DatPath, Local, World, 1.0)))
	{
		return false;
	}
	Local.Advance(World, 1.0);
	if (!TestEqual(TEXT("the local player has a placed movement snapshot"), Local.GetSnapshot().ObjectId, Player))
	{
		return false;
	}
	Remote.Advance(World, 1.0);

	// A new wasp corpse arrives after physics. Its create carries interpreted Dead.
	const uint32 CorpseWords[]{
		AcCore::CreateObjectMessageType, Corpse, 0x11, AcCore::PhysicsDescFlags::HasMovement |
			AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup | AcCore::PhysicsDescFlags::HasMotionTable,
		5, 12, 0x003D0000, 0x02, 0x0011, 0,
		Cell, std::bit_cast<uint32>(64.0f), SanamarNorth, SanamarHeight, Identity, 0, 0, 0, 0x09000167, 0x02001121,
		0, 0, 0, 0, 1, 0, 0, 21, 0x200, 0x2000,
	};
	AcCore::FInboundMessage Create;
	const auto Decode = World.Consume(reinterpret_cast<const uint8*>(CorpseWords), sizeof(CorpseWords), Create);
	if (!TestTrue(TEXT("decoded a newly created corpse"), Decode == AcCore::EInboundDecode::Decoded && Create.bCreatedObjectInstance))
	{
		return false;
	}
	Remote.Observe(World, Create, 1.01, true);
	std::optional<AcCore::FRemoteMovementSnapshot> Pose = Remote.InitializeCorpsePose(World, Create, 1.01);
	if (!TestTrue(TEXT("the corpse has a pose before the next physics tick"), Pose && Pose->Cursor))
	{
		return false;
	}
	std::vector<AcCore::FRemoteMovementSnapshot> Movement;
	Movement.push_back(std::move(*Pose));
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	uint16 Teleport = 0;
	if (!TestTrue(TEXT("publication contains the corpse"), AcBuildNativeWorldFrame(World, Player, *Frame,
		Teleport, nullptr, &Movement) && Frame->header.object_count == 2u))
	{
		return false;
	}
	const AcObject& Row = Frame->objects[1];
	TestEqual(TEXT("the row is the authoritative corpse"), Row.object_id, Corpse);
	TestEqual(TEXT("the first corpse animation is the wasp's death clip"), Row.playback_anim_id, 0x03000A62u);
	TestEqual(TEXT("the first corpse frame holds the authored terminal pose"), Row.playback_frame, 14.0f);
	TestEqual(TEXT("the corpse pose does not advance"), Row.playback_framerate, 0.0f);

	// A same-stance death replaces a running fidget before the delete can sample it.
	constexpr uint32 Statue = 0x80000003;
	const auto Observe = [&World, &Remote](const TArray<uint32>& Words, double Time)
	{
		AcCore::FInboundMessage Message;
		return World.Consume(reinterpret_cast<const uint8*>(Words.GetData()), Words.Num() * sizeof(uint32), Message,
			Time, [&](const AcCore::FInboundMessage& Applied) { Remote.Observe(World, Applied, Time, true); });
	};
	Observe({AcCore::CreateObjectMessageType, Statue, 0x11, AcCore::PhysicsDescFlags::HasPosition |
		AcCore::PhysicsDescFlags::HasSetup | AcCore::PhysicsDescFlags::HasMotionTable | AcCore::PhysicsDescFlags::HasScale,
		0, Cell, std::bit_cast<uint32>(67.0f), SanamarNorth, SanamarHeight, Identity, 0, 0, 0,
		0x09000007, 0x020007DD, std::bit_cast<uint32>(2.5f), 0, 0, 0, 0, 1, 0, 0, 19288, 0x10, 0}, 1.02);
	Remote.Advance(World, 1.03);
	Observe({AcCore::UpdateMotionMessageType, Statue, 0x00010001, 0, 0x003D0000, 0x80, 0x00010053, Identity}, 1.04);
	Movement.clear();
	Remote.CollectSnapshots(Movement);
	const AcCore::FRemoteMovementSnapshot* Fidget = nullptr;
	for (const AcCore::FRemoteMovementSnapshot& Candidate : Movement)
	{
		if (Candidate.ObjectId == Statue)
		{
			Fidget = &Candidate;
			break;
		}
	}
	if (!TestTrue(TEXT("the statue is already playing its fidget"), Fidget && Fidget->Cursor &&
		Fidget->Cursor->Clip.AnimationId == 0x03000585u))
	{
		return false;
	}
	TestFalse(TEXT("a running fidget starts a tail"), Remote.FindDyingCreature(Statue, 1).has_value());
	Observe({AcCore::UpdateMotionMessageType, Statue, 0x00020001, 0, 0x003D0000, 2, 0x11}, 1.05);
	const std::optional<AcCore::FRemoteCreatureDeathSnapshot> Death = Remote.FindDyingCreature(Statue, 1);
	if (TestTrue(TEXT("the death link preempts the fidget immediately"), Death && Death->Motion.Cursor))
	{
		TestEqual(TEXT("only the authored death clip can detach"), Death->Motion.Cursor->Clip.AnimationId, 0x030000EFu);
		TestTrue(TEXT("the large statue keeps its scaled death travel"), Death->FramePoses.size() == 40 &&
			FMath::Abs(Death->FramePoses.back().Origin.Y - Death->FramePoses.front().Origin.Y) > 2.0f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCreatureDeathTest,
	"Mattekar.NativeCore.WorldPublication.CreatureDeathHandoff",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCreatureDeathTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Player = 0x50000001;
	constexpr uint32 Creature = 0x80000001;
	constexpr uint32 OldCorpse = 0x80000002;
	constexpr uint32 Corpse = 0x80000003;
	constexpr uint32 Cell = 0xA9B40019;
	constexpr uint32 CreatureType = 0x10;
	constexpr uint32 ContainerType = 0x200;
	constexpr uint32 CorpseFlag = 0x2000;
	AcCore::FShadowState State;
	FAcNativeCreatureDeath Death;
	ConsumeWords(State, {AcCore::CreatePlayerMessageType, Player});
	ConsumePlacedObject(State, Player, Cell);
	ConsumeWeenieObject(State, Creature, Cell, 4.0f, CreatureType, 0, 0);
	const uint8 BronzeAppearance[]{
		0x25, 0xF6, 0, 0, 1, 0, 0, 0x80,
		0x11, 1, 1, 1, 0x51, 0x13, 0x52, 0x13, 2, 8,
		5, 0xE9, 0x18, 0xEA, 0x18, 5, 0xAA, 0, 0, 0,
		1, 0, 1, 0,
	};
	AcCore::FInboundMessage DescriptionUpdate;
	State.Consume(BronzeAppearance, sizeof(BronzeAppearance), DescriptionUpdate);
	AcCore::FRemoteMovementSnapshot Motion;
	Motion.ObjectId = Creature;
	Motion.Instance = 1;
	Motion.Position = State.GetObjects().at(Creature).Description.Physics.Position;
	Motion.Movement.emplace().Forward.Command = AcCore::MotionCommand::Dead;
	Motion.Cursor = AcCore::FMotionCursor{{0x030000EF, 0, 39, 30.0f}, 10.0, false, AcCore::MotionCommand::Dead};
	Motion.PlaybackGeneration = 5;

	const auto Receive = [&State, &Death](const TArray<uint32>& Words, double Time,
		const std::optional<AcCore::FRemoteMovementSnapshot>& DeletedMotion = std::nullopt)
	{
		AcCore::FInboundMessage Message;
		return State.Consume(reinterpret_cast<const uint8*>(Words.GetData()), Words.Num() * sizeof(uint32),
			Message, Time, [&](const AcCore::FInboundMessage& Event)
		{
			std::optional<AcCore::FRemoteCreatureDeathSnapshot> Capture;
			if (DeletedMotion)
			{
				Capture.emplace().Motion = *DeletedMotion;
				for (int32 Step = 0; Step <= 29; ++Step)
				{
					AcCore::FObjectPosition Pose = DeletedMotion->Position;
					Pose.Origin.X += 0.03f * static_cast<float>(Step);
					Capture->FramePoses.push_back(Pose);
				}
			}
			Death.Observe(State, Event, std::move(Capture), Time);
		});
	};
	const auto CreateCorpse = [&Receive](uint32 Id, double Time)
	{
		return Receive({AcCore::CreateObjectMessageType, Id, 0x11,
			AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup, 0,
			Cell, std::bit_cast<uint32>(4.5f), 0, 0, 0x3F800000u, 0, 0, 0, 0x02000001,
			0, 0, 0, 0, 1, 1u << 4, 0, 21, ContainerType, CorpseFlag, 0}, Time);
	};
	const auto Publish = [&State, &Death](double Time, const std::vector<AcCore::FRemoteMovementSnapshot>& Remotes)
	{
		FAcNativeOriginalViewFrame View;
		for (const auto& [Id, Object] : State.GetObjects())
		{
			if (!Object.VisibilityExpiry)
			{
				View.ObjectInstances.Add(Id, Object.Description.Physics.Timestamps[8]);
			}
		}
		Death.Publish(State, Remotes, Time, View);
		return View;
	};

	CreateCorpse(OldCorpse, 5.0);
	Receive({AcCore::DeleteObjectMessageType, Creature, 0}, 9.9, Motion);
	TestTrue(TEXT("a stale delete leaves the creature live"), State.GetObjects().count(Creature) == 1);
	TestTrue(TEXT("a stale delete starts no visual"), Publish(9.9, {}).DyingCreatures.IsEmpty());
	CreateCorpse(Corpse, 9.95);
	State.UpdateObjectVisibility(0xDA55001Du, 0, 9.96);
	TestFalse(TEXT("the unloaded corpse is absent from publication"), Publish(9.97, {}).ObjectInstances.Contains(Corpse));
	State.UpdateObjectVisibility(Cell, 0, 9.98);
	const FAcNativeOriginalViewFrame BeforeDelete = Publish(10.0, {Motion});
	TestTrue(TEXT("a quickly returned corpse still matches the live death animation"), BeforeDelete.HiddenCorpses.Contains(Corpse));
	TestFalse(TEXT("an existing same-setup corpse is still visible"), BeforeDelete.HiddenCorpses.Contains(OldCorpse));

	Receive({AcCore::DeleteObjectMessageType, Creature, 1}, 10.0, Motion);
	TestTrue(TEXT("the accepted delete removes the live creature immediately"), State.GetObjects().count(Creature) == 0);
	TestTrue(TEXT("the matched corpse is already in authoritative state"), State.GetObjects().count(Corpse) == 1);
	const FAcNativeOriginalViewFrame Tail = Publish(10.25, {});
	const AcObject* Dying = Tail.DyingCreatures.Find(Creature);
	if (!TestNotNull(TEXT("the deleted creature still has a presentation pose"), Dying))
	{
		return false;
	}
	TestFalse(TEXT("the visual does not enter the native instance index"), Tail.ObjectInstances.Contains(Creature));
	TestEqual(TEXT("the fractional cursor continues from the server-time sample"), Dying->playback_frame, 17.5f);
	TestEqual(TEXT("the detached body continues the authored root motion"), Dying->origin.x, 4.21f, 0.001f);
	TestEqual(TEXT("the visual has no collision flag"), Dying->flags & AC_OBJ_SOLID, 0u);
	TestTrue(TEXT("the corpse drawing waits for the final pose"), Tail.HiddenCorpses.Contains(Corpse));
	const FAcNativeOriginalViewAppearance* Appearance = Tail.Appearance.Find(Creature);
	if (TestTrue(TEXT("the deleted instance retains its palette, range, texture and part swaps"), Appearance &&
		Appearance->Subpalettes.size() == 1 && Appearance->Textures.size() == 1 && Appearance->Parts.size() == 1))
	{
		TestEqual(TEXT("bronze base palette"), Appearance->Palette, 0x04001351u);
		TestEqual(TEXT("subpalette range start"), Appearance->Subpalettes[0].Offset, static_cast<uint16>(16));
		TestEqual(TEXT("bronze texture"), Appearance->Textures[0].NewTextureId, 0x050018EAu);
		TestEqual(TEXT("replacement part"), Appearance->Parts[0].PartId, 0x010000AAu);
	}
	const FAcNativeOriginalViewFrame Terminal = Publish(10.98, {});
	const AcObject* Last = Terminal.DyingCreatures.Find(Creature);
	if (TestNotNull(TEXT("the last authored frame is still drawn"), Last))
	{
		TestEqual(TEXT("terminal pose is bounded by the authored clip"), Last->playback_frame, 39.0f);
		TestEqual(TEXT("terminal pose includes the remaining root motion"), Last->origin.x, 4.87f, 0.001f);
	}
	const FAcNativeOriginalViewFrame Handoff = Publish(11.0, {});
	TestTrue(TEXT("the visual retires at clip end"), Handoff.DyingCreatures.IsEmpty());
	TestTrue(TEXT("the normal corpse now draws"), Handoff.HiddenCorpses.IsEmpty());

	ConsumeWeenieObject(State, Creature, Cell, 4.0f, CreatureType, 0, 0, false, 0, 2);
	Motion.Instance = 2;
	Receive({AcCore::DeleteObjectMessageType, Creature, 2}, 12.0, Motion);
	CreateCorpse(0x80000004, 12.1);
	TestTrue(TEXT("a corpse arriving after the delete also waits"), Publish(12.2, {}).HiddenCorpses.Contains(0x80000004));
	CreateCorpse(0x80000005, 12.3);
	const FAcNativeOriginalViewFrame Ambiguous = Publish(12.4, {});
	TestTrue(TEXT("ambiguous corpses remain visible"), Ambiguous.HiddenCorpses.IsEmpty());
	TestTrue(TEXT("ambiguous corpses take precedence over the visual"), Ambiguous.DyingCreatures.IsEmpty());

	ConsumeWeenieObject(State, Creature, Cell, 4.0f, CreatureType, 0, 0, false, 0, 3);
	Motion.Instance = 3;
	TestTrue(TEXT("a replacement instance cannot inherit the visual"), Publish(12.5, {}).DyingCreatures.IsEmpty());
	Motion.Cursor = AcCore::FMotionCursor{{0x030000F3, 0, 89, 30.0f}, 42.0, false, 0x10000053};
	CreateCorpse(0x80000006, 15.9);
	TestTrue(TEXT("the corpse draws while the current clip is a fidget"),
		Publish(16.0, {Motion}).HiddenCorpses.IsEmpty());
	Receive({AcCore::DeleteObjectMessageType, Creature, 3}, 16.0, Motion);
	TestTrue(TEXT("a delete during a fidget goes directly to the corpse"), Publish(16.0, {}).DyingCreatures.IsEmpty());

	ConsumeWeenieObject(State, Creature, Cell, 4.0f, CreatureType, 0, 0, false, 0, 4);
	Motion.Instance = 4;
	Motion.Movement->Forward.Command = AcCore::MotionCommand::Ready;
	Motion.Cursor = AcCore::FMotionCursor{{0x030000EF, 0, 39, 30.0f}, 10.0, false, AcCore::MotionCommand::Dead};
	Receive({AcCore::DeleteObjectMessageType, Creature, 4}, 20.0, Motion);
	TestTrue(TEXT("an active death clip survives a later Ready request"), Publish(20.9, {}).DyingCreatures.Contains(Creature));
	const FAcNativeOriginalViewFrame Overrun = Publish(21.04, {});
	if (const AcObject* LastFrame = Overrun.DyingCreatures.Find(Creature);
		TestNotNull(TEXT("a skipped terminal frame is drawn once on the next tick"), LastFrame))
	{
		TestEqual(TEXT("that extra sample stays at the last authored frame"), LastFrame->playback_frame, 39.0f);
	}
	TestTrue(TEXT("the skipped terminal pose cannot repeat"), Publish(21.06, {}).DyingCreatures.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSolidFixtureTest,
	"Mattekar.NativeCore.WorldPublication.SolidFixtures",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSolidFixtureTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Player = 0x50000001;
	constexpr uint32 Cell = 0xA9B40019;
	constexpr uint32 Stuck = 0x4;
	constexpr uint32 Door = 0x1000;
	AcCore::FShadowState State;
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	uint16 TeleportStamp = 0;
	ConsumeWords(State, {AcCore::CreatePlayerMessageType, Player});
	ConsumePlacedObject(State, Player, Cell);
	ConsumeWeenieObject(State, 0x80000001, Cell, 1.0f, 0x80, Stuck | Door, 0, false, 0x0);     // a closed door
	ConsumeWeenieObject(State, 0x80000002, Cell, 2.0f, 0x80, Stuck | Door, 0, false, 0x4);     // an open door
	ConsumeWeenieObject(State, 0x80000003, Cell, 3.0f, 0x10, 0, 0, false, 0x400000);           // a creature
	ConsumeWeenieObject(State, 0x80000004, Cell, 4.0f, 0x1, 0, 0, false, 0x0);                 // a solid item
	ConsumeWeenieObject(State, 0x80000005, Cell, 5.0f, 0x1, 0, 0, false, 0x40);                // an arrow in flight
	TestTrue(TEXT("native world frame publishes"), AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp));
	const auto FlagsOf = [&Frame](uint32 Id) -> uint32
	{
		for (uint32 Index = 0; Index < Frame->header.object_count; ++Index)
		{
			if (Frame->objects[Index].object_id == Id)
			{
				return Frame->objects[Index].flags;
			}
		}
		return 0xFFFFFFFFu;
	};
	constexpr uint32 Fixture = AC_OBJ_SOLID | AC_OBJ_IS_MISSILE;
	TestEqual(TEXT("a closed door is a fixture the camera meets"), FlagsOf(0x80000001) & Fixture, uint32{AC_OBJ_SOLID});
	TestEqual(TEXT("an open (ethereal) door is passed through"), FlagsOf(0x80000002) & Fixture, 0u);
	TestEqual(TEXT("a creature slides along walls and is no fixture"), FlagsOf(0x80000003) & Fixture, 0u);
	TestEqual(TEXT("an item is never solid"), FlagsOf(0x80000004) & Fixture, 0u);
	TestEqual(TEXT("a missile is a missile, not solid"), FlagsOf(0x80000005) & Fixture, uint32{AC_OBJ_IS_MISSILE});

	// GDLE opens and closes a door by motion alone: the animation's Ethereal hook decides it, not the state.
	std::vector<AcCore::FRemoteMovementSnapshot> Remote(2);
	Remote[0].ObjectId = 0x80000001;
	Remote[0].Instance = 1;
	Remote[0].Position = {Cell, {1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}};
	Remote[0].HookEthereal = true;
	Remote[1].ObjectId = 0x80000002;
	Remote[1].Instance = 1;
	Remote[1].Position = {Cell, {2.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}};
	Remote[1].HookEthereal = false;
	TestTrue(TEXT("native world frame publishes with predictions"),
		AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp, nullptr, &Remote));
	TestEqual(TEXT("a door its open hook made ethereal is passed through"), FlagsOf(0x80000001) & Fixture, 0u);
	TestEqual(TEXT("a door its close hook made solid is met"), FlagsOf(0x80000002) & Fixture, uint32{AC_OBJ_SOLID});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeFixtureStateTest,
	"Mattekar.NativeCore.WorldPublication.FixtureState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeFixtureStateTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Player = 0x50000001;
	constexpr uint32 Portal = 0x80000001;
	constexpr uint32 Door = 0x80000002;
	constexpr uint32 Walker = 0x80000003;
	constexpr uint32 Creature = 0x80000004;
	constexpr uint32 Cell = 0xA9B40100;
	constexpr uint32 Stuck = 0x4;
	constexpr uint32 PortalPhysics = 0x804;
	AcCore::FShadowState State;
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	FAcNativePlacementSamples Placements;
	uint16 TeleportStamp = 0;
	ConsumeWords(State, {AcCore::CreatePlayerMessageType, Player});
	ConsumePlacedObject(State, Player, Cell);
	ConsumeWeenieObject(State, Portal, Cell, 1.0f, 0x10000, Stuck, 0, false, PortalPhysics);
	ConsumeWeenieObject(State, Door, Cell, 2.0f, 0x80, Stuck | 0x1000, 0);
	ConsumeWeenieObject(State, Walker, Cell, 3.0f, 0x10, 0, 0, false, 0x400000);
	// #7292: a creature the server sends without EDGE_SLIDE (an ACE drudge) is still a mover.
	ConsumeWeenieObject(State, Creature, Cell, 4.0f, 0x10, 0, 0, false, 0);
	std::vector<AcCore::FRemoteMovementSnapshot> Remote(1);
	Remote[0].ObjectId = Portal;
	Remote[0].Instance = 1;
	Remote[0].Position.CellId = Cell;
	Remote[0].Position.Origin.X = 1.0f;
	Remote[0].bLightsActive = true;
	const auto Sample = [&](uint64 NowMs)
	{
		TestTrue(TEXT("native frame publishes"), AcBuildNativeWorldFrame(State, Player, *Frame,
			TeleportStamp, nullptr, &Remote));
		Placements.Project(State, *Frame, NowMs);
	};
	const auto FlagsOf = [this, &Frame](uint32 Id) -> uint32
	{
		for (uint32 Index = 0; Index < Frame->header.object_count; ++Index)
		{
			if (Frame->objects[Index].object_id == Id)
			{
				return Frame->objects[Index].flags;
			}
		}
		AddError(FString::Printf(TEXT("object %08x missing from native frame"), Id));
		return 0;
	};
	constexpr uint32 FixtureState = AC_OBJ_STATIC_PLACEMENT | AC_OBJ_LIGHTS_ACTIVE;
	Sample(1000);
	TestEqual(TEXT("a portal registers its light immediately"), FlagsOf(Portal) & FixtureState, uint32{AC_OBJ_LIGHTS_ACTIVE});
	Sample(1499);
	TestEqual(TEXT("an unchanged pose waits 500 ms"), FlagsOf(Portal) & FixtureState, uint32{AC_OBJ_LIGHTS_ACTIVE});
	Sample(1500);
	TestEqual(TEXT("an ethereal portal settles as a static placement"), FlagsOf(Portal) & FixtureState, FixtureState);
	TestEqual(TEXT("doors do not settle as static placements"), FlagsOf(Door) & FixtureState, 0u);
	TestEqual(TEXT("edge-slide objects do not settle as static placements"), FlagsOf(Walker) & FixtureState, 0u);
	TestTrue(TEXT("the still creature is published as a creature"), (FlagsOf(Creature) & AC_OBJ_IS_CREATURE) != 0u);
	TestEqual(TEXT("a still creature never settles as a static placement"), FlagsOf(Creature) & FixtureState, 0u);
	Remote[0].bLightsActive = false;
	Remote[0].bHookNoDraw = true;
	Sample(1501);
	TestEqual(TEXT("a light can switch off while the pose stays static"), FlagsOf(Portal) & FixtureState, uint32{AC_OBJ_STATIC_PLACEMENT});
	TestEqual(TEXT("the same sample also applies NoDraw"), FlagsOf(Portal) & AC_OBJ_NODRAW, uint32{AC_OBJ_NODRAW});
	Remote[0].Position.Origin.X = 2.0f;
	Sample(1510);
	TestEqual(TEXT("movement clears placement on the first changed pose"), FlagsOf(Portal) & FixtureState, 0u);
	Sample(2010);
	TestEqual(TEXT("placement settles again at the new pose"), FlagsOf(Portal) & FixtureState, uint32{AC_OBJ_STATIC_PLACEMENT});
	ConsumeWeenieObject(State, Portal, Cell, 2.0f, 0x10000, Stuck, 0, false, PortalPhysics, 2);
	Remote[0].bLightsActive = true;
	Sample(2011);
	TestEqual(TEXT("a reused IID starts fresh and rejects the old light snapshot"), FlagsOf(Portal) & FixtureState, 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeObjectKindTest,
	"Mattekar.NativeCore.WorldPublication.ObjectKinds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeObjectKindTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Player = 0x50000001;
	constexpr uint32 Cell = 0xA9B40019;
	constexpr uint32 Stuck = 0x4;
	constexpr uint32 Remote = 0x20;
	AcCore::FShadowState State;
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	uint16 TeleportStamp = 0;
	ConsumeWords(State, {AcCore::CreatePlayerMessageType, Player});
	ConsumePlacedObject(State, Player, Cell);
	TestTrue(TEXT("a dropped sword decodes"),
		ConsumeWeenieObject(State, 0x80000001, Cell, 1.0f, 0x1, 0, 0) == AcCore::EInboundDecode::Decoded);
	ConsumeWeenieObject(State, 0x80000002, Cell, 2.0f, 0x80, Stuck, Remote);          // a lever
	ConsumeWeenieObject(State, 0x80000003, Cell, 3.0f, 0x80, Stuck, 0);               // a stuck prop
	ConsumeWeenieObject(State, 0x80000004, Cell, 4.0f, 0x80, Stuck | 0x1000, Remote); // a door
	ConsumeWeenieObject(State, 0x80000005, Cell, 5.0f, 0x200, Stuck, Remote);         // a chest
	ConsumeWeenieObject(State, 0x80000006, Cell, 6.0f, 0x80, Stuck, Remote, true);    // a house hook
	ConsumeWeenieObject(State, 0x80000007, Cell, 7.0f, 0x80, 0x2000, 0);              // a corpse
	ConsumeWeenieObject(State, 0x80000008, Cell, 8.0f, 0x10, 0x200, Remote);          // a vendor
	ConsumeWeenieObject(State, 0x80000009, Cell, 9.0f, 0x1, 0x80, 0);                // UI-hidden sword
	TestTrue(TEXT("native world frame publishes"), AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp));
	const auto FlagsOf = [&Frame](uint32 Id) -> uint32
	{
		for (uint32 Index = 0; Index < Frame->header.object_count; ++Index)
		{
			if (Frame->objects[Index].object_id == Id)
			{
				return Frame->objects[Index].flags;
			}
		}
		return 0xFFFFFFFFu;
	};
	constexpr uint32 Kinds = AC_OBJ_IS_ITEM | AC_OBJ_IS_SWITCH | AC_OBJ_IS_DOOR | AC_OBJ_IS_PORTAL |
		AC_OBJ_IS_LIFESTONE | AC_OBJ_IS_VENDOR;
	TestEqual(TEXT("a loose item is an item"), FlagsOf(0x80000001) & Kinds, uint32{AC_OBJ_IS_ITEM});
	TestEqual(TEXT("a visible sword is eligible"), FlagsOf(0x80000001) & AC_OBJ_WORLD_PICK_REJECTED, 0u);
	TestEqual(TEXT("UI-hidden state rejects a pick without suppressing drawing"),
		FlagsOf(0x80000009) & (AC_OBJ_WORLD_PICK_REJECTED | AC_OBJ_NODRAW), uint32{AC_OBJ_WORLD_PICK_REJECTED});
	TestEqual(TEXT("a stuck object used from afar is a switch"), FlagsOf(0x80000002) & Kinds, uint32{AC_OBJ_IS_SWITCH});
	TestEqual(TEXT("a stuck prop is neither"), FlagsOf(0x80000003) & Kinds, 0u);
	TestEqual(TEXT("a door stays a door, not a switch"), FlagsOf(0x80000004) & Kinds, uint32{AC_OBJ_IS_DOOR});
	TestEqual(TEXT("a container is never a switch"), FlagsOf(0x80000005) & Kinds, 0u);
	TestEqual(TEXT("a house hook is never a switch"), FlagsOf(0x80000006) & Kinds, 0u);
	TestEqual(TEXT("a corpse is not loose to pick up"), FlagsOf(0x80000007) & Kinds, 0u);
	TestEqual(TEXT("a vendor keeps its own mark, never an item"), FlagsOf(0x80000008) & Kinds, uint32{AC_OBJ_IS_VENDOR});
	TestEqual(TEXT("the player is no item"), FlagsOf(Player) & Kinds, 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativePartPosesTest,
	"Mattekar.NativeCore.WorldPublication.PartPoses",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativePartPosesTest::RunTest(const FString& Parameters)
{
	// #5715: the remote predictions' retained part poses reach the paired part frame, one range per row.
	constexpr uint32 Player = 0x50000001;
	constexpr uint32 Cell = 0xA9B40019;
	constexpr uint32 Archer = 0x80000001;
	constexpr uint32 Chest = 0x80000002;
	constexpr uint32 Statue = 0x80000003;
	AcCore::FShadowState State;
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	TUniquePtr<AcAnimationPartFrame> Parts = MakeUnique<AcAnimationPartFrame>();
	uint16 TeleportStamp = 0;
	ConsumeWords(State, {AcCore::CreatePlayerMessageType, Player});
	ConsumePlacedObject(State, Player, Cell);
	ConsumeWeenieObject(State, Archer, Cell, 1.0f, 0x10, 0, 0);
	ConsumeWeenieObject(State, Chest, Cell, 2.0f, 0x200, 0x4, 0);
	ConsumeWeenieObject(State, Statue, Cell, 3.0f, 0x80, 0x4, 0);
	const auto PoseAt = [](float X)
	{
		AcCore::FPartPose Pose;
		Pose.CellId = Cell;
		Pose.Frame.Origin = {X, 0.0f, 0.0f};
		return Pose;
	};
	std::vector<AcCore::FRemoteMovementSnapshot> Remotes(2);
	// An archer whose clip authors 2 of its 3 parts: the third keeps its pose.
	Remotes[0].ObjectId = Archer;
	Remotes[0].Instance = 1;
	Remotes[0].Position = {Cell, {1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}};
	Remotes[0].Cursor = AcCore::FMotionCursor{{0x03000002, 0, 8, 30.0f}, 2.0, true};
	Remotes[0].Parts.PartCount = 3;
	Remotes[0].Parts.FirstRetainedPart = 2;
	Remotes[0].Parts.Poses = {PoseAt(7.0f)};
	// A chest with nothing playing: every part is held.
	Remotes[1].ObjectId = Chest;
	Remotes[1].Instance = 1;
	Remotes[1].Position = {Cell, {2.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}};
	Remotes[1].Parts.PartCount = 2;
	Remotes[1].Parts.bHeld = true;
	Remotes[1].Parts.Poses = {PoseAt(2.0f), PoseAt(2.5f)};
	Parts->frame_index = 9;
	Parts->pose_count = 77;
	TestTrue(TEXT("native world frame publishes"), AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp,
		nullptr, &Remotes, {}, nullptr, nullptr, nullptr, nullptr, Parts.Get()));
	TestEqual(TEXT("the caller keeps the frame index"), Parts->frame_index, uint64{9});
	TestEqual(TEXT("one range per row"), Parts->object_count, Frame->header.object_count);
	TestEqual(TEXT("the retained and held poses"), Parts->pose_count, 3u);
	const auto RangeOf = [&Frame, &Parts](uint32 Id) -> const AcAnimationPartRange*
	{
		for (uint32 Index = 0; Index < Frame->header.object_count; ++Index)
		{
			if (Frame->objects[Index].object_id == Id)
			{
				return &Parts->ranges[Index];
			}
		}
		return nullptr;
	};
	const AcAnimationPartRange* ArcherRange = RangeOf(Archer);
	const AcAnimationPartRange* ChestRange = RangeOf(Chest);
	const AcAnimationPartRange* StatueRange = RangeOf(Statue);
	const AcAnimationPartRange* PlayerRange = RangeOf(Player);
	if (!TestTrue(TEXT("every row has a range"), ArcherRange && ChestRange && StatueRange && PlayerRange))
	{
		return false;
	}
	TestEqual(TEXT("the archer's suffix is complete"), ArcherRange->flags, uint32{AC_ANIMATION_PART_COMPLETE});
	TestEqual(TEXT("from its third part"), ArcherRange->first_part, 2u);
	TestEqual(TEXT("of three"), ArcherRange->live_parts, 3u);
	TestEqual(TEXT("for its clip"), ArcherRange->animation_id, 0x03000002u);
	TestEqual(TEXT("at its kept pose"), Parts->poses[ArcherRange->pose_offset].origin.x, 7.0f);
	TestEqual(TEXT("the chest is held"), ChestRange->flags,
		uint32{AC_ANIMATION_PART_COMPLETE | AC_ANIMATION_PART_HELD});
	TestEqual(TEXT("with every part"), ChestRange->first_part, 0u);
	TestEqual(TEXT("its second part"), Parts->poses[ChestRange->pose_offset + 1].origin.x, 2.5f);
	TestEqual(TEXT("an object without a prediction is not captured"), StatueRange->flags, 0u);
	TestEqual(TEXT("nor is a player without a prediction"), PlayerRange->flags, 0u);

	// #5728: the player's own prediction carries its retained parts (a 26-part clip on a 34-part rig keeps 8).
	AcCore::FPlayerMovementSnapshot Prediction;
	Prediction.ObjectId = Player;
	Prediction.Position = {Cell, {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}};
	Prediction.Cursor = AcCore::FMotionCursor{{0x03000003, 0, 10, 30.0f}, 1.0, true};
	Prediction.Parts.PartCount = 34;
	Prediction.Parts.FirstRetainedPart = 26;
	Prediction.Parts.Poses.assign(8, PoseAt(0.5f));
	TestTrue(TEXT("native world frame publishes"), AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp,
		&Prediction, &Remotes, {}, nullptr, nullptr, nullptr, nullptr, Parts.Get()));
	const AcAnimationPartRange& Own = Parts->ranges[0];
	TestEqual(TEXT("the player's row is first"), Own.object_id, Player);
	TestEqual(TEXT("its suffix is complete"), Own.flags, uint32{AC_ANIMATION_PART_COMPLETE});
	TestEqual(TEXT("from its 27th part"), Own.first_part, 26u);
	TestEqual(TEXT("for its clip"), Own.animation_id, 0x03000003u);
	TestEqual(TEXT("the player's and the others' poses"), Parts->pose_count, 11u);

	Remotes[0].Parts.Poses[0].CellId = 0;
	TestTrue(TEXT("native world frame publishes"), AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp,
		nullptr, &Remotes, {}, nullptr, nullptr, nullptr, nullptr, Parts.Get()));
	TestEqual(TEXT("a pose without a cell faults its row"), RangeOf(Archer)->flags, uint32{AC_ANIMATION_PART_FAULT});
	TestEqual(TEXT("and spends no poses"), Parts->pose_count, 2u);
	TestEqual(TEXT("the fault is counted"), Parts->fault_count, 1u);

	TestFalse(TEXT("out of world nothing publishes"), AcBuildNativeWorldFrame(State, 0, *Frame, TeleportStamp,
		nullptr, &Remotes, {}, nullptr, nullptr, nullptr, nullptr, Parts.Get()));
	TestEqual(TEXT("and no ranges remain"), Parts->object_count, 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativePartTranslucencyTest,
	"Mattekar.NativeCore.WorldPublication.PartTranslucency",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativePartTranslucencyTest::RunTest(const FString& Parameters)
{
	// #5673: the remote predictions' part fades reach the paired translucency frame, and a NoDraw hook hides.
	constexpr uint32 Player = 0x50000001;
	constexpr uint32 Cell = 0xA9B40019;
	constexpr uint32 Door = 0x80000001;
	constexpr uint32 Lever = 0x80000002;
	AcCore::FShadowState State;
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	TUniquePtr<AcTranslucencyFrame> Translucency = MakeUnique<AcTranslucencyFrame>();
	uint16 TeleportStamp = 0;
	ConsumeWords(State, {AcCore::CreatePlayerMessageType, Player});
	ConsumePlacedObject(State, Player, Cell);
	ConsumeWeenieObject(State, Door, Cell, 1.0f, 0x80, 0x4 | 0x1000, 0);
	ConsumeWeenieObject(State, Lever, Cell, 2.0f, 0x80, 0x4, 0x20);
	std::vector<AcCore::FRemoteMovementSnapshot> Remotes(2);
	Remotes[0].ObjectId = Door;
	Remotes[0].Instance = 1;
	Remotes[0].Position = {Cell, {1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}};
	Remotes[0].Translucency = {1, 1, 0.46f, 0.46f};
	Remotes[1].ObjectId = Lever;
	Remotes[1].Instance = 1;
	Remotes[1].Position = {Cell, {2.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 0.0f}};
	Remotes[1].Translucency = {3, 0, 0.0f, 0.0f};
	Translucency->frame_index = 7;
	Translucency->count = 5;
	TestTrue(TEXT("native world frame publishes"), AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp,
		nullptr, &Remotes, {}, nullptr, Translucency.Get()));
	TestEqual(TEXT("the caller keeps the frame index"), Translucency->frame_index, uint64{7});
	TestEqual(TEXT("only the fading object has a record"), Translucency->count, 1u);
	const AcObjectTranslucency& Record = Translucency->objects[0];
	TestEqual(TEXT("the record names the door"), Record.object_id, Door);
	TestEqual(TEXT("its live parts"), Record.live_parts, 1u);
	TestEqual(TEXT("its translucent parts"), Record.translucent_parts, 1u);
	TestEqual(TEXT("its fade"), Record.min_translucency, 0.46f);
	const auto FlagsOf = [&Frame](uint32 Id) -> uint32
	{
		for (uint32 Index = 0; Index < Frame->header.object_count; ++Index)
		{
			if (Frame->objects[Index].object_id == Id)
			{
				return Frame->objects[Index].flags;
			}
		}
		return 0xFFFFFFFFu;
	};
	TestEqual(TEXT("a fading door still draws"), FlagsOf(Door) & AC_OBJ_NODRAW, 0u);

	// A placed ghost with no prediction sample shows its own translucency, and a Hollow weapon the player
	// wields rides the wielder's cell with its own steady value.
	constexpr uint32 Ghost = 0x80000004;
	TestTrue(TEXT("a placed translucent object decodes"), ConsumeWords(State, {
		AcCore::CreateObjectMessageType, Ghost, 0x11,
		AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup |
			AcCore::PhysicsDescFlags::HasTranslucency, 0,
		Cell, std::bit_cast<uint32>(3.0f), 0, 0, 0x3F800000u, 0, 0, 0, 0x02000001, std::bit_cast<uint32>(0.5f),
		0, 0, 0, 0, 1, // PhysicsDesc timestamps and final alignment
		(1u << 4), 0, 1, 0x80, 0, 0,
	}) == AcCore::EInboundDecode::Decoded);
	constexpr uint32 Weapon = 0x80000003;
	TestTrue(TEXT("a wielded translucent weapon decodes"), ConsumeWords(State, {
		AcCore::CreateObjectMessageType, Weapon, 0x11,
		AcCore::PhysicsDescFlags::HasSetup | AcCore::PhysicsDescFlags::HasParent |
			AcCore::PhysicsDescFlags::HasTranslucency, 0,
		0x02000001, Player, 1, std::bit_cast<uint32>(0.7f),
		0, 0, 0, 0, 1, // PhysicsDesc timestamps and final alignment
		(1u << 4), 0, 1, 0x1, 0, 0,
	}) == AcCore::EInboundDecode::Decoded);
	TestTrue(TEXT("native world frame publishes"), AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp,
		nullptr, &Remotes, {}, nullptr, Translucency.Get()));
	TestEqual(TEXT("the weapon is no placed row"), FlagsOf(Weapon), 0xFFFFFFFFu);
	TestEqual(TEXT("the door, the ghost and the weapon have records"), Translucency->count, 3u);
	TestEqual(TEXT("the ghost's record"), Translucency->objects[1].object_id, Ghost);
	TestEqual(TEXT("the ghost at its own translucency"), Translucency->objects[1].min_translucency, 0.5f);
	const AcObjectTranslucency& Wielded = Translucency->objects[2];
	TestEqual(TEXT("the record names the weapon"), Wielded.object_id, Weapon);
	TestEqual(TEXT("as a whole-object value"), Wielded.translucent_parts, Wielded.live_parts);
	TestEqual(TEXT("at its own translucency"), Wielded.min_translucency, 0.7f);

	Remotes[0].Translucency = {1, 1, 0.92f, 0.92f};
	Remotes[0].bHookNoDraw = true;
	TestTrue(TEXT("native world frame publishes"), AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp,
		nullptr, &Remotes, {}, nullptr, Translucency.Get()));
	TestEqual(TEXT("a NoDraw hook parks the door undrawn"), FlagsOf(Door) & AC_OBJ_NODRAW, uint32{AC_OBJ_NODRAW});
	TestEqual(TEXT("the lever still draws"), FlagsOf(Lever) & AC_OBJ_NODRAW, 0u);

	TestFalse(TEXT("out of world nothing publishes"), AcBuildNativeWorldFrame(State, 0, *Frame, TeleportStamp,
		nullptr, &Remotes, {}, nullptr, Translucency.Get()));
	TestEqual(TEXT("and the fades clear"), Translucency->count, 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeWorldPublicationTest,
	"Mattekar.NativeCore.WorldPublication.Lifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeWorldPublicationTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Player = 0x50000002;
	constexpr uint32 Neighbor = 0x50000001;
	constexpr uint32 EntryCell = 0xAABB0001;
	constexpr uint32 DestinationCell = 0xBBCC0002;
	AcCore::FShadowState State;
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	uint16 TeleportStamp = 0;
	EAcNativeFrameGate Gate = EAcNativeFrameGate::NotPolled;
	TestTrue(TEXT("player identity decodes"), ConsumeWords(State, {AcCore::CreatePlayerMessageType, Player}) ==
		AcCore::EInboundDecode::Decoded);
	TestTrue(TEXT("neighbor decodes"), ConsumePlacedObject(State, Neighbor, EntryCell, 0.0f, 0.0f, 0, 0x0400) ==
		AcCore::EInboundDecode::Decoded);
	TestFalse(TEXT("the identity alone cannot enter the rendered world"),
		AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp, nullptr, nullptr, {}, &Gate));
	TestTrue(TEXT("the gate identifies the missing player object"), Gate == EAcNativeFrameGate::MissingObject);
	TestTrue(TEXT("an unplaced player object decodes"), ConsumeWords(State, {
		AcCore::CreateObjectMessageType, Player, 0x11, AcCore::PhysicsDescFlags::HasSetup, 0, 0x02000001,
		0, 0, 0, 0, 1, (1u << 20) | (1u << 23), 0, 1, 0x10, 0, 0,
	}) == AcCore::EInboundDecode::Decoded);
	TestFalse(TEXT("an unplaced object still withholds the world"),
		AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp, nullptr, nullptr, {}, &Gate));
	TestTrue(TEXT("the gate distinguishes a missing position"), Gate == EAcNativeFrameGate::MissingPosition);
	FAcNativeStartupDiagnostics Startup;
	Startup.BeginLogin(9000);
	Startup.ObservePhase(EAcNativeSessionPhase::Entering, EAcNativeSessionError::None);
	Startup.ObservePhase(EAcNativeSessionPhase::InWorld, EAcNativeSessionError::None);
	Startup.ObserveFrameGate(Gate);
	AddExpectedMessage(TEXT("entry=stalled"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	const double PastWarning = FPlatformTime::Seconds() + 6.0;
	Startup.ReportIfStalled(PastWarning);
	Startup.ReportIfStalled(PastWarning + 1.0);
	TestTrue(TEXT("late player placement decodes"), ConsumeWords(State, {
		AcCore::UpdatePositionMessageType, Player, 0x70, EntryCell, 0, 0, 0, 0x3F800000u, 1, 0,
	}) == AcCore::EInboundDecode::Decoded);
	TestTrue(TEXT("placed player enters the rendered world"),
		AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp, nullptr, nullptr, {}, &Gate));
	TestTrue(TEXT("the late position opens the gate"), Gate == EAcNativeFrameGate::Ready);
	Startup.ObserveFrameGate(Gate);
	Startup.ObservePublishedFrame(1);
	Startup.ReportIfStalled(PastWarning + 2.0);
	TestFalse(TEXT("the first published frame ends startup tracking"), Startup.IsTrackingEntry());
	TestEqual(TEXT("player row comes first independently of id order"), Frame->objects[0].object_id, Player);
	TestEqual(TEXT("neighbor row follows"), Frame->objects[1].object_id, Neighbor);
	TestEqual(TEXT("both rows published"), Frame->header.object_count, 2u);

	AcCore::FPlayerMovementSnapshot Prediction;
	Prediction.ObjectId = Player;
	Prediction.Position.CellId = EntryCell + 1;
	Prediction.Position.Origin.X = 15.0f;
	Prediction.Velocity.X = 4.0f;
	Prediction.Movement.Forward = {AcCore::MotionCommand::RunForward, 1.5f};
	Prediction.Cursor = AcCore::FMotionCursor{{0x03000001, 0, 11, 30.0f}, 8.5, true};
	Prediction.PlaybackGeneration = 2;
	TestTrue(TEXT("core publishes the local movement frame"), AcBuildNativeWorldFrame(State, Player, *Frame,
		TeleportStamp, &Prediction));
	TestEqual(TEXT("the predicted cell drives the player row"), Frame->objects[0].cell_id, EntryCell + 1);
	TestEqual(TEXT("the predicted velocity is published"), Frame->objects[0].velocity.x, 4.0f);
	TestEqual(TEXT("the core cursor is published"), Frame->objects[0].playback_frame, 8.5f);
	TestEqual(TEXT("the neighbor keeps its server cell"), Frame->objects[1].cell_id, EntryCell);

	AcCore::FRemoteMovementSnapshot Remote{};
	Remote.ObjectId = Neighbor;
	Remote.Instance = 1;
	Remote.Position = {EntryCell + 2, {12.0f, 14.0f, 2.0f}, {0.0f, 0.0f, 0.0f, 1.0f}};
	Remote.Velocity = {0.0f, 1.0f, 0.0f};
	Remote.Movement = AcCore::FMotionMovement{0x8000003Du, {AcCore::MotionCommand::Ready, 1.0f},
		{}, {AcCore::MotionCommand::TurnLeft, 0.5f}};
	Remote.Cursor = AcCore::FMotionCursor{{0x03000002, 3, 8, -30.0f}, 8.5, true};
	Remote.PlaybackGeneration = 4;
	std::vector<AcCore::FRemoteMovementSnapshot> Remotes{Remote};
	TestTrue(TEXT("core publishes the matching remote prediction"),
		AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp, &Prediction, &Remotes));
	const AcObject& NeighborRow = Frame->objects[1];
	TestEqual(TEXT("remote pose cell"), NeighborRow.cell_id, EntryCell + 2);
	TestEqual(TEXT("remote pose location"), NeighborRow.origin.y, 14.0f);
	TestEqual(TEXT("remote pose rotation"), NeighborRow.rotation.z, 1.0f);
	TestEqual(TEXT("remote velocity"), NeighborRow.velocity.y, 1.0f);
	TestEqual(TEXT("remote style and forward lane"), NeighborRow.anim_state, 0x003D0003u);
	TestEqual(TEXT("remote turn lane"), NeighborRow.aux_cmds, 0xEu);
	TestEqual(TEXT("remote turn rate"), NeighborRow.turn_speed, 0.5f);
	TestEqual(TEXT("remote clip identity"), NeighborRow.playback_anim_id, 0x03000002u);
	TestEqual(TEXT("remote clip cursor"), NeighborRow.playback_frame, 8.5f);
	TestEqual(TEXT("remote clip rate"), NeighborRow.playback_framerate, -30.0f);
	TestEqual(TEXT("remote clip start"), NeighborRow.playback_low_frame, 3);
	TestEqual(TEXT("remote clip end"), NeighborRow.playback_high_frame, 8);
	TestEqual(TEXT("remote playback generation"), NeighborRow.playback_seq, 4u);
	TestEqual(TEXT("remote cyclic playback"), NeighborRow.playback_flags, AC_PLAYBACK_VALID | AC_PLAYBACK_CYCLIC);

	Remotes[0].Instance = 2;
	Remotes[0].bPlacementParked = true;
	TestTrue(TEXT("the server row remains present when the prediction instance differs"),
		AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp, &Prediction, &Remotes));
	TestEqual(TEXT("an old parked instance cannot suppress the replacement"), Frame->header.object_count, 2u);
	TestEqual(TEXT("an unpaired remote prediction keeps the wire pose"), Frame->objects[1].cell_id, EntryCell);
	TestEqual(TEXT("an unpaired remote prediction clears playback"), Frame->objects[1].playback_flags, 0u);

	const uint32 RadarSources = Frame->radar.source_count;
	Remotes[0].Instance = 1;
	TestTrue(TEXT("a parked neighbor leaves the published world"),
		AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp, &Prediction, &Remotes));
	TestEqual(TEXT("a matching parked instance is omitted"), Frame->header.object_count, 1u);
	TestTrue(TEXT("the parked instance leaves radar too"), Frame->radar.source_count < RadarSources);
	Remotes[0].bPlacementParked = false;
	TestTrue(TEXT("the resolved instance can return to the published world"),
		AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp, &Prediction, &Remotes));
	TestEqual(TEXT("the resident prediction supplies the returning pose"), Frame->objects[1].cell_id, EntryCell + 2);

	TestTrue(TEXT("teleport position decodes"), ConsumeWords(State, {
		AcCore::UpdatePositionMessageType, Player, 0x70, DestinationCell, 0, 0, 0, 0x3F800000u,
		0x00010001, 0x00000002,
	}) == AcCore::EInboundDecode::Decoded);
	TestTrue(TEXT("neighbor removal decodes"), ConsumeWords(State, {AcCore::DeleteObjectMessageType, Neighbor, 1}) ==
		AcCore::EInboundDecode::Decoded);
	TestTrue(TEXT("world updates remain publishable"),
		AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp));
	TestEqual(TEXT("the destination is published"), Frame->objects[0].cell_id, DestinationCell);
	TestEqual(TEXT("the teleport stamp follows the player's position"), TeleportStamp, uint16{2});
	TestEqual(TEXT("deleted object drops out"), Frame->header.object_count, 1u);

	State.Reset();
	TestFalse(TEXT("a reset session has no accepted player"),
		AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp));
	TestEqual(TEXT("reset clears the frame counts and identity"), Frame->header.object_count, 0u);
	TestEqual(TEXT("old player id is cleared"), Frame->header.player_object_id, 0u);
	TestEqual(TEXT("old teleport stamp is cleared"), TeleportStamp, uint16{0});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeWorldPlacementTest,
	"Mattekar.NativeCore.WorldPublication.PlacementEvents",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeWorldPlacementTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Player = 0x50000002;
	constexpr uint32 Item = 0x80000001;
	constexpr uint32 Cell = 0xAABB0001;
	AcCore::FShadowState State;
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	uint16 TeleportStamp = 0;
	ConsumeWords(State, {AcCore::CreatePlayerMessageType, Player});
	ConsumePlacedObject(State, Player, Cell);
	ConsumePlacedObject(State, Item, Cell);

	const auto CheckPublished = [&](const TCHAR* Label, uint32 Count)
	{
		TestTrue(TEXT("the player's world is ready"), AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp));
		TestEqual(Label, Frame->header.object_count, Count);
	};
	const auto Move = [&](uint16 Stamp)
	{
		ConsumeWords(State, {AcCore::UpdatePositionMessageType, Item, 0x70, Cell, 0, 0, 0, 0x3F800000u,
			(static_cast<uint32>(Stamp) << 16) | 1u, 0});
	};

	CheckPublished(TEXT("ground item is visible"), 2);
	ConsumeWords(State, {AcCore::PickupEventMessageType, Item, 0x00020002});
	CheckPublished(TEXT("pickup from another instance does not hide the item"), 2);
	ConsumeWords(State, {AcCore::PickupEventMessageType, Item, 0x00020001});
	CheckPublished(TEXT("current pickup removes the item without a delete"), 1);
	Move(2);
	CheckPublished(TEXT("same-stamp position cannot put it back"), 1);
	Move(3);
	CheckPublished(TEXT("newer position puts it back"), 2);

	ConsumeWords(State, {AcCore::ParentEventMessageType, Player, Item, 1, 2, 0x00020001});
	CheckPublished(TEXT("older parent event does not hide a newer world placement"), 2);
	ConsumeWords(State, {AcCore::ParentEventMessageType, Player, Item, 1, 2, 0x00040002});
	CheckPublished(TEXT("parent event checks the parent's instance"), 2);
	ConsumeWords(State, {AcCore::ParentEventMessageType, Player, Item, 1, 2, 0x00040001});
	CheckPublished(TEXT("attached item leaves the world frame"), 1);
	Move(5);
	CheckPublished(TEXT("newer position releases the attachment"), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRadarPublicationTest,
	"Mattekar.NativeCore.WorldPublication.Radar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRadarPublicationTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Player = 0x50000001;
	constexpr uint32 Contact = 0x80000001;
	constexpr uint32 PlayerCell = 0xA9B40019;
	constexpr uint32 EastCell = 0xAAB40001;
	AcCore::FShadowState State;
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	uint16 TeleportStamp = 0;
	ConsumeWords(State, {AcCore::CreatePlayerMessageType, Player});
	ConsumePlacedObject(State, Player, PlayerCell);
	ConsumePlacedObject(State, Contact, EastCell, 6.0f, -2.0f, 0, 0x0409);  // explicit cyan, show always
	ConsumePlacedObject(State, Contact + 1, EastCell, 70.125f, 0.0f, 0, 0x0400);  // between 74 and 75 m
	ConsumePlacedObject(State, Contact + 2, EastCell, 10.0f, 0.0f, 0x80, 0x0400);  // hidden
	ConsumePlacedObject(State, Contact + 3, EastCell, 10.0f, 0.0f, 0, 0x0100);  // show never

	AcCore::FPlayerMovementSnapshot Prediction;
	Prediction.ObjectId = Player;
	Prediction.Position = {PlayerCell, {188.0f, 0.0f, 0.0f}, {0.70710678f, 0.0f, 0.0f, -0.70710678f}};
	TestTrue(TEXT("native world frame publishes"), AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp,
		&Prediction, nullptr, {Contact, true}));
	const AcRadarFrame& Radar = Frame->radar;
	TestEqual(TEXT("radar identity"), Radar.player_object_id, Player);
	TestEqual(TEXT("outdoor range"), Radar.range, 75.0f);
	TestTrue(TEXT("predicted east heading"), FMath::IsNearlyEqual(Radar.heading_degrees, 90.0f));
	TestEqual(TEXT("hidden and disabled objects are excluded from the roster"), Radar.source_count, 2u);
	if (!TestEqual(TEXT("the strict range clips the boundary contact"), Radar.contact_count, 1u))
	{
		return false;
	}
	const AcRadarContact& Blip = Radar.contacts[0];
	TestEqual(TEXT("selected contact"), Blip.object_id, Contact);
	TestTrue(TEXT("selection stays on the native contact"), (Blip.flags & AC_RADAR_CONTACT_SELECTED) != 0);
	TestTrue(TEXT("rotates regional positions into right and forward"),
		FMath::IsNearlyEqual(Blip.relative.x, 2.0f, 1.e-4f) && FMath::IsNearlyEqual(Blip.relative.y, 10.0f, 1.e-4f));
	TestTrue(TEXT("resolves the explicit radar color"),
		Blip.color_rgba[0] == 0.0f && Blip.color_rgba[1] == 1.0f && Blip.color_rgba[2] == 1.0f);
	TestTrue(TEXT("outdoor coordinate option produces both quantized values"),
		(Radar.flags & AC_RADAR_COORDINATES_VALID) && FMath::IsNearlyEqual(Radar.coordinate_east_west, 33.6f) &&
		FMath::IsNearlyEqual(Radar.coordinate_north_south, 42.1f));

	Prediction.Position.CellId = 0xA9B40100;
	AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp, &Prediction, nullptr, {Contact, true});
	TestEqual(TEXT("indoor range"), Radar.range, 25.0f);
	TestFalse(TEXT("indoor radar hides coordinates"), (Radar.flags & AC_RADAR_COORDINATES_VALID) != 0);
	State.Reset();
	AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp);
	TestEqual(TEXT("leaving the world invalidates the retained radar frame"), Radar.flags, 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRadarRelationsTest,
	"Mattekar.NativeCore.WorldPublication.RadarRelations",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRadarRelationsTest::RunTest(const FString& Parameters)
{
	constexpr uint32 PlayerDescriptionBit = 0x8;
	constexpr uint32 PlayerKillerDescriptionBit = 0x20;
	constexpr uint32 PlayerKillerLiteDescriptionBit = 0x02000000;
	constexpr uint32 MonarchId = 0x50000003;
	AcObject Player{};
	Player.object_id = 0x50000001;
	Player.cell_id = 0xDA55001D;
	Player.rotation.w = 1.0f;
	AcObject Contact = Player;
	Contact.object_id = 0x50000002;
	Contact.origin.x = 4.0f;

	AcCore::FPublicWeenieDesc PlayerDescription{};
	PlayerDescription.DescriptionFlags = PlayerDescriptionBit | PlayerKillerLiteDescriptionBit;
	PlayerDescription.MonarchId = MonarchId;
	AcCore::FPublicWeenieDesc ContactDescription{};
	ContactDescription.RadarBehavior = 4;
	AcCore::FShadowFellowship Fellowship{};
	TUniquePtr<AcRadarFrame> Radar = MakeUnique<AcRadarFrame>();
	const auto CheckContact = [&](const TCHAR* Label, uint32 ContactFlags, uint32 ContactMonarch,
		uint32 Shape, float Red, float Green, float Blue)
	{
		ContactDescription.DescriptionFlags = PlayerDescriptionBit | ContactFlags;
		ContactDescription.MonarchId = ContactMonarch;
		Radar->contact_count = 0;
		Radar->source_count = 0;
		FAcNativeRadarProjection Projection(Player, PlayerDescription, Fellowship, {}, *Radar);
		Projection.AddContact(Contact, ContactDescription);
		if (TestEqual(Label, Radar->contact_count, 1u))
		{
			const AcRadarContact& Blip = Radar->contacts[0];
			TestEqual(Label, Blip.shape, Shape);
			TestTrue(Label, Blip.color_rgba[0] == Red && Blip.color_rgba[1] == Green && Blip.color_rgba[2] == Blue);
		}
	};
	CheckContact(TEXT("Allegiance without mutual PK-lite is a white box"),
		0, MonarchId, AC_RADAR_SHAPE_ALLEGIANCE, 1.0f, 1.0f, 1.0f);
	CheckContact(TEXT("Mutual PK-lite outside the allegiance is a pink X"),
		PlayerKillerLiteDescriptionBit, 0, AC_RADAR_SHAPE_THREAT, 1.0f, 0.66f, 0.75f);
	CheckContact(TEXT("Mutual PK-lite within the allegiance keeps the box and gets the pink color"),
		PlayerKillerLiteDescriptionBit, MonarchId, AC_RADAR_SHAPE_ALLEGIANCE, 1.0f, 0.66f, 0.75f);
	PlayerDescription.DescriptionFlags = PlayerDescriptionBit | PlayerKillerDescriptionBit;
	CheckContact(TEXT("Mutual PK outside the allegiance is a red X"),
		PlayerKillerDescriptionBit, 0, AC_RADAR_SHAPE_THREAT, 1.0f, 0.25f, 0.39f);
	CheckContact(TEXT("Mutual PK within the allegiance keeps the box and gets the red color"),
		PlayerKillerDescriptionBit, MonarchId, AC_RADAR_SHAPE_ALLEGIANCE, 1.0f, 0.25f, 0.39f);
	// A full update's roster: no member update has recorded a source yet (#5799).
	Fellowship.Profile.emplace().LeaderId = Player.object_id;
	Fellowship.Profile->Members.push_back({Player.object_id});
	Fellowship.Profile->Members.push_back({Contact.object_id});
	CheckContact(TEXT("Fellowship takes precedence for both the shape and the color"),
		PlayerKillerDescriptionBit, MonarchId, AC_RADAR_SHAPE_FELLOWSHIP, 0.0f, 1.0f, 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRadarCompassRangeTest,
	"Mattekar.NativeCore.WorldPublication.RadarCompassRange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeRadarCompassRangeTest::RunTest(const FString& Parameters)
{
	// #8743: a zoomed-out Compass adds the contacts past the game's range after the in-range ones, and a full list
	// keeps every in-range contact.
	AcObject Player{};
	Player.object_id = 0x50000001;
	Player.cell_id = 0xDA55001D;
	Player.rotation.w = 1.0f;
	AcCore::FPublicWeenieDesc PlayerDescription{};
	AcCore::FPublicWeenieDesc ContactDescription{};
	ContactDescription.RadarBehavior = 4;
	AcCore::FShadowFellowship Fellowship{};
	TUniquePtr<AcRadarFrame> Radar = MakeUnique<AcRadarFrame>();
	const auto Contact = [&Player](uint32 Id, float East)
	{
		AcObject Object = Player;
		Object.object_id = Id;
		Object.origin.x = East;
		return Object;
	};

	FAcNativeRadarOptions Options;
	Options.CompassRange = 200.0f;
	{
		FAcNativeRadarProjection Projection(Player, PlayerDescription, Fellowship, Options, *Radar);
		Projection.AddContact(Contact(0x80000001, 150.0f), ContactDescription); // far
		Projection.AddContact(Contact(0x80000002, 10.0f), ContactDescription);  // in range
		Projection.AddContact(Contact(0x80000003, 250.0f), ContactDescription); // past the Compass
		Projection.Finish();
	}
	TestEqual(TEXT("the game's range is unchanged"), Radar->range, 75.0f);
	if (TestEqual(TEXT("the in-range and the far contact"), Radar->contact_count, 2u))
	{
		TestEqual(TEXT("in-range first"), Radar->contacts[0].object_id, 0x80000002u);
		TestEqual(TEXT("then the far one"), Radar->contacts[1].object_id, 0x80000001u);
	}

	*Radar = {};
	{
		FAcNativeRadarProjection Projection(Player, PlayerDescription, Fellowship, Options, *Radar);
		for (uint32 Index = 0; Index < AC_BRIDGE_MAX_RADAR_CONTACTS; ++Index)
		{
			Projection.AddContact(Contact(0x81000000 + Index, 100.0f), ContactDescription);
		}
		Projection.AddContact(Contact(0x80000002, 10.0f), ContactDescription);
		Projection.Finish();
	}
	TestEqual(TEXT("a full list stays full"), Radar->contact_count, AC_BRIDGE_MAX_RADAR_CONTACTS);
	TestEqual(TEXT("the in-range contact took a far one's place"), Radar->contacts[0].object_id, 0x80000002u);
	TestFalse(TEXT("dropping far contacts is no truncation"), (Radar->flags & AC_RADAR_TRUNCATED) != 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeNameplatePublicationTest,
	"Mattekar.NativeCore.WorldPublication.Nameplates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeNameplatePublicationTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Player = 0x50000001;
	constexpr uint32 Cell = 0xA9B40019;
	constexpr uint32 Attackable = 0x10;
	constexpr uint32 IsPlayer = 0x8;
	constexpr uint32 Shown = 0x0400; // radar behavior 4: show always
	AcCore::FShadowState State;
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	TUniquePtr<AcNameplateFrame> Roster = MakeUnique<AcNameplateFrame>();
	uint16 TeleportStamp = 0;
	ConsumeWords(State, {AcCore::CreatePlayerMessageType, Player});
	ConsumePlacedObject(State, Player, Cell);
	ConsumePlacedObject(State, 0x80000001, Cell, 20.0f, 0.0f, Attackable, Shown);  // a monster
	ConsumePlacedObject(State, 0x50000002, Cell, 5.0f, 0.0f, IsPlayer, Shown);     // another player
	ConsumePlacedObject(State, 0x80000003, Cell, 10.0f, 0.0f, 0, Shown);           // an NPC
	ConsumePlacedObject(State, 0x50000007, Cell, 15.0f, 0.0f, IsPlayer | 0x200000, Shown); // a free PK
	ConsumePlacedObject(State, 0x80000004, Cell, 8.0f, 0.0f, 0x80, Shown);         // hidden
	ConsumePlacedObject(State, 0x80000005, Cell, 9.0f, 0.0f, Attackable, 0x0100);  // never on the radar
	ConsumePlacedObject(State, 0x80000006, Cell, 160.0f, 0.0f, Attackable, Shown); // past 150 m
	TestTrue(TEXT("native world frame publishes"), AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp));
	Roster->frame_index = 7;
	AcBuildNativeNameplates(State, *Frame, *Roster);
	TestEqual(TEXT("the roster keeps its frame index"), Roster->frame_index, uint64{7});
	TestTrue(TEXT("an in-world roster is valid and complete"),
		Roster->flags == AC_NAMEPLATE_FRAME_VALID && Roster->max_range == AC_NAMEPLATE_MAX_RANGE_METERS);
	if (!TestEqual(TEXT("radar-showable creatures within range only"), Roster->count, 4u))
	{
		return false;
	}
	TestEqual(TEXT("candidates in range"), Roster->candidate_count, 4u);
	const AcNameplateEntry& Nearest = Roster->entries[0];
	TestTrue(TEXT("nearest first: the other player, not attackable"), Nearest.object_id == 0x50000002 &&
		FMath::IsNearlyEqual(Nearest.distance, 5.0f) &&
		Nearest.flags == (AC_NAMEPLATE_RELATION_VALID | AC_NAMEPLATE_PLAYER));
	TestTrue(TEXT("then the NPC, neither attackable nor a player"),
		Roster->entries[1].object_id == 0x80000003 && Roster->entries[1].flags == AC_NAMEPLATE_RELATION_VALID);
	TestTrue(TEXT("then a free PK, attackable whatever the player's own status"),
		Roster->entries[2].object_id == 0x50000007 &&
		Roster->entries[2].flags == (AC_NAMEPLATE_RELATION_VALID | AC_NAMEPLATE_ATTACKABLE | AC_NAMEPLATE_PLAYER));
	TestTrue(TEXT("then the monster, attackable"), Roster->entries[3].object_id == 0x80000001 &&
		Roster->entries[3].flags == (AC_NAMEPLATE_RELATION_VALID | AC_NAMEPLATE_ATTACKABLE));

	State.Reset();
	AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp);
	AcBuildNativeNameplates(State, *Frame, *Roster);
	TestTrue(TEXT("leaving the world invalidates the roster"), Roster->flags == 0 && Roster->count == 0);
	return true;
}

// A placed object with a name, item type and description flags (#8743's nearby list).
static AcCore::EInboundDecode ConsumeNamedObject(AcCore::FShadowState& State, uint32 Id, uint32 Cell, float East,
	float North, uint32 ItemType, uint32 DescriptionFlags, const char* Name)
{
	TArray<uint8> NameBytes;
	const int32 Length = static_cast<int32>(FCStringAnsi::Strlen(Name));
	NameBytes.Add(static_cast<uint8>(Length & 0xFF));
	NameBytes.Add(static_cast<uint8>(Length >> 8));
	NameBytes.Append(reinterpret_cast<const uint8*>(Name), Length);
	while (NameBytes.Num() % 4)
	{
		NameBytes.Add(0);
	}
	TArray<uint32> Words = {
		AcCore::CreateObjectMessageType, Id, 0x11,
		AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup, 0,
		Cell, std::bit_cast<uint32>(East), std::bit_cast<uint32>(North), 0, 0x3F800000u, 0, 0, 0, 0x02000001,
		0, 0, 0, 0, 1, // PhysicsDesc timestamps and final alignment
		1u << 4,
	};
	for (int32 Offset = 0; Offset < NameBytes.Num(); Offset += 4)
	{
		Words.Add(NameBytes[Offset] | (NameBytes[Offset + 1] << 8) | (NameBytes[Offset + 2] << 16) |
			(static_cast<uint32>(NameBytes[Offset + 3]) << 24));
	}
	Words.Append({1u, ItemType, DescriptionFlags, 0u});
	return ConsumeWords(State, Words);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeNearbyTest,
	"Mattekar.NativeCore.WorldPublication.Nearby",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeNearbyTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Player = 0x50000001;
	constexpr uint32 Cell = 0xA9B40019;
	constexpr uint32 EastCell = 0xAAB40019;
	constexpr uint32 Creature = 0x10;
	constexpr uint32 Portal = 0x10000000;
	AcCore::FShadowState State;
	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	uint16 TeleportStamp = 0;
	ConsumeWords(State, {AcCore::CreatePlayerMessageType, Player});
	ConsumeNamedObject(State, Player, Cell, 0.0f, 0.0f, Creature, 0x8, "Me");
	ConsumeNamedObject(State, 0x80000001, Cell, 10.0f, 0.0f, Creature, 0x10, "Drudge Skulker");
	ConsumeNamedObject(State, 0x80000002, Cell, 0.0f, 30.0f, Portal, 0x40000, "Portal to Holtburg");
	ConsumeNamedObject(State, 0x80000003, Cell, 5.0f, 0.0f, Creature, 0x80, "Hidden");
	ConsumePlacedObject(State, 0x80000004, Cell, 6.0f, 0.0f); // no name
	ConsumeNamedObject(State, 0x80000005, EastCell, 10.0f, 0.0f, 0x80, 0x1000, "Door");   // 202 m east
	ConsumeNamedObject(State, 0x80000006, Cell, 0.0f, -250.0f, Creature, 0, "Far Away"); // past 240 m
	TestTrue(TEXT("native world frame publishes"), AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp));
	TArray<FAcNativeNearbyObject> Nearby;
	AcBuildNativeNearby(State, *Frame, Nearby);
	if (!TestEqual(TEXT("named, shown objects within range, not the player"), Nearby.Num(), 3))
	{
		for (const FAcNativeNearbyObject& Object : Nearby)
		{
			AddInfo(FString::Printf(TEXT("%08X %s %.1f"), Object.ObjectId, *Object.Name, Object.Distance));
		}
		return false;
	}
	TestTrue(TEXT("nearest first: the drudge, east and attackable"), Nearby[0].ObjectId == 0x80000001 &&
		Nearby[0].Name == TEXT("Drudge Skulker") && FMath::IsNearlyEqual(Nearby[0].East, 10.0f) &&
		FMath::IsNearlyEqual(Nearby[0].Distance, 10.0f) && Nearby[0].bAttackable && Nearby[0].ItemType == Creature &&
		Nearby[0].Wcid == 1u && Nearby[0].Instance == 1u && !Nearby[0].bHook);
	TestTrue(TEXT("then the portal, north, with its flags"), Nearby[1].ObjectId == 0x80000002 &&
		FMath::IsNearlyEqual(Nearby[1].North, 30.0f) && Nearby[1].ItemType == Portal &&
		Nearby[1].DescriptionFlags == 0x40000 && !Nearby[1].bAttackable);
	TestTrue(TEXT("then the door in the next landblock out of doors"), Nearby[2].ObjectId == 0x80000005 &&
		FMath::IsNearlyEqual(Nearby[2].East, 202.0f));

	State.Reset();
	AcBuildNativeWorldFrame(State, Player, *Frame, TeleportStamp);
	AcBuildNativeNearby(State, *Frame, Nearby);
	TestTrue(TEXT("out of world the list is empty"), Nearby.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSelectionIndicatorTest,
	"Mattekar.NativeCore.WorldPublication.SelectionIndicator",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSelectionIndicatorTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Player = 0x50000001;
	constexpr uint32 Monster = 0x80000001;
	constexpr uint32 Cell = 0xA9B40019;
	AcCore::FShadowState State;
	ConsumeWords(State, {AcCore::CreatePlayerMessageType, Player});
	ConsumePlacedObject(State, Player, Cell);
	ConsumePlacedObject(State, Monster, Cell, 10.0f, 0.0f, 0x10, 0x0400); // attackable, on the radar
	const auto Sphere = [](uint32 SetupId) -> std::optional<AcCore::FDatSphere>
	{
		return SetupId == 0x02000001 ? std::optional<AcCore::FDatSphere>({{0.0f, 0.0f, 1.0f}, 0.5f}) : std::nullopt;
	};
	const auto NoSphere = [](uint32) -> std::optional<AcCore::FDatSphere> { return std::nullopt; };

	const AcSelectionIndicator None = AcBuildNativeSelectionIndicator(State, 0, true, Sphere);
	TestEqual(TEXT("no selection: valid, displayed, no target"), None.flags,
		uint32{AC_SELECTION_INDICATOR_VALID | AC_SELECTION_INDICATOR_DISPLAY_ON});
	const AcSelectionIndicator Off = AcBuildNativeSelectionIndicator(State, Monster, false, Sphere);
	TestTrue(TEXT("option 14 off still names the target but does not display"),
		Off.flags == (AC_SELECTION_INDICATOR_VALID | AC_SELECTION_INDICATOR_HAS_TARGET) && Off.target_iid == Monster);
	const AcSelectionIndicator On = AcBuildNativeSelectionIndicator(State, Monster, true, Sphere);
	TestTrue(TEXT("a selected creature is the target"), (On.flags & AC_SELECTION_INDICATOR_HAS_TARGET) &&
		(On.flags & AC_SELECTION_INDICATOR_DISPLAY_ON) && On.target_iid == Monster);
	TestTrue(TEXT("its color is the radar pip's (an attackable creature: orange)"),
		On.color_rgba[0] == 1.0f && FMath::IsNearlyEqual(On.color_rgba[1], 0.67f) && On.color_rgba[2] == 0.0f);
	TestTrue(TEXT("its sphere is the Setup's selection sphere at scale 1"),
		On.sphere_center.z == 1.0f && On.sphere_radius == 0.5f);
	const AcSelectionIndicator Fallback = AcBuildNativeSelectionIndicator(State, Monster, true, NoSphere);
	TestTrue(TEXT("without a selection sphere, retail's 0.1 m sphere"),
		Fallback.sphere_center.z == 0.1f && Fallback.sphere_radius == 0.1f);
	const AcSelectionIndicator Self = AcBuildNativeSelectionIndicator(State, Player, true, Sphere);
	TestFalse(TEXT("the player is never the target"), (Self.flags & AC_SELECTION_INDICATOR_HAS_TARGET) != 0);
	const AcSelectionIndicator Unknown = AcBuildNativeSelectionIndicator(State, 0x80000099, true, Sphere);
	TestFalse(TEXT("an unknown object is not a target"), (Unknown.flags & AC_SELECTION_INDICATOR_HAS_TARGET) != 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeVitalsPublicationTest,
	"Mattekar.NativeCore.WorldPublication.Vitals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeVitalsPublicationTest::RunTest(const FString& Parameters)
{
	constexpr uint32 Player = 0x50000001;
	AcCore::FShadowState State;
	AcCore::FQualityTables Tables;
	Tables.VitalFormulas[0] = {60, 0, 0, 1};
	Tables.VitalFormulas[1] = {70, 0, 0, 1};
	Tables.VitalFormulas[2] = {80, 0, 0, 1};
	ConsumeWords(State, {AcCore::CreatePlayerMessageType, Player});
	TestEqual(TEXT("missing player description stays unknown"), AcProjectNativeVitals(State, Tables).flags, 0u);
	TestTrue(TEXT("player description with three vital records decodes"),
		ConsumeWords(State, {0xF7B0, Player, 1, 0x13, 0, 1, 1, Player, 0x1C0,
			3, 5, 0, 0, 4, 6, 0, 23, 5, 7, 0, 67, 0, 0, 0, 0, 0}) == AcCore::EInboundDecode::Decoded);
	const AcVitals Vitals = AcProjectNativeVitals(State, Tables);
	TestTrue(TEXT("zero current health is valid"), (Vitals.flags & AC_VITALS_VALID) && Vitals.health.current == 0u);
	TestEqual(TEXT("identifies the native character"), Vitals.player_iid, Player);
	TestEqual(TEXT("health maximum uses DAT formula and ranks"), Vitals.health.max, 68u);
	TestEqual(TEXT("stamina current"), Vitals.stamina.current, 23u);
	TestEqual(TEXT("stamina maximum"), Vitals.stamina.max, 80u);
	TestEqual(TEXT("mana current"), Vitals.mana.current, 67u);
	TestEqual(TEXT("mana maximum"), Vitals.mana.max, 92u);
	// Private vital level update: timestamp 1, current health (2), new value 13.
	const uint8 Update[] = {0xE9, 0x02, 0, 0, 1, 2, 0, 0, 0, 13, 0, 0, 0};
	AcCore::FInboundMessage Message;
	TestTrue(TEXT("server vital level update decodes"), State.Consume(Update, sizeof(Update), Message) ==
		AcCore::EInboundDecode::Decoded);
	const AcVitals Updated = AcProjectNativeVitals(State, Tables);
	TestEqual(TEXT("publishes updated current health"), Updated.health.current, 13u);
	TestEqual(TEXT("preserves health maximum across the current update"), Updated.health.max, 68u);
	return true;
}

#endif
