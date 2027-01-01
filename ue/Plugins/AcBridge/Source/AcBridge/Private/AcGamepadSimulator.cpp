// ac.Gamepad.Sim: a gamepad played from a script through Slate's own controller events, for checking gamepad play (#9506)
// where no pad is attached. Editor builds only.

#if WITH_EDITOR

#include "AcBridgeInput.h"
#include "AcBridgeInputLog.h"
#include "AcBridgeSubsystem.h"
#include "AcGamepadVibrationDomain.h"

#include "Containers/Ticker.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/IConsoleManager.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SViewport.h"
#include "Widgets/Text/STextBlock.h"

struct FAcSimulatedStick
{
	FKey X;
	FKey Y;
	FKey Up;
	FKey Down;
	FKey Left;
	FKey Right;
	/** XInput's threshold for the direction buttons it sends beside the axes. */
	float ButtonThreshold = 0.0f;
	FVector2D Value{FVector2D::ZeroVector};
	/** Off its middle when last sent. */
	bool bSent = false;
};

class FAcGamepadSimulator final
{
public:
	FAcGamepadSimulator()
		: Left{EKeys::Gamepad_LeftX, EKeys::Gamepad_LeftY, EKeys::Gamepad_LeftStick_Up, EKeys::Gamepad_LeftStick_Down,
			EKeys::Gamepad_LeftStick_Left, EKeys::Gamepad_LeftStick_Right, 7849.0f / 32767.0f}
		, Right{EKeys::Gamepad_RightX, EKeys::Gamepad_RightY, EKeys::Gamepad_RightStick_Up, EKeys::Gamepad_RightStick_Down,
			EKeys::Gamepad_RightStick_Left, EKeys::Gamepad_RightStick_Right, 8689.0f / 32767.0f}
	{
	}

	void Start(const TArray<FString>& Script, UWorld* InWorld)
	{
		Stop();
		World = InWorld;
		Steps = Script;
		if (UAcBridgeInput* Input = FindInput())
		{
			Input->SetDiagnosticPlatformFocusOverride(true);
		}
		FSlateApplication::Get().SetAllUserFocusToGameViewport();
		// A real push passes through the values between; one step of a script does not, so its first needs a start.
		Left.bSent = Right.bSent = true;
		SendSticks();
		if (UGameViewportClient* Viewport = World->GetGameViewport())
		{
			SAssignNew(Readout, SBox).HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(0.0f, 4.0f, 0.0f, 0.0f)
				.Visibility(EVisibility::HitTestInvisible)
			[
				SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
					.BorderBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.65f)).Padding(12.0f, 6.0f)
				[
					SAssignNew(ReadoutText, STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Mono", 13))
						.ColorAndOpacity(FLinearColor::White)
				]
			];
			Viewport->AddViewportWidgetContent(Readout.ToSharedRef(), 20000);
		}
		Ticker = FTSTicker::GetCoreTicker().AddTicker(
			FTickerDelegate::CreateRaw(this, &FAcGamepadSimulator::Tick));
	}

	void Stop()
	{
		if (!Ticker.IsValid())
		{
			return;
		}
		FTSTicker::RemoveTicker(Ticker);
		Ticker.Reset();
		Left.Value = Right.Value = FVector2D::ZeroVector;
		SendSticks();
		for (const FKey& Key : TArray<FKey>(Held.Array()))
		{
			SendButton(Key, false);
		}
		for (const FKey& Key : TArray<FKey>(HeldKeyboard.Array()))
		{
			SendKeyboardKey(Key, false);
		}
		if (UAcBridgeInput* Input = FindInput())
		{
			Input->SetDiagnosticPlatformFocusOverride(false);
		}
		UGameViewportClient* Viewport = World.IsValid() ? World->GetGameViewport() : nullptr;
		if (Viewport && Readout)
		{
			Viewport->RemoveViewportWidgetContent(Readout.ToSharedRef());
		}
		Readout.Reset();
		ReadoutText.Reset();
		Steps.Reset();
		NextStep = 0;
		CursorGoal.Reset();
		WaitSeconds = 0.0f;
		ReportSeconds = 0.0f;
	}

private:
	UAcBridgeInput* FindInput() const
	{
		UAcBridgeSubsystem* Bridge = World.IsValid() ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		return Bridge ? Bridge->GetInputSource() : nullptr;
	}

	bool Tick(float DeltaSeconds)
	{
		if (!World.IsValid())
		{
			Stop();
			return false;
		}
		WaitSeconds -= DeltaSeconds;
		SteerCursor();
		while (WaitSeconds <= 0.0f && Steps.IsValidIndex(NextStep))
		{
			RunStep(Steps[NextStep++]);
		}
		SendSticks();
		Report(DeltaSeconds);
		if (WaitSeconds <= 0.0f && !Steps.IsValidIndex(NextStep))
		{
			UE_LOG(LogAcBridgeInput, Display, TEXT("AC_PAD done"));
			Stop();
			return false;
		}
		return true;
	}

	/** Pushes the left stick at the window cursor's goal, a share of the view, as a hand would: slower as it nears. */
	void SteerCursor()
	{
		const UAcBridgeInput* Input = CursorGoal ? FindInput() : nullptr;
		if (!Input)
		{
			return;
		}
		const UGameViewportClient* Viewport = World->GetGameViewport();
		const TSharedPtr<SViewport> Screen = Viewport ? Viewport->GetGameViewportWidget() : nullptr;
		if (!Screen || WaitSeconds <= 0.0f)
		{
			CursorGoal.Reset();
			Left.Value = FVector2D::ZeroVector;
			return;
		}
		const FGeometry& View = Screen->GetCachedGeometry();
		const FVector2D Size(View.GetAbsoluteSize());
		const FVector2D Away = FVector2D(View.GetAbsolutePosition()) + *CursorGoal * Size - Input->GetGamepadCursor().GetPosition();
		const double Distance = Away.Size();
		if (Distance < 5.0)
		{
			CursorGoal.Reset();
			Left.Value = FVector2D::ZeroVector;
			WaitSeconds = 0.0f;
			return;
		}
		const double Push = FMath::Clamp(Distance / (Size.Y * 0.3), 0.55, 1.0);
		Left.Value = FVector2D(Away.X, -Away.Y) / Distance * Push;
	}

	void RunStep(const FString& Step)
	{
		FString Name;
		FString Value;
		if (Step.StartsWith(TEXT("+")) || Step.StartsWith(TEXT("-")))
		{
			const FKey* const Button = ButtonNames().Find(Step.Mid(1));
			FString Keyboard = Step.Mid(1);
			if (Keyboard.RemoveFromStart(TEXT("key:")))
			{
				SendKeyboardKey(FKey(FName(Keyboard)), Step[0] == TEXT('+'));
			}
			else if (Button)
			{
				SendButton(*Button, Step[0] == TEXT('+'));
			}
		}
		else if (Step.Split(TEXT("="), &Name, &Value))
		{
			if (Name == TEXT("wait"))
			{
				WaitSeconds = FCString::Atof(*Value);
				return;
			}
			if (Name == TEXT("focus"))
			{
				if (UAcBridgeInput* Input = FindInput())
				{
					Input->SetDiagnosticPlatformFocusOverride(Value != TEXT("0"));
				}
				return;
			}
			FString X;
			FString Y;
			if (Name == TEXT("to") && Value.Split(TEXT("/"), &X, &Y))
			{
				constexpr float MostSeconds = 4.0f;
				CursorGoal = FVector2D(FCString::Atof(*X), FCString::Atof(*Y));
				WaitSeconds = MostSeconds;
				return;
			}
			if (Value.Split(TEXT("/"), &X, &Y) && (Name == TEXT("ls") || Name == TEXT("rs")))
			{
				(Name == TEXT("ls") ? Left : Right).Value = FVector2D(FCString::Atof(*X), FCString::Atof(*Y));
			}
		}
	}

	static const TMap<FString, FKey>& ButtonNames()
	{
		static const TMap<FString, FKey> Buttons = {
			{TEXT("A"), EKeys::Gamepad_FaceButton_Bottom}, {TEXT("B"), EKeys::Gamepad_FaceButton_Right},
			{TEXT("X"), EKeys::Gamepad_FaceButton_Left}, {TEXT("Y"), EKeys::Gamepad_FaceButton_Top},
			{TEXT("LB"), EKeys::Gamepad_LeftShoulder}, {TEXT("RB"), EKeys::Gamepad_RightShoulder},
			{TEXT("LT"), EKeys::Gamepad_LeftTrigger}, {TEXT("RT"), EKeys::Gamepad_RightTrigger},
			{TEXT("L3"), EKeys::Gamepad_LeftThumbstick}, {TEXT("R3"), EKeys::Gamepad_RightThumbstick},
			{TEXT("Up"), EKeys::Gamepad_DPad_Up}, {TEXT("Down"), EKeys::Gamepad_DPad_Down},
			{TEXT("Left"), EKeys::Gamepad_DPad_Left}, {TEXT("Right"), EKeys::Gamepad_DPad_Right},
			{TEXT("Back"), EKeys::Gamepad_Special_Left}, {TEXT("Start"), EKeys::Gamepad_Special_Right}};
		return Buttons;
	}

	void SendButton(const FKey& Key, bool bDown)
	{
		if (!Key.IsValid() || Held.Contains(Key) == bDown)
		{
			return;
		}
		const IPlatformInputDeviceMapper& Devices = IPlatformInputDeviceMapper::Get();
		if (bDown)
		{
			Held.Add(Key);
			FSlateApplication::Get().OnControllerButtonPressed(Key.GetFName(), Devices.GetPrimaryPlatformUser(),
				Devices.GetDefaultInputDevice(), false);
		}
		else
		{
			Held.Remove(Key);
			FSlateApplication::Get().OnControllerButtonReleased(Key.GetFName(), Devices.GetPrimaryPlatformUser(),
				Devices.GetDefaultInputDevice(), false);
		}
	}

	/** For the same way by keyboard, to compare a stick with (#10021). */
	void SendKeyboardKey(const FKey& Key, bool bDown)
	{
		if (!Key.IsValid() || Key.IsGamepadKey() || HeldKeyboard.Contains(Key) == bDown)
		{
			return;
		}
		const FKeyEvent Event(Key, FModifierKeysState(), FSlateApplication::Get().GetUserIndexForKeyboard(), false, 0, 0);
		if (bDown)
		{
			HeldKeyboard.Add(Key);
			FSlateApplication::Get().ProcessKeyDownEvent(Event);
		}
		else
		{
			HeldKeyboard.Remove(Key);
			FSlateApplication::Get().ProcessKeyUpEvent(Event);
		}
	}

	void SendSticks()
	{
		for (FAcSimulatedStick* Stick : {&Left, &Right})
		{
			// As XInput: every poll while the stick is off center, and once more as it returns.
			const bool bCentered = Stick->Value.IsZero();
			if (bCentered && !Stick->bSent)
			{
				continue;
			}
			Stick->bSent = !bCentered;
			const IPlatformInputDeviceMapper& Devices = IPlatformInputDeviceMapper::Get();
			const FPlatformUserId User = Devices.GetPrimaryPlatformUser();
			const FInputDeviceId Device = Devices.GetDefaultInputDevice();
			FSlateApplication::Get().OnControllerAnalog(Stick->X.GetFName(), User, Device, static_cast<float>(Stick->Value.X));
			FSlateApplication::Get().OnControllerAnalog(Stick->Y.GetFName(), User, Device, static_cast<float>(Stick->Value.Y));
			SendButton(Stick->Up, Stick->Value.Y > Stick->ButtonThreshold);
			SendButton(Stick->Down, Stick->Value.Y < -Stick->ButtonThreshold);
			SendButton(Stick->Left, Stick->Value.X < -Stick->ButtonThreshold);
			SendButton(Stick->Right, Stick->Value.X > Stick->ButtonThreshold);
		}
	}

	void Report(float DeltaSeconds)
	{
		const UAcBridgeInput* Input = FindInput();
		if (!Input)
		{
			return;
		}
		int32 Pending = 0;
		uint32 Sequence = 0;
		bool bCoreMovement = false;
		float LastDistance = 0.0f;
		float MaximumDistance = 0.0f;
		uint32 Corrections = 0;
		Input->GetNativeGameplayStatusForDiagnostics(Pending, Sequence, bCoreMovement, LastDistance, MaximumDistance,
			Corrections);
		TArray<FString> Buttons;
		for (const FKey& Key : Held)
		{
			if (const FString* Name = ButtonNames().FindKey(Key))
			{
				Buttons.Add(*Name);
			}
		}
		const UAcGamepadVibrationDomain* const Vibration = World->GetSubsystem<UAcBridgeSubsystem>()->GetDomain<UAcGamepadVibrationDomain>();
		const FAcGamepadVibration::FMotors Motors = Vibration ? Vibration->GetMotors() : FAcGamepadVibration::FMotors();
		StrongestLarge = FMath::Max(StrongestLarge, Motors.Large);
		StrongestSmall = FMath::Max(StrongestSmall, Motors.Small);
		const auto Bar = [](float Value) { return FString::ChrN(FMath::RoundToInt32(Value * 20.0f), TEXT('#')); };
		const FString Text = FString::Printf(
			TEXT("Left stick %+.2f %+.2f   Right stick %+.2f %+.2f   Button %-5s\nLast device: %s   Server corrections: %u   Off by %.2f m\nVibration   left %.2f %-20s right %.2f %-20s   %s"),
			Left.Value.X, Left.Value.Y, Right.Value.X, Right.Value.Y, *FString::Join(Buttons, TEXT(" ")),
			Input->GetLastInputDevice() == EAcInputDevice::Gamepad ? TEXT("gamepad") : TEXT("mouse and keyboard"),
			Corrections, LastDistance, Motors.Large, *Bar(Motors.Large), Motors.Small, *Bar(Motors.Small),
			Input->GetGamepadLockOn().IsLocked() ? TEXT("Locked on") : TEXT("         "));
		if (ReadoutText)
		{
			ReadoutText->SetText(FText::FromString(Text));
		}
		ReportSeconds -= DeltaSeconds;
		if (ReportSeconds <= 0.0f)
		{
			ReportSeconds = 0.25f;
			UE_LOG(LogAcBridgeInput, Display, TEXT("AC_PAD %s (most %.2f m, vibration %.2f %.2f)"), *Text.Replace(TEXT("\n"), TEXT("   ")), MaximumDistance,
				StrongestLarge, StrongestSmall);
			StrongestLarge = StrongestSmall = 0.0f;
		}
	}

	TOptional<FVector2D> CursorGoal;
	FAcSimulatedStick Left;
	FAcSimulatedStick Right;
	TSet<FKey> Held;
	TSet<FKey> HeldKeyboard;
	TWeakObjectPtr<UWorld> World;
	TSharedPtr<SWidget> Readout;
	TSharedPtr<STextBlock> ReadoutText;
	TArray<FString> Steps;
	int32 NextStep = 0;
	float WaitSeconds = 0.0f;
	float ReportSeconds = 0.0f;
	/** Since the last line logged. */
	float StrongestLarge = 0.0f;
	float StrongestSmall = 0.0f;
	FTSTicker::FDelegateHandle Ticker;
};

static FAutoConsoleCommandWithWorldAndArgs CmdGamepadSimulate(
	TEXT("ac.Gamepad.Sim"),
	TEXT("Play a gamepad from steps run in order: ls=X/Y and rs=X/Y set a stick, +A and -A press and let go (A B X Y LB RB ")
	TEXT("LT RT L3 R3 Up Down Left Right Back Start), +key:W and -key:W a keyboard key, to=X/Y moves the window cursor to a share of the view (0 to 1) with the left stick, focus=0 and focus=1 stop and start passing for a window in front (#9732), wait=SECONDS. No steps: let go of everything."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateStatic([](const TArray<FString>& Args, UWorld* World)
	{
		static FAcGamepadSimulator Simulator;
		if (Args.IsEmpty() || !World || !FSlateApplication::IsInitialized())
		{
			Simulator.Stop();
			return;
		}
		Simulator.Start(Args, World);
	}));

#endif
