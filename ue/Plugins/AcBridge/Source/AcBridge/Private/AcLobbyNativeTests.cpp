#include "AcLobbyDomain.h"
#include "AcLobbyNativeSession.h"

#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "AcChatDomain.h"
#include "AcLocalSettingsScope.h"
#include "AcLobbyStore.h"
#include "AcNotificationsDomain.h"
#include "AcUiModel.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcBridgeInput.h"
#include "AcBridgeReader.h"
#include "AcFrameContext.h"
#include "AcHousingDomain.h"
#include "AcHousingModel.h"
#include "AcHudLayoutTestViewport.h"
#include "AcPreWorldScreenTestFixture.h"
#include "AcSurfaceResponseDomain.h"
#include "AcTeleportGate.h"
#include "AcUiModelTestAccess.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "Components/SceneComponent.h"
#include "Kit/AcUiCheckBox.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Util/AcConsoleVariableOverride.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/UObjectGlobals.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"

struct FAcNativeDecalChoiceTestAccess
{
	static HANDLE Prepare(UAcLobbyDomain& Lobby)
	{
		Lobby.Native = MakeShared<FAcNativeLobbySession>();
		Lobby.bDecalInstalled = true;
		Lobby.bDecalHostInstalled = true;
		Lobby.Native->bDecalHostList = true;
		Lobby.Native->bDecalHostEntry = true;
		HANDLE Event = CreateEventW(nullptr, true, false, nullptr);
		Lobby.Native->DecalHost.StopEvent = Event;
		return Event;
	}
	static bool IsFreshStartAllowed(const UAcLobbyDomain& Lobby)
	{
		return !Lobby.Native->bDecalHostList && !Lobby.Native->bDecalHostEntry;
	}
	static void Release(UAcLobbyDomain& Lobby) { Lobby.Native.Reset(); }
	/** The plugin host as a process that ends by itself with ExitCode, reaped by the host's own tick. */
	static bool EndHost(UAcLobbyDomain& Lobby, int32 ExitCode, double RanSeconds, double Now)
	{
		FAcNativeDecalSidecar& Host = Lobby.Native->DecalHost;
		Host.Process = FPlatformProcess::CreateProc(TEXT("cmd.exe"), *FString::Printf(TEXT("/c exit %d"), ExitCode), false,
			true, true, nullptr, 0, nullptr, nullptr);
		if (!Host.Process.IsValid())
		{
			return false;
		}
		FPlatformProcess::WaitForProc(Host.Process);
		Host.StartTime = Now - RanSeconds;
		Lobby.Native->bDecalHostList = true;
		Lobby.Native->bDecalHostEntry = true;
		Host.Tick(Now);
		Lobby.TickDecalHostRestart(Now);
		return !Host.IsRunning();
	}
	/** A host another start brought up during the wait for a restart. */
	static void BeginHost(UAcLobbyDomain& Lobby)
	{
		Lobby.Native->DecalHost.Process = FPlatformProcess::CreateProc(TEXT("cmd.exe"), TEXT("/c exit 0"), false, true,
			true, nullptr, 0, nullptr, nullptr);
	}
	/** What the player reads: Chat bound to the notices and the game's lines, as on a bridge. */
	static UAcChatDomain* MakeChat(UAcLobbyDomain& Lobby, bool bInWorld)
	{
		UAcBridgeSubsystem* Subsystem = NewObject<UAcBridgeSubsystem>();
		UAcUiModel* Model = NewObject<UAcUiModel>(Subsystem);
		UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>(Subsystem);
		UAcChatDomain* Chat = NewObject<UAcChatDomain>(Subsystem);
		Subsystem->Domains = {Model, Notifications, Chat};
		Chat->BindUiModel(Model);
		Chat->BindNotifications(Notifications);
		Lobby.Subsystem = Subsystem;
		Lobby.Phase = bInWorld ? EAcLobbyPhase::NativeInWorld : EAcLobbyPhase::Ready;
		return Chat;
	}
	/** A bridge whose lobby runs the native backend, for a domain that asks which one runs. */
	static UAcBridgeSubsystem* MakeNativeBridge()
	{
		UAcBridgeSubsystem* Subsystem = NewObject<UAcBridgeSubsystem>();
		UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>(Subsystem);
		Lobby->Native = MakeShared<FAcNativeLobbySession>();
		Subsystem->Domains = {Lobby};
		return Subsystem;
	}
	static bool IsRestartPending(const UAcLobbyDomain& Lobby) { return Lobby.Native->DecalRestartAt.IsSet(); }
	static void TickRestart(UAcLobbyDomain& Lobby, double Now) { Lobby.TickDecalHostRestart(Now); }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalChoiceTest, "Mattekar.Lobby.Native.DecalChoice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalChoiceTest::RunTest(const FString& Parameters)
{
	const FString Folder = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"),
		TEXT("DecalChoice-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Lobby->InitializeForTests(Folder);
	const HANDLE Stop = FAcNativeDecalChoiceTestAccess::Prepare(*Lobby);
	if (!TestTrue(TEXT("private lifecycle event"), static_cast<bool>(Stop)))
	{
		FAcNativeDecalChoiceTestAccess::Release(*Lobby);
		IFileManager::Get().DeleteDirectory(*Folder, false, true);
		return false;
	}
	TestFalse(TEXT("choice defaults off"), Lobby->IsLoadDecalChosen());
	TestTrue(TEXT("tick saves the enabled choice"), Lobby->SetLoadDecal(true) && Lobby->IsLoadDecalChosen());
	TestEqual(TEXT("tick does not stop an enabled host"), WaitForSingleObject(Stop, 0), static_cast<DWORD>(WAIT_TIMEOUT));
	TestTrue(TEXT("untick saves the disabled choice"), Lobby->SetLoadDecal(false) && !Lobby->IsLoadDecalChosen());
	TestEqual(TEXT("untick signals normal cleanup"), WaitForSingleObject(Stop, 0), static_cast<DWORD>(WAIT_OBJECT_0));
	TestTrue(TEXT("untick clears both start guards"), FAcNativeDecalChoiceTestAccess::IsFreshStartAllowed(*Lobby));
	// A new automatic host owns a fresh unsignaled event after the previous one has exited.
	ResetEvent(Stop);
	TestTrue(TEXT("retick saves the enabled choice"), Lobby->SetLoadDecal(true) && Lobby->IsLoadDecalChosen());
	TestEqual(TEXT("retick leaves a fresh host unstopped"), WaitForSingleObject(Stop, 0), static_cast<DWORD>(WAIT_TIMEOUT));
	TestTrue(TEXT("retick permits a fresh list or entry start"), FAcNativeDecalChoiceTestAccess::IsFreshStartAllowed(*Lobby));
	FAcNativeDecalChoiceTestAccess::Release(*Lobby);
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	return true;
}

// A server that removes hidden hooks leaves their state unknown: the native client may still ask for them, the retail
// bridge refuses such a request itself.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeUnknownHooksTest, "Mattekar.Lobby.Native.UnknownHouseHooks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeUnknownHooksTest::RunTest(const FString& Parameters)
{
	UAcHousingDomain* Housing = FAcUiModelTestAccess::MakeHousingDomain();
	FAcUiModelTestAccess::SetHousing(*Housing->GetModel(), true, 1, 0xA9B40105u, AC_HOUSING_HOOK_VISIBILITY_UNKNOWN, {}, {});
	FString Reason;
	TestFalse(TEXT("the retail bridge waits for the hooks"),
		Housing->CanSubmitManagement(AC_HOUSING_ACTION_SET_HOOKS_VISIBLE, true, FString(), Reason));
	TestEqual(TEXT("and says so"), Reason, FString(TEXT("Hook settings haven't arrived yet.")));
	UAcBridgeSubsystem* Bridge = FAcNativeDecalChoiceTestAccess::MakeNativeBridge();
	FAcUiModelTestAccess::SetHousingSubsystem(*Housing, *Bridge);
	TestTrue(TEXT("the native client may ask to show them"),
		Housing->CanSubmitManagement(AC_HOUSING_ACTION_SET_HOOKS_VISIBLE, true, FString(), Reason));
	FAcNativeDecalChoiceTestAccess::Release(*Bridge->GetDomain<UAcLobbyDomain>());
	return true;
}

// #9030: a plugin host that ends on its own is started again a few times, never in a loop.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalRestartTest, "Mattekar.Lobby.Native.DecalRestart",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalRestartTest::RunTest(const FString& Parameters)
{
	using FAccess = FAcNativeDecalChoiceTestAccess;
	const FString Folder = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"),
		TEXT("DecalRestart-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Lobby->InitializeForTests(Folder);
	FAccess::Prepare(*Lobby);
	TestTrue(TEXT("Load Decal is chosen"), Lobby->SetLoadDecal(true));
	constexpr int32 AccessViolation = static_cast<int32>(0xC0000005);
	double Now = 10000.0;
	TestTrue(TEXT("the host ended normally"), FAccess::EndHost(*Lobby, 0, 300.0, Now));
	TestFalse(TEXT("a normal end starts nothing"), FAccess::IsRestartPending(*Lobby));
	FAccess::EndHost(*Lobby, 11, 300.0, Now);
	TestFalse(TEXT("nor does a broken Decal installation"), FAccess::IsRestartPending(*Lobby));

	FAccess::EndHost(*Lobby, AccessViolation, 300.0, Now);
	TestTrue(TEXT("a crash after a healthy run restarts"), FAccess::IsRestartPending(*Lobby));
	FAccess::TickRestart(*Lobby, Now + 1.0);
	TestFalse(TEXT("not at once"), FAccess::IsFreshStartAllowed(*Lobby));
	FAccess::TickRestart(*Lobby, Now + FAcDecalHostRestartPolicy::DelaySeconds);
	TestTrue(TEXT("after a short wait"), FAccess::IsFreshStartAllowed(*Lobby) && !FAccess::IsRestartPending(*Lobby));

	Now += 20.0;
	FAccess::EndHost(*Lobby, AccessViolation, 10.0, Now);
	TestFalse(TEXT("a crash soon after its start does not restart"), FAccess::IsRestartPending(*Lobby));
	Now += 100.0;
	FAccess::EndHost(*Lobby, 12, 90.0, Now);
	TestTrue(TEXT("a hung host that ran for a while restarts"), FAccess::IsRestartPending(*Lobby));
	FAccess::EndHost(*Lobby, AccessViolation, 0.0, Now + 1.0);
	TestFalse(TEXT("a host started meanwhile that ends at once does not"), FAccess::IsRestartPending(*Lobby));
	Lobby->RestartDecalHost();
	FAccess::BeginHost(*Lobby);
	FAccess::TickRestart(*Lobby, Now + 1.0);
	TestFalse(TEXT("a host started meanwhile settles the restart"), FAccess::IsRestartPending(*Lobby));
	Now += 100.0;
	FAccess::EndHost(*Lobby, AccessViolation, 90.0, Now);
	TestFalse(TEXT("a third restart in ten minutes does not happen"), FAccess::IsRestartPending(*Lobby));
	Lobby->RestartDecalHost();
	TestTrue(TEXT("the player can still restart it"), FAccess::IsRestartPending(*Lobby));
	FAccess::Release(*Lobby);
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	return true;
}

// #9030: once the restarts are used up in the world, Chat keeps the notice's words; elsewhere the notice is enough.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalStoppedInChatTest, "Mattekar.Lobby.Native.DecalStoppedInChat",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalStoppedInChatTest::RunTest(const FString& Parameters)
{
	using FAccess = FAcNativeDecalChoiceTestAccess;
	const FString Folder = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"),
		TEXT("DecalStopped-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Lobby->InitializeForTests(Folder);
	FAccess::Prepare(*Lobby);
	TestTrue(TEXT("Load Decal is chosen"), Lobby->SetLoadDecal(true));
	const auto SystemLines = [](const UAcChatDomain& Chat)
	{
		TArray<FString> Lines;
		for (const FAcChatLogLine& Line : Chat.GetChatLog().GetLines())
		{
			if (Line.Kind == EAcChatKind::System)
			{
				Lines.Add(Line.Line);
			}
		}
		return Lines;
	};
	const UAcChatDomain* Chat = FAccess::MakeChat(*Lobby, true);
	FAccess::EndHost(*Lobby, 1, 300.0, 10000.0);
	TestEqual(TEXT("a restart says nothing in chat"), SystemLines(*Chat).Num(), 0);
	FAccess::EndHost(*Lobby, 1, 5.0, 10010.0);
	const TArray<FString> Stopped = SystemLines(*Chat);
	TestTrue(TEXT("giving up in the world says how to go on, once"), Stopped.Num() == 1
		&& Stopped[0] == TEXT("Decal plugins stopped unexpectedly. Type /decal restart to start them again."));
	Chat = FAccess::MakeChat(*Lobby, false);
	FAccess::EndHost(*Lobby, 1, 5.0, 10020.0);
	TestEqual(TEXT("giving up at the character list says nothing in chat"), SystemLines(*Chat).Num(), 0);
	FAccess::Release(*Lobby);
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLoginLobbyOptionsScenarioTest, "Mattekar.Lobby.Scenario.OptionsBeforeEntry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLoginLobbyOptionsScenarioTest::RunTest(const FString&)
{
	const FString Folder = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"),
		TEXT("LobbyScenario-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	FHudLayoutTestViewport Viewport;
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Lobby->InitializeForTests(Folder);
	const HANDLE Stop = FAcNativeDecalChoiceTestAccess::Prepare(*Lobby);
	Lobby->Native->SessionEpoch = 1;
	Lobby->Native->Update.Phase = EAcNativeSessionPhase::CharacterList;
	Lobby->Native->Update.AllowedCharacters = 20;
	Lobby->Native->Update.Characters.Add({0x50000456, TEXT("Bea"), 0, false});
	Lobby->bDecalInstalled = true;
	Lobby->bDecalHostInstalled = true;
	UAcPreWorldDomain* PreWorld = FAcUiModelTestAccess::MakePreWorldDomain();
	PreWorld->Lobby = Lobby;
	PreWorld->NativeRevision = 1;
	PreWorld->ApplyNativeRoster(Lobby->Native->Update, 0x50000456);
	AcPreWorldScreenTests::ExpectNoPlayerFocus(*this);
	UAcPreWorldScreen* Screen = AcPreWorldScreenTests::MakeScreen(*this, Viewport);
	ON_SCOPE_EXIT
	{
		if (Screen)
		{
			Screen->RemoveFromParent();
		}
		Lobby->Native.Reset();
		IFileManager::Get().DeleteDirectory(*Folder, false, true);
	};
	if (!Screen)
	{
		return false;
	}
	Screen->SetPreWorldDomain(PreWorld);
	UAcUiCheckBox* Check = AcPreWorldScreenTests::Find<UAcUiCheckBox>(*Screen, TEXT("PreWorldLoadDecal"));
	if (!TestNotNull(TEXT("the roster has its actual Load Decal control"), Check))
	{
		return false;
	}
	TestTrue(TEXT("native with Decal installed offers the checkbox"), Check->IsVisible());
	TestFalse(TEXT("a fresh lobby starts unticked"), Check->IsChecked());
	if (!TestTrue(TEXT("isolated host cleanup signal exists"), static_cast<bool>(Stop)))
	{
		return false;
	}
	for (const bool bWanted : {true, false, true, false, true})
	{
		// Exercise the control's normal change delegate through PreWorld -> Lobby, not SetLoadDecal directly.
		Check->SetIsChecked(bWanted);
		Check->OnCheckStateChanged.Broadcast(bWanted);
		TestEqual(TEXT("the choice seen at entry is the current checkbox value"), Lobby->IsLoadDecalChosen(), bWanted);
		TestEqual(TEXT("the roster reads the same saved choice"), PreWorld->IsLoadDecalChosen(), bWanted);
		TestEqual(TEXT("unticking signals the running host to stop before entry"), WaitForSingleObject(Stop, 0),
			static_cast<DWORD>(bWanted ? WAIT_TIMEOUT : WAIT_OBJECT_0));
		TestEqual(TEXT("the already-created avatar stays selected"), PreWorld->GetModel()->GetSelectedGid(), int64{0x50000456});
		ResetEvent(Stop);
	}
	UAcLobbyDomain* Reloaded = NewObject<UAcLobbyDomain>();
	Reloaded->InitializeForTests(Folder);
	TestTrue(TEXT("a later entry reloads the final non-default ticked choice"), Reloaded->IsLoadDecalChosen());
	return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLobbyGameplayCaptureTest, "Mattekar.Lobby.Domain.NativeGameplayCapture",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLobbyGameplayCaptureTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Fixture(UGameViewportClient::StaticClass(), EWorldType::Game);
	UGameViewportClient& Viewport = *Fixture.World->GetGameViewport();
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>(Fixture.World);
	Lobby->Subsystem = Fixture.World->GetSubsystem<UAcBridgeSubsystem>();
	if (!TestNotNull(TEXT("the test world owns an input subsystem"), Lobby->Subsystem.Get()))
	{
		return false;
	}
	UAcBridgeInput* Input = Lobby->Subsystem->GetInputSource();
	if (!TestNotNull(TEXT("the modal can block the world input"), Input))
	{
		return false;
	}
	FAcInputBindingSet Bindings;
	Bindings.ResetToDefaults();
	Input->ApplyCommittedBindings(Bindings);
	Lobby->Native = MakeShared<FAcNativeLobbySession>();
	Lobby->Phase = EAcLobbyPhase::Idle;
	Lobby->bDirectoryRequested = true;
	Viewport.SetMouseCaptureMode(EMouseCaptureMode::CaptureDuringRightMouseDown);

	Lobby->TickDomain(FAcFrameContextV2{}, 0.0f);
	TestTrue(TEXT("the native lobby presents its screen"), Lobby->IsScreenPresent());
	TestTrue(TEXT("the lobby uses an uncaptured pointer"), Viewport.GetMouseCaptureMode() == EMouseCaptureMode::NoCapture);

	Lobby->Phase = EAcLobbyPhase::Ready;
	Lobby->TickDomain(FAcFrameContextV2{}, 0.0f);
	TestFalse(TEXT("the roster replaces the lobby screen"), Lobby->IsScreenPresent());
	TestTrue(TEXT("the roster keeps the uncaptured pointer"), Viewport.GetMouseCaptureMode() == EMouseCaptureMode::NoCapture);

	Lobby->Phase = EAcLobbyPhase::NativeInWorld;
	Lobby->TickDomain(FAcFrameContextV2{}, 0.0f);
	TestTrue(TEXT("entering the world restores right-button capture without a binding rebuild"),
		Viewport.GetMouseCaptureMode() == EMouseCaptureMode::CaptureDuringRightMouseDown);

	Lobby->Phase = EAcLobbyPhase::Idle;
	Lobby->TickDomain(FAcFrameContextV2{}, 0.0f);
	Input->SetModalInputBlocked(true);
	Viewport.SetIgnoreInput(true);
	Lobby->Phase = EAcLobbyPhase::Ready;
	Lobby->TickDomain(FAcFrameContextV2{}, 0.0f);
	TestFalse(TEXT("the lobby still hands off to the roster under the modal"), Lobby->IsScreenPresent());
	TestTrue(TEXT("the modal keeps capture disabled at the roster"),
		Viewport.IgnoreInput() && Viewport.GetMouseCaptureMode() == EMouseCaptureMode::NoCapture);

	Lobby->Phase = EAcLobbyPhase::NativeInWorld;
	Lobby->TickDomain(FAcFrameContextV2{}, 0.0f);
	TestTrue(TEXT("the world handoff leaves the open modal in control"),
		Viewport.IgnoreInput() && Viewport.GetMouseCaptureMode() == EMouseCaptureMode::NoCapture);

	Input->SetReviewInputBlocked(true);
	Input->SetModalInputBlocked(false);
	Lobby->TickDomain(FAcFrameContextV2{}, 0.0f);
	TestTrue(TEXT("closing Settings leaves an active editor tool in control"),
		Viewport.IgnoreInput() && Viewport.GetMouseCaptureMode() == EMouseCaptureMode::NoCapture);

	Input->SetReviewInputBlocked(false);
	Lobby->TickDomain(FAcFrameContextV2{}, 0.0f);
	TestTrue(TEXT("after the last input owner releases it, gameplay captures on right-button down"),
		!Viewport.IgnoreInput() && Viewport.GetMouseCaptureMode() == EMouseCaptureMode::CaptureDuringRightMouseDown);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLogoutWorldSourceSyncTest, "Mattekar.Lobby.Native.LogoutWorldSourceSync",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeLogoutWorldSourceSyncTest::RunTest(const FString&)
{
	struct FScopedNativeBackend
	{
		FScopedNativeBackend()
		{
			if (Variable)
			{
				SavedValue = Variable->GetString();
				SavedFlags = Variable->GetFlags();
				Variable->Set(1, ECVF_SetByConsole);
			}
		}

		~FScopedNativeBackend()
		{
			if (!Variable)
			{
				return;
			}
			// Drop the console layer unless the console owned it before, matching FAcRetailBackendTestScope.
			if ((SavedFlags & ECVF_SetByMask) == ECVF_SetByConsole)
			{
				Variable->Set(*SavedValue, ECVF_SetByConsole);
			}
			else
			{
				Variable->Unset(ECVF_SetByConsole);
			}
		}

		FScopedNativeBackend(const FScopedNativeBackend&) = delete;
		FScopedNativeBackend& operator=(const FScopedNativeBackend&) = delete;

	private:
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.NativeBackend"));
		FString SavedValue;
		EConsoleVariableFlags SavedFlags = ECVF_Default;
	};
	const FScopedNativeBackend NativeBackendScope;
	UWorld::InitializationValues Initialization;
	Initialization.InitializeScenes(false).AllowAudioPlayback(false).RequiresHitProxies(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false)
		.SetTransactional(false).CreateFXSystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr,
		true, ERHIFeatureLevel::Num, &Initialization);
	if (!TestNotNull(TEXT("native test world creates"), World))
	{
		return false;
	}
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	UAcBridgeSubsystem* Subsystem = World->GetSubsystem<UAcBridgeSubsystem>();
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	UAcTeleportGate* Gate = Subsystem ? Subsystem->GetDomain<UAcTeleportGate>() : nullptr;
	FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	ON_SCOPE_EXIT
	{
		if (Lobby)
		{
			Lobby->TeardownScreen();
			Lobby->Native.Reset();
		}
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	if (!TestNotNull(TEXT("test world owns lobby"), Lobby) || !TestNotNull(TEXT("test world owns teleport gate"), Gate)
		|| !TestNotNull(TEXT("test world owns reader"), Reader)
		|| !TestTrue(TEXT("test world runs native reader"), Reader->IsNative()))
	{
		return false;
	}
	Lobby->bDirectoryRequested = true;
	// An empty account fails BuildAuth on the worker immediately without sending packets, producing a real
	// out-of-world revision that TryReadFrame must sync into Lobby when RefreshNativeFrame clears NativeEpoch.
	FString EmptyPassword;
	Lobby->Native->Session = FAcNativeSession::Start(TEXT("127.0.0.1"), 9, TEXT(""), EmptyPassword, FString(), false);
	if (!TestTrue(TEXT("worker session starts for sync test"), Lobby->Native->Session.IsValid()))
	{
		return false;
	}
	const double WaitDeadline = FPlatformTime::Seconds() + 2.0;
	while (!Lobby->Native->Session->IsFinished() && FPlatformTime::Seconds() < WaitDeadline)
	{
		FPlatformProcess::Sleep(0.005f);
	}
	TestTrue(TEXT("worker finished before TryReadFrame"), Lobby->Native->Session->IsFinished());
	Lobby->Phase = EAcLobbyPhase::NativeInWorld;
	Lobby->Native->SessionEpoch = 2;
	Lobby->Native->Update.Phase = EAcNativeSessionPhase::InWorld;
	Lobby->Native->Update.Revision = 0;
	Reader->NativeEpoch = 2;
	TestTrue(TEXT("reader starts connected before the native world source clears"), Reader->IsConnected());
	AcBridgeFrame* Frame = reinterpret_cast<AcBridgeFrame*>(Subsystem->FrameBuffer.GetData());
	double ReadMs = 0.0;
	TestTrue(TEXT("TryReadFrame reads the cleared native frame"), Subsystem->TryReadFrame(Frame, false, ReadMs));
	TestEqual(TEXT("cleared native frame is out of world"), Frame->header.flags & AC_FRAME_IN_WORLD, 0u);
	TestFalse(TEXT("reader disconnects when the native world source clears"), Reader->IsConnected());
	TestEqual(TEXT("TryReadFrame syncs lobby out of NativeInWorld before out-of-world dispatch"),
		Lobby->GetPhase(), EAcLobbyPhase::Idle);

	// The old screens: the new ones wait for the character's scene before the hold ends (AcTeleportGateWorldExitTests).
	FAcConsoleVariableOverride Screens;
	ON_SCOPE_EXIT { Screens.Restore(); };
	Screens.Apply(TEXT("ac.CharacterScreens"), TEXT("0"));
	// Once Lobby has synced to ReturningToCharacterList after the native world source cleared,
	// UAcTeleportGate::OnBridgeLost preserves the world-exit hold instead of taking bridge-lost teardown.
	FString EmptyPasswordAgain;
	Lobby->Native->Session = FAcNativeSession::Start(TEXT("127.0.0.1"), 9, TEXT(""), EmptyPasswordAgain, FString(), false);
	Lobby->Phase = EAcLobbyPhase::Ready;
	Lobby->Native->Update.Phase = EAcNativeSessionPhase::ReturningToCharacterList;
	const double CutTime = FPlatformTime::Seconds();
	Gate->ResetState();
	Gate->bHolding = true;
	Gate->bWorldExitHold = true;
	Gate->bObservedWorldSession = true;
	Gate->bWorldExitPortalPhase = true;
	Gate->WorldExitPortalStartSeconds = CutTime;
	Gate->bPortalActive = true;
	Gate->OnBridgeLost();
	TestTrue(TEXT("OnBridgeLost keeps the world-exit hold while returning to the roster"),
		Gate->IsHolding() && Gate->bWorldExitHold && Gate->bWorldExitConfirmed);
	TestTrue(TEXT("OnBridgeLost keeps pre-world presentation gated until reveal finishes"),
		Gate->IsPreWorldPresentationPending());
	TestTrue(TEXT("AdvanceWorldExitVisual completes on the normal visual path"),
		Gate->AdvanceWorldExitVisual(nullptr, CutTime + 2.0));
	TestFalse(TEXT("hold ends after logout visual completes"), Gate->IsHolding());
	TestTrue(TEXT("final portal frame survives until next tick"), Gate->bPortalActive);
	Gate->OnBridgeLost();
	TestTrue(TEXT("subsequent OnBridgeLost retains the completed portal frame"), Gate->bPortalActive);

	// #10667: the world let go of behind the tunnel has had its OnBridgeLost, and then the session ends in the lobby.
	const auto BeginLogout = [Gate, Lobby, CutTime](EAcLobbyPhase Phase, EAcNativeSessionPhase SessionPhase)
	{
		Gate->ResetState();
		Gate->bHolding = Gate->bWorldExitHold = Gate->bWorldExitPortalPhase = true;
		Gate->bObservedWorldSession = Gate->bPortalActive = Gate->bReadySent = true;
		Gate->NativeWorldExitEpoch = 1;
		Gate->WorldExitPortalStartSeconds = CutTime;
		Lobby->Phase = Phase;
		Lobby->Native->Update.Phase = SessionPhase;
	};
	FAcFrameContextV2 OutOfWorld{};
	OutOfWorld.World = World;
	BeginLogout(EAcLobbyPhase::NativeInWorld, EAcNativeSessionPhase::InWorld);
	TestFalse(TEXT("the tunnel runs on while the server has not confirmed"), Gate->ReleaseAbandonedWorldExit(OutOfWorld));
	BeginLogout(EAcLobbyPhase::Ready, EAcNativeSessionPhase::ReturningToCharacterList);
	TestFalse(TEXT("and on the way to the character list"), Gate->ReleaseAbandonedWorldExit(OutOfWorld));
	TestTrue(TEXT("with its hold"), Gate->IsHolding() && Gate->bPortalActive);
	// A timeout, a lost connection and a boot all leave the lobby closing, then idle.
	for (const EAcLobbyPhase Phase : {EAcLobbyPhase::ClientEnding, EAcLobbyPhase::Idle})
	{
		BeginLogout(Phase, EAcNativeSessionPhase::Failed);
		TestTrue(TEXT("a session that ends in the lobby takes the tunnel with it"), Gate->ReleaseAbandonedWorldExit(OutOfWorld));
		TestFalse(TEXT("its hold"), Gate->IsHolding() || Gate->bPortalActive);
		TestFalse(TEXT("and its wait for the character list"), Gate->IsPreWorldPresentationPending());
	}
	Lobby->Phase = EAcLobbyPhase::Ready;
	Lobby->Native->Update.Phase = EAcNativeSessionPhase::ReturningToCharacterList;

	// The world left goes a slice at a time while the list that fills the screen, or the next character's entry, is over it,
	// and at once as soon as nothing is (#9567).
	UAcWorldStreamer* Streamer = Subsystem->GetDomain<UAcWorldStreamer>();
	if (!TestNotNull(TEXT("test world owns the world streamer"), Streamer))
	{
		return false;
	}
	TestFalse(TEXT("nothing stands yet"), Streamer->HasWorldStanding());
	Streamer->State().TerrainActors.Add(0xA9B4FFFFu, World->SpawnActor<AActor>());
	TestTrue(TEXT("the world left stands before its first slice, with no portal space holding"), Streamer->HasWorldStanding() && !Gate->IsHolding());
	Streamer->OnBridgeLost();
	TestTrue(TEXT("and while it goes"), Streamer->HasWorldStanding());
	Streamer->FlushRetirement();
	TestFalse(TEXT("until the last of it is gone"), Streamer->HasWorldStanding());
	const auto Depart = [Streamer, World]
	{
		AActor* Actor = World->SpawnActor<AActor>();
		USceneComponent* Root = NewObject<USceneComponent>(Actor);
		Actor->SetRootComponent(Root);
		Root->RegisterComponent();
		Streamer->RetireDepartedActor(*Actor);
		return Root;
	};
	for (const EAcNativeSessionPhase Phase : {EAcNativeSessionPhase::CharacterList, EAcNativeSessionPhase::Entering})
	{
		Lobby->Native->Update.Phase = Phase;
		USceneComponent* Left = Depart();
		Gate->ClearDeparturesOnceVisible();
		TestTrue(TEXT("behind the list and the next entry, what is left waits for its slice"), Left->IsRegistered());
		Streamer->DrainRetirement(false);
		TestFalse(TEXT("which takes it"), Left->IsRegistered());
	}
	USceneComponent* Exposed = Depart();
	Lobby->Native->Update.Phase = EAcNativeSessionPhase::Failed;
	Gate->ClearDeparturesOnceVisible();
	TestFalse(TEXT("a session lost meanwhile leaves nothing standing"), Exposed->IsRegistered());
	Screens.Restore();
	Screens.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	Lobby->Native->Update.Phase = EAcNativeSessionPhase::CharacterList;
	TestFalse(TEXT("the list built around the character shows its scene, so there nothing may be left"), Gate->HidesWorldLeft());

	// The character's scene goes in the first frame in the world, before its first landblocks: those must find the tier they are
	// drawn with, not the Off tier's pipelines to compile (#9793).
	UAcAssetLibrary* Assets = Subsystem->GetDomain<UAcAssetLibrary>();
	UAcSurfaceResponseDomain* Surface = Subsystem->GetDomain<UAcSurfaceResponseDomain>();
	if (!TestNotNull(TEXT("test world owns the asset library"), Assets) || !TestNotNull(TEXT("and the surface domain"), Surface))
	{
		return false;
	}
	if (!TestTrue(TEXT("whose ground tiers are loaded"), Assets->IsSurfaceShaderTierReady())) { return false; }
	for (const EAcNativeSessionPhase Phase : {EAcNativeSessionPhase::Entering, EAcNativeSessionPhase::InWorld})
	{
		Lobby->Native->Update.Phase = Phase;
		Assets->SetSurfaceShaderTier(2);
		Surface->OnBridgeLost();
		TestEqual(TEXT("the scene let go on the way into the world leaves the tier"), static_cast<int32>(Assets->GetSurfaceShaderTier()), 2);
	}
	Lobby->Native->Update.Phase = EAcNativeSessionPhase::Failed;
	Surface->OnBridgeLost();
	TestEqual(TEXT("a session lost drops it"), static_cast<int32>(Assets->GetSurfaceShaderTier()), 0);
	Streamer->FlushRetirement();
	Gate->DespawnPortal();
	Gate->ResetState();
	return true;
}
#endif
