// UAcBridgeInput's gamepad buttons in target mode (#9506): an item waits for its target while the pad plays the game.

#include "AcBridgeInput.h"

#include "AcBridgeSubsystem.h"
#include "AcLobbyDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcTargetedUseDomain.h"
#include "Engine/World.h"
#include "Algo/Find.h"
#include "HAL/PlatformTime.h"
#include "Kit/AcOnScreenKeyboard.h"

UAcTargetedUseDomain* UAcBridgeInput::FindGamepadAim() const
{
	if (!AcGamepad::IsEnabled() || GamepadCursor.IsOn())
	{
		return nullptr;
	}
	const UWorld* CurrentWorld = World.Get();
	const UAcBridgeSubsystem* Bridge = CurrentWorld ? CurrentWorld->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcTargetedUseDomain* Aim = Bridge ? Bridge->GetDomain<UAcTargetedUseDomain>() : nullptr;
#if WITH_DEV_AUTOMATION_TESTS
	Aim = GamepadAimForTest.IsValid() ? GamepadAimForTest.Get() : Aim;
#endif
	return Aim && Aim->IsArmed() && CanUseGamepadCrosses() ? Aim : nullptr;
}

uint32 UAcBridgeInput::GetGamepadAimTarget() const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (GamepadAimTargetForTest)
	{
		return *GamepadAimTargetForTest;
	}
#endif
	return GetNativeSelectedObjectId();
}

bool UAcBridgeInput::OffersGamepadUse() const
{
	return ShowsGamepadUseInWorld() && CanUseGamepadCursor() &&
		GetLastInputDevice() == EAcInputDevice::Gamepad && !GamepadCursor.IsOn() && !IsAnyGamepadWheelOpen() &&
		!GamepadCrosses.IsAsking() && GamepadCrosses.GetSet() == EAcGamepadCrossSet::None && !GamepadFocus.GetQuestion() &&
		!GamepadSpellPlacer.IsOn() && !GamepadSpellAim.IsChoosing() && !IsGamepadAttackHeld() && !FindGamepadAim() &&
		!AcOnScreenKeyboard::IsOpen() && FindGamepadKey(TEXT("gamepad.use")).IsValid();
}

bool UAcBridgeInput::IsGamepadButtonOf(FName ActionId, const FKey& Key) const
{
	return CommittedBindings.Entries.ContainsByPredicate([ActionId, &Key](const FAcInputBindingEntry& Entry)
	{
		return Entry.ActionId == ActionId && Entry.Chord.IsValid() && Entry.Chord.Key == Key;
	});
}

FKey UAcBridgeInput::FindGamepadAimSelfKey() const
{
	for (const FKey& Key : {EKeys::Gamepad_FaceButton_Left, EKeys::Gamepad_FaceButton_Top, EKeys::Gamepad_FaceButton_Bottom,
		EKeys::Gamepad_FaceButton_Right})
	{
		bool bTaken = false;
		for (const TCHAR* ActionId : {TEXT("gamepad.use"), TEXT("gamepad.cancel"), TEXT("gamepad.target_nearest"),
			TEXT("gamepad.target_previous"), TEXT("gamepad.target_next"), TEXT("gamepad.cross_left"),
			TEXT("gamepad.cross_right"), TEXT("gamepad.windows")})
		{
			bTaken |= IsGamepadButtonOf(ActionId, Key);
		}
		if (!bTaken)
		{
			return Key;
		}
	}
	return FKey();
}

UAcBridgeInput* UAcBridgeInput::IfGamepadInUse()
{
	return AcGamepad::IsEnabled() && GetLastInputDevice() == EAcInputDevice::Gamepad ? this : nullptr;
}

void UAcBridgeInput::ChooseGiveTargetWithGamepad(uint32 ItemId)
{
	GamepadCursor.Dismiss();
	if (UAcLobbyDomain* Lobby = NativeLobby.Get())
	{
		Lobby->RequestNativeFocusAction(EAcNativeFocusAction::NearestTarget, ItemId, /*bHelpsOthers=*/false, /*bToGive=*/true);
	}
}

void UAcBridgeInput::ReturnGamepadToWindows()
{
	if (GamepadFocus.HasWindows() && !GamepadCursor.IsWanted())
	{
		GamepadCursor.Toggle();
	}
}

bool UAcBridgeInput::HandleGamepadAimPress(const FKey& Key, bool bRepeat)
{
	// A repeat belongs to whatever took the press.
	if (bRepeat || !Key.IsGamepadKey() || !AcGamepad::IsEnabled())
	{
		return false;
	}
	const bool bUse = IsGamepadButtonOf(TEXT("gamepad.use"), Key);
	const bool bSelf = Key == FindGamepadAimSelfKey();
	UAcTargetedUseDomain* Aim = FindGamepadAim();
	if (!Aim)
	{
		// Pressed twice, the button would go on to open or attack what stands there, or answer the question a gift asks.
		if ((bUse || bSelf) && (!GamepadCursor.IsOn() || bGamepadAimGave) && FPlatformTime::Seconds() < GamepadAimedUntil)
		{
			GamepadCursor.Take(Key);
			return true;
		}
		return false;
	}
	static const TPair<FName, EAcNativeFocusAction> Steps[] = {
		{TEXT("gamepad.target_nearest"), EAcNativeFocusAction::NearestTarget},
		{TEXT("gamepad.target_previous"), EAcNativeFocusAction::PreviousTarget},
		{TEXT("gamepad.target_next"), EAcNativeFocusAction::NextTarget},
	};
	const TPair<FName, EAcNativeFocusAction>* Step = Algo::FindByPredicate(Steps,
		[this, &Key](const TPair<FName, EAcNativeFocusAction>& Each) { return IsGamepadButtonOf(Each.Key, Key); });
	// To give is a step out of the Inventory: once it is done or called off the pad is back there, on the item.
	const bool bGives = Aim->IsGiving();
	if (IsGamepadButtonOf(TEXT("gamepad.cancel"), Key))
	{
		Aim->Cancel();
		if (bGives)
		{
			ReturnGamepadToWindows();
		}
	}
	else if (bUse || bSelf)
	{
		if (bUse)
		{
			Aim->AimAtSelection(GetGamepadAimTarget());
		}
		else
		{
			Aim->AimAtPlayer();
		}
		if (!Aim->IsArmed())
		{
			constexpr double SecondPressSeconds = 0.5;
			GamepadAimedUntil = FPlatformTime::Seconds() + SecondPressSeconds;
			bGamepadAimGave = bGives;
			if (bGives)
			{
				ReturnGamepadToWindows();
			}
		}
	}
	else if (Step)
	{
		if (UAcLobbyDomain* Lobby = NativeLobby.Get())
		{
			Lobby->RequestNativeFocusAction(Step->Value, static_cast<uint32>(Aim->GetSourceIid()),
				/*bHelpsOthers=*/false, bGives);
		}
	}
	else
	{
		return false;
	}
	GamepadCursor.Take(Key);
	return true;
}
