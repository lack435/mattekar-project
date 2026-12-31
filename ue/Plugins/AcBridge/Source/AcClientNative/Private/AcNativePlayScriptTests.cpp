#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcCreateObject.h"
#include "AcCore/AcPhysicsMessages.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "SocketSubsystem.h"
#include "../../AcClientCoreTests/DatTestFile.h"

#include <filesystem>
#include <initializer_list>
#include <map>

// The server's visual scripts on the native session (#5818): PlayScriptId and PlayScriptType for a known object land
// in the session's script rings, which the UE script consumers read as they read the bridge's.

using FAcNativePlayScriptTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativePlayScriptTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativePlayScriptTestAccessTag>
{
	static constexpr uint32 Player = 0x50001234;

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

	static void Close(FAcNativeSessionWorker& Worker)
	{
		Worker.Publish(EAcNativeSessionPhase::Closing);
	}

	static uint64 TeleportParticleSequence(const FAcNativeSessionWorker& Worker)
	{
		// The published copy UE reads, beside the frame whose teleport starts the new world.
		FAcNativeOriginalViewFrame OriginalView;
		TUniquePtr<AcBridgeFrame> Frame = MakeUnique<AcBridgeFrame>();
		uint16 TeleportStamp = 0;
		Worker.CopyWorldFrame(Worker.Update.WorldEntrySequence, *Frame, TeleportStamp, nullptr, &OriginalView);
		return OriginalView.TeleportParticleSequence;
	}

	// An accepted player teleport stamp, as the inbound path observes it after the player movement applies a message.
	static void ObserveTeleportStamp(FAcNativeSessionWorker& Worker, uint16 Stamp)
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		Worker.ObserveTeleportStampLocked(Stamp);
	}

	// A PlayerTeleport as the inbound path observes it, without the stamp re-observation that follows a message.
	static void ObservePlayerTeleport(FAcNativeSessionWorker& Worker, uint16 Stamp)
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		AcCore::FInboundMessage Message;
		Message.Type.Opcode = AcCore::PlayerTeleportMessageType;
		AcCore::FPlayerTeleport Teleport;
		Teleport.TeleportTimestamp = Stamp;
		Message.Payload = Teleport;
		Worker.ObservePlayScriptLocked(Message, 5.0);
	}

	static uint16 MovementTeleportStamp(const FAcNativeSessionWorker& Worker)
	{
		return Worker.PlayerMovement.GetTeleportStamp();
	}

	static void AppendParticle(FAcNativeSessionWorker& Worker, uint32 ScriptId)
	{
		FScopeLock Lock(&Worker.UpdateMutex);
		FAcNativeParticleEvent Event;
		Event.WorldEntrySequence = Worker.Update.WorldEntrySequence;
		Event.ObjectId = Player;
		Event.ScriptId = ScriptId;
		Worker.ParticleEvents.Append(Event);
	}

	static bool OpenMovementDat(FAcNativeSessionWorker& Worker, const std::filesystem::path& Folder)
	{
		return Worker.PlayerMovement.Open(Folder);
	}

	static bool WriteScriptTable(const std::filesystem::path& Folder, uint32 ScriptTable,
		std::initializer_list<uint32> TableWords)
	{
		using AcCoreTest::AppendWords;
		std::map<uint32_t, std::vector<uint8>> Portal{{ScriptTable, {}}, {0x0E000003, {}}, {0x0E000004, {}},
			{0x0E000018, {}}, {0x13000000, {}}};
		AppendWords(Portal[ScriptTable], TableWords);
		AppendWords(Portal[0x0E000003], {0x0E000003});
		Portal[0x0E000003].resize(4 + 18 * 4);
		AppendWords(Portal[0x0E000004], {0x0E000004, 0});
		AppendWords(Portal[0x0E000018], {0x0E000018});
		Portal[0x0E000018].resize(4 + 12 * 4);
		AppendWords(Portal[0x13000000], {0x13000000, 1, 3, 0});
		Portal[0x13000000].resize(16 + 32 + 256 * 4);
		std::error_code DirectoryError;
		return std::filesystem::create_directories(Folder, DirectoryError) &&
			AcCoreTest::WriteMovementDat(Folder / "client_portal.dat", Portal) &&
			AcCoreTest::WriteMovementDat(Folder / "client_cell_1.dat", {});
	}

	static void Inbound(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 5.0, true);
	}

	static void CreateItem(FAcNativeSessionWorker& Worker, uint32 Id, uint32 ItemType,
		uint32 Cell, uint32 Parent, bool bContained)
	{
		const uint32 PlayerWords[] = {0xF746, Player};
		AcCore::FInboundMessage Message;
		Worker.WorldState.Consume(reinterpret_cast<const uint8*>(PlayerWords), sizeof(PlayerWords), Message);
		const uint32 Flags = (Cell ? AcCore::PhysicsDescFlags::HasPosition : 0u) |
			(Parent ? AcCore::PhysicsDescFlags::HasParent : 0u);
		std::vector<uint32> Words{0xF745, Id, 0x11, Flags, 0};
		if (Cell)
		{
			Words.insert(Words.end(), {Cell, 0, 0, 0, 0x3F800000u, 0, 0, 0});
		}
		if (Parent)
		{
			Words.insert(Words.end(), {Parent, 1u});
		}
		Words.insert(Words.end(), {0, 0, 0, 0, 0, 0, 0, 0, ItemType, 0});
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.data()), Words.size() * sizeof(uint32), 0, 5.0, true);
		if (bContained)
		{
			Inbound(Worker, {0xF7B0, Player, 1, 0x23, Id, 0x1E});
		}
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativePlayScriptTest,
	"Mattekar.NativeCore.Gameplay.PlayScripts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativePlayScriptTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativePlayScriptTestAccess;
	constexpr uint32 Creature = 0x80001235;
	constexpr uint32 Script = 0x3300004Fu;
	constexpr uint32 IntensityHalf = 0x3F000000u;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::Inbound(*Worker, {0xF745, Creature, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x10});

	Access::Inbound(*Worker, {0xF754, Creature, Script});
	AcScriptEvents Scripts{};
	Worker->CopyScriptEvents(Scripts);
	TestEqual(TEXT("PlayScriptId lands in the script ring"), Scripts.seq, 1u);
	TestEqual(TEXT("on its object"), Scripts.events[0].object_id, Creature);
	TestEqual(TEXT("with its script"), Scripts.events[0].script_id, Script);
	uint64 ParticleCursor = 0;
	uint32 ParticleDropped = 0;
	TArray<FAcNativeParticleEvent> ParticleEvents;
	Worker->ReadParticleEvents(MAX_uint64, ParticleCursor, ParticleEvents, ParticleDropped);
	TestEqual(TEXT("resolved server script also reaches particle execution"), ParticleEvents.Num(), 1);
	if (ParticleEvents.Num() == 1)
	{
		TestEqual(TEXT("particle script matches the server resolution"), ParticleEvents[0].ScriptId, Script);
		TestTrue(TEXT("raw server request has a presentation ticket before UE runs"), ParticleEvents[0].PresentationTicket != 0);
	}
	const FAcNativePresentationReport PendingPresentation = Worker->GetPresentationAudit()->Snapshot(FPlatformTime::Seconds());
	TestEqual(TEXT("publishing the old script ring alone is not a presentation start"),
		PendingPresentation.Families[static_cast<uint8>(EAcNativePresentationKind::Script)].Pending, 1u);
	TestEqual(TEXT("no script start is fabricated before the consumer"),
		PendingPresentation.Families[static_cast<uint8>(EAcNativePresentationKind::Script)].Started, uint64{0});

	Access::Inbound(*Worker, {0xF755, Creature, 9, IntensityHalf});
	AcScriptTypeEvents Types{};
	Worker->CopyScriptTypeEvents(Types);
	TestEqual(TEXT("PlayScriptType lands in the script-type ring"), Types.seq, 1u);
	TestEqual(TEXT("on its object"), Types.events[0].object_id, Creature);
	TestEqual(TEXT("with its type"), Types.events[0].script_type, 9u);
	TestEqual(TEXT("and its speed"), Types.events[0].speed, 0.5f);
	Worker->CopyScriptEvents(Scripts);
	TestEqual(TEXT("a type the object's tables cannot resolve plays no script"), Scripts.seq, 1u);

	// A script for an object not yet created waits for it, as retail's SmartBox queues it, then plays.
	constexpr uint32 Late = 0x80001236;
	Access::Inbound(*Worker, {0xF754, Late, Script});
	Worker->CopyScriptEvents(Scripts);
	TestEqual(TEXT("a script for an unknown object waits"), Scripts.seq, 1u);
	Access::Inbound(*Worker, {0xF745, Late, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x10});
	Worker->CopyScriptEvents(Scripts);
	TestEqual(TEXT("and plays once the object exists"), Scripts.seq, 2u);
	TestEqual(TEXT("on that object"), Scripts.events[1].object_id, Late);

	Access::Close(*Worker);
	Worker->CopyScriptEvents(Scripts);
	TestEqual(TEXT("closing empties the ring"), Scripts.seq, 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeUnplacedClothingScriptTest,
	"Mattekar.NativeCore.Gameplay.UnplacedClothingScripts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeUnplacedClothingScriptTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativePlayScriptTestAccess;
	struct FCase
	{
		uint32 ItemType;
		uint32 Cell;
		uint32 Parent;
		bool bContained;
		bool bSkipped;
	};
	for (const FCase& Case : {FCase{4, 0, 0, true, true}, FCase{4, 0xC6A9001C, 0, false, false},
		FCase{4, 0, Access::Player, true, false}, FCase{1, 0, 0, true, false}})
	{
		constexpr uint32 Item = 0x80001235;
		constexpr uint32 Script = 0x3300004F;
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
		Access::CreateItem(*Worker, Item, Case.ItemType, Case.Cell, Case.Parent, Case.bContained);
		Access::Inbound(*Worker, {0xF754, Item, Script});
		AcScriptEvents Scripts{};
		Worker->CopyScriptEvents(Scripts);
		TestEqual(TEXT("raw script history retains the request"), Scripts.seq, 1u);
		uint64 Cursor = 0;
		uint32 Dropped = 0;
		TArray<FAcNativeParticleEvent> Events;
		Worker->ReadParticleEvents(MAX_uint64, Cursor, Events, Dropped);
		TestEqual(TEXT("only contained clothing without a world placement bypasses the consumer"),
			Events.Num(), Case.bSkipped ? 0 : 1);
		const FAcNativePresentationReport Report = Worker->GetPresentationAudit()->Snapshot(FPlatformTime::Seconds());
		const FAcNativePresentationCounts& Counts = Report.Families[static_cast<uint8>(EAcNativePresentationKind::Script)];
		TestEqual(TEXT("unplaced clothing is classified explicitly"), Counts.Skipped, Case.bSkipped ? uint64{1} : uint64{0});
		TestEqual(TEXT("other targets still await their real consumer"), Counts.Pending, Case.bSkipped ? 0u : 1u);
		TestEqual(TEXT("skipping never claims a particle start"), Counts.Started, uint64{0});
		if (Case.bSkipped)
		{
			const FAcNativePresentationReport Expired = Worker->GetPresentationAudit()->Snapshot(FPlatformTime::Seconds() + 6.0);
			TestTrue(TEXT("unplaced clothing does not become an unmatched timeout"), Expired.IsClean());
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativePortalStormScriptTest,
	"Mattekar.NativeCore.Gameplay.PortalStormScripts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativePortalStormScriptTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativePlayScriptTestAccess;
	constexpr uint32 ScriptTable = 0x34000100u;
	constexpr uint32 BrewingScript = 0x33000100u;
	constexpr uint32 ImminentScript = 0x33000101u;
	constexpr uint32 WarningLevel = 0x3F000000u;
	const FString FixtureDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()) / TEXT("Automation") /
		FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const std::filesystem::path Folder(*FixtureDirectory);
	ON_SCOPE_EXIT
	{
		std::error_code Error;
		std::filesystem::remove_all(Folder, Error);
	};
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	if (!TestTrue(TEXT("the authored script DATs are written and opened"),
		Access::WriteScriptTable(Folder, ScriptTable,
			{ScriptTable, 1u, 0x73u, 2u, 0u, BrewingScript, 0x3F800000u, ImminentScript}) &&
		Access::OpenMovementDat(*Worker, Folder)))
	{
		return false;
	}
	Access::Inbound(*Worker, {0x02C9u, WarningLevel});
	AcScriptEvents Scripts{};
	Worker->CopyScriptEvents(Scripts);
	TestEqual(TEXT("a warning with no player object does not play a script"), Scripts.seq, 0u);

	Access::Inbound(*Worker, {AcCore::CreateObjectMessageType, Access::Player, 0x11,
		AcCore::PhysicsDescFlags::HasPhysicsScriptTable, 0, ScriptTable, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x10});
	Access::Inbound(*Worker, {0xF7B0u, Access::Player, 1u, 0x02C9u, WarningLevel});
	Access::Inbound(*Worker, {0x02CAu, WarningLevel});
	Access::Inbound(*Worker, {0x02CBu});
	Access::Inbound(*Worker, {0x02CCu});
	Access::Inbound(*Worker, {0x02CAu});
	Worker->CopyScriptEvents(Scripts);
	TestEqual(TEXT("only complete brewing and imminent notices play the cue"), Scripts.seq, 2u);
	TestEqual(TEXT("brewing uses the local player"), Scripts.events[0].object_id, Access::Player);
	TestEqual(TEXT("brewing selects the zero-intensity script from the player table"), Scripts.events[0].script_id, BrewingScript);
	TestEqual(TEXT("imminent uses the local player"), Scripts.events[1].object_id, Access::Player);
	TestEqual(TEXT("imminent selects the full-intensity script from the player table"), Scripts.events[1].script_id, ImminentScript);
	AcScriptTypeEvents Types{};
	Worker->CopyScriptTypeEvents(Types);
	TestEqual(TEXT("a local cue does not publish a server PlayScriptType"), Types.seq, 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeHiddenStateScriptTest,
	"Mattekar.NativeCore.Gameplay.HiddenStateScripts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeHiddenStateScriptTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativePlayScriptTestAccess;
	constexpr uint32 ScriptTable = 0x34000100u;
	constexpr uint32 HiddenScript = 0x33000100u;
	constexpr uint32 UnhideScript = 0x33000101u;
	constexpr uint32 IntensityFull = 0x3F800000u;
	constexpr uint32 Hidden = AcCore::PhysicsStateFlags::Hidden;
	const FString FixtureDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()) / TEXT("Automation") /
		FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const std::filesystem::path Folder(*FixtureDirectory);
	ON_SCOPE_EXIT
	{
		std::error_code Error;
		std::filesystem::remove_all(Folder, Error);
	};
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	if (!TestTrue(TEXT("the authored script DATs are written and opened"),
		Access::WriteScriptTable(Folder, ScriptTable,
			{ScriptTable, 2u, 0x76u, 1u, IntensityFull, HiddenScript, 0x75u, 1u, IntensityFull, UnhideScript}) &&
		Access::OpenMovementDat(*Worker, Folder)))
	{
		return false;
	}

	Access::Inbound(*Worker, {AcCore::CreateObjectMessageType, Access::Player, 0x11,
		AcCore::PhysicsDescFlags::HasPhysicsScriptTable, 0, ScriptTable, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0x10});
	Access::Inbound(*Worker, {AcCore::SetStateMessageType, Access::Player, Hidden, 0x00010000u});
	Access::Inbound(*Worker, {AcCore::SetStateMessageType, Access::Player, Hidden | 0x20u, 0x00020000u});
	Access::Inbound(*Worker, {AcCore::SetStateMessageType, Access::Player, 0u, 0x00030000u});
	Access::Inbound(*Worker, {AcCore::SetStateMessageType, Access::Player, Hidden, 0x00020000u});
	Access::Inbound(*Worker, {AcCore::SetStateMessageType, Access::Player, 0u, 0x00030000u});

	uint64 Cursor = 0;
	uint32 Dropped = 0;
	TArray<FAcNativeParticleEvent> Events;
	Worker->ReadParticleEvents(MAX_uint64, Cursor, Events, Dropped);
	if (TestEqual(TEXT("only accepted hidden state changes publish scripts"), Events.Num(), 2))
	{
		TestEqual(TEXT("the hidden script starts on the actor"), Events[0].ObjectId, Access::Player);
		TestEqual(TEXT("hiding plays the hidden script"), Events[0].ScriptId, HiddenScript);
		TestEqual(TEXT("the stop script targets the same actor"), Events[1].ObjectId, Access::Player);
		TestEqual(TEXT("unhiding plays the stop script"), Events[1].ScriptId, UnhideScript);
	}
	AcScriptTypeEvents Types{};
	Worker->CopyScriptTypeEvents(Types);
	TestEqual(TEXT("local state scripts do not impersonate server script-type events"), Types.seq, 0u);

	// #7244: a teleport starts a new UE presentation world, which reads from the teleport's start. The previous
	// teleport's hidden and unhide scripts are before it, so the new world plays only this teleport's swirl.
	Access::Inbound(*Worker, {AcCore::PlayerTeleportMessageType, 3u});
	Access::Inbound(*Worker, {AcCore::SetStateMessageType, Access::Player, Hidden, 0x00040000u});
	uint64 TeleportCursor = Access::TeleportParticleSequence(*Worker);
	TestEqual(TEXT("the teleport starts after the earlier teleport's scripts"), TeleportCursor, uint64{2});
	Worker->ReadParticleEvents(MAX_uint64, TeleportCursor, Events, Dropped);
	if (TestEqual(TEXT("the new world replays only this teleport's scripts"), Events.Num(), 1))
	{
		TestEqual(TEXT("this teleport's hidden script"), Events[0].ScriptId, HiddenScript);
	}

	// The movement accepting that PlayerTeleport's stamp (3) keeps the boundary it marked, so its swirl still plays.
	// From here the stamps are fed directly: the fixture's movement has no player body to accept them.
	TestNotEqual(TEXT("the fixture's movement stamp is not the teleport's"), Access::MovementTeleportStamp(*Worker),
		uint16{3});
	Access::ObserveTeleportStamp(*Worker, 3);
	TestEqual(TEXT("the stamp after its PlayerTeleport keeps its boundary"), Access::TeleportParticleSequence(*Worker),
		uint64{2});
	// A stamp the position path accepts with no PlayerTeleport before it starts the new world where it lands.
	Access::AppendParticle(*Worker, UnhideScript);
	Access::AppendParticle(*Worker, HiddenScript);
	Access::ObserveTeleportStamp(*Worker, 4);
	Access::AppendParticle(*Worker, UnhideScript);
	TeleportCursor = Access::TeleportParticleSequence(*Worker);
	TestEqual(TEXT("a position-only teleport starts after the events before it"), TeleportCursor, uint64{5});
	Worker->ReadParticleEvents(MAX_uint64, TeleportCursor, Events, Dropped);
	if (TestEqual(TEXT("the position-only teleport's world replays only its own events"), Events.Num(), 1))
	{
		TestEqual(TEXT("the event after the position-only teleport"), Events[0].ScriptId, UnhideScript);
	}
	// A repeated PlayerTeleport the movement rejects (stamp 3 again) does not lend its mark to a later position-only one.
	Access::ObservePlayerTeleport(*Worker, 3);
	Access::AppendParticle(*Worker, HiddenScript);
	Access::ObserveTeleportStamp(*Worker, 5);
	TestEqual(TEXT("a rejected PlayerTeleport's mark is not the next stamp's boundary"),
		Access::TeleportParticleSequence(*Worker), uint64{7});
	// A stale PlayerTeleport arriving while a newer one's mark is pending leaves that mark, so its swirl still plays.
	Access::ObservePlayerTeleport(*Worker, 6);
	Access::AppendParticle(*Worker, HiddenScript);
	Access::ObservePlayerTeleport(*Worker, 3);
	Access::ObserveTeleportStamp(*Worker, 6);
	TeleportCursor = Access::TeleportParticleSequence(*Worker);
	TestEqual(TEXT("a stale PlayerTeleport keeps the pending teleport's boundary"), TeleportCursor, uint64{7});
	Worker->ReadParticleEvents(MAX_uint64, TeleportCursor, Events, Dropped);
	if (TestEqual(TEXT("the pending teleport's world replays its swirl"), Events.Num(), 1))
	{
		TestEqual(TEXT("the pending teleport's hidden script"), Events[0].ScriptId, HiddenScript);
	}
	// GDLE's PlayerTeleport carries the stamp the player still has (6); its arrival's is newer (#9637).
	Access::ObservePlayerTeleport(*Worker, 6);
	Access::AppendParticle(*Worker, HiddenScript);
	Access::ObserveTeleportStamp(*Worker, 8);
	TestEqual(TEXT("a notice with the current stamp marks its teleport's boundary"),
		Access::TeleportParticleSequence(*Worker), uint64{8});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeNearbyTeleportClearTest,
	"Mattekar.NativeCore.WorldPublication.NearbyClearsOnTeleport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeNearbyTeleportClearTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using Access = FAcNativePlayScriptTestAccess;
	const TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::Inbound(*Worker, {AcCore::CreatePlayerMessageType, Access::Player});
	Access::Inbound(*Worker, {
		AcCore::CreateObjectMessageType, Access::Player, 0x11,
		AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup, 0,
		0xA9B40019u, 0, 0, 0, 0x3F800000u, 0, 0, 0, 0x02000001u,
		0, 0, 0, 0, 1,
		0, 0, 0, 0x10u, 0x8u, 0u});
	Access::ObserveTeleportStamp(*Worker, 1);

	Worker->RequestNearby();
	Access::TeleportParticleSequence(*Worker); // triggers CopyWorldFrame, building NearbySnapshot
	uint32 Serial = 0;
	TArray<FAcNativeNearbyObject> Snapshot;
	TestTrue(TEXT("CopyNearby delivers snapshot built before teleport"), Worker->CopyNearby(Serial, Snapshot));

	// A new teleport stamp drops the pre-portal snapshot so no caller can read old-place objects.
	Access::ObserveTeleportStamp(*Worker, 2);
	uint32 FreshCallerSerial = 0;
	TestFalse(TEXT("CopyNearby refuses pre-portal snapshot after teleport"),
		Worker->CopyNearby(FreshCallerSerial, Snapshot));

	// A gather requested after the teleport publishes cleanly with a newer serial.
	Worker->RequestNearby();
	Access::TeleportParticleSequence(*Worker);
	TestTrue(TEXT("CopyNearby delivers fresh post-teleport snapshot"), Worker->CopyNearby(Serial, Snapshot));
	return true;
}

#endif
