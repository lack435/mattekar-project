#include "AcGamepadCursor.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInputTestAccess.h"
#include "AcGamepad.h"
#include "AcGamepadFocus.h"
#include "AcGamepadTestPointer.h"
#include "AcGamepadTestSwitch.h"
#include "AcHudLayoutTestViewport.h"
#include "AcUiSlateTestHost.h"
#include "Kit/AcUiConfirmation.h"

#include "Blueprint/WidgetTree.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Slate/SceneViewport.h"
#include "UObject/Package.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/SViewport.h"

// #9506: the gamepad's window cursor.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadCursorFollowTest, "Mattekar.Input.Gamepad.CursorFollowsWindows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadCursorFollowTest::RunTest(const FString&)
{
	FAcGamepadCursor Cursor;
	ON_SCOPE_EXIT { Cursor.Dismiss(); };
	const int32 Pack = 0;
	const int32 Shop = 0;
	const TArray<const void*> None;
	const TArray<const void*> One = {&Pack};
	const TArray<const void*> Two = {&Pack, &Shop};
	Cursor.Follow(true, true, None);
	TestFalse(TEXT("no window, no cursor"), Cursor.IsOn());
	Cursor.Follow(true, true, One);
	TestTrue(TEXT("a window that opens turns it on"), Cursor.IsOn());
	Cursor.Follow(true, false, One);
	TestFalse(TEXT("the mouse takes over"), Cursor.IsOn());
	Cursor.Follow(true, true, One);
	TestTrue(TEXT("and the pad again"), Cursor.IsOn());
	Cursor.Follow(false, true, One);
	TestFalse(TEXT("a shell menu has the pad"), Cursor.IsOn());
	Cursor.Follow(true, true, One);
	Cursor.Toggle();
	Cursor.Follow(true, true, One);
	TestFalse(TEXT("the player goes back to the game with the window open"), Cursor.IsOn());
	Cursor.Follow(true, true, Two);
	TestTrue(TEXT("until another opens"), Cursor.IsOn());
	Cursor.Follow(true, true, One);
	TestTrue(TEXT("one closing leaves it on for the other"), Cursor.IsOn());
	Cursor.Follow(true, true, None);
	TestFalse(TEXT("the last turns it off"), Cursor.IsOn());
	Cursor.Toggle();
	Cursor.Follow(true, true, None);
	TestTrue(TEXT("the player can have it for the HUD"), Cursor.IsOn());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadCursorPressTest, "Mattekar.Input.Gamepad.CursorPresses",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadCursorPressTest::RunTest(const FString&)
{
	const FVector2D OnWindow(100.0, 100.0);
	const FVector2D OnWorld(600.0, 300.0);
	FAcGamepadCursor Cursor;
	Cursor.SetInterfaceForTest(FBox2D(FVector2D(0.0, 0.0), FVector2D(200.0, 200.0)));
	const TSharedRef<FAcTestPointerRecorder> Sent = MakeShared<FAcTestPointerRecorder>(Cursor);
	FSlateApplication::Get().RegisterInputPreProcessor(Sent, 0);
	ON_SCOPE_EXIT
	{
		Cursor.Dismiss();
		FSlateApplication::Get().UnregisterInputPreProcessor(Sent);
	};
	const FKey A = EKeys::Gamepad_FaceButton_Bottom;
	const FKey X = EKeys::Gamepad_FaceButton_Left;
	const FKey Y = EKeys::Gamepad_FaceButton_Top;
	TestTrue(TEXT("off, every button is the game's"), !Cursor.Press(A, false) && !Cursor.Release(A) && Sent->Take().IsEmpty());

	const int32 Id = 0;
	Cursor.Press(Y, false);
	Cursor.Follow(true, true, {&Id});
	TestFalse(TEXT("a button held since before keeps what it was doing"), Cursor.Press(Y, true) || Cursor.Release(Y));
	Cursor.PlaceAt(OnWindow);
	TestTrue(TEXT("A is the cursor's"), Cursor.Press(A, false) && Cursor.Press(A, true) && Cursor.IsPressed());
	TestEqual(TEXT("one press"), Sent->Take(), TEXT("down"));
	Cursor.PlaceAt(OnWorld);
	TestTrue(TEXT("let go"), Cursor.Release(A) && !Cursor.IsPressed());
	TestEqual(TEXT("over the world the release still comes, so a drag ends there"), Sent->Take(), TEXT("up"));
	TestTrue(TEXT("a press on the world goes nowhere"), Cursor.Press(A, false) && Cursor.Release(A) && Sent->Take().IsEmpty());
	Cursor.PlaceAt(OnWindow);
	Cursor.Press(X, false);
	Cursor.Release(X);
	TestEqual(TEXT("X is the right button"), Sent->Take(), TEXT("right-down right-up"));
	Cursor.Press(Y, false);
	Cursor.Release(Y);
	TestEqual(TEXT("Y a double click"), Sent->Take(), TEXT("down up double up"));
	Cursor.Press(EKeys::Gamepad_RightShoulder, false);
	TestTrue(TEXT("a shoulder steps a tab, once"), Cursor.TakeTabStep() == 1 && Cursor.TakeTabStep() == 0);
	const FKey R3 = EKeys::Gamepad_RightThumbstick;
	TestTrue(TEXT("the right stick's press asks for detail"), Cursor.Press(R3, false) && Cursor.Release(R3) && Cursor.ShowsDetail());
	TestTrue(TEXT("until the next"), Cursor.Press(R3, false) && Cursor.Release(R3) && !Cursor.ShowsDetail());
	TestTrue(TEXT("targeting and the stance wait"), Cursor.Press(EKeys::Gamepad_DPad_Up, false) &&
		Cursor.Press(EKeys::Gamepad_DPad_Down, false));
	TestFalse(TEXT("the triggers do not"), Cursor.Press(EKeys::Gamepad_LeftTrigger, false));

	const FBox2D View(FVector2D(0.0, 0.0), FVector2D(1000.0, 500.0));
	constexpr float DeadZone = FAcGamepadSettings::DefaultStickDeadZone;
	Cursor.NoteStick(EKeys::Gamepad_LeftX, 1.0f);
	Cursor.Move(View, DeadZone, 0.05f);
	TestTrue(TEXT("a stick still walking as the window opens moves nothing"), Cursor.GetPosition().Equals(OnWindow));
	Cursor.NoteStick(EKeys::Gamepad_LeftX, 0.0f);
	Cursor.Move(View, DeadZone, 0.05f);
	Cursor.NoteStick(EKeys::Gamepad_LeftX, 1.0f);
	Cursor.Move(View, DeadZone, 0.05f);
	TestTrue(TEXT("once let go it moves the cursor"), Cursor.GetPosition().X > OnWindow.X + 5.0 &&
		FMath::IsNearlyEqual(Cursor.GetPosition().Y, OnWindow.Y));
	Cursor.Move(View, DeadZone, 60.0f);
	TestTrue(TEXT("no further than the screen"), View.IsInside(Cursor.GetPosition()));
	Cursor.NoteStick(EKeys::Gamepad_LeftX, 0.0f);

	Cursor.PlaceAt(OnWindow);
	Cursor.NoteStick(EKeys::Gamepad_RightY, -1.0f);
	Cursor.Move(View, DeadZone, 0.01f);
	TestEqual(TEXT("the right stick scrolls at once"), Sent->Wheel, -1.0f);
	Cursor.Move(View, DeadZone, 1.0f);
	TestTrue(TEXT("and goes on while held"), Sent->Wheel < -5.0f);

	Cursor.Press(A, false);
	Sent->Take();
	Cursor.Follow(true, true, {});
	TestEqual(TEXT("the window closing under a held button lets go of it"), Sent->Take(), TEXT("up"));
	TestTrue(TEXT("whose release is not the game's"), Cursor.Release(A));
	TestTrue(TEXT("every event was marked as the cursor's own"), Sent->bAllMarked);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadCursorInputTest, "Mattekar.Input.Gamepad.CursorTakesThePad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadCursorInputTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	IConsoleVariable& Switch = *IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Gamepad"));
	const int32 Previous = Switch.GetInt();
	ON_SCOPE_EXIT { Switch.SetWithCurrentPriority(Previous); };
	Switch.SetWithCurrentPriority(1);
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	Access::SetInWorld(*Input, true);
	FAcInputBindingSet Player;
	Player.ResetToPreset(EAcInputPreset::Modern);
	Input->ApplyCommittedBindings(Player);
	FAcGamepadCursor& Cursor = Input->GetGamepadCursor();
	ON_SCOPE_EXIT { Cursor.Dismiss(); };
	const FKey B = EKeys::Gamepad_FaceButton_Right;
	const FKey Left = EKeys::Gamepad_DPad_Left;
	const int32 Id = 0;

	TestTrue(TEXT("the world lets it on"), Input->CanUseGamepadCursor());
	TestFalse(TEXT("off, B is the game's"), Access::PressForCursor(*Input, B));
	Cursor.Follow(true, true, {&Id});
	{
		// The mouse's own gesture in the world is not the cursor's to start, move or end.
		const TSharedRef<FAcGameInputPreprocessor> Game = MakeShared<FAcGameInputPreprocessor>(Input);
		const TSharedRef<FAcTestPointerRecorder> Sent = MakeShared<FAcTestPointerRecorder>(Cursor);
		FSlateApplication& Slate = FSlateApplication::Get();
		Slate.RegisterInputPreProcessor(Sent, 0);
		Slate.RegisterInputPreProcessor(Game, 0);
		ON_SCOPE_EXIT
		{
			Slate.UnregisterInputPreProcessor(Game);
			Slate.UnregisterInputPreProcessor(Sent);
		};
		Cursor.SetInterfaceForTest(FBox2D(FVector2D(0.0, 0.0), FVector2D(200.0, 200.0)));
		Cursor.PlaceAt(FVector2D(100.0, 100.0));
		Access::StartWorldDrag(*Input, FVector2D(400.0, 400.0));
		for (const FKey& Button : {EKeys::Gamepad_FaceButton_Left, EKeys::Gamepad_FaceButton_Bottom, EKeys::Gamepad_FaceButton_Top})
		{
			Cursor.Press(Button, false);
			Cursor.PlaceAt(Cursor.GetPosition() + FVector2D(3.0, 0.0));
			Cursor.Release(Button);
		}
		TestEqual(TEXT("its presses reach the interface"), Sent->Take(), TEXT("right-down right-up down up down up double up"));
		TestTrue(TEXT("and leave the mouse's drag alone"), Access::HasWorldDrag(*Input));
		Access::CancelOrbitWithoutViewport(*Input, false);
	}
	const int32 Look = Access::AddStickBinding(*Input, TEXT("gamepad.look"), EKeys::Gamepad_Right2D);
	const float Pitch = Input->GetCameraPitchDeg();
	Access::PushStick(*Input, Look, FVector2D(0.0, 1.0));
	Access::TickLookStick(*Input, 0.1f);
	TestEqual(TEXT("the camera rests while it is on"), Input->GetCameraPitchDeg(), Pitch);
	Input->SetCharacterHeadingDeg(0.0f);
	Input->SetCameraYawDeg(0.0f);
	const int32 Move = Access::AddStickBinding(*Input, TEXT("gamepad.move"), EKeys::Gamepad_Left2D);
	uint32 Buttons = 0;
	Access::PushStick(*Input, Move, FVector2D(0.0, 1.0));
	TestFalse(TEXT("and the character stands"), Access::TickMoveStick(*Input, Buttons, 0.1f).IsSet());
	TestTrue(TEXT("its button turns it off"), Access::PressForCursor(*Input, Left) && !Cursor.IsOn());
	TestTrue(TEXT("and that press ends there"), Access::PressForCursor(*Input, Left, true) && Cursor.Release(Left));
	Access::PushStick(*Input, Look, FVector2D(0.0, 1.0));
	Access::TickLookStick(*Input, 0.1f);
	TestTrue(TEXT("the stick looks again"), Input->GetCameraPitchDeg() != Pitch);
	Cursor.Follow(true, true, {});
	Cursor.Toggle();
	Cursor.Follow(true, true, {});
	TestTrue(TEXT("with nothing to close B turns it off"), Access::PressForCursor(*Input, B) && !Cursor.IsOn());

	// Over a window the pad steps through it instead.
	FAcGamepadFocus& Focus = Input->GetGamepadFocus();
	const FKey View = EKeys::Gamepad_Special_Left;
	const FKey L3 = EKeys::Gamepad_LeftThumbstick;
	const auto Follow = [&Cursor, &Focus, &Id]()
	{
		Cursor.Follow(true, true, {&Id});
		Focus.Follow(Cursor, {&Id}, false);
	};
	Follow();
	TestTrue(TEXT("a window is stepped through"), Focus.IsOn() && Access::PressForCursor(*Input, Left) && Focus.IsOn());
	TestFalse(TEXT("the triggers' slots wait"), Input->CanUseGamepadCrosses() ||
		Access::PressForCross(*Input, EKeys::Gamepad_LeftTrigger, false, true));
	TestTrue(TEXT("for the triggers are the window's"), Access::PressForCursor(*Input, EKeys::Gamepad_LeftTrigger));
	TestFalse(TEXT("Start is still the menu's"), Access::PressForCursor(*Input, EKeys::Gamepad_Special_Right));
	Access::PressForCursor(*Input, L3);
	Follow();
	TestTrue(TEXT("L3 gives the free cursor"), Cursor.IsOn() && !Focus.IsOn() && Input->CanUseGamepadCrosses());
	Access::PressForCursor(*Input, Left);
	Follow();
	TestTrue(TEXT("and the D-pad goes back to stepping"), Focus.IsOn());
	UAcUiConfirmation* Question = NewObject<UWidgetTree>(GetTransientPackage())->ConstructWidget<UAcUiConfirmation>();
	Question->Ask(FText::FromString(TEXT("How many?")), FText::FromString(TEXT("Drop")));
	TestTrue(TEXT("B answers a question no"), Access::PressForCursor(*Input, B) && !Question->IsPending());
	Follow();
	TestTrue(TEXT("and leaves the windows as they were"), Focus.IsOn());
	Question->Ask(FText::FromString(TEXT("How many?")), FText::FromString(TEXT("Drop")));
	TestTrue(TEXT("View gives the pad back to the game with the window left open"), Access::PressForCursor(*Input, View));
	TestFalse(TEXT("and its question answered no, which would hold the game's buttons back"), Question->IsPending());
	Follow();
	TestTrue(TEXT("at once"), !Cursor.IsOn() && !Focus.IsOn());
	Focus.Follow(Cursor, {}, false);

	Access::SetInWorld(*Input, false);
	TestFalse(TEXT("out of the world it stays off"), Input->CanUseGamepadCursor());
	Access::SetInWorld(*Input, true);
	Switch.SetWithCurrentPriority(0);
	Access::FollowGamepadSwitch(*Input);
	TestFalse(TEXT("switched off there is none"), Input->CanUseGamepadCursor() || Access::PressForCursor(*Input, B) ||
		Input->FindGamepadKey(TEXT("gamepad.cursor")).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadFirstPressTest, "Mattekar.Input.Gamepad.FirstPressTakesTheWindow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadFirstPressTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	FScopedGamepadSwitch Switch(true);
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	Access::SetInWorld(*Input, true);
	FAcInputBindingSet Player;
	Player.ResetToPreset(EAcInputPreset::Modern);
	Input->ApplyCommittedBindings(Player);
	FAcGamepadCursor& Cursor = Input->GetGamepadCursor();
	ON_SCOPE_EXIT { Cursor.Dismiss(); };
	FSlateApplication& Slate = FSlateApplication::Get();
	FAcGameInputPreprocessor Game(Input);
	const auto MakeEvent = [](const FKey& Key, bool bRepeat) { return FKeyEvent(Key, FModifierKeysState(), 0, bRepeat, 0, 0); };
	const auto Press = [&](const FKey& Key, bool bRepeat = false) { return Game.HandleKeyDownEvent(Slate, MakeEvent(Key, bRepeat)); };
	const auto Release = [&](const FKey& Key) { return Game.HandleKeyUpEvent(Slate, MakeEvent(Key, false)); };
	const int32 Id = 0;
	/** A frame, with the window open. */
	const auto Follow = [&]()
	{
		Cursor.Follow(Input->CanUseGamepadCursor(), Input->GetLastInputDevice() == EAcInputDevice::Gamepad, {&Id});
	};
	const auto UseMouse = [&]()
	{
		Access::DeviceTracker(*Input).NoteKey(EKeys::LeftMouseButton);
		Follow();
	};

	// A uses the target, X attacks, D-pad right is a window's own, View opens the wheel and Start the System Menu.
	for (const FKey& Key : {EKeys::Gamepad_FaceButton_Bottom, EKeys::Gamepad_FaceButton_Left, EKeys::Gamepad_DPad_Right,
		EKeys::Gamepad_LeftTrigger, EKeys::Gamepad_Special_Left, EKeys::Gamepad_Special_Right})
	{
		const FString Name = Key.ToString();
		UseMouse();
		TestFalse(TEXT("the mouse has the window"), Cursor.IsOn());
		TestTrue(Name + TEXT(" as the pad's first press goes no further"), Press(Key) && Press(Key, true));
		TestFalse(TEXT("nor opens the wheel or a set"), Input->GetGamepadWheel().IsOpen());
		Follow();
		TestTrue(TEXT("and the pad has the window"), Cursor.IsOn());
		TestTrue(TEXT("its release does nothing either"), Release(Key));
		TestTrue(TEXT("which leaves the pad there"), Cursor.IsOn());
	}
	UseMouse();
	Access::DeviceTracker(*Input).NoteAnalog(EKeys::Gamepad_LeftTrigger, 1.0f, FAcGamepadSettings::DefaultStickDeadZone);
	TestTrue(TEXT("a trigger whose pull came before its press too"), Press(EKeys::Gamepad_LeftTrigger));
	Release(EKeys::Gamepad_LeftTrigger);

	Follow();
	Cursor.Dismiss();
	UseMouse();
	TestFalse(TEXT("a window left for the game leaves the first press to the game"), Press(EKeys::Gamepad_FaceButton_Bottom));
	Release(EKeys::Gamepad_FaceButton_Bottom);

	Cursor.Follow(true, true, {});
	UseMouse();
	Switch.Set(false);
	Access::FollowGamepadSwitch(*Input);
	TestFalse(TEXT("switched off, no press is taken"), Press(EKeys::Gamepad_FaceButton_Bottom) || Release(EKeys::Gamepad_FaceButton_Bottom));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadLeavesTextFieldTest, "Mattekar.Input.Gamepad.LeavesTextField",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadLeavesTextFieldTest::RunTest(const FString&)
{
	using Access = FAcBridgeInputTestAccess;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the keyboard focus checks are skipped"));
		return true;
	}
	FScopedGamepadSwitch Switch(true);
	FSlateApplication& Slate = FSlateApplication::Get();
	FHudLayoutTestViewport Game;
	const TSharedRef<SEditableText> Field = SNew(SEditableText);
	Game.Layer->AddSlot()[Field];
	const TSharedRef<SViewport> Viewport = SNew(SViewport)[Game.Layer];
	const TSharedRef<FSceneViewport> Interface = MakeShared<FSceneViewport>(Game.World->GetGameViewport(), Viewport);
	Viewport->SetViewportInterface(Interface);
	FAcUiSlateTestHost Host(Viewport, FVector2D(1920.0, 1080.0));
	const TSharedPtr<SViewport> Previous = Slate.GetGameViewport();
	Slate.RegisterGameViewport(Viewport);
	ON_SCOPE_EXIT
	{
		Slate.UnregisterGameViewport();
		if (Previous)
		{
			Slate.RegisterGameViewport(Previous.ToSharedRef());
		}
	};
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Access::SetNativeLobby(*Input, *Lobby);
	Access::SetInWorld(*Input, true);
	FAcInputBindingSet Player;
	Player.ResetToPreset(EAcInputPreset::Modern);
	Input->ApplyCommittedBindings(Player);
	const auto IsTyping = [&]() { return Slate.GetUserFocusedWidget(0) == Field; };
	const FKey B = EKeys::Gamepad_FaceButton_Right;
	const FKey View = EKeys::Gamepad_Special_Left;

	for (const FKey& Key : {B, View})
	{
		Slate.SetKeyboardFocus(Field);
		TestFalse(TEXT("another button leaves the field alone"), Access::PressForCursor(*Input, EKeys::Gamepad_FaceButton_Left));
		TestTrue(TEXT("which has the keyboard"), IsTyping());
		TestTrue(TEXT("B or View is taken"), Access::PressForCursor(*Input, Key));
		TestFalse(TEXT("and the field no longer has the keyboard"), IsTyping());
		TestTrue(TEXT("its release does nothing else"), Input->GetGamepadCursor().Release(Key));
		TestFalse(TEXT("the next is the game's"), Access::PressForCursor(*Input, Key));
	}
	Switch.Set(false);
	Access::FollowGamepadSwitch(*Input);
	Slate.SetKeyboardFocus(Field);
	TestFalse(TEXT("switched off, no pad button leaves a field"), Access::PressForCursor(*Input, B) || Access::PressForCursor(*Input, View));
	TestTrue(TEXT("which keeps the keyboard"), IsTyping());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
