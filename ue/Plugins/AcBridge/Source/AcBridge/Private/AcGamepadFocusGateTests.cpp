#include "AcGamepadFocusGate.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGamepad.h"
#include "AcUiSlateTestHost.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Widgets/Input/SButton.h"

namespace
{
/** What gets past the gate, as "+key", "~key" (a repeat), "-key" and "key=value". */
struct FPadGateRecorder final : IInputProcessor
{
	void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override {}
	bool HandleKeyDownEvent(FSlateApplication&, const FKeyEvent& Event) override
	{
		return Note((Event.IsRepeat() ? TEXT("~") : TEXT("+")) + Event.GetKey().ToString());
	}
	bool HandleKeyUpEvent(FSlateApplication&, const FKeyEvent& Event) override
	{
		return Note(TEXT("-") + Event.GetKey().ToString());
	}
	bool HandleAnalogInputEvent(FSlateApplication&, const FAnalogInputEvent& Event) override
	{
		return Note(FString::Printf(TEXT("%s=%.1f"), *Event.GetKey().ToString(), Event.GetAnalogValue()));
	}
	bool Note(const FString& Entry)
	{
		Seen.Add(Entry);
		return bTakes;
	}
	FString Take()
	{
		const FString All = FString::Join(Seen, TEXT(" "));
		Seen.Reset();
		return All;
	}
	TArray<FString> Seen;
	bool bTakes = true;
};

/** A pad played through Slate's own controller events, behind a gate whose focus the test holds. */
struct FPadGateTest
{
	bool bFocused = true;
	FSlateApplication& Slate = FSlateApplication::Get();
	TSharedRef<FAcGamepadFocusGate> Gate = MakeShared<FAcGamepadFocusGate>([this] { return bFocused; },
		[] { return FAcGamepadSettings::DefaultStickDeadZone; });
	TSharedRef<FPadGateRecorder> Recorder = MakeShared<FPadGateRecorder>();
	const FPlatformUserId User = IPlatformInputDeviceMapper::Get().GetPrimaryPlatformUser();
	const FInputDeviceId Device = IPlatformInputDeviceMapper::Get().GetDefaultInputDevice();

	FPadGateTest()
	{
		Slate.RegisterInputPreProcessor(Gate, EInputPreProcessorType::PreEngine);
		Slate.RegisterInputPreProcessor(Recorder, 0);
	}
	~FPadGateTest()
	{
		Slate.UnregisterInputPreProcessor(Recorder);
		Slate.UnregisterInputPreProcessor(Gate);
	}
	void Press(const FKey& Key, bool bRepeat = false) { Slate.OnControllerButtonPressed(Key.GetFName(), User, Device, bRepeat); }
	void Release(const FKey& Key) { Slate.OnControllerButtonReleased(Key.GetFName(), User, Device, false); }
	void Push(const FKey& Axis, float Value) { Slate.OnControllerAnalog(Axis.GetFName(), User, Device, Value); }
	void Wait(float Seconds)
	{
		for (float Left = Seconds; Left > 0.0f; Left -= 0.05f)
		{
			Gate->Advance(0.05f, Slate);
		}
	}
	void Leave()
	{
		bFocused = false;
		Wait(FAcGamepadFocusGate::GraceSeconds + 0.1f);
	}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadFocusGateTest, "Mattekar.Input.GamepadFocus.BackgroundIsIgnored",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadFocusGateTest::RunTest(const FString&)
{
	const FKey Y = EKeys::Gamepad_FaceButton_Top;
	const FKey Start = EKeys::Gamepad_Special_Right;
	const FKey StickX = EKeys::Gamepad_LeftX;
	const FKey StickY = EKeys::Gamepad_LeftY;
	const FKey StickUp = EKeys::Gamepad_LeftStick_Up;
	const FKey Trigger = EKeys::Gamepad_RightTriggerAxis;
	FPadGateTest Pad;
	Pad.Press(Y);
	Pad.Push(StickX, 0.1f);
	Pad.Push(StickY, 0.9f);
	Pad.Press(StickUp);
	Pad.Push(Trigger, 1.0f);
	TestEqual(TEXT("in front, the pad plays"), Pad.Recorder->Seen.Num(), 5);
	Pad.Recorder->Take();

	Pad.Leave();
	const TArray<FString> Released = Pad.Recorder->Seen;
	for (const FString& Entry : {TEXT("-") + Y.ToString(), TEXT("-") + StickUp.ToString(), StickX.ToString() + TEXT("=0.0"),
		StickY.ToString() + TEXT("=0.0"), Trigger.ToString() + TEXT("=0.0")})
	{
		TestTrue(TEXT("focus gone lets go of ") + Entry, Released.Contains(Entry));
	}
	TestEqual(TEXT("each once"), Released.Num(), 5);
	Pad.Recorder->Take();

	Pad.Press(Y, true);
	Pad.Push(StickY, 0.8f);
	Pad.Press(Start);
	Pad.Press(EKeys::Gamepad_DPad_Down);
	Pad.Release(EKeys::Gamepad_DPad_Down);
	Pad.Wait(0.1f);
	TestEqual(TEXT("in the background the pad does nothing"), Pad.Recorder->Take(), FString());
	Pad.Slate.ProcessKeyDownEvent(FKeyEvent(EKeys::K, FModifierKeysState(), 0u, false, 0, 0));
	TestEqual(TEXT("a key is none of the gate's"), Pad.Recorder->Take(), FString(TEXT("+K")));

	Pad.bFocused = true;
	Pad.Press(Y, true);
	Pad.Press(Start, true);
	Pad.Push(StickY, 0.8f);
	Pad.Press(StickUp, true);
	Pad.Push(Trigger, 0.7f);
	Pad.Release(Start);
	TestEqual(TEXT("back in front, what was held stays let go"), Pad.Recorder->Take(), FString());
	Pad.Press(EKeys::Gamepad_DPad_Down);
	TestEqual(TEXT("and a fresh press counts at once"), Pad.Recorder->Take(), TEXT("+") + EKeys::Gamepad_DPad_Down.ToString());
	Pad.Press(Start);
	TestEqual(TEXT("as does one of a button released since"), Pad.Recorder->Take(), TEXT("+") + Start.ToString());
	Pad.Release(Y);
	Pad.Press(Y);
	TestEqual(TEXT("and the held one after its release"), Pad.Recorder->Take(), TEXT("+") + Y.ToString());

	// A worn stick rests off center, here with its direction's button still down.
	Pad.Push(StickX, 0.0f);
	Pad.Push(StickY, 0.2f);
	Pad.Recorder->Take();
	Pad.Push(StickY, 0.9f);
	Pad.Press(StickUp, true);
	TestEqual(TEXT("a stick back inside its dead zone is released"), Pad.Recorder->Take(),
		FString::Printf(TEXT("%s=0.9 ~%s"), *StickY.ToString(), *StickUp.ToString()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadFocusGateLostPadTest, "Mattekar.Input.GamepadFocus.LostPadAndShortBlips",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadFocusGateLostPadTest::RunTest(const FString&)
{
	const FKey Y = EKeys::Gamepad_FaceButton_Top;
	const FKey StickY = EKeys::Gamepad_LeftY;
	FPadGateTest Pad;
	Pad.Press(Y);
	Pad.Push(StickY, 0.9f);
	Pad.Leave();
	Pad.Wait(FAcGamepadFocusGate::SilenceSeconds + 0.1f); // unplugged: no release comes
	Pad.bFocused = true;
	Pad.Recorder->Take();
	Pad.Push(StickY, 0.8f);
	Pad.Press(Y, true);
	TestEqual(TEXT("a pad pulled out in the background is not ignored for good"), Pad.Recorder->Seen.Num(), 2);

	Pad.Leave();
	for (int32 Each = 0; Each < 20; ++Each)
	{
		Pad.Press(Y, true);
		Pad.Wait(0.1f);
	}
	Pad.bFocused = true;
	Pad.Recorder->Take();
	Pad.Press(Y, true);
	TestEqual(TEXT("one held all the while still is"), Pad.Recorder->Take(), FString());
	Pad.Release(Y);

	Pad.Press(Y);
	Pad.Recorder->Take();
	Pad.bFocused = false;
	Pad.Wait(FAcGamepadFocusGate::GraceSeconds - 0.1f);
	Pad.Press(EKeys::Gamepad_FaceButton_Left);
	Pad.bFocused = true;
	Pad.Wait(0.1f);
	Pad.Press(Y, true);
	TestEqual(TEXT("the window changing its mode swallows nothing"), Pad.Recorder->Take(),
		FString::Printf(TEXT("+%s ~%s"), *EKeys::Gamepad_FaceButton_Left.ToString(), *Y.ToString()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadFocusGateMenuTest, "Mattekar.Input.GamepadFocus.MenuButtonIsNotClicked",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadFocusGateMenuTest::RunTest(const FString&)
{
	const FKey Accept = EKeys::Gamepad_FaceButton_Bottom;
	int32 Clicks = 0;
	const TSharedRef<SButton> Button = SNew(SButton).OnClicked_Lambda([&Clicks] { ++Clicks; return FReply::Handled(); });
	FAcUiSlateTestHost Host(Button);
	FPadGateTest Pad;
	Pad.Recorder->bTakes = false;
	Pad.Slate.SetKeyboardFocus(Button);
	Pad.Press(Accept);
	TestTrue(TEXT("A presses the menu's button"), Button->IsPressed());
	Pad.Leave();
	TestFalse(TEXT("focus gone lets go of it"), Button->IsPressed());
	TestTrue(TEXT("which keeps the keyboard"), Button->HasKeyboardFocus());
	Pad.Release(Accept);
	Pad.Press(Accept);
	Pad.Release(Accept);
	TestEqual(TEXT("and nothing was clicked"), Clicks, 0);
	Pad.bFocused = true;
	Pad.Press(Accept);
	Pad.Release(Accept);
	TestEqual(TEXT("back in front, A clicks"), Clicks, 1);
	return true;
}

#endif
