#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

#include "AcNativeDecalChannel.h"
#include "AcNativeGameplay.h"
#include "AcNativeMovementTestFixture.h"
#include "AcCore/AcMotionInterpreter.h"
#include "AcCore/AcMotionMessages.h"
#include "AcOriginalViewCameraControls.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "SocketSubsystem.h"
#include "../../AcClientCoreTests/DatTestFile.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
#include "ac_decal_action_channel.h"
THIRD_PARTY_INCLUDES_END

#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

#include <filesystem>
#include <map>

// The movement keys that act once when pressed (#5767, #5771): Autorun and Stop as retail's command interpreter
// takes them, and the posture keys' held stances, through the worker's gameplay queue and movement frame.

using FAcNativeMovementActionTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeMovementActionTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeMovementActionTestAccessTag>
{
	/** The fixture's clock: each movement frame is a tenth of a second, long enough for a physics quantum. */
	inline static double Now = 1.0;
	static constexpr uint32 Player = 0x50001234;
	static constexpr uint32 Cell = 0x12340001;
	static constexpr uint32 Setup = 0x02000001;

	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->PlayerId = Player;
		return Worker;
	}

	static void SetPhase(FAcNativeSessionWorker& Worker, EAcNativeSessionPhase Phase)
	{
		Worker.Publish(Phase);
	}

	static bool OpenMovement(FAcNativeSessionWorker& Worker, const std::filesystem::path& Folder)
	{
		if (!Worker.PlayerMovement.Open(Folder))
		{
			return false;
		}
		const auto Observe = [&Worker](std::initializer_list<uint32> Words)
		{
			const uint8* Bytes = reinterpret_cast<const uint8*>(Words.begin());
			AcCore::FInboundMessage Message;
			return Worker.WorldState.Consume(Bytes, Words.size() * sizeof(uint32), Message, Now) ==
				AcCore::EInboundDecode::Decoded;
		};
		constexpr uint32 Ten = 0x41200000;
		constexpr uint32 One = 0x3F800000;
		if (!Observe({AcCore::CreatePlayerMessageType, Player}) ||
			!Observe({AcCore::CreateObjectMessageType, Player, 0x11,
				AcCore::PhysicsDescFlags::HasPosition | AcCore::PhysicsDescFlags::HasSetup,
				0x400, Cell, Ten, Ten, 0, One, 0, 0, 0, Setup, 0, 0, 0, 0, 1, 0, 0, 1, 0x10, 0}))
		{
			return false;
		}
		return Advance(Worker) != 0 && Worker.PlayerMovement.GetSnapshot().bGrounded;
	}

	/** Advance movement and return the forward command. */
	static uint32 Advance(FAcNativeSessionWorker& Worker, double Seconds = 0.1)
	{
		Now += Seconds;
		Worker.LastMovementInputTime = Now;
		Worker.AdvanceMovement(Now, false);
		return Worker.PlayerMovement.GetSnapshot().Movement.Forward.Command;
	}

	static void TickAmbience(FAcNativeSessionWorker& Worker, double Seconds)
	{
		Worker.MovementSnapshot = Worker.PlayerMovement.GetSnapshot();
		Worker.PlayTerrainAmbienceLocked(Seconds);
	}

	/** The server's UpdateMotion for the player, not autonomous: a move-to takes control (#5803). */
	static bool ServerMove(FAcNativeSessionWorker& Worker)
	{
		const std::initializer_list<uint32> Words{AcCore::UpdateMotionMessageType, Player, 0x00010001u, 0,
			0x003D0000u, 1, 0x003D};
		AcCore::FInboundMessage Message;
		if (Worker.WorldState.Consume(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32),
			Message, Now) != AcCore::EInboundDecode::Decoded)
		{
			return false;
		}
		Worker.PlayerMovement.Observe(Worker.WorldState, Message, Now);
		return true;
	}

	static bool ServerTurn(FAcNativeSessionWorker& Worker)
	{
		constexpr uint32 One = 0x3F800000;
		constexpr uint32 Ninety = 0x42B40000;
		const std::initializer_list<uint32> Words{AcCore::UpdateMotionMessageType, Player, 0x00020001u, 0,
			0x003D0009u, 0x10000, One, Ninety};
		AcCore::FInboundMessage Message;
		if (Worker.WorldState.Consume(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32),
			Message, Now) != AcCore::EInboundDecode::Decoded)
		{
			return false;
		}
		Worker.PlayerMovement.Observe(Worker.WorldState, Message, Now);
		return true;
	}

	static void Suppress(FAcNativeSessionWorker& Worker)
	{
		Worker.LastMovementInput = {};
		Worker.LastMovementInputTime = Now;
		Worker.MovementInputs.Add({{}, Now});
	}

	static AcCore::FPlayerMovementSnapshot Snapshot(const FAcNativeSessionWorker& Worker)
	{
		return Worker.PlayerMovement.GetSnapshot();
	}

	/** A press as the input layer sends it, then taken off the gameplay queue as PumpGameplay takes it (the pump
	 *  itself would send on the fixture's unconnected transport, which closes the session). */
	static EAcNativeGameplayResult Press(FAcNativeSessionWorker& Worker, EAcNativeMovementAction Action)
	{
		const EAcNativeGameplayResult Result = Worker.RequestMovementAction(Action);
		FAcNativeGameplayCommand Command;
		if (Worker.GameplayCommands.Dequeue(Command))
		{
			if (const EAcNativeMovementAction* Queued = std::get_if<EAcNativeMovementAction>(&Command))
			{
				Worker.ApplyMovementAction(*Queued, Now);
			}
		}
		return Result;
	}

	/** The server's CombatCommenceAttack: a swing or shot of the player's is under way. */
	static void CommenceAttack(FAcNativeSessionWorker& Worker)
	{
		const std::initializer_list<uint32> Words{0xF7B0, Player, 2, 0x01B8};
		AcCore::FInboundMessage Message;
		Worker.WorldState.Consume(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), Message, Now);
		Worker.Combat = {};
		Worker.Combat.Observe(Message, Player);
	}

	static bool IsAttackCancelled(const FAcNativeSessionWorker& Worker) { return Worker.Combat.IsCancelPending(); }

	/** SetMovementInput, stamped on the fixture's clock. */
	static void Hold(FAcNativeSessionWorker& Worker, uint32 Buttons)
	{
		Worker.LastMovementInput = {Buttons, {}, true};
		Worker.LastMovementInputTime = Now;
		Worker.MovementInputs.Add({Worker.LastMovementInput, Now});
	}

	static void LoadRunPreference(FAcNativeSessionWorker& Worker, bool bRunByDefault)
	{
		AcCore::FPlayerDescription Description;
		// The persisted PlayerModule bit comes in with the character description.
		Description.Options.PrimaryOptions = bRunByDefault ? 0x400u : 0u;
		AcCore::FInboundMessage Message;
		Message.ObjectId = Player;
		Message.Payload = MoveTemp(Description);
		Worker.ObservePlayerState(Message);
	}

	static uint32 SubmitMovement(FAcNativeSessionWorker& Worker, uint32 Buttons, bool bUseModifier)
	{
		Worker.SetMovementInput({Buttons, {}, true, bUseModifier});
		return Worker.LastMovementInput.Buttons;
	}

	static bool SubmitTapGait(FAcNativeSessionWorker& Worker, bool bRunModifier)
	{
		Worker.SetMovementInput({0, {}, true, true, 1.0f, AC_IN_FORWARD, bRunModifier});
		return Worker.MovementInputs.Last().State.bTapRun;
	}

	static bool OpenDecal(FAcNativeSessionWorker& Worker)
	{
		Worker.Decal = MakeUnique<FAcNativeDecalChannel>();
		if (!Worker.Decal->Open())
		{
			return false;
		}
		Worker.DecalEndpoint = Worker.Decal->GetEndpoint();
		Worker.SetDecalHostActive(true);
		return true;
	}

	/** One request on the session's sidecar pipe, as a plugin's hook sends it; Unavailable when nothing answered. */
	static AcDecal::EResult ExchangeDecal(FAcNativeSessionWorker& Worker, uint32 RequestId, AcDecal::EAction Action,
		uint32 First, uint32 Second = 0)
	{
		const FString Pipe = FString(AcDecal::ActionsPrefix) + Worker.Decal->GetEndpoint();
		Worker.PumpDecalAction(Now);
		const HANDLE Client = CreateFileW(*Pipe, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
		if (Client == INVALID_HANDLE_VALUE)
		{
			return AcDecal::EResult::Unavailable;
		}
		AcDecal::FRequest Request{AcDecal::ActionVersion, RequestId, Player, Action, First, Second};
		Request.DeadlineMilliseconds = GetTickCount64() + 1000;
		AcDecal::FReply Reply{};
		DWORD Count = 0;
		if (WriteFile(Client, &Request, sizeof(Request), &Count, nullptr) && Count == sizeof(Request))
		{
			Worker.PumpDecalAction(Now);
			DWORD Available = 0;
			if (!PeekNamedPipe(Client, nullptr, 0, nullptr, &Available, nullptr) || Available != sizeof(Reply)
				|| !ReadFile(Client, &Reply, sizeof(Reply), &Count, nullptr) || Count != sizeof(Reply))
			{
				Reply = {};
			}
		}
		CloseHandle(Client);
		Worker.PumpDecalAction(Now); // The pipe listens again for the next request.
		return Reply.RequestId == RequestId ? Reply.Result : AcDecal::EResult::Unavailable;
	}

	/** The Decal channel's half of a character reset (ResetCharacterLocked); the plugin's motion as it stands after. */
	static uint32 ResetDecalCharacter(FAcNativeSessionWorker& Worker)
	{
		Worker.Decal->ResetCharacter();
		return Worker.Decal->GetPluginMotion();
	}

	/** RynthLink movement frames, as PumpRynthLink hands them on once the connection read them. */
	static void RunRynth(FAcNativeSessionWorker& Worker, std::initializer_list<AcCore::RynthLink::FMoveRequest> Moves)
	{
		Worker.RunRynthMoves(TArray<AcCore::RynthLink::FMoveRequest>(Moves), Now);
	}

	static void ResetMovement(FAcNativeSessionWorker& Worker) { Worker.ResetMovementActions(); }

	static int32 CountNotices(const FAcNativeSessionWorker& Worker, const TCHAR* Text)
	{
		int32 Count = 0;
		for (const FAcNativeUiEvent& Event : Worker.UiEvents)
		{
			const FAcNativeGameplayText* Notice = std::get_if<FAcNativeGameplayText>(&Event.Payload);
			Count += Notice && Notice->Text == Text ? 1 : 0;
		}
		return Count;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDefaultGaitTest,
	"Mattekar.NativeCore.Gameplay.DefaultGait", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDefaultGaitTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeMovementActionTestAccess;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	constexpr uint32 Turning = AC_IN_TURN_RIGHT;
	constexpr uint32 WithModifier = Turning | AC_IN_RUN;
	TestEqual(TEXT("the default before a character description is Run"),
		Access::SubmitMovement(*Worker, Turning, true), WithModifier);
	Access::LoadRunPreference(*Worker, false);
	TestEqual(TEXT("the saved Walk default applies on the next input"),
		Access::SubmitMovement(*Worker, Turning, true), Turning);
	TestEqual(TEXT("holding the modifier runs with Walk as default"),
		Access::SubmitMovement(*Worker, WithModifier, true), WithModifier);
	Access::LoadRunPreference(*Worker, true);
	TestEqual(TEXT("holding the same modifier walks with Run as default"),
		Access::SubmitMovement(*Worker, WithModifier, true), Turning);
	TestEqual(TEXT("autopilot's requested Walk does not use the modifier"),
		Access::SubmitMovement(*Worker, Turning, false), Turning);
	TestEqual(TEXT("autopilot still requests Run directly"),
		Access::SubmitMovement(*Worker, WithModifier, false), WithModifier);
	TestFalse(TEXT("with Run as default a tap made with the modifier remains a walk"), Access::SubmitTapGait(*Worker, true));
	TestTrue(TEXT("with Run as default an unmodified tap runs"), Access::SubmitTapGait(*Worker, false));
	Access::LoadRunPreference(*Worker, false);
	TestTrue(TEXT("with Walk as default a tap made with the modifier runs"), Access::SubmitTapGait(*Worker, true));
	return true;
}

static bool WriteStanceMovementDat(const std::filesystem::path& Folder, bool bWithAmbience = false)
{
	using AcCoreTest::AppendWords;
	using AcCoreTest::WriteMovementDat;
	constexpr uint32 Setup = FAcNativeMovementActionTestAccess::Setup;
	constexpr uint32 Animation = 0x03000001;
	constexpr uint32 MotionTable = 0x09000001;
	constexpr uint32 Style = 0x8000003D;
	constexpr uint32 Block = (FAcNativeMovementActionTestAccess::Cell & 0xFFFF0000) | 0xFFFF;
	constexpr uint32 One = 0x3F800000;
	constexpr uint32 Half = 0x3F000000;
	constexpr uint32 Quarter = 0x3E800000;
	constexpr uint32 Thirty = 0x41F00000;
	std::map<uint32_t, std::vector<uint8>> Portal{{Setup, {}}, {Animation, AcCoreTest::MakeUnposedAnimation(Animation)},
		{MotionTable, {}}, {0x0E000003, {}}, {0x0E000004, {}}, {0x0E000018, {}}, {0x13000000, {}}};
	AppendWords(Portal[Setup], {Setup, 0, 0, 0, 0, 0, 0, 1, 0, 0, Quarter, Quarter, One, Quarter, Half, Half});
	Portal[Setup].resize(Portal[Setup].size() + 32); // Sorting and selection spheres.
	AppendWords(Portal[Setup], {0, Animation, 0, MotionTable, 0, 0});
	// The peace style's Ready, walk and run cycles, and the posture keys' Crouch, Sitting and Sleeping.
	AppendWords(Portal[MotionTable], {MotionTable, Style, 1, Style, AcCore::MotionCommand::Ready, 6,
		0x003D0003, 1, Animation, 0, 0, Thirty,
		0x003D0005, 0x00010001, Animation, 0, 0, Thirty, 0, One, 0,
		0x003D0007, 0x00010001, Animation, 0, 0, Thirty, 0, One, 0,
		0x003D0012, 1, Animation, 0, 0, Thirty,
		0x003D0013, 1, Animation, 0, 0, Thirty,
		0x003D0014, 1, Animation, 0, 0, Thirty,
		1, 0x003D000D, 0x00020000, 0, 0, 0xBF800000, 0});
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
	if (bWithAmbience)
	{
		constexpr uint32 SoundTable = 0x20000012;
		constexpr uint32 CenterWave = 0x0A000051;
		constexpr uint32 DirectionalWave = 0x0A000052;
		constexpr uint32 TwoSeconds = 0x40000000;
		constexpr uint32 ThreeSeconds = 0x40400000;
		std::vector<uint8>& Region = Portal[0x13000000];
		Region.resize(Region.size() + 36); // Empty calendar.
		AppendWords(Region, {3, 1, SoundTable, 2,
			70, Half, 0, TwoSeconds, TwoSeconds, 73, One, One, ThreeSeconds, ThreeSeconds,
			1, 0, 0, // One scene type with STB index zero and no scenery.
			1, 0, 0, 2, 0xFFFFFFFF, 0}); // Terrain type zero, with only scene slot one wired.
		AppendWords(Portal[SoundTable], {SoundTable, 0, 0, 2,
			70, 1, CenterWave, Quarter, One, One, 0, 73, 1, DirectionalWave, Half, One, One, 0});
		// Vertex (1, 0), east of the player. Only its scene slot has an STB.
		Cells[Block][8 + 9 * 2 + 1] = 8;
	}
	return WriteMovementDat(Folder / "client_portal.dat", Portal) && WriteMovementDat(Folder / "client_cell_1.dat", Cells);
}

bool AcOpenNativeMovementTestFixture(FAcNativeSessionWorker& Worker, const std::filesystem::path& Folder)
{
	std::error_code Error;
	return std::filesystem::create_directories(Folder, Error) && WriteStanceMovementDat(Folder) &&
		FAcNativeMovementActionTestAccess::OpenMovement(Worker, Folder);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativePhysicalTapStepTest, "Mattekar.NativeCore.Gameplay.PhysicalTapStep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativePhysicalTapStepTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeMovementActionTestAccess;
	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()) / TEXT("Automation") /
		FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const std::filesystem::path Folder(*Directory);
	ON_SCOPE_EXIT
	{
		std::error_code Error;
		std::filesystem::remove_all(Folder, Error);
	};
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	if (!TestTrue(TEXT("the generated player starts grounded"), AcOpenNativeMovementTestFixture(*Worker, Folder)))
	{
		return false;
	}
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	constexpr double Step = 1.0 / 30.0;
	const auto ForwardPosition = [&Worker]() { return Access::Snapshot(*Worker).Position.Origin.Y; };
	const float Before = ForwardPosition();
	Worker->SetMovementInput({0, {}, true, false, 1.0f, AC_IN_FORWARD});
	TestEqual(TEXT("a brief pulse leaves the interpreter idle"), Access::Advance(*Worker, Step), AcCore::MotionCommand::Ready);
	const float AfterPulse = ForwardPosition();
	TestTrue(TEXT("the pulse moved the character once"), AfterPulse > Before);
	Access::Advance(*Worker, Step);
	TestEqual(TEXT("a brief pulse does not keep walking"), ForwardPosition(), AfterPulse);

	Worker->SetMovementInput({AC_IN_FORWARD, {}, true});
	Worker->SetMovementInput({0, {}, true});
	Access::Advance(*Worker, Step);
	const float AfterBothEdges = ForwardPosition();
	TestTrue(TEXT("an ordinary down and up in the same transport frame also moves"), AfterBothEdges > AfterPulse);
	Access::Advance(*Worker, Step);
	TestEqual(TEXT("the collapsed hold releases immediately"), ForwardPosition(), AfterBothEdges);

	Worker->SetMovementInput({0, {}, true, false, 1.0f, AC_IN_FORWARD});
	Worker->SetMovementInput({});
	Access::Advance(*Worker, Step);
	TestEqual(TEXT("focus suppression discards a tap waiting for transport"), ForwardPosition(), AfterBothEdges);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeTerrainAmbienceTest,
	"Mattekar.NativeCore.Gameplay.TerrainAmbience", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeTerrainAmbienceTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeMovementActionTestAccess;
	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()) / TEXT("Automation") /
		FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const std::filesystem::path Folder(*Directory);
	ON_SCOPE_EXIT
	{
		std::error_code Error;
		std::filesystem::remove_all(Folder, Error);
	};
	std::error_code Error;
	if (!TestTrue(TEXT("the terrain and ambient DATs are written"),
		std::filesystem::create_directories(Folder, Error) && WriteStanceMovementDat(Folder, true)))
	{
		return false;
	}
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	if (!TestTrue(TEXT("the player settles on the test terrain"), Access::OpenMovement(*Worker, Folder)))
	{
		return false;
	}

	TUniquePtr<AcSoundEvents> Ring = MakeUnique<AcSoundEvents>();
	Access::TickAmbience(*Worker, 10.0);
	Worker->CopySoundEvents(*Ring);
	if (!TestEqual(TEXT("only the encoded scene slot emits its two descriptors"), Ring->seq, 2u))
	{
		return false;
	}
	const AcSoundEvent& Center = Ring->events[0];
	const AcSoundEvent& Directional = Ring->events[1];
	TestEqual(TEXT("a center repeat uses the installed sound table"), Center.sound_id, 0x0A000051u);
	TestEqual(TEXT("a center repeat has the expected flags"), Center.flags,
		static_cast<uint32>(AC_SOUND_AMBIENT | AC_SOUND_TYPED | AC_SOUND_FROM_CENTER));
	TestEqual(TEXT("the center is at half level"), Center.client_gain, -600);
	TestEqual(TEXT("the intermittent entry resolves its own wave"), Directional.sound_id, 0x0A000052u);
	TestEqual(TEXT("terrain has no object emitter"), Directional.object_id, 0u);
	TestEqual(TEXT("the intermittent entry has the ambient category"), Directional.flags,
		static_cast<uint32>(AC_SOUND_AMBIENT | AC_SOUND_TYPED));
	TestTrue(TEXT("the east source is panned right and attenuated"),
		Directional.client_pan > 0 && Directional.client_gain < 0);

	Access::TickAmbience(*Worker, 11.9);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("both deadlines hold before the next play"), Ring->seq, 2u);
	Access::TickAmbience(*Worker, 12.1);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("only the fixed two-second center repeat is due"), Ring->seq, 3u);
	Access::TickAmbience(*Worker, 13.1);
	Worker->CopySoundEvents(*Ring);
	TestEqual(TEXT("the intermittent entry has its own three-second deadline"), Ring->seq, 4u);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeMovementActionTest,
	"Mattekar.NativeCore.Gameplay.MovementActions", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeMovementActionTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeMovementActionTestAccess;
	using AcCore::MotionCommand::Crouch;
	using AcCore::MotionCommand::Ready;
	using AcCore::MotionCommand::RunForward;
	using AcCore::MotionCommand::Sitting;
	using AcCore::MotionCommand::Sleeping;
	using AcCore::MotionCommand::WalkForward;
	const FString FixtureDirectory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()) / TEXT("Automation") /
		FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const std::filesystem::path Folder(*FixtureDirectory);
	ON_SCOPE_EXIT
	{
		std::error_code Error;
		std::filesystem::remove_all(Folder, Error);
	};
	std::error_code DirectoryError;
	if (!TestTrue(TEXT("the movement DATs are written"),
		std::filesystem::create_directories(Folder, DirectoryError) && WriteStanceMovementDat(Folder)))
	{
		return false;
	}
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	TestTrue(TEXT("nothing is taken out of world"),
		Worker->RequestMovementAction(EAcNativeMovementAction::ToggleAutorun) == EAcNativeGameplayResult::Unavailable);
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	if (!TestTrue(TEXT("the fixture player starts grounded"), Access::OpenMovement(*Worker, Folder)))
	{
		return false;
	}

	// Autorun runs forward with no key held, and says so.
	TestTrue(TEXT("autorun is queued"),
		Access::Press(*Worker, EAcNativeMovementAction::ToggleAutorun) == EAcNativeGameplayResult::Queued);
	TestEqual(TEXT("autorun runs forward"), Access::Advance(*Worker), RunForward);
	TestEqual(TEXT("autorun says it is on"), Access::CountNotices(*Worker, TEXT("AutoRun ON")), 1);
	Access::Press(*Worker, EAcNativeMovementAction::ToggleAutorun);
	TestEqual(TEXT("the key again stops it"), Access::Advance(*Worker), Ready);
	TestEqual(TEXT("and says it is off"), Access::CountNotices(*Worker, TEXT("AutoRun OFF")), 1);

	// A new forward press ends autorun; letting it go then stops the player. (The input layer holds Run at rest:
	// it runs by default and walks with the key.)
	constexpr uint32 Idle = AC_IN_RUN;
	constexpr uint32 Forward = AC_IN_FORWARD | AC_IN_RUN;
	Access::Hold(*Worker, Idle);
	Access::Press(*Worker, EAcNativeMovementAction::ToggleAutorun);
	TestEqual(TEXT("autorun runs while keys are idle"), Access::Advance(*Worker), RunForward);
	Access::Hold(*Worker, AC_IN_FORWARD);
	TestEqual(TEXT("the held key walks"), Access::Advance(*Worker), WalkForward);
	TestEqual(TEXT("a forward press ends autorun"), Access::CountNotices(*Worker, TEXT("AutoRun OFF")), 2);
	Access::Hold(*Worker, Idle);
	TestEqual(TEXT("letting go stops"), Access::Advance(*Worker), Ready);

	// Stop ends autorun and the keys held now, until they are pressed again.
	Access::Hold(*Worker, Forward);
	TestEqual(TEXT("the held key runs"), Access::Advance(*Worker), RunForward);
	Access::Press(*Worker, EAcNativeMovementAction::ToggleAutorun);
	Access::Advance(*Worker);
	Access::Press(*Worker, EAcNativeMovementAction::Stop);
	TestEqual(TEXT("Stop stops the player with the key still held"), Access::Advance(*Worker), Ready);
	TestEqual(TEXT("and ends autorun"), Access::CountNotices(*Worker, TEXT("AutoRun OFF")), 3);
	Access::Hold(*Worker, AC_IN_FORWARD);
	TestEqual(TEXT("walking on the same key keeps the stop"), Access::Advance(*Worker), Ready);
	Access::Hold(*Worker, Idle);
	Access::Advance(*Worker);
	Access::Hold(*Worker, Forward);
	TestEqual(TEXT("pressing the key again moves"), Access::Advance(*Worker), RunForward);
	Access::Hold(*Worker, Idle);
	Access::Advance(*Worker);

	// The posture keys hold their stance; the Sit key toggles.
	Access::Press(*Worker, EAcNativeMovementAction::ToggleSit);
	TestEqual(TEXT("Sit sits"), Access::Advance(*Worker), Sitting);
	TestEqual(TEXT("and holds"), Access::Advance(*Worker), Sitting);
	Access::Press(*Worker, EAcNativeMovementAction::ToggleSit);
	TestEqual(TEXT("Sit again stands"), Access::Advance(*Worker), Ready);
	Access::Press(*Worker, EAcNativeMovementAction::Crouch);
	TestEqual(TEXT("Crouch crouches"), Access::Advance(*Worker), Crouch);
	Access::Press(*Worker, EAcNativeMovementAction::Sleep);
	TestEqual(TEXT("Sleep sleeps"), Access::Advance(*Worker), Sleeping);
	Access::Press(*Worker, EAcNativeMovementAction::Ready);
	TestEqual(TEXT("Ready stands"), Access::Advance(*Worker), Ready);
	Access::Press(*Worker, EAcNativeMovementAction::Crouch);
	Access::Advance(*Worker);
	Access::Hold(*Worker, Forward);
	TestEqual(TEXT("moving stands up from a stance"), Access::Advance(*Worker), RunForward);
	Access::Hold(*Worker, Idle);
	TestEqual(TEXT("and stopping returns to Ready"), Access::Advance(*Worker), Ready);

	// Every movement key ends the attack under way (#9712); letting one go, or getting the keyboard back, does not.
	for (const uint32 Key : {AC_IN_FORWARD, AC_IN_BACKWARD, AC_IN_TURN_LEFT, AC_IN_TURN_RIGHT, AC_IN_STRAFE_LEFT,
		AC_IN_STRAFE_RIGHT, AC_IN_JUMP})
	{
		Access::CommenceAttack(*Worker);
		Access::Hold(*Worker, Idle | Key);
		Access::Advance(*Worker);
		TestTrue(*FString::Printf(TEXT("movement key %u ends the attack"), Key), Access::IsAttackCancelled(*Worker));
		Access::CommenceAttack(*Worker);
		Access::Hold(*Worker, Idle);
		Access::Advance(*Worker);
		TestFalse(*FString::Printf(TEXT("letting go of %u does not"), Key), Access::IsAttackCancelled(*Worker));
	}
	Access::Hold(*Worker, 0);
	Access::Advance(*Worker);
	TestTrue(TEXT("the run key ends the attack"), Access::IsAttackCancelled(*Worker));
	Access::Suppress(*Worker);
	Access::Advance(*Worker);
	Access::CommenceAttack(*Worker);
	Access::Hold(*Worker, Idle);
	Access::Advance(*Worker);
	TestFalse(TEXT("the keyboard coming back does not"), Access::IsAttackCancelled(*Worker));

	// A server movement (a move-to) takes control: autorun ends, as retail's LoseControlToServer (#5803).
	Access::Hold(*Worker, Idle);
	Access::Press(*Worker, EAcNativeMovementAction::ToggleAutorun);
	TestEqual(TEXT("autorun runs before the takeover"), Access::Advance(*Worker), RunForward);
	const int32 OffBefore = Access::CountNotices(*Worker, TEXT("AutoRun OFF"));
	TestTrue(TEXT("the server movement decodes"), Access::ServerMove(*Worker));
	Access::Advance(*Worker);
	TestEqual(TEXT("a server movement ends autorun"), Access::CountNotices(*Worker, TEXT("AutoRun OFF")), OffBefore + 1);

	Access::SetPhase(*Worker, EAcNativeSessionPhase::Closing);
	TestTrue(TEXT("nothing is taken once closing"),
		Worker->RequestMovementAction(EAcNativeMovementAction::Stop) == EAcNativeGameplayResult::Unavailable);

	// Default Run on the focused input mask does not set the interpreter's hold key on an idle login.
	Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	if (!TestTrue(TEXT("the fresh turn fixture starts grounded"), Access::OpenMovement(*Worker, Folder)))
	{
		return false;
	}
	Access::Hold(*Worker, Idle);
	TestEqual(TEXT("focus leaves an idle player in Ready"), Access::Advance(*Worker), Ready);
	TestTrue(TEXT("the fresh player's server turn decodes"), Access::ServerTurn(*Worker));
	Access::Advance(*Worker);
	const AcCore::FPlayerMovementSnapshot FreshTurn = Access::Snapshot(*Worker);
	TestEqual(TEXT("the server starts the fresh player's turn"),
		FreshTurn.Movement.Turn.Command, AcCore::MotionCommand::TurnRight);
	TestEqual(TEXT("the fresh server turn uses the wire speed"), FreshTurn.Movement.Turn.Rate, 1.0f);
	Access::Hold(*Worker, AC_IN_TURN_LEFT | AC_IN_RUN);
	Access::Advance(*Worker);
	const AcCore::FPlayerMovementSnapshot ManualTurn = Access::Snapshot(*Worker);
	TestEqual(TEXT("the local left turn still reverses the right-turn motion"),
		ManualTurn.Movement.Turn.Command, AcCore::MotionCommand::TurnRight);
	TestEqual(TEXT("the local turn uses the Run multiplier"), ManualTurn.Movement.Turn.Rate, -1.5f);

	// #6059: chat/background suppression must retain the hold key already set by running.
	Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	if (!TestTrue(TEXT("the suppressed-input fixture starts grounded"), Access::OpenMovement(*Worker, Folder)))
	{
		return false;
	}
	Access::Hold(*Worker, Forward);
	TestEqual(TEXT("the fixture first runs"), Access::Advance(*Worker), RunForward);
	Access::Suppress(*Worker);
	TestEqual(TEXT("suppression releases forward movement"), Access::Advance(*Worker), Ready);
	TestTrue(TEXT("the server turn decodes"), Access::ServerTurn(*Worker));
	Access::Suppress(*Worker);
	Access::Advance(*Worker);
	const AcCore::FPlayerMovementSnapshot Turning = Access::Snapshot(*Worker);
	TestEqual(TEXT("the server owns the turn while input is suppressed"),
		Turning.Movement.Turn.Command, AcCore::MotionCommand::TurnRight);
	TestEqual(TEXT("the turn inherits retail's Run multiplier"), Turning.Movement.Turn.Rate, 1.5f);
	TestEqual(TEXT("the suppressed turn does not restore forward motion"), Turning.Movement.Forward.Command, Ready);

	// Suppressing input while a walk turn is active must leave that server turn in progress.
	Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	if (!TestTrue(TEXT("the walking takeover fixture starts grounded"), Access::OpenMovement(*Worker, Folder)))
	{
		return false;
	}
	Access::Hold(*Worker, AC_IN_FORWARD);
	TestEqual(TEXT("the fixture first walks"), Access::Advance(*Worker), WalkForward);
	TestTrue(TEXT("the walking server turn decodes"), Access::ServerTurn(*Worker));
	Access::Advance(*Worker);
	const AcCore::FPlayerMovementSnapshot WalkingTurn = Access::Snapshot(*Worker);
	TestEqual(TEXT("the active turn inherited walk"), WalkingTurn.Movement.Turn.Rate, 1.0f);
	Access::Suppress(*Worker);
	Access::Advance(*Worker);
	const AcCore::FPlayerMovementSnapshot SuppressedTurn = Access::Snapshot(*Worker);
	TestEqual(TEXT("suppression keeps the server turn active"),
		SuppressedTurn.Movement.Turn.Command, AcCore::MotionCommand::TurnRight);
	TestEqual(TEXT("suppression does not re-dispatch the active turn"), SuppressedTurn.Movement.Turn.Rate, 1.0f);
	TestEqual(TEXT("the old walking input stays released"), SuppressedTurn.Movement.Forward.Command, Ready);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeInHeadTapTest, "Mattekar.Camera.OriginalView.InHeadTap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeInHeadTapTest::RunTest(const FString&)
{
	using Access = FAcNativeMovementActionTestAccess;
	const FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()) / TEXT("Automation") /
		FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const std::filesystem::path Folder(*Directory);
	ON_SCOPE_EXIT
	{
		std::error_code Error;
		std::filesystem::remove_all(Folder, Error);
	};
	const TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	if (!TestTrue(TEXT("the generated player starts grounded"), AcOpenNativeMovementTestFixture(*Worker, Folder)))
	{
		return false;
	}
	FAcOriginalViewCameraControls Camera;
	Camera.SetInHeadView();
	constexpr double InputSeconds = 0.1;
	constexpr float AdjustmentSpeed = 40.0f;
	const auto Heading = [&Worker]()
	{
		const AcCore::FQuaternion Rotation = Access::Snapshot(*Worker).Position.Rotation;
		return -2.0 * FMath::RadiansToDegrees(FMath::Atan2(Rotation.Z, Rotation.W));
	};
	const auto Request = [this, &Worker](EAcCameraRotation Direction)
	{
		TestTrue(TEXT("the worker admits the heading command"), Access::Press(*Worker,
			Direction == EAcCameraRotation::Right ? EAcNativeMovementAction::InHeadTurnRight :
			EAcNativeMovementAction::InHeadTurnLeft) == EAcNativeGameplayResult::Queued);
	};
	uint64 InputFrame = 1;
	const EAcCameraRotation Taps[] = {EAcCameraRotation::Left, EAcCameraRotation::Right,
		EAcCameraRotation::Right, EAcCameraRotation::Left};
	for (const EAcCameraRotation Direction : Taps)
	{
		const double Before = Heading();
		TestTrue(TEXT("the in-head key immediately requests a turn"),
			Camera.PressRotation(Direction, Access::Now, InputSeconds, AdjustmentSpeed, InputFrame));
		Request(Direction);
		Access::Advance(*Worker, InputSeconds * 0.5);
		const double Progress = FMath::Abs(FMath::FindDeltaAngleDegrees(Before, Heading()));
		TestTrue(TEXT("the transport has already advanced part of the turn"), Progress > 0.0 && Progress < 8.0);
		if (const TOptional<EAcCameraRotation> Repeat =
			Camera.UpdateRotation(Access::Now, InputSeconds, AdjustmentSpeed, InputFrame))
		{
			Request(Repeat.GetValue());
		}
		Access::Advance(*Worker, InputSeconds * 0.5);
		Camera.ReleaseRotation();
		Access::Advance(*Worker);
		Access::Advance(*Worker);
		Access::Advance(*Worker);
		const double Expected = Direction == EAcCameraRotation::Right ? 8.0 : -8.0;
		TestTrue(TEXT("each tap settles at exactly one eight-degree step, including reversals"),
			FMath::IsNearlyEqual(FMath::FindDeltaAngleDegrees(Before, Heading()), Expected, 0.001));
		InputFrame += 4;
	}
	TestTrue(TEXT("a held direction still starts on an edge"),
		Camera.PressRotation(EAcCameraRotation::Right, Access::Now, InputSeconds, AdjustmentSpeed, InputFrame));
	TestTrue(TEXT("the next input frame admits a genuine held repeat"),
		Camera.UpdateRotation(Access::Now + InputSeconds, InputSeconds, AdjustmentSpeed, InputFrame + 1) ==
			EAcCameraRotation::Right);
	Camera.ReleaseRotation();
	TestFalse(TEXT("release clears the held repeat"),
		Camera.UpdateRotation(Access::Now + 2.0 * InputSeconds, InputSeconds, AdjustmentSpeed, InputFrame + 2).IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalPluginMotionTest,
	"Mattekar.NativeCore.Gameplay.DecalPluginMotion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #7191: UtilityBelt's setmotion holds motions through the client's command interpreter, which the sidecar forwards.
bool FAcNativeDecalPluginMotionTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeMovementActionTestAccess;
	using AcCore::MotionCommand::Ready;
	using AcCore::MotionCommand::RunForward;
	using AcCore::MotionCommand::TurnRight;
	using AcCore::MotionCommand::WalkForward;
	using AcDecal::EAction;
	using AcDecal::EResult;
	const std::filesystem::path Folder(*(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()) /
		TEXT("Automation") / FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	ON_SCOPE_EXIT
	{
		std::error_code Error;
		std::filesystem::remove_all(Folder, Error);
	};
	std::error_code DirectoryError;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	if (!TestTrue(TEXT("the grounded player has its sidecar pipe"),
		std::filesystem::create_directories(Folder, DirectoryError) && WriteStanceMovementDat(Folder)
		&& Access::OpenMovement(*Worker, Folder) && Access::OpenDecal(*Worker)))
	{
		return false;
	}

	TestTrue(TEXT("jump is not a held motion"), Access::ExchangeDecal(*Worker, 1, EAction::SetMotion, AC_IN_JUMP) ==
		EResult::InvalidArgument);
	TestTrue(TEXT("reserved words must be zero"),
		Access::ExchangeDecal(*Worker, 2, EAction::SetMotion, AC_IN_FORWARD, 1) == EResult::InvalidArgument);
	TestEqual(TEXT("refused requests hold nothing"), Access::Advance(*Worker), Ready);

	TestTrue(TEXT("a held run forward is accepted"),
		Access::ExchangeDecal(*Worker, 3, EAction::SetMotion, AC_IN_FORWARD | AC_IN_RUN) == EResult::Succeeded);
	const AcCore::FPlayerMovementSnapshot Before = Access::Snapshot(*Worker);
	TestEqual(TEXT("the plugin's motion runs forward with no key held"), Access::Advance(*Worker), RunForward);
	Access::Advance(*Worker);
	TestTrue(TEXT("the player advances"), Access::Snapshot(*Worker).Position.Origin.Y > Before.Position.Origin.Y);
	TestTrue(TEXT("walking is the same motion without run"),
		Access::ExchangeDecal(*Worker, 4, EAction::SetMotion, AC_IN_FORWARD) == EResult::Succeeded);
	TestEqual(TEXT("the plugin's walk applies"), Access::Advance(*Worker), WalkForward);

	// The player's own keys hold alongside: a turn joins the plugin's forward, and the player's own gait wins.
	Access::Hold(*Worker, AC_IN_TURN_RIGHT | AC_IN_RUN);
	Access::Advance(*Worker);
	TestEqual(TEXT("the player's turn joins the plugin's forward"),
		Access::Snapshot(*Worker).Movement.Turn.Command, TurnRight);
	TestEqual(TEXT("with the player's run"), Access::Snapshot(*Worker).Movement.Forward.Command, RunForward);
	Access::Hold(*Worker, AC_IN_RUN);

	TestTrue(TEXT("a run flag alone holds nothing"),
		Access::ExchangeDecal(*Worker, 5, EAction::SetMotion, AC_IN_RUN) == EResult::Succeeded);
	TestEqual(TEXT("releasing every direction stops the player"), Access::Advance(*Worker), Ready);
	TestTrue(TEXT("releasing again is idempotent"),
		Access::ExchangeDecal(*Worker, 6, EAction::SetMotion, 0) == EResult::Succeeded);

	// Stop ends the plugin's held directions too, until the plugin releases and holds them again.
	Access::ExchangeDecal(*Worker, 7, EAction::SetMotion, AC_IN_FORWARD | AC_IN_RUN);
	TestEqual(TEXT("the plugin's forward runs again"), Access::Advance(*Worker), RunForward);
	Access::Press(*Worker, EAcNativeMovementAction::Stop);
	TestEqual(TEXT("Stop stops the plugin's held forward"), Access::Advance(*Worker), Ready);
	Access::ExchangeDecal(*Worker, 8, EAction::SetMotion, AC_IN_FORWARD | AC_IN_TURN_RIGHT | AC_IN_RUN);
	Access::Advance(*Worker);
	TestEqual(TEXT("a new plugin turn moves"), Access::Snapshot(*Worker).Movement.Turn.Command, TurnRight);
	TestEqual(TEXT("while the stopped forward stays stopped"), Access::Snapshot(*Worker).Movement.Forward.Command, Ready);
	Access::ExchangeDecal(*Worker, 9, EAction::SetMotion, 0);
	Access::Advance(*Worker);
	Access::ExchangeDecal(*Worker, 10, EAction::SetMotion, AC_IN_FORWARD | AC_IN_RUN);
	TestEqual(TEXT("holding it again after a release moves"), Access::Advance(*Worker), RunForward);

	// A character reset keeps the sidecar's pipe but drops the plugin's motion with the rest of its state.
	TestEqual(TEXT("a character reset releases the plugin's motion"), Access::ResetDecalCharacter(*Worker), 0u);
	TestEqual(TEXT("so nothing moves the next character"), Access::Advance(*Worker), Ready);
	return true;
}

static AcCore::RynthLink::FMoveRequest RynthKey(uint32 Motion, bool bDown, bool bRun = true)
{
	AcCore::RynthLink::FMoveRequest Move;
	Move.Type = AcCore::RynthLink::Key;
	Move.Motion = Motion;
	Move.bOn = bDown;
	Move.bRun = bRun;
	return Move;
}

static AcCore::RynthLink::FMoveRequest RynthMove(uint8 Type, bool bOn = false, float Degrees = 0.0f)
{
	AcCore::RynthLink::FMoveRequest Move;
	Move.Type = Type;
	Move.bOn = bOn;
	Move.Degrees = Degrees;
	return Move;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthMovementTest,
	"Mattekar.NativeCore.Gameplay.RynthMovement", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #7629: RynthLink's KEY, AUTORUN, STOP and FACE hold keys alongside the player's, as Rynth's own driver keeps them.
bool FAcNativeRynthMovementTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeMovementActionTestAccess;
	using AcCore::MotionCommand::Ready;
	using AcCore::MotionCommand::RunForward;
	using AcCore::MotionCommand::TurnRight;
	using AcCore::MotionCommand::WalkBackwards;
	using AcCore::MotionCommand::WalkForward;
	namespace RynthFrames = AcCore::RynthLink;
	const std::filesystem::path Folder(*(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()) /
		TEXT("Automation") / FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	ON_SCOPE_EXIT
	{
		std::error_code Error;
		std::filesystem::remove_all(Folder, Error);
	};
	std::error_code DirectoryError;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	Access::RunRynth(*Worker, {RynthKey(RunForward, true)});
	Access::SetPhase(*Worker, EAcNativeSessionPhase::InWorld);
	if (!TestTrue(TEXT("the grounded player opens"), std::filesystem::create_directories(Folder, DirectoryError)
		&& WriteStanceMovementDat(Folder) && Access::OpenMovement(*Worker, Folder)))
	{
		return false;
	}
	TestEqual(TEXT("a key before the world holds nothing"), Access::Advance(*Worker), Ready);

	const AcCore::FPlayerMovementSnapshot Before = Access::Snapshot(*Worker);
	Access::RunRynth(*Worker, {RynthKey(RunForward, true)});
	TestEqual(TEXT("Rynth's run forward runs"), Access::Advance(*Worker), RunForward);
	Access::Advance(*Worker);
	TestTrue(TEXT("the player advances"), Access::Snapshot(*Worker).Position.Origin.Y > Before.Position.Origin.Y);
	Access::RunRynth(*Worker, {RynthKey(WalkForward, true, false)});
	TestEqual(TEXT("forward without run walks"), Access::Advance(*Worker), WalkForward);
	Access::RunRynth(*Worker, {RynthKey(WalkBackwards, false)});
	TestEqual(TEXT("releasing a key it did not press keeps forward"), Access::Advance(*Worker), WalkForward);
	Access::RunRynth(*Worker, {RynthKey(TurnRight, true)});
	Access::Advance(*Worker);
	TestEqual(TEXT("a turn joins the forward"), Access::Snapshot(*Worker).Movement.Turn.Command, TurnRight);
	Access::RunRynth(*Worker, {RynthKey(TurnRight, false), RynthKey(AcCore::MotionCommand::Ready, true)});
	TestEqual(TEXT("Ready stops forward"), Access::Advance(*Worker), Ready);
	TestEqual(TEXT("and the turn's release stops it"), Access::Snapshot(*Worker).Movement.Turn.Command, 0u);

	Access::RunRynth(*Worker, {RynthMove(RynthFrames::Autorun, true)});
	TestEqual(TEXT("Rynth's autorun runs"), Access::Advance(*Worker), RunForward);
	Access::RunRynth(*Worker, {RynthMove(RynthFrames::Autorun, false)});
	TestEqual(TEXT("and stops when it ends it"), Access::Advance(*Worker), Ready);

	// STOP lets go of everything, and a key Rynth presses after it moves at once.
	Access::RunRynth(*Worker, {RynthKey(RunForward, true), RynthMove(RynthFrames::Autorun, true)});
	TestEqual(TEXT("running again"), Access::Advance(*Worker), RunForward);
	Access::RunRynth(*Worker, {RynthMove(RynthFrames::Stop)});
	TestEqual(TEXT("STOP stops the keys and the autorun"), Access::Advance(*Worker), Ready);
	Access::RunRynth(*Worker, {RynthKey(RunForward, true)});
	TestEqual(TEXT("a key after STOP moves"), Access::Advance(*Worker), RunForward);

	// The player's Stop ends Rynth's held keys until Rynth presses them again, as it does a Decal plugin's.
	Access::Press(*Worker, EAcNativeMovementAction::Stop);
	TestEqual(TEXT("the player's Stop stops Rynth's forward"), Access::Advance(*Worker), Ready);
	Access::RunRynth(*Worker, {RynthKey(RunForward, false)});
	Access::Advance(*Worker);
	Access::RunRynth(*Worker, {RynthKey(RunForward, true)});
	TestEqual(TEXT("pressing it again moves"), Access::Advance(*Worker), RunForward);
	Access::RunRynth(*Worker, {RynthMove(RynthFrames::Stop)});
	Access::Advance(*Worker);
	// A key that arrived since the last movement frame is stopped too, and a release and press in one batch moves.
	Access::RunRynth(*Worker, {RynthKey(RunForward, true)});
	Access::Press(*Worker, EAcNativeMovementAction::Stop);
	TestEqual(TEXT("the player's Stop stops a key not yet applied"), Access::Advance(*Worker), Ready);
	Access::RunRynth(*Worker, {RynthKey(RunForward, false), RynthKey(RunForward, true)});
	TestEqual(TEXT("a release and press in one batch moves"), Access::Advance(*Worker), RunForward);
	Access::RunRynth(*Worker, {RynthMove(RynthFrames::Stop)});
	Access::Advance(*Worker);

	Access::RunRynth(*Worker, {RynthMove(RynthFrames::Face, false, 180.0f)});
	Access::Advance(*Worker);
	TestNotEqual(TEXT("FACE turns the player"), Access::Snapshot(*Worker).Movement.Turn.Command, 0u);

	// Leaving the world lets go of Rynth's keys with the rest of the movement state.
	Access::RunRynth(*Worker, {RynthKey(RunForward, true), RynthMove(RynthFrames::Autorun, true)});
	Access::ResetMovement(*Worker);
	Access::Advance(*Worker, 2.0);
	TestEqual(TEXT("a reset releases Rynth's keys"), Access::Advance(*Worker), Ready);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeRynthDriveTest,
	"Mattekar.NativeCore.Gameplay.RynthDrive", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #7629: RynthLink's movement frames as decoded, and a JUMP held as a player holds it: the motions and the jump key
// until the charge reaches Rynth's extent, the release with the motions still held, then the motions dropped.
bool FAcNativeRynthDriveTest::RunTest(const FString& Parameters)
{
	namespace RynthFrames = AcCore::RynthLink;
	RynthFrames::FMoveRequest Move;
	TestTrue(TEXT("a key is six bytes"), RynthFrames::DecodeMove(RynthFrames::Key, {5, 0, 0, 0x45, 1, 0}, Move)
		&& Move.Motion == 0x45000005u && Move.bOn && !Move.bRun);
	TestFalse(TEXT("a short key is dropped"), RynthFrames::DecodeMove(RynthFrames::Key, {5, 0, 0, 0x45, 1}, Move));
	TestFalse(TEXT("STOP has no body"), RynthFrames::DecodeMove(RynthFrames::Stop, {0}, Move));
	TestFalse(TEXT("a heading that is not a number is dropped"),
		RynthFrames::DecodeMove(RynthFrames::Face, {0, 0, 0xC0, 0x7F}, Move));
	TestTrue(TEXT("a jump's extent is clamped"), RynthFrames::DecodeMove(RynthFrames::Jump,
		{0, 0, 0, 0x40, 0, 0, 0, 0, 0, 0, 0x80, 0x40, 0, 0, 0, 0}, Move) && Move.Extent == 1.0f && Move.Velocity.Y == 4.0f);

	FAcNativeRynthDrive Drive;
	TestFalse(TEXT("a motion Rynth does not send holds nothing"), Drive.ApplyKey(0x41000012u, true, true));
	Drive.ApplyKey(AcCore::MotionCommand::WalkBackwards, true, true);
	Drive.SetAutorun(true);
	Drive.ApplyKey(AcCore::MotionCommand::WalkForward, false, true);
	TestEqual(TEXT("a forward release keeps backward"), Drive.GetButtons({}, 0.0), uint32(AC_IN_BACKWARD | AC_IN_RUN));
	Drive.ApplyKey(AcCore::MotionCommand::Ready, true, true);
	TestEqual(TEXT("Ready stops it"), Drive.GetButtons({}, 0.0), 0u);
	TestFalse(TEXT("and the autorun"), Drive.IsAutorunActive());

	// The player's Stop latches what Rynth holds; a press on an axis lifts that axis only.
	Drive.ApplyKey(AcCore::MotionCommand::RunForward, true, true);
	Drive.ApplyKey(AcCore::MotionCommand::TurnRight, true, true);
	Drive.SetAutorun(true);
	Drive.LatchStop();
	TestEqual(TEXT("Stop latches the held keys"), Drive.GetButtons({}, 0.0), 0u);
	TestFalse(TEXT("and ends Rynth's autorun"), Drive.IsAutorunActive());
	Drive.ApplyKey(AcCore::MotionCommand::RunForward, true, true);
	TestEqual(TEXT("a press moves that axis again"), Drive.GetButtons({}, 0.0), uint32(AC_IN_FORWARD | AC_IN_RUN));
	Drive.ApplyKey(AcCore::MotionCommand::TurnLeft, true, true);
	TestEqual(TEXT("and a turn press the turn"), Drive.GetButtons({}, 0.0),
		uint32(AC_IN_FORWARD | AC_IN_TURN_LEFT | AC_IN_RUN));
	// Walk and run forward are one key, as in Rynth's own driver: a WalkForward release stops a RunForward.
	Drive.ApplyKey(AcCore::MotionCommand::WalkForward, false, true);
	TestEqual(TEXT("walk forward's release stops run forward"), Drive.GetButtons({}, 0.0),
		uint32(AC_IN_TURN_LEFT | AC_IN_RUN));
	Drive.Release();

	// A running jump forward to half charge.
	Drive.ApplyKey(AcCore::MotionCommand::SidestepLeft, true, true);
	Drive.StartJump(0.5f, {1.0f, 4.0f, 2.0f}, 10.0);
	const uint32 Charging = AC_IN_FORWARD | AC_IN_STRAFE_RIGHT | AC_IN_RUN | AC_IN_JUMP;
	TestEqual(TEXT("the jump holds its motions and the key"), Drive.GetButtons({}, 10.0), Charging);
	Drive.ObserveApplied(Charging);
	TestEqual(TEXT("it charges"), Drive.GetButtons(0.3f, 10.3), Charging);
	TestEqual(TEXT("and lets go at the extent"), Drive.GetButtons(0.5f, 10.5), Charging & ~uint32(AC_IN_JUMP));
	TestEqual(TEXT("until the release is applied"), Drive.GetButtons({}, 10.5), Charging & ~uint32(AC_IN_JUMP));
	Drive.ObserveApplied(Charging & ~uint32(AC_IN_JUMP));
	TestEqual(TEXT("then the held sidestep is back"), Drive.GetButtons({}, 10.6), uint32(AC_IN_STRAFE_LEFT | AC_IN_RUN));
	Drive.Release();

	Drive.StartJump(1.0f, {0.0f, 3.12f, 2.0f}, 20.0);
	TestEqual(TEXT("a jump at walking speed walks"), Drive.GetButtons({}, 20.0), uint32(AC_IN_FORWARD | AC_IN_JUMP));
	Drive.StartJump(1.0f, {0.0f, -2.5f, 2.0f}, 20.0);
	TestEqual(TEXT("a fast jump back runs"), Drive.GetButtons({}, 20.0), uint32(AC_IN_BACKWARD | AC_IN_RUN | AC_IN_JUMP));
	Drive.ObserveApplied(AC_IN_BACKWARD | AC_IN_RUN | AC_IN_JUMP);
	TestEqual(TEXT("a press that charged nothing lets go"), Drive.GetButtons({}, 20.1), uint32(AC_IN_BACKWARD | AC_IN_RUN));
	Drive.Release();

	Drive.StartJump(1.0f, {0.0f, 0.0f, 2.0f}, 30.0);
	TestEqual(TEXT("a standing jump holds only the key"), Drive.GetButtons({}, 30.0), uint32(AC_IN_JUMP));
	TestEqual(TEXT("a press never applied gives up"),
		Drive.GetButtons({}, 30.0 + FAcNativeRynthDrive::JumpTimeoutSeconds), 0u);
	return true;
}

#endif
