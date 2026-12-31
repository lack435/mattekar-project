#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputTestAccess.h"
#include "AcGamepadPointer.h"
#include "AcGamepadTestSwitch.h"

#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

namespace
{
	/** Notes where the mouse's presses and wheel reach Slate, and lets none of them on. */
	class FPressPlaces final : public IInputProcessor
	{
	public:
		virtual void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override {}
		virtual bool HandleMouseButtonDownEvent(FSlateApplication&, const FPointerEvent& Event) override { return Note(Event); }
		virtual bool HandleMouseButtonUpEvent(FSlateApplication&, const FPointerEvent&) override { return true; }
		virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication&, const FPointerEvent& Event) override { return Note(Event); }
		virtual bool HandleMouseWheelOrGestureEvent(FSlateApplication&, const FPointerEvent& Event, const FPointerEvent*) override
		{
			return Note(Event);
		}

		TArray<FVector2D> Places;

	private:
		bool Note(const FPointerEvent& Event)
		{
			Places.Add(FVector2D(Event.GetScreenSpacePosition()));
			return true;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadPointerTest, "Mattekar.Input.Gamepad.PointerGoesAndComes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadPointerTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	FScopedGamepadSwitch Switch(true);
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSharedPtr<ICursor> Platform = Slate.GetPlatformCursor();
	if (!TestTrue(TEXT("Slate has a pointer"), Platform && FVector2D(Slate.GetCursorPos()) == Platform->GetPosition()))
	{
		return false;
	}
	// Drawn off screen, the engine's stand-in for the system's pointer has one shape always.
	Slate.SetPlatformCursorVisibility(false);
	const bool bHasShape = Platform->GetType() == EMouseCursor::None;
	Slate.SetPlatformCursorVisibility(true);
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	FAcGameInputPreprocessor Game(Input);
	FAcGamepadPointer& Pointer = Access::GamepadPointer(*Input);
	const TSharedRef<FPressPlaces> Reached = MakeShared<FPressPlaces>();
	Slate.RegisterInputPreProcessor(Reached, 0);
	ON_SCOPE_EXIT
	{
		Pointer.Return();
		Slate.UnregisterInputPreProcessor(Reached);
	};
	const FVector2D Left = Platform->GetPosition();
	const auto IsShown = [&]()
	{
		return FVector2D(Slate.GetCursorPos()) == Platform->GetPosition() && Platform->GetType() != EMouseCursor::None;
	};
	/** The pad is pressed, and a frame passes. */
	const auto UsePad = [&]()
	{
		Access::DeviceTracker(*Input).NoteKey(EKeys::Gamepad_FaceButton_Bottom);
		Pointer.Follow(true, false, nullptr);
	};
	const auto MakeEvent = [&](const FVector2D& At, const FVector2D& From, const FKey& Button, float Wheel = 0.0f)
	{
		return FPointerEvent(Slate.GetUserIndexForMouse(), FSlateApplication::CursorPointerIndex, At, From, TSet<FKey>(), Button,
			Wheel, FModifierKeysState());
	};

	UsePad();
	TestTrue(TEXT("with the pad in use the pointer is not drawn"), Pointer.IsParked() &&
		(!bHasShape || Platform->GetType() == EMouseCursor::None));
	TestFalse(TEXT("and Slate's is on no window"),
		Slate.LocateWindowUnderMouse(Slate.GetCursorPos(), Slate.GetInteractiveTopLevelWindows()).IsValid());
	TestEqual(TEXT("the system's stays where it was left"), Platform->GetPosition(), Left);

	TestTrue(TEXT("a bump of the desk reaches nothing"),
		Game.HandleMouseMoveEvent(Slate, MakeEvent(Left + FVector2D(1.0, 1.0), Left, EKeys::Invalid)));
	TestTrue(TEXT("and shows nothing"), Pointer.IsParked());
	Game.HandleMouseMoveEvent(Slate, MakeEvent(Left + FVector2D(30.0, 0.0), Left, EKeys::Invalid));
	TestTrue(TEXT("moved on purpose, the mouse has its pointer back at once"), !Pointer.IsParked() && IsShown());

	const FVector2D Away = FVector2D(-100000.0, -100000.0);
	UsePad();
	TestTrue(TEXT("a click brings it back"), Game.HandleMouseButtonDownEvent(Slate, MakeEvent(Away, Away, EKeys::LeftMouseButton)) &&
		IsShown());
	UsePad();
	TestFalse(TEXT("what the mouse still holds, it lets go of first"), Pointer.IsParked());
	Slate.ProcessMouseButtonUpEvent(MakeEvent(Left, Left, EKeys::LeftMouseButton));
	UsePad();
	Game.HandleMouseButtonDoubleClickEvent(Slate, MakeEvent(Away, Away, EKeys::LeftMouseButton));
	Slate.ProcessMouseButtonUpEvent(MakeEvent(Left, Left, EKeys::LeftMouseButton));
	UsePad();
	Game.HandleMouseWheelOrGestureEvent(Slate, MakeEvent(Away, Away, EKeys::Invalid, 1.0f), nullptr);
	TestTrue(TEXT("each acts where the pointer is, once"), Reached->Places == TArray<FVector2D>({Left, Left, Left}));

	UsePad();
	Game.HandleKeyDownEvent(Slate, FKeyEvent(EKeys::Gamepad_DPad_Down, FModifierKeysState(), 0, false, 0, 0));
	TestTrue(TEXT("the pad's keys leave it away"), Pointer.IsParked());
	Game.HandleKeyDownEvent(Slate, FKeyEvent(EKeys::LeftShift, FModifierKeysState(), 0, false, 0, 0));
	TestTrue(TEXT("a key of the keyboard brings it back"), IsShown());

	UsePad();
	Pointer.Follow(false, false, nullptr);
	TestTrue(TEXT("and another window in front"), IsShown());
	UsePad();
	Pointer.Follow(true, /*bPadHasCursor=*/true, nullptr);
	TestFalse(TEXT("the pad's own cursor has Slate's"), Pointer.IsParked());
	Input->GetGamepadCursor().Toggle();
	Input->GetGamepadCursor().Follow(true, true, {});
	TestTrue(TEXT("beside it a bump shows nothing either"), Input->GetGamepadCursor().IsOn() &&
		Game.HandleMouseMoveEvent(Slate, MakeEvent(Left + FVector2D(1.0, 1.0), Left, EKeys::Invalid)) &&
		(!bHasShape || Platform->GetType() == EMouseCursor::None));
	Reached->Places.Reset();
	Game.HandleMouseButtonDownEvent(Slate, MakeEvent(Left + FVector2D(40.0, 0.0), Left, EKeys::LeftMouseButton));
	Slate.ProcessMouseButtonUpEvent(MakeEvent(Left, Left, EKeys::LeftMouseButton));
	TestTrue(TEXT("and a click is the mouse's own, where its pointer is"), !Input->GetGamepadCursor().IsOn() && IsShown() &&
		Reached->Places == TArray<FVector2D>({Left}));
	Input->GetGamepadCursor().Dismiss();
	Slate.UsePlatformCursorForCursorUser(true);
	Slate.SetPlatformCursorVisibility(true);
	Switch.Set(false);
	Access::TickGamepadPointer(*Input);
	TestTrue(TEXT("with the switch off nothing is hidden"), IsShown());
	return true;
}

#endif
