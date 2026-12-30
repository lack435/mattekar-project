#include "AcGamepadPointer.h"

#include "MattekarCursorSubsystem.h"

#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/ICursor.h"
#include "Input/Events.h"

static const FName GamepadPointerLease(TEXT("input.gamepad"));
/** Over the shells' own (1000), which only say that the mouse may be used there. */
static constexpr int32 GamepadPointerPriority = 1100;

void FAcGamepadPointer::Follow(bool bAway, bool bPadHasCursor, UMattekarCursorSubsystem* Cursor)
{
	if (!bAway)
	{
		Return();
		return;
	}
	if (Cursor && HiddenIn.Get() != Cursor)
	{
		Cursor->SetVisibilityLease(GamepadPointerLease, false, GamepadPointerPriority, EMattekarCursorLeaseScope::Shell);
		HiddenIn = Cursor;
	}
	if (!FSlateApplication::IsInitialized())
	{
		return;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSharedPtr<ICursor> Platform = Slate.GetPlatformCursor();
	// What the mouse still holds, it lets go of first.
	if (!Platform || (!bPadHasCursor && !bParked && (!Slate.GetPressedMouseButtons().IsEmpty() || Slate.IsDragDropping())))
	{
		return;
	}
	bParked = !bPadHasCursor;
	if (bParked)
	{
		// Slate's own stand-in starts outside every window. A few small moves of the mouse give Slate the real one back.
		Slate.UsePlatformCursorForCursorUser(false);
	}
	if (Platform->GetType() != EMouseCursor::None)
	{
		Slate.SetPlatformCursorVisibility(false);
	}
}

bool FAcGamepadPointer::Return(bool bPadHadCursor)
{
	if (UMattekarCursorSubsystem* Cursor = HiddenIn.Get())
	{
		Cursor->ClearVisibilityLease(GamepadPointerLease);
	}
	HiddenIn.Reset();
	if (!bParked && !bPadHadCursor)
	{
		return false;
	}
	bParked = false;
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		Slate.UsePlatformCursorForCursorUser(true);
		Slate.SetPlatformCursorVisibility(true);
		// What it rests on knows of it before the press that brought it back.
		const FVector2D Position = Slate.GetCursorPos();
		Slate.ProcessMouseMoveEvent(FPointerEvent(Slate.GetUserIndexForMouse(), FSlateApplication::CursorPointerIndex,
			Position, Position, Slate.GetPressedMouseButtons(), EKeys::Invalid, 0.0f, Slate.GetModifierKeys()), true);
	}
	return true;
}

FPointerEvent FAcGamepadPointer::MoveToPointer(const FPointerEvent& Event)
{
	const FVector2D Position = FSlateApplication::Get().GetCursorPos();
	return FPointerEvent(Event.GetUserIndex(), Event.GetPointerIndex(), Position, Position, Event.GetPressedButtons(),
		Event.GetEffectingButton(), Event.GetWheelDelta(), Event.GetModifierKeys());
}
