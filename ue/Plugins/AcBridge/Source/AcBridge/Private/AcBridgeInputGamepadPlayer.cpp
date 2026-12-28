// UAcBridgeInput's gamepad use button with another player targeted (#10119): a tap uses as ever, held it opens the wheel of
// what can be done to that player (UAcGamepadPlayerDomain).

#include "AcBridgeInput.h"

#include "AcBridgeSubsystem.h"
#include "AcUiModel.h"
#include "Engine/World.h"

uint32 UAcBridgeInput::FindGamepadPlayer() const
{
	if (!CanUseGamepadCrosses() || GamepadCursor.IsOn() || GetLastInputDevice() != EAcInputDevice::Gamepad ||
		GamepadSpellAim.IsChoosing() || FindGamepadAim())
	{
		return 0u;
	}
	const uint32 Target = GetGamepadAimTarget();
#if WITH_DEV_AUTOMATION_TESTS
	if (GamepadPlayerForTest != 0u)
	{
		return GamepadPlayerForTest == Target ? Target : 0u;
	}
#endif
	const UWorld* CurrentWorld = World.Get();
	const UAcBridgeSubsystem* Bridge = CurrentWorld ? CurrentWorld->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcUiModel* Model = Bridge ? Bridge->GetUiModel() : nullptr;
	return Model && Model->IsOtherPlayer(Target) ? Target : 0u;
}

bool UAcBridgeInput::HandleGamepadPlayerPress(const FKeyEvent& Event)
{
	// A repeat belongs to whatever took the press.
	if (!AcGamepad::IsEnabled() || Event.IsRepeat() || !IsGamepadButtonOf(TEXT("gamepad.use"), Event.GetKey()))
	{
		return false;
	}
	const uint32 Target = FindGamepadPlayer();
	if (Target == 0u)
	{
		return false;
	}
	GamepadPlayerHeld = Target;
	GamepadPlayerWheel.Hold(Event, false);
	return true;
}

bool UAcBridgeInput::ReleaseGamepadPlayer(const FKey& Key)
{
	const bool bTaken = GamepadPlayerWheel.Release(Key);
	if (GamepadPlayerWheel.TakeTap() && CanUseGamepadCrosses() && !GamepadCursor.IsOn())
	{
		DispatchGamepadBinding(TEXT("gamepad.use"));
	}
	return bTaken;
}

void UAcBridgeInput::GiveGamepadToWheel(const FAcGamepadWheel& Opened)
{
	if (GamepadCrosses.IsAsking())
	{
		GamepadCrosses.StopAsking();
	}
	GamepadCrosses.LetGo();
	for (FAcGamepadWheel* Wheel : {&GamepadWheel, &GamepadTabWheel, &GamepadPlayerWheel})
	{
		if (Wheel != &Opened)
		{
			Wheel->Close();
		}
	}
	GamepadSpellWalk.LetGo();
	// They hear nothing of the sticks from now on, so they are told that both are at rest.
	for (const FKey& Axis : {EKeys::Gamepad_LeftX, EKeys::Gamepad_LeftY, EKeys::Gamepad_RightX, EKeys::Gamepad_RightY})
	{
		GamepadCursor.NoteStick(Axis, 0.0f);
		GamepadFocus.NoteStick(Axis, 0.0f);
	}
}
