#include "AcGamepadCursor.h"

#include "AcGamepad.h"
#include "AcHudPanel.h"
#include "AcUiWindowManager.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/SlateUser.h"
#include "Layout/WidgetPath.h"
#include "Widgets/SViewport.h"

void FAcGamepadCursor::Follow(bool bCanUse, bool bPadInUse, TConstArrayView<const void*> OpenWindows)
{
	bool bOpened = false;
	for (const void* Window : OpenWindows)
	{
		bOpened |= !KnownWindows.Contains(Window);
	}
	if (bOpened)
	{
		bWaitsForRest |= !bOn;
		bWanted = true;
	}
	else if (OpenWindows.IsEmpty() && !KnownWindows.IsEmpty())
	{
		bWanted = false;
	}
	KnownWindows.Reset();
	KnownWindows.Append(OpenWindows);
	SetOn(bWanted && bCanUse && bPadInUse);
}

void FAcGamepadCursor::Toggle()
{
	if (bOn)
	{
		Dismiss();
	}
	else
	{
		bWaitsForRest = true;
		bWanted = true;
	}
}

void FAcGamepadCursor::Dismiss()
{
	bWanted = false;
	SetOn(false);
}

bool FAcGamepadCursor::GiveWay()
{
	const bool bWasOn = bOn;
	SetOn(false);
	return bWasOn;
}

void FAcGamepadCursor::SetOn(bool bNewOn)
{
	if (bOn == bNewOn)
	{
		return;
	}
	const bool bSlate = FSlateApplication::IsInitialized();
	if (bNewOn)
	{
		bOn = true;
		if (bSlate)
		{
			// Drawn by the system where the mouse was left, it would stay on screen beside this one.
			FSlateApplication::Get().SetPlatformCursorVisibility(false);
			FSlateApplication::Get().UsePlatformCursorForCursorUser(false);
			SendMove();
		}
		return;
	}
	if (bSlate)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		// An item still in hand goes back: letting go of it here could drop it on the ground.
		if (Slate.IsDragDropping() && !Held.IsEmpty())
		{
			Slate.CancelDragDrop();
		}
		for (const FKey& Button : TArray<FKey>(Held.Array()))
		{
			SendButton(Button, false);
		}
		Slate.UsePlatformCursorForCursorUser(true);
		Slate.SetPlatformCursorVisibility(true);
	}
	bOn = false;
	Held.Reset();
	FullSeconds = 0.0;
	WheelNotches = 0.0;
	TabStep = 0;
	bDetail = false;
}

bool FAcGamepadCursor::Press(const FKey& Key, bool bRepeat)
{
	if (bRepeat)
	{
		return Taken.Contains(Key);
	}
	Taken.Remove(Key);
	if (!bOn)
	{
		return false;
	}
	if (Key == EKeys::Gamepad_FaceButton_Bottom)
	{
		// Already down with an item picked up by its mark: this press's release puts it down.
		if (!IsPressed())
		{
			SendButton(EKeys::LeftMouseButton, true);
		}
	}
	else if (Key == EKeys::Gamepad_FaceButton_Left)
	{
		SendButton(EKeys::RightMouseButton, true);
	}
	else if (Key == EKeys::Gamepad_FaceButton_Top)
	{
		SendDoubleClick();
	}
	else if (Key == EKeys::Gamepad_LeftShoulder || Key == EKeys::Gamepad_RightShoulder)
	{
		TabStep += Key == EKeys::Gamepad_LeftShoulder ? -1 : 1;
	}
	else if (Key == EKeys::Gamepad_RightThumbstick)
	{
		bDetail = !bDetail;
	}
	// Targeting, the combat stance and Slate's own stick navigation wait until the cursor is off.
	else if (Key != EKeys::Gamepad_DPad_Up && Key != EKeys::Gamepad_DPad_Down && AcGamepad::WholeStick(Key) == Key)
	{
		return false;
	}
	Taken.Add(Key);
	return true;
}

bool FAcGamepadCursor::Release(const FKey& Key)
{
	if (Taken.Remove(Key) == 0)
	{
		return false;
	}
	if (Key == EKeys::Gamepad_FaceButton_Bottom)
	{
		bClicked = bOn;
		SendButton(EKeys::LeftMouseButton, false);
	}
	else if (Key == EKeys::Gamepad_FaceButton_Left)
	{
		SendButton(EKeys::RightMouseButton, false);
	}
	return true;
}

void FAcGamepadCursor::NoteStick(const FKey& Key, float Value)
{
	if (Key == EKeys::Gamepad_LeftX)
	{
		LeftStick.X = Value;
	}
	else if (Key == EKeys::Gamepad_LeftY)
	{
		LeftStick.Y = Value;
	}
	else if (Key == EKeys::Gamepad_RightY)
	{
		RightStickY = Value;
	}
}

double FAcGamepadCursor::Speed(double Push, double FullSeconds, double ViewHeight, bool bOverControl)
{
	// A light push places it on a small control; held at the edge it picks up speed to cross the screen.
	constexpr double ViewsPerSecond = 0.85;
	constexpr double CurvePower = 1.5;
	constexpr double RunUpDelay = 0.2;
	constexpr double RunUpSeconds = 0.5;
	constexpr double RunUpGain = 1.0;
	constexpr double ControlDrag = 0.7;
	const double RunUp = FMath::Clamp((FullSeconds - RunUpDelay) / RunUpSeconds, 0.0, 1.0);
	return ViewHeight * ViewsPerSecond * FMath::Pow(FMath::Clamp(Push, 0.0, 1.0), CurvePower) *
		(1.0 + RunUpGain * RunUp) * (bOverControl && RunUp < 1.0 ? ControlDrag : 1.0);
}

void FAcGamepadCursor::Move(const FBox2D& View, float StickDeadZone, float DeltaSeconds)
{
	if (!bOn || !View.bIsValid || View.GetSize().GetMin() <= 2.0)
	{
		return;
	}
	FVector2D Stick = AcGamepad::ApplyDeadZone(LeftStick, StickDeadZone);
	if (bWaitsForRest)
	{
		bWaitsForRest = !Stick.IsZero();
		Stick = FVector2D::ZeroVector;
	}
	const double Push = Stick.Size();
	FullSeconds = Push > 0.95 ? FullSeconds + DeltaSeconds : 0.0;
	if (Push > 0.0)
	{
		bool bOverControl = false;
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication& Slate = FSlateApplication::Get();
			const FWidgetPath Path = Slate.LocateWindowUnderMouse(Position, Slate.GetInteractiveTopLevelWindows(), false,
				FSlateApplication::CursorUserIndex);
			bOverControl = Path.IsValid() && Path.GetLastWidget()->IsInteractable();
		}
		Position += FVector2D(Stick.X, -Stick.Y) / Push *
			(Speed(Push, FullSeconds, View.GetSize().Y, bOverControl) * DeltaSeconds);
	}
	Position = FVector2D(FMath::Clamp(Position.X, View.Min.X + 1.0, View.Max.X - 2.0),
		FMath::Clamp(Position.Y, View.Min.Y + 1.0, View.Max.Y - 2.0));
	SendMove();
	Scroll(StickDeadZone, DeltaSeconds);
}

bool FAcGamepadCursor::Scroll(float StickDeadZone, float DeltaSeconds, const TOptional<FVector2D>& At)
{
	const double Push = AcGamepad::ApplyDeadZone(FVector2D(0.0, RightStickY), StickDeadZone).Y;
	if (Push == 0.0)
	{
		WheelNotches = 0.0;
		return false;
	}
	// The first notch comes with the push, the rest at a rate that follows it.
	constexpr double SlowNotches = 3.0;
	constexpr double FastNotches = 14.0;
	WheelNotches = WheelNotches == 0.0 ? 1.0
		: WheelNotches + FMath::Lerp(SlowNotches, FastNotches, FMath::Square(Push)) * DeltaSeconds;
	const bool bTurned = WheelNotches >= 1.0;
	while (WheelNotches >= 1.0)
	{
		// Never back to exactly nothing, which is a stick at rest.
		WheelNotches = FMath::Max(WheelNotches - 1.0, UE_DOUBLE_SMALL_NUMBER);
		SendWheel(Push > 0.0 ? 1.0f : -1.0f, At.Get(Position));
	}
	return bTurned;
}

void FAcGamepadCursor::Click(const FKey& Button)
{
	SendButton(Button, true);
	SendButton(Button, false);
}

void FAcGamepadCursor::HoldNoMore()
{
	if (IsPressed())
	{
		FSlateApplication::Get().ReleaseAllPointerCapture(FSlateApplication::CursorUserIndex);
		SendButton(EKeys::LeftMouseButton, false);
	}
}

void FAcGamepadCursor::PlaceAt(const FVector2D& NewPosition)
{
	Position = NewPosition;
	if (bOn)
	{
		SendMove();
	}
}

int32 FAcGamepadCursor::TakeTabStep()
{
	const int32 Step = TabStep;
	TabStep = 0;
	return Step;
}

bool FAcGamepadCursor::TakeClick()
{
	const bool bResult = bClicked;
	bClicked = false;
	return bResult;
}

bool FAcGamepadCursor::IsOverInterface() const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (InterfaceForTest)
	{
		return InterfaceForTest->IsInside(Position);
	}
#endif
	if (UAcHudPanel::IsPointerOverHud(Position))
	{
		return true;
	}
	// A dropdown's open list may lie over the world, outside every panel.
	FSlateApplication& Slate = FSlateApplication::Get();
	if (!Slate.AnyMenusVisible())
	{
		return false;
	}
	const FWidgetPath Path = Slate.LocateWindowUnderMouse(Position, Slate.GetInteractiveTopLevelWindows(), false,
		FSlateApplication::CursorUserIndex);
	return Path.IsValid() && Path.GetLastWidget() != Slate.GetGameViewport();
}

static FPointerEvent MakeCursorEvent(const FVector2D& Position, const FVector2D& Previous, const TSet<FKey>& Held,
	const FKey& Button, float Wheel = 0.0f)
{
	return FPointerEvent(FSlateApplication::CursorUserIndex, FSlateApplication::CursorPointerIndex, Position, Previous,
		Held, Button, Wheel, FModifierKeysState());
}

void FAcGamepadCursor::SendButton(const FKey& Button, bool bDown)
{
	if (!FSlateApplication::IsInitialized() || (!bDown && !Held.Contains(Button)))
	{
		return;
	}
	if (bDown && !IsOverInterface())
	{
		// The world is not pressed, but a menu open beside it closes as it would for the mouse.
		UAcUiWindowManager::DismissAllMenus();
		return;
	}
	const TGuardValue<bool> Sending(bSending, true);
	FSlateApplication& Slate = FSlateApplication::Get();
	if (bDown)
	{
		Held.Add(Button);
		Slate.ProcessMouseButtonDownEvent(nullptr, MakeCursorEvent(Position, Position, Held, Button));
	}
	else
	{
		// Always sent, wherever the pointer is by now: a drag ends where it is let go.
		Held.Remove(Button);
		Slate.ProcessMouseButtonUpEvent(MakeCursorEvent(Position, Position, Held, Button));
	}
}

void FAcGamepadCursor::SendDoubleClick()
{
	if (!Held.IsEmpty())
	{
		return;
	}
	SendButton(EKeys::LeftMouseButton, true);
	if (!IsPressed())
	{
		return;
	}
	SendButton(EKeys::LeftMouseButton, false);
	// The first click may have closed what it was on.
	if (!bOn || !IsOverInterface())
	{
		return;
	}
	const TGuardValue<bool> Sending(bSending, true);
	Held.Add(EKeys::LeftMouseButton);
	FSlateApplication::Get().ProcessMouseButtonDoubleClickEvent(nullptr,
		MakeCursorEvent(Position, Position, Held, EKeys::LeftMouseButton));
	SendButton(EKeys::LeftMouseButton, false);
}

void FAcGamepadCursor::SendMove()
{
	const FVector2D Pixel(FMath::FloorToDouble(Position.X), FMath::FloorToDouble(Position.Y));
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSharedPtr<FSlateUser> User = Slate.GetCursorUser();
	if (!User || Pixel == FVector2D(User->GetCursorPosition()))
	{
		return;
	}
	// A nudged mouse gives Slate its own cursor back, which must not be moved.
	Slate.UsePlatformCursorForCursorUser(false);
	const TGuardValue<bool> Sending(bSending, true);
	User->SetCursorPosition(Pixel);
	Slate.ProcessMouseMoveEvent(MakeCursorEvent(Pixel, SentPosition, Held, EKeys::Invalid));
	SentPosition = Pixel;
}

void FAcGamepadCursor::SendWheel(float Notches, const FVector2D& At)
{
	if (!FSlateApplication::IsInitialized() || !IsOverInterface())
	{
		return;
	}
	const TGuardValue<bool> Sending(bSending, true);
	FSlateApplication::Get().ProcessMouseWheelOrGestureEvent(
		MakeCursorEvent(At, At, Held, EKeys::MouseWheelAxis, Notches), nullptr);
}
