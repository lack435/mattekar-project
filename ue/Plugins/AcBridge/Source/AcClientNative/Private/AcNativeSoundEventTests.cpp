#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

#include "AcCore/AcCreateObject.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "SocketSubsystem.h"
#include "../../AcClientCoreTests/DatTestFile.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

#include <filesystem>
#include <initializer_list>
#include <map>
#include <vector>

// The server's sounds on the native session (#5819): a SoundEvent on an object with a sound table lands in the
// session's sound ring with the wave its table picks and retail's level and pan; one for an object not
// yet created waits for it; each session's ring has its own epoch, and closing clears it.

using FAcNativeSoundEventTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeSoundEventTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeSoundEventTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;
	static constexpr uint32 Cell = 0x12340001;
	static constexpr uint32 SoundTable = 0x20000012;
	static constexpr uint32 InterfaceTable = 0x2000004B;
	static constexpr uint32 Wave = 0x0A000051;
	static constexpr uint32 Script = 0x33000100;
	static constexpr uint32 ScriptWave = 0x0A000052;
	static constexpr uint32 LoopSetup = 0x02000101;
	static constexpr uint32 LoopRoot = 0x33000102;
	static constexpr uint32 LoopScript = 0x33000103;
	static constexpr uint32 FountainSetup = 0x020005EC;
	static constexpr uint32 FountainScript = 0x33000711;
	static constexpr uint32 FountainWave = 0x0A000341;
	static constexpr uint32 PlayerSetup = 0x02000110;
	static constexpr uint32 DistantCell = 0x12360001;
	static constexpr uint32 UnconnectedRoom = 0x12360100;
	static constexpr uint32 VisibleRoom = 0x12360101;
	static constexpr uint32 SourceRoom = 0x12360102;
	static constexpr uint32 PorchRoom = 0x12360103;
	static constexpr uint32 One = 0x3F800000;
	static constexpr uint32 Ten = 0x41200000;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		Worker->Publish(EAcNativeSessionPhase::InWorld);
		return Worker;
	}

	static bool OpenDats(FAcNativeSessionWorker& Worker, const std::filesystem::path& Folder)
	{
		return Worker.PlayerMovement.Open(Folder);
	}

	static void Close(FAcNativeSessionWorker& Worker)
	{
		Worker.Publish(EAcNativeSessionPhase::Closing);
	}

	static void Inbound(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 5.0, true);
	}

	/** An object placed in the fixture's cell, facing north, with SoundTableId (0 for none). */
	static void Place(FAcNativeSessionWorker& Worker, uint32 Id, uint32 X, uint32 TableId)
	{
		using namespace AcCore::PhysicsDescFlags;
		if (TableId)
		{
			Inbound(Worker, {AcCore::CreateObjectMessageType, Id, 0x11, HasPosition | HasSoundTable, 0, Cell, X, Ten, 0,
				One, 0, 0, 0, TableId, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x10});
		}
		else
		{
			Inbound(Worker, {AcCore::CreateObjectMessageType, Id, 0x11, HasPosition, 0, Cell, X, Ten, 0,
				One, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x10});
		}
	}

	static void Sound(FAcNativeSessionWorker& Worker, uint32 Id, uint32 Type)
	{
		Inbound(Worker, {AcCore::SoundEventMessageType, Id, Type, One});
	}

	static void PlaceLoop(FAcNativeSessionWorker& Worker, uint32 Id)
	{
		using namespace AcCore::PhysicsDescFlags;
		constexpr uint32 Twenty = 0x41A00000;
		Inbound(Worker, {AcCore::CreateObjectMessageType, Id, 0x11, HasPosition | HasSetup, 0, Cell, Twenty, Ten, 0,
			One, 0, 0, 0, LoopSetup, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x10});
	}

	/** Animation hooks' sounds, as the worker plays them after a movement frame (#5848). */
	static void PlayHooks(FAcNativeSessionWorker& Worker, const std::vector<AcCore::FHookSound>& Sounds)
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		Worker.PlayHookSoundsLocked(Sounds);
	}

	static void PlayDueScripts(FAcNativeSessionWorker& Worker, double Time)
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		Worker.PlayDueScriptSoundsLocked(Time);
	}

	static void CreateMovingPlayer(FAcNativeSessionWorker& Worker)
	{
		using namespace AcCore::PhysicsDescFlags;
		Inbound(Worker, {AcCore::CreatePlayerMessageType, Player});
		Inbound(Worker, {AcCore::CreateObjectMessageType, Player, 0x11, HasPosition | HasSetup,
			0x400, Cell, Ten, Ten, 0, One, 0, 0, 0, PlayerSetup, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
		Worker.PlayerMovement.Advance(Worker.WorldState, 5.0);
		Worker.MovementSnapshot = Worker.PlayerMovement.GetSnapshot();
	}

	static void UpdatePlayerPosition(FAcNativeSessionWorker& Worker, uint32 CellId, uint32 Stamp)
	{
		const uint32 Instance = Worker.WorldState.GetObjects().at(Player).Description.Physics.Timestamps[8];
		Inbound(Worker, {AcCore::UpdatePositionMessageType, Player, 0, CellId, Ten, Ten, 0, One, 0, 0, 0,
			Instance | (Stamp << 16), Stamp << 16});
	}

	static void PublishMovement(FAcNativeSessionWorker& Worker)
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		Worker.MovementSnapshot = Worker.PlayerMovement.GetSnapshot();
	}

	static bool InstallRegion(FAcNativeSessionWorker& Worker, const std::vector<uint8>& Region)
	{
		Worker.ServerClockOffset = 1000.0;
		Worker.Update.ActiveCharacterId = Player;
		return Worker.RegionLighting.Decode(Region.data(), Region.size());
	}

	static uint64 EntrySequence(const FAcNativeSessionWorker& Worker)
	{
		return Worker.Update.WorldEntrySequence;
	}

	static uint32 PlayerCell(const FAcNativeSessionWorker& Worker)
	{
		return Worker.MovementSnapshot.Position.CellId;
	}
};

static bool WriteSoundDats(const std::filesystem::path& Folder, bool bWithLocalPlacement = false,
	bool bWithIndoorPlacement = false)
{
	using Access = FAcNativeSoundEventTestAccess;
	using AcCoreTest::AppendWords;
	using AcCoreTest::WriteMovementDat;
	constexpr uint32 Block = (Access::Cell & 0xFFFF0000) | 0xFFFF;
	std::map<uint32_t, std::vector<uint8>> Portal{{Access::SoundTable, {}}, {0x0E000003, {}}, {0x0E000004, {}},
		{0x0E000018, {}}, {0x13000000, {}}};
	// One set, type 5: one sound that always plays.
	AppendWords(Portal[Access::SoundTable], {Access::SoundTable, 0, 0, 1, 5, 1, Access::Wave, 0x3E800000, Access::One,
		Access::One, 0});
	// The interface table's thunder, which the server's AdminEnvirons 0x79 plays.
	AppendWords(Portal[Access::InterfaceTable], {Access::InterfaceTable, 0, 0, 1, 0x88, 1, Access::ScriptWave, 0x3E800000,
		Access::One, Access::One, 0});
	// One table and one tweaked cue, both a quarter-second into a one-second script.
	AppendWords(Portal[Access::Script], {Access::Script, 3,
		0, 0x3FD00000, 2, 0xFFFFFFFE, 5,
		0, 0x3FD00000, 21, 0xFFFFFFFE, Access::ScriptWave, Access::One, 0, 0x3F000000,
		0, 0x3FF00000, 0, 0xFFFFFFFE});
	// A placed Setup defaults to a silent CallPES root. Its child plays at time zero and calls itself at one second.
	AppendWords(Portal[Access::LoopSetup], {Access::LoopSetup, 0, 0, 0, 0, 0, 0, 0,
		0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, Access::LoopRoot, 0, 0, 0});
	AppendWords(Portal[Access::LoopRoot], {Access::LoopRoot, 1, 0, 0, 19, 0xFFFFFFFE, Access::LoopScript, 0});
	AppendWords(Portal[Access::LoopScript], {Access::LoopScript, 2,
		0, 0, 21, 0xFFFFFFFE, Access::ScriptWave, Access::One, 0, 0x3F000000,
		0, 0x3FF00000, 19, 0xFFFFFFFE, Access::LoopScript, 0});
	AppendWords(Portal[0x0E000003], {0x0E000003});
	Portal[0x0E000003].resize(4 + 18 * 4);
	AppendWords(Portal[0x0E000004], {0x0E000004, 0});
	AppendWords(Portal[0x0E000018], {0x0E000018});
	Portal[0x0E000018].resize(4 + 12 * 4);
	AppendWords(Portal[0x13000000], {0x13000000, 1, 3, 0});
	Portal[0x13000000].resize(16 + 32 + 256 * 4);
	std::map<uint32_t, std::vector<uint8>> Cells{{Block, {}}};
	AppendWords(Cells[Block], {Block, 0});
	Cells[Block].resize(252);
	if (bWithLocalPlacement)
	{
		constexpr uint32 Animation = 0x03000001;
		constexpr uint32 MotionTable = 0x09000001;
		constexpr uint32 PeaceStyle = 0x8000003D;
		constexpr uint32 Quarter = 0x3E800000;
		constexpr uint32 Half = 0x3F000000;
		Portal[Animation] = AcCoreTest::MakeUnposedAnimation(Animation);
		AppendWords(Portal[MotionTable], {MotionTable, PeaceStyle, 1, PeaceStyle, AcCore::MotionCommand::Ready,
			1, 0x003D0003, 1, Animation, 0, 0, 0x41F00000, 0, 0});
		AppendWords(Portal[Access::PlayerSetup], {Access::PlayerSetup, 0, 0, 0, 0, 0, 0, 1, 0, 0, Quarter,
			Quarter, Access::One, Quarter, Half, Half});
		Portal[Access::PlayerSetup].resize(Portal[Access::PlayerSetup].size() + 32);
		AppendWords(Portal[Access::PlayerSetup], {0, Animation, 0, MotionTable, 0, 0});
		AppendWords(Portal[Access::FountainSetup], {Access::FountainSetup, 0, 0, 0, 0, 0, 0, 0,
			0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, Access::FountainScript, 0, 0, 0});
		// The local fountain's wave and three-second self-call on a synthetic level landblock.
		AppendWords(Portal[Access::FountainScript], {Access::FountainScript, 2,
			0, 0, 21, 0xFFFFFFFE, Access::FountainWave, Access::One, 0, 0x3DCCCCCD,
			0, 0x40080000, 19, 0xFFFFFFFE, Access::FountainScript, 0});
		const uint32 BlockInfo = (Block & 0xFFFF0000u) | 0xFFFE;
		AppendWords(Cells[BlockInfo], {BlockInfo, 0, 1, Access::FountainSetup, 0x41A00000, Access::Ten, 0,
			Access::One, 0, 0, 0, 0});
		const uint32 DistantBlock = (Access::DistantCell & 0xFFFF0000u) | 0xFFFF;
		AppendWords(Cells[DistantBlock], {DistantBlock, 0});
		Cells[DistantBlock].resize(252);
	}
	if (bWithIndoorPlacement)
	{
		constexpr uint32 Environment = 0x0D000001;
		constexpr uint32 BlockInfo = 0x1236FFFE;
		AppendWords(Portal[Environment], {Environment, 0});
		AppendWords(Cells[BlockInfo], {BlockInfo, 4, 0, 0, 0});
		AppendWords(Cells[Access::UnconnectedRoom], {Access::UnconnectedRoom, 0, Access::UnconnectedRoom,
			0, 1, 0, 0, 0, Access::One, 0, 0, 0});
		AppendWords(Cells[Access::VisibleRoom], {Access::VisibleRoom, 0, Access::VisibleRoom,
			0x00010000, 1, 0, 0, 0, Access::One, 0, 0, 0});
		Cells[Access::VisibleRoom].push_back(static_cast<uint8>(Access::SourceRoom));
		Cells[Access::VisibleRoom].push_back(static_cast<uint8>(Access::SourceRoom >> 8));
		AppendWords(Cells[Access::SourceRoom], {Access::SourceRoom, 2, Access::SourceRoom,
			0, 1, 0, 0, 0, Access::One, 0, 0, 0,
			1, Access::FountainSetup, 0x41A00000, Access::Ten, 0, Access::One, 0, 0, 0});
		// A room seen from outside (flag 1), with its fountain due north of the outdoor player.
		AppendWords(Cells[Access::PorchRoom], {Access::PorchRoom, 3, Access::PorchRoom,
			0, 1, 0, 0, 0, Access::One, 0, 0, 0,
			1, Access::FountainSetup, Access::Ten, 0x41700000, 0, Access::One, 0, 0, 0});
	}
	return WriteMovementDat(Folder / "client_portal.dat", Portal) && WriteMovementDat(Folder / "client_cell_1.dat", Cells);
}

// A region of one day group with one keyframe: fog 150 to 2400 m, and zero refresh periods, so every frame refreshes.
static std::vector<uint8> MakeFogRegion()
{
	using AcCoreTest::AppendWords;
	constexpr uint32 One = 0x3F800000;
	std::vector<uint8> Bytes;
	AppendWords(Bytes, {0x13000000, 0, 3});
	Bytes.resize(Bytes.size() + 4 + 32 + 256 * 4);
	AppendWords(Bytes, {0, 0, 1, 0x41000000, 3, 0, 0, 0, 0, 0x10, 0, 0, 0, 0, 1, 0, 0, 0, 1,
		0, One, 0, 0x42B40000, 0xFFFFFFFF, 0x3F000000, 0xFFFFFFFF, 0x43160000, 0x45160000, 0xFF80A0C0, 1, 0});
	return Bytes;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeAdminEnvironsTest,
	"Mattekar.NativeCore.Gameplay.AdminEnvirons", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeAdminEnvironsTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeSoundEventTestAccess;
	constexpr uint32 AdminEnvirons = 0xEA60;
	const FString FixtureDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()) / TEXT("Automation") /
		FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const std::filesystem::path Folder(*FixtureDirectory);
	ON_SCOPE_EXIT
	{
		std::error_code Error;
		std::filesystem::remove_all(Folder, Error);
	};
	std::error_code DirectoryError;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	if (!TestTrue(TEXT("the DATs open"), std::filesystem::create_directories(Folder, DirectoryError) &&
		WriteSoundDats(Folder) && Access::OpenDats(*Worker, Folder)) ||
		!TestTrue(TEXT("the region decodes"), Access::InstallRegion(*Worker, MakeFogRegion())))
	{
		return false;
	}

	TUniquePtr<AcSoundEvents> Ring = MakeUnique<AcSoundEvents>();
	Access::Inbound(*Worker, {AdminEnvirons, 0x79});
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("no sound before the player exists"), Ring->seq, 0u);
	Access::CreateMovingPlayer(*Worker);
	Access::Inbound(*Worker, {AdminEnvirons, 0x79});
	Access::Inbound(*Worker, {AdminEnvirons, 0x73});
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("the thunder mode plays once; an unused mode plays nothing"), Ring->seq, 1u);
	TestEqual(TEXT("with the interface table's wave"), Ring->events[0].sound_id, Access::ScriptWave);
	TestEqual(TEXT("at the listener"), Ring->events[0].flags, static_cast<uint32>(AC_SOUND_TYPED | AC_SOUND_FROM_CENTER));
	TestEqual(TEXT("at full volume"), Ring->events[0].client_gain, 0);

	TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
	FAcNativeOriginalViewFrame View;
	uint16 TeleportStamp = 0;
	const auto Copy = [&]
	{
		return Worker->CopyWorldFrame(Access::EntrySequence(*Worker), *Frame, TeleportStamp, nullptr, &View);
	};
	if (!TestTrue(TEXT("the world frame copies"), Copy()))
	{
		return false;
	}
	TestFalse(TEXT("no fog without a fog mode"), View.Environment.IsSet());
	const uint32 ScheduledAmbient = Frame->header.lighting.ambient_color;
	Access::Inbound(*Worker, {AdminEnvirons, 1});
	for (int32 Refresh = 0; Refresh < 60; ++Refresh)
	{
		FPlatformProcess::Sleep(0.0001f);
		Copy();
	}
	if (TestTrue(TEXT("the red fog is published"), View.Environment.IsSet()))
	{
		TestEqual(TEXT("in full"), View.Environment->FogColor, 0xFF960000u);
		TestEqual(TEXT("to 50 m"), View.Environment->FogFarMeters, 50.0f);
		TestEqual(TEXT("with its light"), View.Environment->AmbientSourceColor, 0xFF960000u);
		TestTrue(TEXT("over the sky"), View.Environment->bFogsSky);
		TestEqual(TEXT("and on actors in rooms"), View.Fog.color_argb, 0xFF960000u);
	}
	TestEqual(TEXT("the light Remastered reads keeps the schedule"), Frame->header.lighting.ambient_color, ScheduledAmbient);
	Access::Inbound(*Worker, {AdminEnvirons, 0});
	FPlatformProcess::Sleep(0.0001f);
	Copy();
	TestFalse(TEXT("the clear mode ends it"), View.Environment.IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeSoundEventTest,
	"Mattekar.NativeCore.Gameplay.SoundEvents", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeSoundEventTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeSoundEventTestAccess;
	const FString FixtureDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()) / TEXT("Automation") /
		FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const std::filesystem::path Folder(*FixtureDirectory);
	ON_SCOPE_EXIT
	{
		std::error_code Error;
		std::filesystem::remove_all(Folder, Error);
	};
	std::error_code DirectoryError;
	if (!TestTrue(TEXT("the sound DATs are written"),
		std::filesystem::create_directories(Folder, DirectoryError) && WriteSoundDats(Folder)))
	{
		return false;
	}
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	if (!TestTrue(TEXT("the DATs open"), Access::OpenDats(*Worker, Folder)))
	{
		return false;
	}
	TUniquePtr<AcSoundEvents> Ring = MakeUnique<AcSoundEvents>();
	Worker->CopySoundEvents(*Ring);
	const uint32 Epoch = Ring->epoch;
	TestTrue(TEXT("a session's ring has an epoch"), Epoch != 0u);
	{
		TUniquePtr<FAcNativeSessionWorker> Next = Access::MakeWorker();
		TUniquePtr<AcSoundEvents> NextRing = MakeUnique<AcSoundEvents>();
		Next->CopySoundEvents(*NextRing);
		TestTrue(TEXT("and the next session another"), NextRing->epoch != 0u && NextRing->epoch != Epoch);
	}

	// The player at (10, 10) facing north; a creature with the table 10 m east of it.
	constexpr uint32 Creature = 0x80001235;
	constexpr uint32 Twenty = 0x41A00000;
	Access::Place(*Worker, Access::Player, Access::Ten, 0);
	Access::Place(*Worker, Creature, Twenty, Access::SoundTable);
	Access::Sound(*Worker, Creature, 5);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("a SoundEvent lands in the ring"), Ring->seq, 1u);
	const FAcNativePresentationReport Presentation = Worker->GetPresentationAudit()->Snapshot(FPlatformTime::Seconds());
	TestEqual(TEXT("admitted server sound waits for an actual UE voice"),
		Presentation.Families[static_cast<uint8>(EAcNativePresentationKind::Sound)].Pending, 1u);
	TestEqual(TEXT("publishing a wave is not yet playback"),
		Presentation.Families[static_cast<uint8>(EAcNativePresentationKind::Sound)].Started, uint64{0});
	const AcSoundEvent& Played = Ring->events[0];
	TestEqual(TEXT("on its object"), Played.object_id, Creature);
	TestEqual(TEXT("as the wave its table picks"), Played.sound_id, Access::Wave);
	TestEqual(TEXT("for its type"), Played.sound_type, 5u);
	TestEqual(TEXT("at the table's priority"), Played.ring_priority, 0.25f);
	TestEqual(TEXT("a quarter as loud at 10 m: -12 dB"), Played.client_gain, -1200);
	TestEqual(TEXT("on the right of a player facing north"), Played.client_pan, 1400);

	Access::Sound(*Worker, Creature, 6);
	Access::Sound(*Worker, Access::Player, 5);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("a type the table lacks, or an object with no table, plays nothing"), Ring->seq, 1u);

	// A sound for an object not yet created waits for it, as retail's SmartBox queues it, then plays.
	constexpr uint32 Late = 0x80001236;
	constexpr uint32 Eleven = 0x41300000;
	Access::Sound(*Worker, Late, 5);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("a sound for an unknown object waits"), Ring->seq, 1u);
	Access::Place(*Worker, Late, Eleven, Access::SoundTable);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("and plays once the object exists"), Ring->seq, 2u);
	TestEqual(TEXT("on that object"), Ring->events[1].object_id, Late);
	TestEqual(TEXT("at full volume within 5 m"), Ring->events[1].client_gain, 0);

	// Animation hooks (#5848): a wave plays by its id at its own volume; a type through the object's table at the
	// entry's volume; a tweaked hook whose probability rolls it out plays nothing, while a plain Sound hook takes no
	// roll at all.
	constexpr uint32 HookWave = 0x0A000102;
	Access::PlayHooks(*Worker, {{Creature, HookWave, 0, 0.0f, 0.0f, 0.5f, false}, {Creature, 0, 5, 0.0f, 1.0f, 1.0f},
		{Creature, HookWave, 0, 0.0f, 0.0f, 1.0f, true}});
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("two hook sounds play"), Ring->seq, 4u);
	TestEqual(TEXT("a Sound hook plays its wave"), Ring->events[2].sound_id, HookWave);
	TestEqual(TEXT("as a wave, not a type"), Ring->events[2].flags, static_cast<uint32>(AC_SOUND_NONE));
	TestEqual(TEXT("at its volume: an eighth at 10 m, -18 dB"), Ring->events[2].client_gain, -1800);
	TestEqual(TEXT("a SoundTable hook plays its table's wave"), Ring->events[3].sound_id, Access::Wave);
	TestEqual(TEXT("as that type"), Ring->events[3].sound_type, 5u);
	TestEqual(TEXT("at the entry's volume"), Ring->events[3].client_gain, -1200);

	// Both requests arrive at time 5. The second waits for the first script's silent tail.
	Access::Inbound(*Worker, {0xF754, Creature, Access::Script});
	Access::Inbound(*Worker, {0xF754, Creature, Access::Script});
	Access::PlayDueScripts(*Worker, 5.125);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("a script sound waits for its hook time"), Ring->seq, 4u);
	Access::PlayDueScripts(*Worker, 5.25);
	Access::PlayDueScripts(*Worker, 6.125);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("first script sounds once and the second waits"), Ring->seq, 6u);
	TestEqual(TEXT("first equal-time hook resolves the sound table"), Ring->events[4].sound_id, Access::Wave);
	TestEqual(TEXT("second equal-time hook plays the specified wave"), Ring->events[5].sound_id, Access::ScriptWave);
	TestEqual(TEXT("tweaked script cue uses its own volume"), Ring->events[5].client_gain, -1800);
	Access::PlayDueScripts(*Worker, 6.25);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("the second script plays after the full first script"), Ring->seq, 8u);
	TestEqual(TEXT("script sound comes from the target object"), Ring->events[7].object_id, Creature);

	// The same source is now 4 m from the camera, inside the full-volume, centered band.
	Worker->SetOriginalViewSoundListener({Access::Cell, {16.0f, 10.0f, 0.0f}});
	Access::Sound(*Worker, Creature, 5);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("camera admits the same positional wave"), Ring->seq, 9u);
	TestEqual(TEXT("viewer is inside the near distance"), Ring->events[8].client_gain, 0);
	TestEqual(TEXT("near viewer suppresses pan"), Ring->events[8].client_pan, 0);

	// Moving across the near boundary and facing south pans the eastward sound to the left.
	Worker->SetOriginalViewSoundListener({Access::Cell, {14.0f, 10.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}});
	Access::Sound(*Worker, Creature, 5);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("viewer receives inverse-square gain from 6 m"), Ring->events[9].client_gain, -300);
	TestTrue(TEXT("viewer heading pans left"), Ring->events[9].client_pan < 0);

	Worker->SetOriginalViewSoundListener({});
	Access::Sound(*Worker, Creature, 5);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("leaving Original View uses player gain"), Ring->events[10].client_gain, -1200);
	TestEqual(TEXT("leaving Original View uses player pan"), Ring->events[10].client_pan, 1400);

	Access::Close(*Worker);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("closing clears the ring's epoch, so a reader re-baselines"), Ring->epoch, 0u);
	TestEqual(TEXT("and its events"), Ring->seq, 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativePlacedSoundTest,
	"Mattekar.NativeCore.Gameplay.PlacedSoundScript", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativePlacedSoundTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeSoundEventTestAccess;
	const std::filesystem::path Folder(*(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()) / TEXT("Automation") /
		FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	ON_SCOPE_EXIT
	{
		std::error_code Error;
		std::filesystem::remove_all(Folder, Error);
	};
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	std::error_code DirectoryError;
	if (!TestTrue(TEXT("the placed sound DATs open"), std::filesystem::create_directories(Folder, DirectoryError) &&
		WriteSoundDats(Folder) && Access::OpenDats(*Worker, Folder)))
	{
		return false;
	}
	constexpr uint32 Fixture = 0x7DA55046;
	Access::Place(*Worker, Access::Player, Access::Ten, 0);
	Access::PlaceLoop(*Worker, Fixture);
	Access::PlayDueScripts(*Worker, 8.0);
	TUniquePtr<AcSoundEvents> Ring = MakeUnique<AcSoundEvents>();
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("the default root reaches its sound child"), Ring->seq, 1u);
	TestEqual(TEXT("the wave is positional on the placed owner"), Ring->events[0].object_id, Fixture);
	TestEqual(TEXT("the child uses its authored wave"), Ring->events[0].sound_id, Access::ScriptWave);
	TestEqual(TEXT("tweaked volume and attenuation both apply"), Ring->events[0].client_gain, -1800);
	Access::PlaceLoop(*Worker, Fixture);
	Access::PlayDueScripts(*Worker, 8.5);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("a refresh does not restart a live loop"), Ring->seq, 1u);
	Access::PlayDueScripts(*Worker, 9.0);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("CallPES repeats at the script time"), Ring->seq, 2u);
	Access::Inbound(*Worker, {AcCore::DeleteObjectMessageType, Fixture, 0});
	Access::PlayDueScripts(*Worker, 10.0);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("removed owners stop repeating"), Ring->seq, 2u);
	Access::Close(*Worker);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLocalPlacementSoundTest,
	"Mattekar.NativeCore.Gameplay.LocalPlacementSoundScript", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLocalPlacementSoundTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeSoundEventTestAccess;
	const std::filesystem::path Folder(*(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()) / TEXT("Automation") /
		FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	ON_SCOPE_EXIT
	{
		std::error_code Error;
		std::filesystem::remove_all(Folder, Error);
	};
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	std::error_code DirectoryError;
	if (!TestTrue(TEXT("the synthetic local placement DATs open"),
		std::filesystem::create_directories(Folder, DirectoryError) && WriteSoundDats(Folder, true) &&
		Access::OpenDats(*Worker, Folder)))
	{
		return false;
	}
	Access::CreateMovingPlayer(*Worker);
	TestEqual(TEXT("the player enters the placement landblock"), Access::PlayerCell(*Worker), Access::Cell);
	Access::PlayDueScripts(*Worker, 5.0);
	TUniquePtr<AcSoundEvents> Ring = MakeUnique<AcSoundEvents>();
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("the installed Setup script starts without a server object"), Ring->seq, 1u);
	TestEqual(TEXT("the fountain wave is unnumbered"), Ring->events[0].object_id, 0u);
	TestEqual(TEXT("the fountain wave is positional"), Ring->events[0].flags, static_cast<uint32>(AC_SOUND_NONE));
	TestEqual(TEXT("the authored SoundTweaked wave plays"), Ring->events[0].sound_id, Access::FountainWave);
	TestEqual(TEXT("the sound is attenuated from the placed position"), Ring->events[0].client_gain, -3200);
	TestTrue(TEXT("the eastward placement pans right"), Ring->events[0].client_pan > 0);
	Access::PlayDueScripts(*Worker, 7.875);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("the loop waits until the authored repeat time"), Ring->seq, 1u);
	Access::PlayDueScripts(*Worker, 8.0);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("the same local instance repeats after three seconds"), Ring->seq, 2u);

	Access::UpdatePlayerPosition(*Worker, Access::DistantCell, 10);
	Access::PublishMovement(*Worker);
	TestEqual(TEXT("the player leaves the resident placement window"), Access::PlayerCell(*Worker), Access::DistantCell);
	Access::PlayDueScripts(*Worker, 8.125);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("departing the placement emits nothing"), Ring->seq, 2u);
	Access::UpdatePlayerPosition(*Worker, Access::Cell, 11);
	Access::PublishMovement(*Worker);
	TestEqual(TEXT("the player reenters the landblock"), Access::PlayerCell(*Worker), Access::Cell);
	Access::PlayDueScripts(*Worker, 8.25);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("the entering placement starts a fresh script before the old repeat was due"), Ring->seq, 3u);

	// A game-thread camera tick can run after transport changes resident cells, before the next movement publication.
	constexpr uint32 Creature = 0x80001235;
	constexpr uint32 Twenty = 0x41A00000;
	Access::Place(*Worker, Creature, Twenty, Access::SoundTable);
	Access::UpdatePlayerPosition(*Worker, Access::DistantCell, 12);
	const AcCore::FObjectPosition Camera{Access::Cell, {16.0f, 10.0f, 0.0f}};
	Worker->SetOriginalViewSoundListener(Camera);
	Access::Sound(*Worker, Creature, 5);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("the camera still belongs to the published cell during the transport transition"), Ring->seq, 4u);
	TestEqual(TEXT("the matching camera receives the near sound"), Ring->events[3].client_gain, 0);

	Access::PublishMovement(*Worker);
	TestEqual(TEXT("the next publication reaches the destination cell"), Access::PlayerCell(*Worker), Access::DistantCell);
	Worker->SetOriginalViewSoundListener(Camera);
	Access::Sound(*Worker, Creature, 5);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("the old camera no longer admits sounds after the cell change publishes"), Ring->seq, 4u);
	Access::Close(*Worker);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeIndoorPlacementSoundTest,
	"Mattekar.NativeCore.Gameplay.IndoorPlacementSoundScope", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeIndoorPlacementSoundTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeSoundEventTestAccess;
	const std::filesystem::path Folder(*(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()) / TEXT("Automation") /
		FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	ON_SCOPE_EXIT
	{
		std::error_code Error;
		std::filesystem::remove_all(Folder, Error);
	};
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	std::error_code DirectoryError;
	if (!TestTrue(TEXT("the synthetic indoor sound DATs open"), std::filesystem::create_directories(Folder, DirectoryError) &&
		WriteSoundDats(Folder, true, true) && Access::OpenDats(*Worker, Folder)))
	{
		return false;
	}
	Access::CreateMovingPlayer(*Worker);
	TUniquePtr<AcSoundEvents> Ring = MakeUnique<AcSoundEvents>();
	uint32 Stamp = 9;
	const auto MoveAndPlay = [&](uint32 Room, double Time)
	{
		Access::UpdatePlayerPosition(*Worker, Room, ++Stamp);
		Access::PublishMovement(*Worker);
		TestEqual(TEXT("player enters the intended indoor cell"), Access::PlayerCell(*Worker), Room);
		Access::PlayDueScripts(*Worker, Time);
		Worker->CopySoundEvents(*Ring);
	};
	MoveAndPlay(Access::UnconnectedRoom, 5.0);
	TestEqual(TEXT("a resident source outside the room visibility does not play"), Ring->seq, 0u);
	MoveAndPlay(Access::VisibleRoom, 6.0);
	TestEqual(TEXT("entering a room which can see the source starts its sound"), Ring->seq, 1u);
	TestEqual(TEXT("the indoor placement uses its authored wave"), Ring->events[0].sound_id, Access::FountainWave);
	MoveAndPlay(Access::SourceRoom, 7.0);
	TestEqual(TEXT("a still-admitted sound keeps its clock as the player enters the source room"), Ring->seq, 1u);
	MoveAndPlay(Access::UnconnectedRoom, 9.0);
	TestEqual(TEXT("losing visibility retires a loop even within the same landblock"), Ring->seq, 1u);
	MoveAndPlay(Access::SourceRoom, 9.5);
	TestEqual(TEXT("entering the source room again begins a fresh loop"), Ring->seq, 2u);
	// #7253: outdoors, a room seen from outside is heard and an enclosed (dungeon) room is not.
	MoveAndPlay(Access::DistantCell, 10.0);
	TestEqual(TEXT("an outdoor listener hears only the room seen from outside"), Ring->seq, 3u);
	TestEqual(TEXT("the heard fountain is the one due north"), Ring->events[2].client_pan, 0);
	// The enclosed loop's next cue (9.5 + 3) passes before the porch repeats at 13: a kept queue would play here.
	Access::PlayDueScripts(*Worker, 12.6);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("the enclosed room's loop does not carry on outdoors"), Ring->seq, 3u);
	Access::Close(*Worker);
	return true;
}

#endif
