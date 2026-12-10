#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputTestAccess.h"
#include "AcHudLayoutTestViewport.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/StrongObjectPtr.h"

// #7462: a new character entered the world and no world click selected anything. World entry (and focus regain) arms
// the physical-release gate from the keys PlayerInput holds, and while a gated key reads down every world click and
// key is held back. A key down as the window lost focus (the Alt of an Alt+Tab) is released in another window, so
// PlayerInput kept it down and the gate never opened. The gate must follow the key's real state.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputStaleKeyReleaseGateTest,
	"Mattekar.Input.ReleaseGateIgnoresStaleHeldKey",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputStaleKeyReleaseGateTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using Access = FAcBridgeInputTestAccess;
	FHudLayoutTestViewport Fixture;
	APlayerController* Controller = Fixture.World->SpawnActor<APlayerController>();
	if (!TestNotNull(TEXT("the world has a player"), Controller))
	{
		return false;
	}
	ON_SCOPE_EXIT { Controller->Destroy(); };
	Controller->InitInputSystem();
	if (!TestNotNull(TEXT("with its player input"), Controller->PlayerInput.Get()))
	{
		return false;
	}
	TStrongObjectPtr<UAcBridgeInput> Input(NewObject<UAcBridgeInput>());
	Access::SetBoundPlayerController(*Input, Controller);
	// A bound key nobody holds at the test machine's keyboard.
	const FKey Key = EKeys::LeftAlt;
	Access::AddBinding(*Input, TEXT("move.forward"), Key);
	const auto PressInPlayerInput = [Controller](const FKey& Pressed)
	{
		Controller->PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(Pressed, IE_Pressed, 1.0f));
		// PlayerInput takes the press into its key state when the controller's input ticks.
		Controller->PlayerInput->ProcessInputStack(TArray<UInputComponent*>(), 1.0f / 60.0f, false);
	};

	Access::BeginReleaseGate(*Input);
	TestFalse(TEXT("nothing held: the gate holds nothing back"), Input->IsGameplayInputSuppressed());

	const FKey Button = EKeys::ThumbMouseButton;
	const FPointerEvent ButtonUp(0, FVector2D::ZeroVector, FVector2D::ZeroVector, TSet<FKey>(), Button, 0.0f,
		FModifierKeysState());
	FAcGameInputPreprocessor& Preprocessor = Access::RecordForwardedMousePress(*Input, Button);
	TestTrue(TEXT("the preprocessor owns a forwarded press's release"),
		Preprocessor.HandleMouseButtonUpEvent(FSlateApplication::Get(), ButtonUp));
	Access::RecordForwardedMousePress(*Input, Button);

	// Alt+Tab: Alt goes down in the game, the window loses focus, and Alt comes up in another window.
	PressInPlayerInput(Key);
	if (!TestTrue(TEXT("PlayerInput holds the key"), Controller->IsInputKeyDown(Key)))
	{
		return false;
	}
	Access::SetApplicationActive(*Input, false);
	TestFalse(TEXT("losing focus lets go of what PlayerInput held"), Controller->IsInputKeyDown(Key));
	Access::SetApplicationActive(*Input, true);
	Access::ReconcileReleaseGate(*Input);
	TestFalse(TEXT("back in focus, no stale key holds the player's input"), Input->IsGameplayInputSuppressed());
	TestFalse(TEXT("a release no longer belongs to a press from before focus loss"),
		Preprocessor.HandleMouseButtonUpEvent(FSlateApplication::Get(), ButtonUp));

	// A key PlayerInput still reads down at world entry, though it is up.
	PressInPlayerInput(Key);
	Access::BeginReleaseGate(*Input);
	TestTrue(TEXT("entering the world gates the key PlayerInput holds"), Input->IsGameplayInputSuppressed());
	TestTrue(TEXT("and the log names it"), Access::DescribeSuppression(*Input).Contains(Key.ToString()));
	Access::ReconcileReleaseGate(*Input);
#if PLATFORM_WINDOWS
	TestFalse(TEXT("a key that is not physically down does not hold the gate"), Input->IsGameplayInputSuppressed());
	TestEqual(TEXT("and nothing is left to release"), Input->GetDigitalReleaseGateCountForDiagnostics(), 0);
#endif
	return true;
}

#endif
