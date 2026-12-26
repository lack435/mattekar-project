#include "AcNativeSessionWorker.h"

// Native session tests that drive the Decal plugin channel (Windows only).
#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

#include "AcNativeStageFourTestAccess.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalSelectionTest,
	"Mattekar.NativeCore.Gameplay.DecalSelection", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalSelectionTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	if (!TestTrue(TEXT("native Decal endpoint opens"), Access::OpenDecalSelection(*Worker)))
	{
		return false;
	}
	const FString RingName = FString(AcDecal::MessagesPrefix) + Worker->GetDecalEndpoint();
	HANDLE Mapping = OpenFileMappingW(FILE_MAP_READ, false, *RingName);
	if (!TestTrue(TEXT("reader opens the same ring"), Mapping != nullptr))
	{
		return false;
	}
	ON_SCOPE_EXIT { CloseHandle(Mapping); };
	const auto* Ring = static_cast<const AcDecal::FNativeMessageSection*>(
		MapViewOfFile(Mapping, FILE_MAP_READ, 0, 0, sizeof(AcDecal::FNativeMessageSection)));
	if (!TestTrue(TEXT("reader maps the ring"), Ring != nullptr))
	{
		return false;
	}
	ON_SCOPE_EXIT { UnmapViewOfFile(Ring); };
	AcMessageRingReader Reader{};
	AcMessageRecord Record{};
	uint8 Bytes[128]{};
	const auto Read = [&]
	{
		return AcMessageRing_ReadNextSized(&Ring->Header, Ring->Data, AcDecal::NativeMessageDataBytes, &Reader, &Record,
			Bytes, sizeof(Bytes));
	};

	Access::Inbound(*Worker, {AcCore::CreateObjectMessageType, Access::Board, 0x11,
		AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup,
		0x400, 0x12340001, 0, 0, 0, 0x3F800000, 0, 0, 0, 0x02000001, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0});
	Worker->SetSelection(Access::Board);
	Worker->RequestChatCommand(TEXT("/vt testmonster"));
	Access::TickDecal(*Worker, 1.0);
	AcDecal::FNotice Notice{};
	if (!TestTrue(TEXT("the chat offer reaches the ring"), Read() == AC_MESSAGE_READ_RECORD &&
		Record.direction == AcDecal::LocalNoticeDirection && Record.payload_bytes > sizeof(Notice)))
	{
		return false;
	}
	FMemory::Memcpy(&Notice, Bytes, sizeof(Notice));
	TestTrue(TEXT("the offer is a chat command"), Notice.Kind == AcDecal::ENotice::ChatCommand);
	TestEqual(TEXT("UI selection is visible at the chat offer"), static_cast<uint32>(Ring->SelectedObjectId), Access::Board);
	TestEqual(TEXT("selection publishes without consuming ring space"), Read(), AC_MESSAGE_READ_NONE);
	Worker->SetSelection(0);
	Access::TickDecal(*Worker, 1.2);
	TestEqual(TEXT("the UI clear is published"), static_cast<uint32>(Ring->SelectedObjectId), 0u);
	const AcDecal::FReply Reply = Access::ExchangeDecalRequest(*Worker, {AcDecal::ActionVersion, 1, Access::Player,
		AcDecal::EAction::SelectItem, Access::Board});
	TestTrue(TEXT("plugin selection succeeds"), Reply.Result == AcDecal::EResult::Succeeded);
	TestEqual(TEXT("plugin selection publishes its object"), static_cast<uint32>(Ring->SelectedObjectId), Access::Board);
	return true;
}

// #9032: each request took two 25 ms waits with a quiet socket, so a burst of plugin actions held up every plugin.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalBurstTest,
	"Mattekar.NativeCore.Gameplay.DecalBurst", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalBurstTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	if (!TestTrue(TEXT("the pipe opens"), Access::OpenDecalSelection(*Worker)))
	{
		return false;
	}
	constexpr int32 Requests = 40;
	// A busy machine can slow one burst; the waits this guards against slow every one.
	constexpr double Limit = Requests * 0.0125;
	double Fastest = TNumericLimits<double>::Max();
	for (int32 Attempt = 0; Attempt < 3 && Fastest >= Limit; ++Attempt)
	{
		const double Seconds = Access::TimeDecalBurst(*Worker, Requests);
		if (!TestTrue(TEXT("every request is answered"), Seconds >= 0.0))
		{
			return false;
		}
		Fastest = FMath::Min(Fastest, Seconds);
	}
	AddInfo(FString::Printf(TEXT("%d requests took %.0f ms"), Requests, Fastest * 1000.0));
	TestTrue(TEXT("a burst takes far less than a full wait for each request"), Fastest < Limit);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalAppraiseTest,
	"Mattekar.NativeCore.Gameplay.DecalAppraise", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalAppraiseTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	using AcDecal::EResult;
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FUniqueSocket Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Decal appraisal peer"), FNetworkProtocolTypes::IPv4);
	const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Address->SetIp(0x7F000001u);
	Address->SetPort(0);
	if (!TestTrue(TEXT("loopback peer binds"), Peer && Peer->Bind(*Address) && Peer->SetNonBlocking(true)))
	{
		return false;
	}
	Peer->GetAddress(*Address);
	const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	if (!TestTrue(TEXT("native transport and pipe open"),
		Access::ConnectDecalAppraisal(*Worker, *Destination, static_cast<uint16>(Address->GetPort()))))
	{
		return false;
	}
	const auto RequestAppraise = [&](uint32 RequestId, uint32 PlayerId, uint32 ObjectId)
	{
		return Access::ExchangeDecalRequest(*Worker, {AcDecal::ActionVersion, RequestId, PlayerId,
			AcDecal::EAction::Appraise, ObjectId});
	};

	constexpr uint32 Object = 0x80003412u;
	const AcDecal::FReply Accepted = RequestAppraise(7, Access::Player, Object);
	TestTrue(TEXT("the pipe acknowledges transport acceptance"), Accepted.RequestId == 7
		&& Accepted.PlayerId == Access::Player && Accepted.Result == EResult::Succeeded);
	uint8 Datagram[512]{};
	int32 Read = 0;
	const uint32 Expected[] = {0xF7B1, 1, 0x00C8, Object};
	TestTrue(TEXT("the loopback peer receives the exact GameAction"), Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(1))
		&& Peer->Recv(Datagram, sizeof(Datagram), Read) && Read >= static_cast<int32>(sizeof(Expected))
		&& FMemory::Memcmp(Datagram + Read - sizeof(Expected), Expected, sizeof(Expected)) == 0);
	TestTrue(TEXT("zero object id is rejected"), RequestAppraise(8, Access::Player, 0).Result == EResult::InvalidArgument);
	TestTrue(TEXT("stale character is rejected"), RequestAppraise(9, Access::Player + 1, Object).Result == EResult::StaleSession);
	TestEqual(TEXT("only the accepted action advances the sequence"), Access::LastActionSequence(*Worker), 1u);
	uint32 Pending = 0;
	TestFalse(TEXT("rejected requests send no datagrams"), Peer->HasPendingData(Pending));
	TestEqual(TEXT("appraisal leaves selection alone"), Access::DecalSelection(*Worker), Access::Board);

	Access::IdentifyPlayer(*Worker);
	Access::NoHouseReply(*Worker);
	TestTrue(TEXT("an empty UI selection cannot be appraised"), Worker->RequestAppraise(0) == EAcNativeGameplayResult::Unavailable);
	TestTrue(TEXT("the UI queues an appraisal"), Worker->RequestAppraise(Object) == EAcNativeGameplayResult::Queued);
	TestEqual(TEXT("enqueue does not allocate a wire sequence"), Access::LastActionSequence(*Worker), 1u);
	Access::PumpGameplay(*Worker);
	const uint32 ExpectedUi[] = {0xF7B1, 2, 0x00C8, Object};
	TestTrue(TEXT("the UI sends the same GameAction with the next sequence"),
		Peer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(1))
		&& Peer->Recv(Datagram, sizeof(Datagram), Read) && Read >= static_cast<int32>(sizeof(ExpectedUi))
		&& FMemory::Memcmp(Datagram + Read - sizeof(ExpectedUi), ExpectedUi, sizeof(ExpectedUi)) == 0);

	uint32 Cursor = ~0u;
	uint32 Dropped = 0;
	TArray<FAcNativeUiEvent> Events;
	Worker->ReadUiEvents(Cursor, Events, Dropped);
	Access::Inbound(*Worker, {0xF7B0, Access::Player + 1, 7, 0x00C9, Object, 0, 0});
	Access::Inbound(*Worker, {0xF7B0, Access::Player, 8, 0x01CB, Object});
	Worker->ReadUiEvents(Cursor, Events, Dropped);
	TestEqual(TEXT("AppraiseDone publishes no appraisal"), Events.Num(), 0);
	Access::Inbound(*Worker, {0xF7B0, Access::Player, 9, 0x00C9, Object, 1, 1, 0x00080001, 19, 0});
	Access::Inbound(*Worker, {0xF7B0, Access::Player, 10, 0x00C9, Object, 1, 1}); // Truncated table.
	Access::Inbound(*Worker, {0xF7B0, Access::Player, 11, 0x00C9, Object, 0, 0});
	Worker->ReadUiEvents(Cursor, Events, Dropped);
	if (TestEqual(TEXT("only complete replies for this player publish"), Events.Num(), 2))
	{
		const FAcNativeAppraisalRef* SuccessEvent = std::get_if<FAcNativeAppraisalRef>(&Events[0].Payload);
		const FAcNativeAppraisalRef* FailureEvent = std::get_if<FAcNativeAppraisalRef>(&Events[1].Payload);
		const FAcNativeAppraisal* Success = SuccessEvent ? &SuccessEvent->Get() : nullptr;
		const FAcNativeAppraisal* Failure = FailureEvent ? &FailureEvent->Get() : nullptr;
		TestTrue(TEXT("the successful reply preserves target identity and present zero value"),
			Success && Success->ObjectId == Object && Success->Profile.WireSuccess == 1 &&
			Success->Profile.Integers.Entries.count(19) == 1 && Success->Profile.Integers.Entries.at(19) == 0);
		TestTrue(TEXT("a negative reply also reaches the UI"),
			Failure && Failure->ObjectId == Object && Failure->Profile.WireSuccess == 0);
	}
	TestEqual(TEXT("no replies dropped"), Dropped, 0u);
	return true;
}

static bool WriteAutorunMovementDat(const std::filesystem::path& Folder)
{
	using AcCoreTest::AppendWords;
	using AcCoreTest::WriteMovementDat;
	constexpr uint32 Setup = FAcNativeRouteTestAccess::MovementSetup;
	constexpr uint32 Animation = 0x03000001;
	constexpr uint32 MotionTable = 0x09000001;
	constexpr uint32 Style = 0x8000003D;
	constexpr uint32 Block = (FAcNativeRouteTestAccess::MovementCell & 0xFFFF0000) | 0xFFFF;
	constexpr uint32 One = 0x3F800000;
	constexpr uint32 Half = 0x3F000000;
	constexpr uint32 Quarter = 0x3E800000;
	constexpr uint32 Thirty = 0x41F00000;
	std::map<uint32_t, std::vector<uint8>> Portal{{Setup, {}}, {Animation, AcCoreTest::MakeUnposedAnimation(Animation)},
		{MotionTable, {}}, {0x0E000003, {}}, {0x0E000004, {}}, {0x0E000018, {}}, {0x13000000, {}}};
	AppendWords(Portal[Setup], {Setup, 0, 0, 0, 0, 0, 0, 1, 0, 0, Quarter, Quarter, One, Quarter, Half, Half});
	Portal[Setup].resize(Portal[Setup].size() + 32); // Sorting and selection spheres.
	AppendWords(Portal[Setup], {0, Animation, 0, MotionTable, 0, 0});
	AppendWords(Portal[MotionTable], {MotionTable, Style, 1, Style, AcCore::MotionCommand::Ready, 3,
		0x003D0003, 1, Animation, 0, 0, Thirty,
		0x003D0005, 0x00010001, Animation, 0, 0, Thirty, 0, One, 0,
		0x003D0007, 0x00010001, Animation, 0, 0, Thirty, 0, One, 0, 0, 0});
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
	return WriteMovementDat(Folder / "client_portal.dat", Portal) && WriteMovementDat(Folder / "client_cell_1.dat", Cells);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalAutorunTest,
	"Mattekar.NativeCore.Gameplay.DecalAutorun", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalAutorunTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	using AcDecal::EResult;
	const FString SavedDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
	const FString FixtureDirectory = SavedDirectory / TEXT("Automation") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const std::filesystem::path Folder(*FixtureDirectory);
	ON_SCOPE_EXIT
	{
		std::error_code Error;
		std::filesystem::remove(Folder / "client_portal.dat", Error);
		std::filesystem::remove(Folder / "client_cell_1.dat", Error);
		std::filesystem::remove(Folder, Error);
	};
	std::error_code DirectoryError;
	if (!TestTrue(TEXT("the flat movement DATs are written"),
		std::filesystem::create_directories(Folder, DirectoryError) && WriteAutorunMovementDat(Folder)))
	{
		return false;
	}

	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	if (!TestTrue(TEXT("the sidecar pipe opens"), Access::OpenDecal(*Worker)))
	{
		return false;
	}
	if (!TestTrue(TEXT("the fixture player starts grounded"), Access::OpenAutorunMovement(*Worker, Folder, 1.0)))
	{
		return false;
	}
	Access::TakeDecalMovementReport(*Worker); // Drain the initial movement report.

	const auto SetAutorun = [&](uint32 RequestId, uint32 PlayerId, uint32 Mode, uint32 Reserved = 0)
	{
		return Access::ExchangeDecalRequest(*Worker, {AcDecal::ActionVersion, RequestId, PlayerId,
			AcDecal::EAction::SetAutorun, Mode, Reserved});
	};
	TestTrue(TEXT("invalid values are refused"), SetAutorun(1, Access::Player, 2).Result == EResult::InvalidArgument);
	TestTrue(TEXT("reserved words must be zero"), SetAutorun(2, Access::Player, 1, 1).Result == EResult::InvalidArgument);
	TestTrue(TEXT("stale players cannot start"), SetAutorun(3, Access::Player + 1, 1).Result == EResult::StaleSession);
	const AcCore::FPlayerMovementSnapshot Idle = Access::AdvanceDecalMovement(*Worker, 1.01);
	TestEqual(TEXT("refused requests leave the interpreter idle"), Idle.Movement.Forward.Command, AcCore::MotionCommand::Ready);
	const AcDecal::FReply Started = SetAutorun(4, Access::Player, 1);
	TestTrue(TEXT("the start is acknowledged"), Started.Result == EResult::Succeeded && Started.RequestId == 4);
	const AcCore::FPlayerMovementSnapshot StartedMoving = Access::AdvanceDecalMovement(*Worker, 1.02);
	TestEqual(TEXT("the interpreter runs forward after the request pipe closes"),
		StartedMoving.Movement.Forward.Command, AcCore::MotionCommand::RunForward);
	TestTrue(TEXT("start emits a movement report"), Access::TakeDecalMovementReport(*Worker));
	TestTrue(TEXT("starting from the same process is idempotent"), SetAutorun(5, Access::Player, 1).Result == EResult::Succeeded);
	const AcCore::FPlayerMovementSnapshot Running = Access::AdvanceDecalMovement(*Worker, 1.12);
	TestTrue(TEXT("the player advances across the flat cell"), Running.Position.Origin.Y > Idle.Position.Origin.Y);
	TestTrue(TEXT("the process can stop"), SetAutorun(6, Access::Player, 0).Result == EResult::Succeeded);
	const AcCore::FPlayerMovementSnapshot Stopped = Access::AdvanceDecalMovement(*Worker, 1.13);
	TestEqual(TEXT("stop releases the interpreter on the next frame"), Stopped.Movement.Forward.Command, AcCore::MotionCommand::Ready);
	TestTrue(TEXT("stop emits a movement report"), Access::TakeDecalMovementReport(*Worker));
	TestTrue(TEXT("stopping again is idempotent"), SetAutorun(7, Access::Player, 0).Result == EResult::Succeeded);
	TestEqual(TEXT("configuration requests do not consume a gameplay sequence"), Access::LastActionSequence(*Worker), 0u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeWorldNameTest,
	"Mattekar.NativeCore.Gameplay.WorldNameQuery", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeWorldNameTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	constexpr uint32 Sword = 0x80001234;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	FAcNativeWorldName Answer;
	TestFalse(TEXT("nothing is named out of world"), Worker->QueryWorldName(Sword, Answer));
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	// A dropped "Sword": placed, item type 1 (a melee weapon), no description flags (#5706).
	TestTrue(TEXT("the sword decodes"), Access::ConsumeIntoWorld(*Worker, {
		AcCore::CreateObjectMessageType, Sword, 0x11,
		AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup, 0,
		0xA9B40019, 0, 0, 0, 0x3F800000u, 0, 0, 0, 0x02000001, 0, 0, 0, 0, 1,
		0, 0x77530005, 0x0064726F, 1, 1, 0}));
	TestTrue(TEXT("a placed object is answered"), Worker->QueryWorldName(Sword, Answer));
	TestEqual(TEXT("with its name"), Answer.Name, FString(TEXT("Sword")));
	TestEqual(TEXT("and its item type"), Answer.ItemType, 1u);
	TestFalse(TEXT("an object the world does not hold is not"), Worker->QueryWorldName(Sword + 1, Answer));

	// The server's names are Windows-1252: "Caf" and the byte 0xE9.
	constexpr uint32 Accented = Sword + 2;
	TestTrue(TEXT("an accented object decodes"), Access::ConsumeIntoWorld(*Worker, {
		AcCore::CreateObjectMessageType, Accented, 0x11,
		AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup, 0,
		0xA9B40019, 0, 0, 0, 0x3F800000u, 0, 0, 0, 0x02000001, 0, 0, 0, 0, 1,
		0, 0x61430004, 0x0000E966, 1, 1, 0}));
	TestTrue(TEXT("and is named with its accent"),
		Worker->QueryWorldName(Accented, Answer) && Answer.Name == TEXT("Caf\u00E9"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalCombatModeTest,
	"Mattekar.NativeCore.Gameplay.DecalCombatMode", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalCombatModeTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeRouteTestAccess;
	using AcDecal::EResult;
	const FString SavedDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
	const std::filesystem::path Folder(*(SavedDirectory / TEXT("Automation") / FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	ON_SCOPE_EXIT
	{
		std::error_code Error;
		std::filesystem::remove(Folder / "client_portal.dat", Error);
		std::filesystem::remove(Folder / "client_cell_1.dat", Error);
		std::filesystem::remove(Folder, Error);
	};
	std::error_code DirectoryError;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	// A grounded bare-handed player at peace: no properties, so its combat mode is the default.
	if (!TestTrue(TEXT("the player is in world with the sidecar pipe open"),
		std::filesystem::create_directories(Folder, DirectoryError) && WriteAutorunMovementDat(Folder)
		&& Access::OpenDecal(*Worker) && Access::OpenAutorunMovement(*Worker, Folder, 1.0)))
	{
		return false;
	}
	Access::SeedMagicSnapshot(*Worker);

	const auto SetCombatMode = [&](uint32 RequestId, uint32 PlayerId, uint32 Mode, uint32 Reserved = 0)
	{
		return Access::ExchangeDecalRequest(*Worker, {AcDecal::ActionVersion, RequestId, PlayerId,
			AcDecal::EAction::SetCombatMode, Mode, Reserved}).Result;
	};
	TestTrue(TEXT("a value that names no stance is invalid"), SetCombatMode(1, Access::Player, 3) == EResult::InvalidArgument);
	TestTrue(TEXT("reserved words must be zero"), SetCombatMode(2, Access::Player, 2, 1) == EResult::InvalidArgument);
	TestTrue(TEXT("a stale player is refused"), SetCombatMode(3, Access::Player + 1, 2) == EResult::StaleSession);
	TestTrue(TEXT("asking for the current stance changes nothing"), SetCombatMode(4, Access::Player, 1) == EResult::Succeeded);
	TestTrue(TEXT("magic needs a held caster"), SetCombatMode(5, Access::Player, 8) == EResult::Refused);
	TestTrue(TEXT("bare hands can enter melee"), SetCombatMode(6, Access::Player, 2) == EResult::Succeeded);
	TestTrue(TEXT("asking again while it waits is accepted"), SetCombatMode(7, Access::Player, 2) == EResult::Succeeded);
	TestTrue(TEXT("another stance waits for the first"), SetCombatMode(8, Access::Player, 1) == EResult::Busy);
	return true;
}

#endif
