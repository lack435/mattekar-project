#include "AcLegacyViewDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcCameraDomain.h"
#include "AcInventoryDomain.h"
#include "AcInventoryWidget.h"
#include "AcPreWorldDomain.h"
#include "Misc/App.h"
#if WITH_EDITOR
#include "Tests/AutomationEditorCommon.h"
#endif
#include "AcTeleportGate.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// #6113: the owner has hit Original View not appearing on G and a first Original View frame pitched away from the
// rest. This soak plays its own native PIE session (the active profile's character on the local server), then
// switches views the way G does, 50 times while the player walks forward on a held W, then through two teleport
// holds. Each switch must arrive, keep the camera's pitch steady over its first frames, leave the key set of the view
// it shows, keep the walk, and leave the inventory window in the view's mode. It needs the live stack, so a headless
// run (the headless suite) skips it; run it from an editor that renders.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewSwitchSoakTest, "Mattekar.Live.OriginalView.SwitchSoak",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace AcOriginalViewSwitchSoak
{
	constexpr int32 WalkSwitches = 50;
	constexpr int32 SwitchFrameLimit = 300;     // a switch that has not shown in this many frames did not appear
	constexpr int32 PitchFrames = 4;            // the switch frame and the frames after it share one pitch
	constexpr int32 SettleFrames = 6;           // frames after the pitch check before the next switch
	constexpr double PitchToleranceDegrees = 1.5;
	constexpr double TeleportStartSeconds = 15.0;
	constexpr double TeleportHoldSeconds = 60.0;
	constexpr int32 HoldToggleFrames = 15;      // a toggle this often while the hold lasts
	constexpr double MinHoldSecondsForShow = 2.0; // a hold this long has time for an entry to show in it (#7449)
	constexpr double LoginSeconds = 180.0;

	enum class EPhase : uint8
	{
		Settle,
		Walk,
		Switch,
		Pitch,
		AfterSwitch,
		StopWalk,
		TeleportSend,
		TeleportWait,
		TeleportHold,
		TeleportArrive,
		Done,
	};

	struct FState
	{
		TWeakObjectPtr<UWorld> World;
		TWeakObjectPtr<UAcBridgeSubsystem> Bridge;
		EPhase Phase = EPhase::Settle;
		int32 Frames = 0;
		int32 Switches = 0;
		bool bTargetOriginal = false;
		double FirstPitch = 0.0;
		int32 PitchSamples = 0;
		FVector WalkStart{FVector::ZeroVector};
		int32 Teleports = 0;
		int32 HoldToggles = 0;
		bool bOriginalInHold = false;
		double HoldSeconds = 0.0;
		double PhaseStartSeconds = 0.0;
		bool bLoginSent = false;
		bool bFailed = false;
	};

	UWorld* FindLivePlayWorld()
	{
		if (!GEngine)
		{
			return nullptr;
		}
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* Candidate = Context.World();
			if ((Context.WorldType == EWorldType::PIE || Context.WorldType == EWorldType::Game) && Candidate &&
				Candidate->GetSubsystem<UAcBridgeSubsystem>())
			{
				return Candidate;
			}
		}
		return nullptr;
	}

	void SendKey(APlayerController& Controller, const FKey& Key, EInputEvent Event)
	{
		const FInputDeviceId Device = IPlatformInputDeviceMapper::Get().GetDefaultInputDevice();
		Controller.InputKey(FInputKeyEventArgs(nullptr, Device, Key, Event, FPlatformTime::Cycles64()));
	}

	/** The G key's request: enter from a settled Remastered view, otherwise leave (a pending entry is cancelled). */
	bool PressToggle(UAcLegacyViewDomain& Legacy)
	{
		const double Now = FPlatformTime::Seconds();
		if (Legacy.GetMode() == EAcLegacyViewMode::Remastered && !Legacy.IsEmulationEntryPending())
		{
			return Legacy.RequestEnter(Now);
		}
		Legacy.RequestExit(TEXT("toggle"), Now);
		return true;
	}

	double CameraPitch(const UAcCameraDomain& Camera)
	{
		const AActor* Actor = Camera.GetCameraActor();
		return Actor ? Actor->GetActorRotation().Pitch : 0.0;
	}

	FVector CameraLocation(const UAcCameraDomain& Camera)
	{
		const AActor* Actor = Camera.GetCameraActor();
		return Actor ? Actor->GetActorLocation() : FVector{FVector::ZeroVector};
	}
}

bool FAcOriginalViewSwitchSoakTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcOriginalViewSwitchSoak;
#if WITH_EDITOR
	// The automation controller ends any play session a test run starts under, so the soak plays its own: a native
	// login of the active profile's character against the local server. A headless (-nullrhi) run skips it.
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("The switch soak plays a live native session and is skipped in a headless run."));
		return true;
	}
	const TSharedRef<FState> State = MakeShared<FState>();
	ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
	AddCommand(new FFunctionLatentCommand([this, State]() -> bool
	{
		// Log in and enter the world, until Original View could be entered warm from Remastered.
		UWorld* World = FindLivePlayWorld();
		UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		const double Elapsed = FPlatformTime::Seconds() - State->PhaseStartSeconds;
		if (State->PhaseStartSeconds == 0.0)
		{
			State->PhaseStartSeconds = FPlatformTime::Seconds();
		}
		else if (Elapsed > LoginSeconds)
		{
			AddError(TEXT("The session never reached the world: is the local server up and a profile active?"));
			State->bFailed = true;
			return true;
		}
		if (!Bridge)
		{
			return false;
		}
		const UAcLegacyViewDomain* Legacy = Bridge->GetDomain<UAcLegacyViewDomain>();
		if (Legacy && Legacy->ShouldWarmEntryPose())
		{
			State->World = World;
			State->Bridge = Bridge;
			State->Frames = 0;
			State->PhaseStartSeconds = FPlatformTime::Seconds();
			return true;
		}
		if (!State->bLoginSent)
		{
			GEngine->Exec(World, TEXT("ac.Native.Login"));
			State->bLoginSent = true;
		}
		else if (UAcPreWorldDomain* PreWorld = Bridge->GetDomain<UAcPreWorldDomain>(); PreWorld &&
			++State->Frames % 30 == 0)
		{
			PreWorld->RequestEnter();
		}
		return false;
	}));

	AddCommand(new FFunctionLatentCommand([this, State]() -> bool
	{
		if (State->bFailed)
		{
			return true;
		}
		UAcBridgeSubsystem* Bridge = State->Bridge.Get();
		UWorld* World = State->World.Get();
		UAcLegacyViewDomain* Legacy = Bridge ? Bridge->GetDomain<UAcLegacyViewDomain>() : nullptr;
		UAcCameraDomain* Camera = Bridge ? Bridge->GetDomain<UAcCameraDomain>() : nullptr;
		UAcBridgeInput* Input = Bridge ? Bridge->GetInputSource() : nullptr;
		const UAcTeleportGate* Gate = Bridge ? Bridge->GetDomain<UAcTeleportGate>() : nullptr;
		const UAcInventoryDomain* Inventory = Bridge ? Bridge->GetDomain<UAcInventoryDomain>() : nullptr;
		APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
		if (!Legacy || !Camera || !Input || !Gate || !Controller)
		{
			AddError(TEXT("The play session ended during the soak"));
			return true;
		}
		const bool bOriginal = Legacy->GetMode() == EAcLegacyViewMode::Original;
		const double Elapsed = FPlatformTime::Seconds() - State->PhaseStartSeconds;
		const auto Enter = [&State](EPhase Next)
		{
			State->Phase = Next;
			State->Frames = 0;
			State->PhaseStartSeconds = FPlatformTime::Seconds();
		};
		// After a switch has shown: one key set per view, and the inventory window styled for it.
		const auto CheckSettledView = [this, Legacy, Input, Inventory](const TCHAR* When)
		{
			const bool bShown = Legacy->GetMode() == EAcLegacyViewMode::Original;
			TestEqual(FString::Printf(TEXT("%s: Original View's keys are live exactly in Original View"), When),
				Input->AreOriginalViewBindingsActive(), bShown);
			const UAcInventoryWidget* Widget = Inventory ? Inventory->GetInventoryWidget() : nullptr;
			if (TestNotNull(FString::Printf(TEXT("%s: the inventory window exists"), When), Widget))
			{
				TestEqual(FString::Printf(TEXT("%s: the inventory window is in the view's mode"), When),
					Widget->IsRetailWindowMode(), bShown);
			}
		};
		++State->Frames;

		switch (State->Phase)
		{
		case EPhase::Settle:
			// Start from a settled Remastered view with a warm entry pose.
			if (bOriginal && State->Frames == 1)
			{
				Legacy->RequestExit(TEXT("soak_start"));
			}
			if (!bOriginal && !Legacy->IsEmulationEntryPending() && Legacy->ShouldWarmEntryPose() && State->Frames > 10)
			{
				// The editor runs in the background, and held input is dropped while the app is
				// unfocused; the diagnostic override lets the injected key hold as a player's would.
				Input->SetDiagnosticPlatformFocusOverride(true);
				SendKey(*Controller, EKeys::W, IE_Pressed);
				State->WalkStart = CameraLocation(*Camera);
				Enter(EPhase::Walk);
			}
			else if (State->Frames > SwitchFrameLimit)
			{
				AddError(TEXT("The session never settled in world in Remastered with a warm entry pose"));
				return true;
			}
			return false;

		case EPhase::Walk:
			if (State->Frames < 20)
			{
				return false;
			}
			if (!TestTrue(TEXT("held W walks forward"), (Input->GetHeldButtonMaskForDiagnostics() & AC_IN_FORWARD) != 0))
			{
				SendKey(*Controller, EKeys::W, IE_Released);
				return true;
			}
			[[fallthrough]];

		case EPhase::AfterSwitch:
			if (State->Phase == EPhase::AfterSwitch && State->Frames < SettleFrames)
			{
				return false;
			}
			if (State->Phase == EPhase::AfterSwitch)
			{
				CheckSettledView(*FString::Printf(TEXT("switch %d"), State->Switches));
				TestTrue(FString::Printf(TEXT("switch %d: the walk goes on through the switch"), State->Switches),
					(Input->GetHeldButtonMaskForDiagnostics() & AC_IN_FORWARD) != 0);
			}
			if (State->Switches >= WalkSwitches)
			{
				Enter(EPhase::StopWalk);
				return false;
			}
			State->bTargetOriginal = !bOriginal;
			TestTrue(FString::Printf(TEXT("switch %d is accepted"), State->Switches + 1), PressToggle(*Legacy));
			++State->Switches;
			Enter(EPhase::Switch);
			return false;

		case EPhase::Switch:
			if (bOriginal == State->bTargetOriginal && !Legacy->IsEmulationEntryPending())
			{
				State->FirstPitch = CameraPitch(*Camera);
				State->PitchSamples = 1;
				Enter(EPhase::Pitch);
			}
			else if (State->Frames > SwitchFrameLimit)
			{
				AddError(FString::Printf(TEXT("switch %d to %s never appeared"), State->Switches,
					State->bTargetOriginal ? TEXT("Original View") : TEXT("Remastered")));
				SendKey(*Controller, EKeys::W, IE_Released);
				return true;
			}
			return false;

		case EPhase::Pitch:
			if (State->PitchSamples < PitchFrames)
			{
				const double Pitch = CameraPitch(*Camera);
				TestTrue(FString::Printf(TEXT("switch %d: frame %d keeps the switch frame's pitch (%.2f vs %.2f)"),
					State->Switches, State->PitchSamples + 1, Pitch, State->FirstPitch),
					FMath::Abs(FRotator::NormalizeAxis(Pitch - State->FirstPitch)) <= PitchToleranceDegrees);
				++State->PitchSamples;
				return false;
			}
			Enter(EPhase::AfterSwitch);
			return false;

		case EPhase::StopWalk:
			TestTrue(TEXT("the player walked during the soak"),
				FVector::Dist(CameraLocation(*Camera), State->WalkStart) > 100.0);
			AddInfo(FString::Printf(TEXT("%d switches mid-walk over %.0f cm"), State->Switches,
				FVector::Dist(CameraLocation(*Camera), State->WalkStart)));
			SendKey(*Controller, EKeys::W, IE_Released);
			Enter(EPhase::TeleportSend);
			return false;

		case EPhase::TeleportSend:
			if (State->Frames < 10)
			{
				return false;
			}
			// Two hops so the soak ends where it started (Shoushi when run from there).
			GEngine->Exec(World, State->Teleports == 0
				? TEXT("ac.Native.Say @telepoi Holtburg") : TEXT("ac.Native.Say @telepoi Shoushi"));
			State->HoldToggles = 0;
			State->bOriginalInHold = false;
			Enter(EPhase::TeleportWait);
			return false;

		case EPhase::TeleportWait:
			if (Gate->IsHolding())
			{
				Enter(EPhase::TeleportHold);
			}
			else if (Elapsed > TeleportStartSeconds)
			{
				AddError(FString::Printf(TEXT("teleport %d never held presentation, so no switch was made in a hold"),
					State->Teleports + 1));
				return true;
			}
			return false;

		case EPhase::TeleportHold:
			if (Gate->IsHolding())
			{
				// #7449: Original View shows in portal space, not only after the arrival.
				State->bOriginalInHold = State->bOriginalInHold || bOriginal;
				// The first held frame switches too, so even a short hold takes one.
				if ((State->Frames - 1) % HoldToggleFrames == 0 && PressToggle(*Legacy))
				{
					++State->HoldToggles;
				}
				if (Elapsed > TeleportHoldSeconds)
				{
					AddError(TEXT("The teleport hold never ended"));
					return true;
				}
				return false;
			}
			State->HoldSeconds = Elapsed;
			Enter(EPhase::TeleportArrive);
			return false;

		case EPhase::TeleportArrive:
			// Whatever the toggles in the hold left, the view settles: a pending entry shows, and one G more switches.
			if (Legacy->IsEmulationEntryPending())
			{
				if (State->Frames > SwitchFrameLimit)
				{
					AddError(FString::Printf(TEXT("teleport %d: the entry requested in the hold never appeared"),
						State->Teleports + 1));
					return true;
				}
				return false;
			}
			if (State->Frames < SettleFrames)
			{
				return false;
			}
			TestTrue(FString::Printf(TEXT("teleport %d: a switch was accepted in its hold"), State->Teleports + 1),
				State->HoldToggles > 0);
			if (State->HoldSeconds >= MinHoldSecondsForShow)
			{
				TestTrue(FString::Printf(TEXT("teleport %d: Original View showed in portal space (%.1f s hold)"),
					State->Teleports + 1, State->HoldSeconds), State->bOriginalInHold);
			}
			CheckSettledView(*FString::Printf(TEXT("teleport %d (%d toggles in the hold)"), State->Teleports + 1,
				State->HoldToggles));
			AddInfo(FString::Printf(TEXT("teleport %d settled after %d switches in its hold"), State->Teleports + 1,
				State->HoldToggles));
			++State->Teleports;
			if (State->Teleports < 2)
			{
				Enter(EPhase::TeleportSend);
				return false;
			}
			if (bOriginal)
			{
				Legacy->RequestExit(TEXT("soak_end"));
			}
			Enter(EPhase::Done);
			return false;

		case EPhase::Done:
			return true;
		}
		return true;
	}));
	AddCommand(new FFunctionLatentCommand([State]() -> bool
	{
		if (UAcBridgeSubsystem* Bridge = State->Bridge.Get())
		{
			if (UAcBridgeInput* Input = Bridge->GetInputSource())
			{
				Input->SetDiagnosticPlatformFocusOverride(false);
			}
		}
		return true;
	}));
	ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
#else
	AddInfo(TEXT("The switch soak plays a session in the editor and is skipped here."));
#endif
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
