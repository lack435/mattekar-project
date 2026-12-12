#include "AcLobbyDomain.h"
#include "AcLobbyNativeSession.h"

#include "AcBridgeSubsystem.h"
#include "AcLocalSettingsScope.h"
#include "AcLobbyStore.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcBridgeInput.h"
#include "AcBridgeReader.h"
#include "AcFrameContext.h"
#include "AcHudLayoutTestViewport.h"
#include "AcPreWorldScreenTestFixture.h"
#include "AcTeleportGate.h"
#include "Kit/AcUiCheckBox.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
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
	Gate->DespawnPortal();
	Gate->ResetState();
	return true;
}
#endif
