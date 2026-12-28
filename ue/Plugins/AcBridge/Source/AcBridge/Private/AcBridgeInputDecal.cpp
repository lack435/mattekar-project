#include "AcBridgeInput.h"
#include "AcBridgeInputLog.h"

#include "AcClientWindowInput.h"
#include "AcCore/AcSelectionCycle.h"
#include "AcLobbyDomain.h"
#include "AcOriginalViewKeymap.h"
#include "Input/Events.h"
#include "HAL/PlatformTime.h"
#include "ac_bridge_protocol.h"
#include "ac_decal_overlay.h"
#include "AcNativeSessionTypes.h"

static uint32 DecalBindingKeyCode(const FKey& Key)
{
	return AcMapKeyboardVirtualKey(Key) | (AcIsExtendedTwinKey(Key) ? 0x100u : 0u);
}

static FModifierKeysState DecalModifiers(const TSet<uint32>& Keys)
{
	return FModifierKeysState(Keys.Contains(0xA0), Keys.Contains(0xA1), Keys.Contains(0xA2), Keys.Contains(0xA3),
		Keys.Contains(0xA4), Keys.Contains(0xA5), Keys.Contains(0x5B), Keys.Contains(0x5C), false);
}

bool UAcBridgeInput::DispatchNativeBinding(const FRuntimeBinding& Runtime, bool bDecal)
{
	if (!UsesNativeGameplayInput())
	{
		return false;
	}
	if (Runtime.ActionId == TEXT("selected.examine"))
	{
		if (Runtime.Chord.Key.IsGamepadKey() && AcGamepad::IsEnabled())
		{
			bGamepadInspects = true;
			return true;
		}
		if (const uint32 ObjectId = GetNativeSelectedObjectId())
		{
			SendObjectCommand(AC_USE_VERB_EXAMINE, ObjectId);
		}
		return true;
	}
	if (Runtime.ActionId == TEXT("selected.use") || Runtime.ActionId == TEXT("selected.pick_up"))
	{
		RequestSelectedNativeItem(Runtime.ActionId == TEXT("selected.pick_up"));
		return true;
	}
	if (Runtime.ActionId == TEXT("item_shortcut.create"))
	{
		RequestSelectedNativeShortcut();
		return true;
	}
	if (bDecal && Runtime.ActionId == TEXT("combat.toggle"))
	{
		RequestCombatToggle(1);
		return true;
	}
	if (RequestNativeMovementAction(Runtime.ActionId) || RequestNativeAnimationEmoteAction(Runtime.ActionId))
	{
		return true;
	}
	if (AcCore::IsSelectionKey(Runtime.RetailAction))
	{
		RequestNativeSelectionKey(Runtime.RetailAction);
		return true;
	}
	if (int32 Height = AcInputActionCatalog::AttackHeightOfAction(Runtime.ActionId))
	{
		if (!bDecal && Height == AC_ATK_HEIGHT_MEDIUM && Runtime.Chord.Key.IsGamepadKey() && AcGamepad::IsEnabled())
		{
			// The pad's one attack button goes at the height last chosen with it.
			Height = static_cast<int32>(GamepadAttackHeight);
			GamepadAttackHeldFrom = FPlatformTime::Seconds();
			bGamepadSetPower = false;
		}
		SetAttackSourceHeld(bDecal ? bDecalAttackHeld : bAttackKeyHeld, Height, true);
		return true;
	}
	constexpr uint32 SupportedMovement = AC_IN_FORWARD | AC_IN_BACKWARD | AC_IN_TURN_LEFT | AC_IN_TURN_RIGHT |
		AC_IN_STRAFE_LEFT | AC_IN_STRAFE_RIGHT | AC_IN_RUN | AC_IN_JUMP;
	if (((Runtime.BridgeButtonBit & ~SupportedMovement) != 0 || Runtime.RetailAction != 0) &&
		RefuseUnsupportedNativeGameplay())
	{
		return true;
	}
	return false;
}

void UAcBridgeInput::BuildDecalBindings(const FAcOriginalViewKeymap& Keymap)
{
	DecalBindings.Reset();
	for (const FAcInputActionDefinition& Definition : AcInputActionCatalog::Definitions())
	{
		if (Definition.ValueType != EAcInputValueType::Digital)
		{
			continue;
		}
		for (int32 Slot = 0; Slot < FAcOriginalViewKeymap::SlotCount; ++Slot)
		{
			const FAcInputChord* Chord = Keymap.Find(Definition.Id, Slot);
			if (!Chord || !Chord->IsValid() || Chord->Key.IsMouseButton() || Chord->Key.IsGamepadKey())
			{
				continue;
			}
			FRuntimeBinding Runtime;
			Runtime.ActionId = Definition.Id;
			Runtime.Chord = *Chord;
			Runtime.Context = Definition.Context;
			Runtime.CombatModes = Definition.CombatModes;
			Runtime.BridgeButtonBit = Definition.BridgeButtonBit;
			Runtime.RetailAction = Definition.RetailAction;
			Runtime.RetailInputMap = Definition.RetailInputMap;
			DecalBindings.Add(MoveTemp(Runtime));
		}
	}
}

bool UAcBridgeInput::IsDecalKeyHeld(uint32 VirtualKey, uint32 LParam) const
{
	return DecalKeys.Contains(AcDecal::NormalizePostedVirtualKey(VirtualKey, LParam));
}

void UAcBridgeInput::EnsureDecalBindings()
{
	if (DecalBindings.IsEmpty())
	{
		FAcOriginalViewKeymap Keymap;
		Keymap.Load();
		BuildDecalBindings(Keymap);
	}
}

bool UAcBridgeInput::HasDecalBinding(uint32 VirtualKey, uint32 LParam)
{
	EnsureDecalBindings();
	const uint32 Key = AcDecal::NormalizePostedVirtualKey(VirtualKey, LParam);
	const FModifierKeysState Modifiers = DecalModifiers(DecalKeys);
	return DecalBindings.ContainsByPredicate([Key, &Modifiers](const FRuntimeBinding& Runtime)
	{
		return DecalBindingKeyCode(Runtime.Chord.Key) == Key && Runtime.Chord.MatchesModifiers(Modifiers,
			Runtime.ActionId != TEXT("ui.options"));
	});
}

bool UAcBridgeInput::ApplyDecalKey(uint32 Message, uint32 VirtualKey, uint32 LParam)
{
	const bool bDown = Message == 0x0100 || Message == 0x0104;
	const bool bUp = Message == 0x0101 || Message == 0x0105;
	if ((!bDown && !bUp) || VirtualKey == 0 || VirtualKey >= 256 || !UsesNativeGameplayInput())
	{
		return false;
	}
	// Generic modifier VKs carry their side in the scan/extended bits. Keep both sides independent.
	VirtualKey = AcDecal::NormalizePostedVirtualKey(VirtualKey, LParam);
	if (bUp)
	{
		const bool bAlternateHeld = IsAlternateCameraHeld();
		DecalKeys.Remove(VirtualKey);
		for (TSet<int32>::TIterator It(ActiveDecalBindings); It; ++It)
		{
			if (DecalBindingKeyCode(DecalBindings[*It].Chord.Key) == VirtualKey)
			{
				const FName ActionId = DecalBindings[*It].ActionId;
				It.RemoveCurrent();
				DispatchOriginalViewCameraAdjustment(ActionId, false);
			}
		}
		RefreshOriginalViewAlternateArrows();
		if (bAlternateHeld && !IsAlternateCameraHeld())
		{
			ResumeHeldArrowKeyBindings();
		}
		RecomputeDecalButtons();
		return false;
	}
	if (DecalKeys.Contains(VirtualKey))
	{
		return false; // Repeated WM_KEYDOWN must not repeat a toggle or selection action.
	}
	DecalKeys.Add(VirtualKey);
	EnsureDecalBindings();
	const FModifierKeysState Modifiers = DecalModifiers(DecalKeys);
	TSet<FName> Dispatched;
	bool bUiAction = false;
	for (int32 Index = 0; Index < DecalBindings.Num(); ++Index)
	{
		const FRuntimeBinding& Runtime = DecalBindings[Index];
		if (DecalBindingKeyCode(Runtime.Chord.Key) != VirtualKey || Dispatched.Contains(Runtime.ActionId) ||
			!RuntimeBindingModifiersMatch(Runtime, DecalBindings, Modifiers))
		{
			continue;
		}
		if (bUseNativeOriginalViewCamera && VirtualKey >= 0x25 && VirtualKey <= 0x28 &&
			IsAlternateCameraHeld() && Runtime.ActionId != TEXT("camera.alternate_mode"))
		{
			continue;
		}
		Dispatched.Add(Runtime.ActionId);
		ActiveDecalBindings.Add(Index);
		LastActivatedActionId = Runtime.ActionId;
		++ActionActivationSerial;
		if (DispatchNativeBinding(Runtime, true) || DispatchCameraBinding(Runtime.ActionId) ||
			DispatchOriginalViewCameraAdjustment(Runtime.ActionId, true))
		{
			continue;
		}
		if (Runtime.ActionId == TEXT("camera.alternate_mode"))
		{
			ReleaseArrowKeyBindings();
		}
		else if (Runtime.BridgeButtonBit == 0 && !Runtime.ActionId.ToString().StartsWith(TEXT("camera.")))
		{
			DecalPressedActions.Record(Runtime.ActionId, GFrameCounter, FPlatformTime::Seconds());
			bUiAction |= Runtime.Context == EAcInputContext::Ui;
		}
	}
	RefreshOriginalViewAlternateArrows();
	RecomputeDecalButtons();
	return bUiAction;
}

void UAcBridgeInput::RecomputeDecalButtons()
{
	const uint32 PreviousButtons = DecalButtonMask;
	DecalButtonMask = 0;
	bool bAttackHeld = false;
	for (int32 Index : ActiveDecalBindings)
	{
		const FRuntimeBinding& Runtime = DecalBindings[Index];
		const FKey& Key = Runtime.Chord.Key;
		const bool bArrow = Key == EKeys::Left || Key == EKeys::Right || Key == EKeys::Up || Key == EKeys::Down;
		if (!bArrow || !IsAlternateCameraHeld())
		{
			DecalButtonMask |= Runtime.BridgeButtonBit;
		}
		bAttackHeld |= AcInputActionCatalog::AttackHeightOfAction(Runtime.ActionId) != 0;
	}
	if (!bAttackHeld && bDecalAttackHeld)
	{
		SetAttackSourceHeld(bDecalAttackHeld, AC_ATK_HEIGHT_MEDIUM, false);
	}
	if (DecalButtonMask != PreviousButtons)
	{
		if (IsUnpublishedHeldMotionRepress(DecalButtonMask))
		{
			// A plugin re-presses a held motion key as key-up then key-down (Virindi Tank every ~0.5 s while it steers);
			// retail's message pump handles both in one pass, so the motion never stops. Drop the unpublished release
			// rather than publish a frame that stops the turn (#9102).
			DecalMovementTransitions.Pop(EAllowShrinking::No);
			return;
		}
		if (DecalMovementTransitions.Num() == AcDecal::PostedKeyCapacity)
		{
			UE_LOG(LogAcBridgeInput, Warning, TEXT("Decal movement input overflow; releasing plugin keys"));
			ReleaseDecalKeys();
			return;
		}
		DecalMovementTransitions.Add(DecalButtonMask);
	}
}

bool UAcBridgeInput::IsUnpublishedHeldMotionRepress(uint32 Buttons) const
{
	// Only held motion: a jump or an attack acts on its release, so its up/down pair must stay two edges.
	constexpr uint32 HeldMotionButtons = AC_IN_FORWARD | AC_IN_BACKWARD | AC_IN_TURN_LEFT | AC_IN_TURN_RIGHT |
		AC_IN_STRAFE_LEFT | AC_IN_STRAFE_RIGHT | AC_IN_RUN;
	if (DecalMovementTransitions.IsEmpty())
	{
		return false;
	}
	const uint32 Release = DecalMovementTransitions.Last();
	const uint32 BeforeRelease = DecalMovementTransitions.Num() > 1
		? DecalMovementTransitions[DecalMovementTransitions.Num() - 2]
		: PublishedDecalButtonMask;
	const uint32 Released = BeforeRelease & ~Release;
	// The last pending transition only released held motion, and this one restores exactly what it released.
	return Released != 0 && (Release & ~BeforeRelease) == 0 && (Released & ~HeldMotionButtons) == 0 &&
		Buttons == BeforeRelease;
}

uint32 UAcBridgeInput::TakeDecalMovementButtons()
{
	// Keep a down/up pair separate even when both arrived in the same overlay read.
	// One transition per input publication gives each press a frame before its release.
	if (!DecalMovementTransitions.IsEmpty())
	{
		PublishedDecalButtonMask = DecalMovementTransitions[0];
		DecalMovementTransitions.RemoveAt(0, 1, EAllowShrinking::No);
	}
	return PublishedDecalButtonMask;
}

void UAcBridgeInput::ReleaseDecalKeys()
{
	const bool bAlternateHeld = IsAlternateCameraHeld();
	TSet<int32> ReleasedBindings;
	Swap(ReleasedBindings, ActiveDecalBindings);
	for (const int32 Index : ReleasedBindings)
	{
		DispatchOriginalViewCameraAdjustment(DecalBindings[Index].ActionId, false);
	}
	DecalKeys.Reset();
	DecalPressedActions.Reset();
	RefreshOriginalViewAlternateArrows();
	DecalButtonMask = 0;
	PublishedDecalButtonMask = 0;
	DecalMovementTransitions.Reset();
	if (bDecalAttackHeld && !bRequestedAttackHeld && !bAttackKeyHeld)
	{
		RequestNativeCombat({EAcNativeCombatInputKind::Cancel});
	}
	bDecalAttackHeld = false;
	if (bAlternateHeld && !IsAlternateCameraHeld())
	{
		ResumeHeldArrowKeyBindings();
	}
}
