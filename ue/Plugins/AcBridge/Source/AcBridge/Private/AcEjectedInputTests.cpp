#include "AcBridgeInput.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputPreprocessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

// #2808: while the PIE viewport is ejected (Shift+F8) the editor camera owns the mouse and keyboard. The ejected editor
// viewport reuses the game's SViewport, so Mattekar's world gestures and shell chords used to keep claiming input
// there: an LMB drag started the game's camera orbit (high-precision capture, consumed moves) under the editor
// camera's own drag, and Shift+Esc logged the character out. Ejected, gameplay input stands aside; possessed
// again, it comes back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEjectedInputTest,
	"Mattekar.Input.EjectedViewportStandsAside",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcEjectedInputTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("Slate is not initialized; the preprocessor path cannot run here."));
		return true;
	}
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	Input->bBound = true; // a bound PlayerController: the chords are live
	FAcGameInputPreprocessor Preprocessor(Input);
	const FModifierKeysState Shift(true, false, false, false, false, false, false, false, false);
	const FKeyEvent ShiftEscape(EKeys::Escape, Shift, 0, false, 0, 0);

	// A focused text box keeps the chord for itself; the control below needs one that is not.
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
	if (!Focused.IsValid() || !Focused->GetTypeAsString().Contains(TEXT("EditableText")))
	{
		TestTrue(TEXT("possessed: Shift+Esc is the character-select chord"),
			Preprocessor.HandleKeyDownEvent(FSlateApplication::Get(), ShiftEscape));
	}
	else
	{
		AddInfo(TEXT("A text box has keyboard focus; the possessed Shift+Esc control is skipped."));
	}

	// A world LMB drag already orbiting the game camera when the eject lands.
	const TSet<FKey> LeftHeld{EKeys::LeftMouseButton};
	const FPointerEvent DragStep(0, FVector2D(140.0, 100.0), FVector2D(100.0, 100.0), LeftHeld,
		EKeys::Invalid, 0.0f, FModifierKeysState());
	Input->OrbitGesture.Begin(FVector2D(100.0, 100.0), 0.0);
	Input->OrbitGesture.Move(FVector2D(40.0, 0.0));
	Input->PendingOrbitYawDelta = 30.0f;
	Input->bOrbitRotated = true;
	Input->bSelectPressed = true;

	Input->SetEjectedInputBlocked(true);
	TestTrue(TEXT("ejected: gameplay input is suppressed"), Input->IsGameplayInputSuppressed());
	TestTrue(TEXT("ejected: the keyboard is the editor camera's"), Input->IsKeyboardOwnedElsewhere());
	TestFalse(TEXT("ejected: the in-flight orbit is cancelled"), Input->IsCameraOrbitHeld());
	float YawDelta = 0.0f;
	TestFalse(TEXT("ejected: no sampled orbit motion is left to apply"), Input->ConsumeCameraOrbitRotation(YawDelta));
	TestEqual(TEXT("ejected: orbit yaw is discarded"), YawDelta, 0.0f);
	TestFalse(TEXT("ejected: a pending select is dropped"), Input->ConsumeSelectPressed());
	TestFalse(TEXT("ejected: Shift+Esc reaches the editor, no logoff"),
		Preprocessor.HandleKeyDownEvent(FSlateApplication::Get(), ShiftEscape));

	// Even a gesture somehow dragging while ejected never takes the editor camera's drag (unsuppressed, this
	// move is consumed and its yaw queued for the game camera).
	Input->OrbitGesture.Begin(FVector2D(100.0, 100.0), 0.0);
	Input->OrbitGesture.Move(FVector2D(40.0, 0.0));
	TestFalse(TEXT("ejected: a drag move reaches the editor camera"),
		Preprocessor.HandleMouseMoveEvent(FSlateApplication::Get(), DragStep));
	TestFalse(TEXT("ejected: the move cancels the gesture"), Input->IsCameraOrbitHeld());
	TestFalse(TEXT("ejected: the drag rotates nothing"), Input->ConsumeCameraOrbitRotation(YawDelta));

	Input->SetEjectedInputBlocked(false);
	TestFalse(TEXT("possessed again: the keyboard is the game's"), Input->IsKeyboardOwnedElsewhere());
	return true;
}

#endif
