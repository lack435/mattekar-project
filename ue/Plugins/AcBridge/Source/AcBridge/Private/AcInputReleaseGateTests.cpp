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
#include "Widgets/Input/SEditableTextBox.h"

// #7462: a new character entered the world and no world click selected anything. World entry (and focus regain) arms
// the physical-release gate from keys still held, and while a gated key reads down its bindings are held back. A key
// down as the window lost focus (the Alt of an Alt+Tab) is released in another window, so PlayerInput kept it down and
// the gate never opened. The gate must follow the key's real state, and hold back only the held key's own bindings.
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
	// Out of it a pad's buttons are the menus' (#9506).
	Access::SetInWorld(*Input, true);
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

#if PLATFORM_WINDOWS
	// #7742: the lobby receives the Tab release while a text field owns the keyboard.
	// PlayerInput misses that release and still has the press when the world opens.
	const int32 TabBinding = Access::AddBinding(*Input, TEXT("ui.chat_focus"), EKeys::Tab);
	PressInPlayerInput(EKeys::Tab);
	const FKeyEvent TabUp(EKeys::Tab, FModifierKeysState(), 0, false, 0, 0);
	Preprocessor.HandleKeyUpEvent(FSlateApplication::Get(), TabUp);
	const TSharedRef<SWidget> Field = SNew(SEditableTextBox);
	Field->OnKeyUp(FGeometry(), TabUp);
	TestTrue(TEXT("the release routed to Slate left Tab down in PlayerInput"), Controller->IsInputKeyDown(EKeys::Tab));
	Access::BeginReleaseGate(*Input);
	TestFalse(TEXT("released login Tab is not held back at entry"),
		Access::IsAwaitingRelease(*Input, EKeys::Tab));
#endif

	// A genuinely held controller button has no Windows virtual key. PlayerInput owns its state.
	const FKey HeldButton = EKeys::Gamepad_FaceButton_Bottom;
	const int32 JumpBinding = Access::AddBinding(*Input, TEXT("move.jump"), HeldButton);
	const int32 StrafeBinding = Access::AddBinding(*Input, TEXT("move.strafe_right"), EKeys::E);
	PressInPlayerInput(HeldButton);
	Access::BeginReleaseGate(*Input);
	Access::ReconcileReleaseGate(*Input);
	TestTrue(TEXT("a button still held at world entry waits for its release"), Access::IsAwaitingRelease(*Input, HeldButton));
	TestTrue(TEXT("the gate names the held button"), Access::DescribeSuppression(*Input).Contains(HeldButton.ToString()));
	Access::Press(*Input, JumpBinding);
	TestFalse(TEXT("the held button's own binding stays held back"), Access::IsBindingActive(*Input, JumpBinding));
	// A key that reads held forever (a Tab Windows never saw released after an Alt+Tab) once held every key and click back.
	TestFalse(TEXT("a held button does not hold back the rest of gameplay"), Input->IsGameplayInputSuppressed());
	Access::Press(*Input, StrafeBinding);
	TestTrue(TEXT("another key moves the character while the button is held"), Access::IsBindingActive(*Input, StrafeBinding));
	Access::Release(*Input, StrafeBinding);
#if PLATFORM_WINDOWS
	Access::Press(*Input, TabBinding);
	TestEqual(TEXT("a delayed gameplay callback cannot re-add released Tab"),
		Input->GetDigitalReleaseGateCountForDiagnostics(), 1);
#endif
	Controller->PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(HeldButton, IE_Released, 0.0f));
	Controller->PlayerInput->ProcessInputStack(TArray<UInputComponent*>(), 1.0f / 60.0f, false);
	Access::ReconcileReleaseGate(*Input);
	TestFalse(TEXT("the gate opens as soon as the held button is released"), Access::IsAwaitingRelease(*Input, HeldButton));
	Access::Press(*Input, JumpBinding);
	TestTrue(TEXT("a fresh press of the released button acts"), Access::IsBindingActive(*Input, JumpBinding));
	return true;
}

#endif
