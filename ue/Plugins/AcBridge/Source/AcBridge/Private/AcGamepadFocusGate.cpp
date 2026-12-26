#include "AcGamepadFocusGate.h"

#include "AcGamepad.h"
#include "AcUiFocusPolicy.h"

#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "UObject/NameTypes.h"
#include "Widgets/SWidget.h"

FAcGamepadFocusGate::FAcGamepadFocusGate(TFunction<bool()> InHasFocus, TFunction<float()> InStickDeadZone)
	: HasFocus(MoveTemp(InHasFocus))
	, StickDeadZone(MoveTemp(InStickDeadZone))
{
}

bool FAcGamepadFocusGate::IsAway()
{
	// The pad is read before the frame's tick, so the first press after the return asks for itself.
	if (bAway && HasFocus())
	{
		bAway = false;
		UnfocusedSeconds = 0.0f;
	}
	return bAway;
}

void FAcGamepadFocusGate::Advance(float DeltaSeconds, FSlateApplication& Slate)
{
	// A stalled frame says nothing about how long a control was silent.
	const float Seconds = FMath::Min(DeltaSeconds, 0.1f);
	// Slate reads no pad behind a modal window, so silence then is no release.
	const float Silence = Slate.GetActiveModalWindow() ? 0.0f : Seconds;
	for (TMap<FControl, FHeld>::TIterator Each = Held.CreateIterator(); Each; ++Each)
	{
		Each->Value.SilentSeconds += Silence;
		if (Each->Value.bIgnored && Each->Value.SilentSeconds > SilenceSeconds)
		{
			Each.RemoveCurrent();
		}
	}
	UnfocusedSeconds = HasFocus() ? 0.0f : UnfocusedSeconds + Seconds;
	if (!IsAway() && UnfocusedSeconds > GraceSeconds)
	{
		bAway = true;
		LetGo(Slate);
	}
}

void FAcGamepadFocusGate::LetGo(FSlateApplication& Slate)
{
	TMap<FControl, FHeld> Down;
	for (TPair<FControl, FHeld>& Each : Held)
	{
		if (!Each.Value.bIgnored)
		{
			Down.Add(Each.Key, Each.Value);
			Each.Value.bIgnored = true;
			Each.Value.SilentSeconds = 0.0f;
		}
	}
	TGuardValue<bool> Guard(bLettingGo, true);
	const FModifierKeysState Modifiers = Slate.GetModifierKeys();
	for (const TPair<FControl, FHeld>& Each : Down)
	{
		const FInputDeviceId Device = Each.Key.Key;
		const FKey Key = Each.Key.Value;
		const auto Center = [&](const FKey& Axis)
		{
			Slate.ProcessAnalogInputEvent(FAnalogInputEvent(Axis, Modifiers, Device, false, 0, 0, 0.0f, Each.Value.User));
		};
		if (AcGamepad::IsWholeStick(Key))
		{
			const bool bLeft = Key == EKeys::Gamepad_Left2D;
			Center(bLeft ? EKeys::Gamepad_LeftX : EKeys::Gamepad_RightX);
			Center(bLeft ? EKeys::Gamepad_LeftY : EKeys::Gamepad_RightY);
			continue;
		}
		if (Key.IsAnalog())
		{
			Center(Key);
			continue;
		}
		const FKeyEvent Release(Key, Modifiers, Device, false, 0, 0, Each.Value.User);
		if (Slate.GetNavigationActionFromKey(Release) == EUINavigationAction::Accept)
		{
			// A menu button clicks as its key comes up. Losing the focus lets go of it without a click.
			static const FName ViewportType(TEXT("SViewport"));
			const uint32 User = Release.GetUserIndex();
			const TSharedPtr<SWidget> Focused = Slate.GetUserFocusedWidget(User);
			if (Focused && Focused->GetType() != ViewportType && !AcUiFocusPolicy::IsTextEntryWidget(*Focused))
			{
				Slate.ClearUserFocus(User, EFocusCause::SetDirectly);
				Slate.SetUserFocus(User, Focused, EFocusCause::Navigation);
			}
		}
		Slate.ProcessKeyUpEvent(Release);
	}
}

bool FAcGamepadFocusGate::HandleKeyDownEvent(FSlateApplication&, const FKeyEvent& Event)
{
	if (bLettingGo || !Event.GetKey().IsGamepadKey())
	{
		return false;
	}
	const bool bIsAway = IsAway();
	FHeld& Control = Held.FindOrAdd(FControl(Event.GetInputDeviceId(), Event.GetKey()));
	Control.User = Event.GetUserIndex();
	Control.SilentSeconds = 0.0f;
	// A fresh press here means the last one's release was missed.
	Control.bIgnored = bIsAway || (Control.bIgnored && Event.IsRepeat());
	return Control.bIgnored;
}

bool FAcGamepadFocusGate::HandleKeyUpEvent(FSlateApplication&, const FKeyEvent& Event)
{
	if (bLettingGo || !Event.GetKey().IsGamepadKey())
	{
		return false;
	}
	FHeld Control;
	Held.RemoveAndCopyValue(FControl(Event.GetInputDeviceId(), Event.GetKey()), Control);
	return IsAway() || Control.bIgnored;
}

bool FAcGamepadFocusGate::HandleAnalogInputEvent(FSlateApplication&, const FAnalogInputEvent& Event)
{
	const FKey Key = Event.GetKey();
	if (bLettingGo || !Key.IsGamepadKey())
	{
		return false;
	}
	const bool bIsAway = IsAway();
	const FKey Whole = AcGamepad::WholeStick(Key);
	const FControl Control(Event.GetInputDeviceId(), Whole);
	FHeld& State = Held.FindOrAdd(Control);
	State.User = Event.GetUserIndex();
	State.SilentSeconds = 0.0f;
	State.bIgnored |= bIsAway;
	const bool bVertical = Key == EKeys::Gamepad_LeftY || Key == EKeys::Gamepad_RightY;
	(bVertical ? State.Value.Y : State.Value.X) = Event.GetAnalogValue();
	if (State.Value.Size() > StickDeadZone())
	{
		return State.bIgnored;
	}
	Held.Remove(Control);
	// A stick at rest off center can hold a direction's button down for good; it is as released as the stick.
	for (TMap<FControl, FHeld>::TIterator Each = Held.CreateIterator(); Each; ++Each)
	{
		if (Each->Value.bIgnored && Each->Key.Key == Control.Key && AcGamepad::WholeStick(Each->Key.Value) == Whole)
		{
			Each.RemoveCurrent();
		}
	}
	return bIsAway;
}
