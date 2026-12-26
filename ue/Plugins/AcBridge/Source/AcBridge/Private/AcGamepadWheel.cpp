#include "AcGamepadWheel.h"

#include "AcGamepad.h"
#include "AcShellGamepad.h"

#include "Math/UnrealMathUtility.h"

/** How far a stick is pushed to point at a place. */
static constexpr double PointingPush = 0.5;
/** A stick springs back a moment before or after its thumb's partner lets the button go. */
static constexpr float SpringBackSeconds = 0.15f;
/** A stick already pushed as the button goes down points only once it has been moved this far. */
static constexpr double MovedPush = 0.6;

void FAcGamepadWheel::Hold(const FKeyEvent& Event, bool bAtOnce)
{
	Held = Event;
	Taken.Add(Event.GetKey());
	Seconds = 0.0f;
	for (FStick* Stick : {&Left, &Right})
	{
		Stick->Before = Stick->Value;
	}
	if (bAtOnce)
	{
		Open();
	}
}

void FAcGamepadWheel::Open()
{
	bOpen = true;
	Marked = INDEX_NONE;
	bByStick = false;
	Directions.Reset();
	RestSeconds = 0.0f;
	Left.bHeld = !bRightStickOnly;
	Right.bHeld = true;
}

void FAcGamepadWheel::Close()
{
	bOpen = false;
	Held.Reset();
	Marked = INDEX_NONE;
	Directions.Reset();
}

bool FAcGamepadWheel::Press(const FKey& Key, bool bRepeat)
{
	if (bRepeat)
	{
		return Taken.Contains(Key);
	}
	if (!bOpen || !Key.IsGamepadKey())
	{
		Taken.Remove(Key);
		return false;
	}
	Taken.Add(Key);
	if (Key == EKeys::Gamepad_FaceButton_Right)
	{
		Close();
	}
	else if (Key == EKeys::Gamepad_FaceButton_Top && !bRightStickOnly)
	{
		bChat = true;
		Close();
	}
	else if (Key == EKeys::Gamepad_FaceButton_Bottom && Marked != INDEX_NONE)
	{
		Chosen = Marked;
		Close();
	}
	else if (!bRightStickOnly && AcGamepad::WholeStick(Key) == Key && AcShellGamepad::FindDirection(Key) != FIntPoint::ZeroValue)
	{
		Directions.Add(Key);
	}
	return true;
}

bool FAcGamepadWheel::Release(const FKey& Key)
{
	Directions.Remove(Key);
	if (Held && Held->GetKey() == Key)
	{
		if (bOpen)
		{
			Chosen = Marked;
		}
		else
		{
			Tapped = Held;
		}
		Close();
	}
	return Taken.Remove(Key) > 0;
}

void FAcGamepadWheel::NoteStick(const FKey& Key, float Value)
{
	if (!bRightStickOnly && (Key == EKeys::Gamepad_LeftX || Key == EKeys::Gamepad_LeftY))
	{
		(Key == EKeys::Gamepad_LeftX ? Left.Value.X : Left.Value.Y) = Value;
	}
	else if (Key == EKeys::Gamepad_RightX || Key == EKeys::Gamepad_RightY)
	{
		(Key == EKeys::Gamepad_RightX ? Right.Value.X : Right.Value.Y) = Value;
	}
}

FVector2D FAcGamepadWheel::FindPush(float StickDeadZone)
{
	FVector2D Furthest{FVector2D::ZeroVector};
	for (FStick* Stick : {&Left, &Right})
	{
		if (Stick->Value.Size() <= StickDeadZone || FVector2D::Distance(Stick->Value, Stick->Before) >= MovedPush)
		{
			Stick->Before = FVector2D::ZeroVector;
		}
		if (Stick->Before.Size() <= StickDeadZone && Stick->Value.SizeSquared() > Furthest.SizeSquared())
		{
			Furthest = Stick->Value;
		}
	}
	return Furthest.Size() >= PointingPush ? Furthest : FVector2D::ZeroVector;
}

int32 FAcGamepadWheel::FindPlace(const FVector2D& Push, int32 PlaceCount)
{
	if (Push.IsZero() || PlaceCount <= 0)
	{
		return INDEX_NONE;
	}
	const double Turn = FMath::Atan2(Push.X, Push.Y) / UE_DOUBLE_TWO_PI;
	return (FMath::RoundToInt32(Turn * PlaceCount) + PlaceCount) % PlaceCount;
}

void FAcGamepadWheel::Tick(int32 PlaceCount, float StickDeadZone, float DeltaSeconds)
{
	const FVector2D Push = FindPush(StickDeadZone);
	if (!bOpen)
	{
		for (FStick* Stick : {&Left, &Right})
		{
			Stick->bHeld &= Stick->Value.Size() > StickDeadZone;
		}
		// Pointing already tells the hold from a tap, unless it is the first instant of one.
		constexpr float SoonestSeconds = 0.1f;
		Seconds += DeltaSeconds;
		if (!Held || (Seconds < HoldSeconds && (Seconds < SoonestSeconds || Push.IsZero())))
		{
			return;
		}
		Open();
	}
	FIntPoint Way{FIntPoint::ZeroValue};
	for (const FKey& Key : Directions)
	{
		Way += AcShellGamepad::FindDirection(Key);
	}
	if (!Push.IsZero())
	{
		Marked = FindPlace(Push, PlaceCount);
		bByStick = true;
		RestSeconds = 0.0f;
	}
	else if (Way != FIntPoint::ZeroValue)
	{
		Marked = FindPlace(FVector2D(Way.X, -Way.Y), PlaceCount);
		bByStick = false;
	}
	else if (bByStick)
	{
		RestSeconds += DeltaSeconds;
		if (RestSeconds >= SpringBackSeconds)
		{
			Marked = INDEX_NONE;
			bByStick = false;
		}
	}
}

int32 FAcGamepadWheel::TakeChosen()
{
	const int32 Taking = Chosen;
	Chosen = INDEX_NONE;
	return Taking;
}

bool FAcGamepadWheel::TakeChat()
{
	const bool bTaking = bChat;
	bChat = false;
	return bTaking;
}

TOptional<FKeyEvent> FAcGamepadWheel::TakeTap()
{
	TOptional<FKeyEvent> Taking = Tapped;
	Tapped.Reset();
	return Taking;
}
