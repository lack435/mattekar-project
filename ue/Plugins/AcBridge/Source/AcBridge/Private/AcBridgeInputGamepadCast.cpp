// UAcBridgeInput's gamepad X where a tap and a hold differ (#10024): who a helpful item spell goes on, and an enemy at
// peace. Every other press of it stays the binding's (combat.attack_medium, spell.cast_selected, selected.examine).

#include "AcBridgeInput.h"

#include "AcActionBarDomain.h"
#include "AcBridgeSubsystem.h"
#include "AcGamepadCrossDomain.h"
#include "AcLobbyDomain.h"
#include "AcNameplateRoster.h"
#include "AcNativeSessionTypes.h"
#include "AcTargetedUseDomain.h"
#include "AcUiModel.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

UAcBridgeInput::FGamepadCast UAcBridgeInput::FindGamepadCast() const
{
	FGamepadCast Cast;
	if (!CanUseGamepadSpells())
	{
		return Cast;
	}
#if WITH_DEV_AUTOMATION_TESTS
	if (GamepadCastForTest)
	{
		return *GamepadCastForTest;
	}
#endif
	const UWorld* CurrentWorld = World.Get();
	const UAcBridgeSubsystem* Bridge = CurrentWorld ? CurrentWorld->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcActionBarDomain* ActionBar = Bridge ? Bridge->GetDomain<UAcActionBarDomain>() : nullptr;
	const UAcLobbyDomain* Lobby = NativeLobby.Get();
	if (!ActionBar || !Lobby)
	{
		return Cast;
	}
	// A wielded caster's own spell is a use of that item, on the selected target.
	const UAcActionBarDomain::FSpellInUse Now = ActionBar->FindSpellInUse();
	if (Now.Spell && !Now.bEndowment &&
		Lobby->FindNativeHelpfulSpellAim(static_cast<uint32>(Now.Spell->SpellId), Cast.Target, Cast.Choices))
	{
		Cast.SpellId = Now.Spell->SpellId;
	}
	return Cast;
}

TOptional<FAcNativeCombatInput> UAcBridgeInput::FindGamepadOpening() const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (GamepadOpeningForTest)
	{
		return GamepadOpeningForTest();
	}
#endif
	const UWorld* CurrentWorld = World.Get();
	const UAcBridgeSubsystem* Bridge = CurrentWorld ? CurrentWorld->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcUiModel* Model = Bridge ? Bridge->GetUiModel() : nullptr;
	const UAcLobbyDomain* Lobby = NativeLobby.Get();
	const uint32 Target = GetNativeSelectedObjectId();
	// On the way to a stance already, X is that stance's.
	if (!Model || !Lobby || Target == 0u || Lobby->ReadNativeRequestedCombatMode() != 0u)
	{
		return {};
	}
	const FAcNameplate* Plate = Model->GetNameplates().Entries.FindByPredicate(
		[Target](const FAcNameplate& Entry) { return Entry.ObjectIid == Target; });
	if (!Plate || Plate->Relation != EAcNameplateRelation::Hostile || Plate->bPlayer)
	{
		return {};
	}
	const UAcActionBarDomain* ActionBar = Bridge->GetDomain<UAcActionBarDomain>();
	// A fight the pad starts begins at medium (SetCombatMode).
	FAcNativeCombatInput Attack{EAcNativeCombatInputKind::Press, AC_ATK_HEIGHT_MEDIUM};
	Attack.bDrawsWeapon = true;
	Attack.TargetId = Target;
	Attack.OpeningSpellId = ActionBar ? static_cast<uint32>(ActionBar->FindOpeningSpell()) : 0u;
	return Attack;
}

void UAcBridgeInput::FollowGamepadSides(float DeltaSeconds, bool bCasts)
{
	using ESide = FAcGamepadSides::ESide;
	UAcLobbyDomain* Lobby = NativeLobby.Get();
	if (!Lobby || !AcGamepad::IsEnabled() || GetLastInputDevice() != EAcInputDevice::Gamepad)
	{
		GamepadSides.Reset();
		return;
	}
	if (!CanUseGamepadCrosses() || GamepadCursor.IsOn())
	{
		// A window has the pad for now.
		return;
	}
	const UAcTargetedUseDomain* Aim = FindGamepadAim();
	const bool bAims = Aim && !Aim->IsGiving();
	const bool bMagic = CurrentCombatMode == EAcInputCombatModes::Magic;
	ESide Side = ESide::Either;
	if (bAims)
	{
		Side = ESide::Help;
	}
	else if (CurrentCombatMode == EAcInputCombatModes::Peace)
	{
		Side = ESide::None;
	}
	else if (!bMagic)
	{
		Side = Aim ? ESide::Either : ESide::Fight;
	}
	else if (const UAcBridgeSubsystem* Bridge = World.IsValid() ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr)
	{
		const UAcGamepadCrossDomain* Spells = Bridge->GetDomain<UAcGamepadCrossDomain>();
		const UAcActionBarDomain* ActionBar = Bridge->GetDomain<UAcActionBarDomain>();
		if (Spells && Spells->IsHelpingOthers())
		{
			// A helpful item spell goes on the player with the enemy still selected (FindGamepadCast).
			Side = FindGamepadCast().SpellId != 0 ? ESide::Either : ESide::Help;
		}
		else if (ActionBar && ActionBar->FindOpeningSpell() != 0)
		{
			Side = ESide::Fight;
		}
	}
	if (const TOptional<ESide> Turn = GamepadSides.Follow(Side, DeltaSeconds, bCasts || bAims || !bMagic, /*bStarts=*/bAims))
	{
		Lobby->RequestNativeFocusAction(*Turn == ESide::Help ? EAcNativeFocusAction::ReturnToFriend
			: EAcNativeFocusAction::ReturnToEnemy, bAims ? static_cast<uint32>(Aim->GetSourceIid()) : 0u);
	}
}

void UAcBridgeInput::TellGamepadMagic() const
{
	UAcLobbyDomain* Lobby = NativeLobby.Get();
	if (!Lobby)
	{
		return;
	}
	const bool bPad = AcGamepad::IsEnabled() && UsesNativeGameplayInput() && !bOriginalViewBindings &&
		GetLastInputDevice() == EAcInputDevice::Gamepad;
	const UAcBridgeSubsystem* Bridge = bPad && World.IsValid() ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	// None without the pad: a keyboard and mouse get neither.
	const UAcActionBarDomain* ActionBar = Bridge ? Bridge->GetDomain<UAcActionBarDomain>() : nullptr;
	Lobby->SetNativeGamepadMagic(bPad && CanUseGamepadCrosses() && !GamepadCursor.IsOn(),
		ActionBar && ActionBar->FindOpeningSpell() != 0);
}

bool UAcBridgeInput::HandleGamepadCastPress(const FKey& Key, bool bRepeat)
{
	// A repeat belongs to whatever took the press.
	if (bRepeat || !Key.IsGamepadKey() || !CanUseGamepadCrosses() || GamepadCursor.IsOn())
	{
		return false;
	}
	if (GamepadSpellAim.IsChoosing())
	{
		// The spell or the stance may have changed since the last frame.
		const FGamepadCast Now = FindGamepadCast();
		GamepadSpellAim.Follow(Now.SpellId, Now.Choices);
	}
	if (GamepadSpellAim.IsChoosing())
	{
		const bool bUse = IsGamepadButtonOf(TEXT("gamepad.use"), Key);
		const bool bNext = IsGamepadButtonOf(TEXT("gamepad.target_next"), Key);
		if (bUse || IsGamepadButtonOf(TEXT("spell.cast_selected"), Key))
		{
			RequestNativeSpellCast(GamepadSpellAim.GetSpell(), bUse ? GamepadSpellAim.GetTarget() : GamepadSpellAim.GetCaster());
			GamepadSpellAim.Stop();
			// Pressed twice, the button would go on to use what stands there, or cast again (HandleGamepadAimPress).
			constexpr double SecondPressSeconds = 0.5;
			GamepadAimedUntil = FPlatformTime::Seconds() + SecondPressSeconds;
			bGamepadAimGave = false;
		}
		else if (IsGamepadButtonOf(TEXT("gamepad.cancel"), Key))
		{
			GamepadSpellAim.Stop();
		}
		else if (bNext || IsGamepadButtonOf(TEXT("gamepad.target_previous"), Key))
		{
			GamepadSpellAim.Step(bNext);
		}
		else
		{
			return false;
		}
		GamepadCursor.Take(Key);
		return true;
	}
	if (CurrentCombatMode == EAcInputCombatModes::Magic && IsGamepadButtonOf(TEXT("spell.cast_selected"), Key))
	{
		// The spell may have been selected a moment ago: the cast follows, and goes on the target this turns to.
		FollowGamepadSides(0.0f, /*bCasts=*/true);
		const FGamepadCast Cast = FindGamepadCast();
		if (Cast.Target == 0u)
		{
			return false;
		}
		if (Cast.Choices.Num() > 1)
		{
			GamepadSpellAim.Hold(Key, Cast.SpellId);
		}
		else
		{
			RequestNativeSpellCast(Cast.SpellId, Cast.Target);
		}
	}
	else if (CurrentCombatMode == EAcInputCombatModes::Peace && IsGamepadButtonOf(TEXT("selected.examine"), Key) &&
		FindGamepadOpening())
	{
		GamepadSpellAim.Hold(Key, 0);
	}
	else
	{
		return false;
	}
	GamepadCursor.Take(Key);
	return true;
}

void UAcBridgeInput::ReleaseGamepadCast(const FKey& Key)
{
	const TOptional<int64> Tapped = GamepadSpellAim.Release(Key);
	if (!Tapped || !CanUseGamepadCrosses() || GamepadCursor.IsOn())
	{
		return;
	}
	if (*Tapped != 0)
	{
		const FGamepadCast Cast = FindGamepadCast();
		if (Cast.SpellId == *Tapped)
		{
			RequestNativeSpellCast(Cast.SpellId, Cast.Target);
		}
	}
	else if (const TOptional<FAcNativeCombatInput> Attack = FindGamepadOpening())
	{
		RequestNativeCombat(*Attack);
	}
}

void UAcBridgeInput::TickGamepadCast(float DeltaSeconds)
{
	if (!GamepadSpellAim.IsHeld() && !GamepadSpellAim.IsChoosing())
	{
		return;
	}
	if (!CanUseGamepadCrosses() || GamepadCursor.IsOn() || GetLastInputDevice() != EAcInputDevice::Gamepad || FindGamepadAim())
	{
		GamepadSpellAim.Stop();
		return;
	}
	const FGamepadCast Cast = FindGamepadCast();
	if (const TOptional<int64> Held = GamepadSpellAim.Tick(DeltaSeconds))
	{
		if (*Held == 0)
		{
			bGamepadInspects = true;
		}
		else if (*Held == Cast.SpellId)
		{
			GamepadSpellAim.Choose(Cast.SpellId, Cast.Choices);
		}
	}
	GamepadSpellAim.Follow(Cast.SpellId, Cast.Choices);
}
