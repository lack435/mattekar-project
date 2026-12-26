// UAcBridgeInput's gamepad buttons for the spell bar in the magic stance (#9506); UAcGamepadSpellsDomain runs them.

#include "AcBridgeInput.h"

bool UAcBridgeInput::CanUseGamepadSpells() const
{
	return CurrentCombatMode == EAcInputCombatModes::Magic && CanUseGamepadCrosses();
}

bool UAcBridgeInput::IsGamepadSpellButton(const FKey& Key) const
{
	return IsGamepadButtonOf(TEXT("gamepad.spell_previous"), Key) || IsGamepadButtonOf(TEXT("gamepad.spell_next"), Key) ||
		IsGamepadButtonOf(TEXT("gamepad.spell_tabs"), Key);
}

FKey UAcBridgeInput::FindGamepadKeyNow(FName ActionId) const
{
	const FKey Key = FindGamepadKey(ActionId);
	return CurrentCombatMode == EAcInputCombatModes::Magic && Key.IsValid() && IsGamepadSpellButton(Key) ? FKey() : Key;
}

bool UAcBridgeInput::HandleGamepadSpellPress(const FKeyEvent& Event)
{
	const FKey Key = Event.GetKey();
	if (Event.IsRepeat())
	{
		return GamepadSpellWalk.IsTaken(Key);
	}
	// A release it never heard is no longer awaited.
	GamepadSpellWalk.Release(Key);
	if (!Key.IsGamepadKey() || !CanUseGamepadSpells())
	{
		return false;
	}
	if (IsGamepadButtonOf(TEXT("gamepad.spell_tabs"), Key))
	{
		GamepadTabWheel.Hold(Event, false);
		return true;
	}
	const bool bNext = IsGamepadButtonOf(TEXT("gamepad.spell_next"), Key);
	if (!bNext && !IsGamepadButtonOf(TEXT("gamepad.spell_previous"), Key))
	{
		return false;
	}
	GamepadSpellWalk.Press(Key, bNext);
	return true;
}

bool UAcBridgeInput::HandleGamepadPlacePress(const FKeyEvent& Event)
{
	const FKey Key = Event.GetKey();
	if (!Key.IsGamepadKey())
	{
		return false;
	}
	if (GamepadSpellPlacer.IsOn() && !Event.IsRepeat())
	{
		if (Key == EKeys::Gamepad_Special_Left || Key == EKeys::Gamepad_Special_Right || Key == EKeys::Gamepad_LeftThumbstick)
		{
			// Out of the window, or to the free cursor: that button does what it always does there.
			GamepadSpellPlacer.Stop();
			return false;
		}
		if (Key == EKeys::Gamepad_DPad_Up)
		{
			GamepadTabWheel.Hold(Event, false);
			return true;
		}
	}
	return GamepadSpellPlacer.Press(Key, Event.IsRepeat());
}
