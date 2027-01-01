#include "AcInputActionCatalog.h"

#include "AcGamepad.h"
#include "AcOriginalViewKeymap.h"
#include "AcUiThemeOverlays.h"
#include "Algo/StableSort.h"
#include "Input/Events.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

const FKey AcInputKeys::NumPadEnter(TEXT("Mattekar_NumPadEnter"));
const FKey AcInputKeys::TypedSlash(TEXT("Mattekar_TypedSlash"));
const FKey AcInputKeys::TypedAt(TEXT("Mattekar_TypedAt"));

void AcInputKeys::Register()
{
	const auto AddKeyboardKey = [](const FKey& Key, const FText& Name)
	{
		if (!EKeys::GetKeyDetails(Key).IsValid())
		{
			EKeys::AddKey(FKeyDetails(Key, Name, FKeyDetails::NoFlags, EKeys::NAME_KeyboardCategory));
		}
	};
	AddKeyboardKey(NumPadEnter, NSLOCTEXT("MattekarInput", "KeyNumPadEnter", "Num Enter"));
	AddKeyboardKey(TypedSlash, NSLOCTEXT("MattekarInput", "KeyTypedSlash", "/"));
	AddKeyboardKey(TypedAt, NSLOCTEXT("MattekarInput", "KeyTypedAt", "@"));
}

FName AcInputKeys::TypedCharacterAction(const FKey& Key)
{
	if (Key == TypedSlash)
	{
		return AcInputActionCatalog::ChatStartSlashAction;
	}
	if (Key == TypedAt)
	{
		return AcInputActionCatalog::ChatStartAtAction;
	}
	return NAME_None;
}

namespace
{
	FAcInputChord Chord(const FKey& Key, bool bShift = false,
		bool bControl = false, bool bAlt = false, bool bCommand = false)
	{
		FAcInputChord Result;
		Result.Key = Key;
		Result.bShift = bShift;
		Result.bControl = bControl;
		Result.bAlt = bAlt;
		Result.bCommand = bCommand;
		return Result;
	}

	FAcInputDefaultBinding Default(
		EAcInputBindingDevice Device, EAcInputBindingSlot Slot, const FAcInputChord& Value)
	{
		FAcInputDefaultBinding Result;
		Result.Device = Device;
		Result.Slot = Slot;
		Result.Chord = Value;
		return Result;
	}

	void AddGamepadDefault(TArray<FAcInputActionDefinition>& Out, FName ActionId,
		const FKey& Key, EAcInputBindingSlot Slot = EAcInputBindingSlot::Primary)
	{
		FAcInputActionDefinition* Definition = Out.FindByPredicate(
			[ActionId](const FAcInputActionDefinition& Candidate)
			{
				return Candidate.Id == ActionId;
			});
		if (ensureMsgf(Definition != nullptr,
			TEXT("Gamepad default references unknown action %s"), *ActionId.ToString()))
		{
			Definition->Defaults.Add(Default(
				EAcInputBindingDevice::Gamepad, Slot, Chord(Key)));
		}
	}

	FAcInputActionDefinition& Add(TArray<FAcInputActionDefinition>& Out, const TCHAR* Id,
		const FText& Label, EAcInputCategory Category, EAcInputContext Context, EAcInputValueType Type,
		const FAcInputChord& Primary = FAcInputChord(),
		const FAcInputChord& Secondary = FAcInputChord(), uint32 BridgeBit = 0,
		bool bRebindable = true, bool bEnhancedInput = true)
	{
		FAcInputActionDefinition Definition;
		Definition.Id = FName(Id);
		Definition.DisplayName = Label;
		Definition.Category = Category;
		Definition.Context = Context;
		Definition.ValueType = Type;
		Definition.bRebindable = bRebindable;
		Definition.bEnhancedInput = bEnhancedInput;
		Definition.BridgeButtonBit = BridgeBit;
		if (Primary.IsValid())
		{
			Definition.Defaults.Add(Default(EAcInputBindingDevice::KeyboardMouse,
				EAcInputBindingSlot::Primary, Primary));
		}
		if (Secondary.IsValid())
		{
			Definition.Defaults.Add(Default(EAcInputBindingDevice::KeyboardMouse,
				EAcInputBindingSlot::Secondary, Secondary));
		}
		return Out.Add_GetRef(MoveTemp(Definition));
	}

	/** #3698: an action that runs retail's own keymap action Retail, bound in input map RetailMap. */
	FAcInputActionDefinition& AddRetail(TArray<FAcInputActionDefinition>& Out, const TCHAR* Id, const FText& Label,
		EAcInputCategory Category, uint32 Retail, uint32 RetailMap,
		const FAcInputChord& Primary = FAcInputChord(), const FAcInputChord& Secondary = FAcInputChord())
	{
		FAcInputActionDefinition& Definition = Add(Out, Id, Label, Category, EAcInputContext::Gameplay,
			EAcInputValueType::Digital, Primary, Secondary);
		Definition.RetailAction = Retail;
		Definition.RetailInputMap = RetailMap;
		return Definition;
	}

	FString EntryKey(FName ActionId, EAcInputBindingDevice Device,
		EAcInputBindingSlot Slot)
	{
		return FString::Printf(TEXT("%s|%d|%d"), *ActionId.ToString(),
			static_cast<int32>(Device), static_cast<int32>(Slot));
	}

	bool ChordConflicts(const FAcInputBindingEntry& Existing,
		const FAcInputActionDefinition& ExistingDefinition,
		const FAcInputChord& Candidate, const FAcInputActionDefinition& CandidateDefinition)
	{
		return Existing.Chord.IsValid() && Existing.Chord.Equals(Candidate) &&
			!ExistingDefinition.bSharesButton && !CandidateDefinition.bSharesButton &&
			AcInputActionCatalog::ContextsOverlap(
				ExistingDefinition.Context, CandidateDefinition.Context) &&
			(ExistingDefinition.bModAction || CandidateDefinition.bModAction
				? AcUiThemeOverlays::AreModsEnabled()
				: AcInputActionCatalog::CombatModesConflict(
					ExistingDefinition.CombatModes, CandidateDefinition.CombatModes));
	}

	int32 ModifierCount(const FAcInputChord& ChordValue)
	{
		return static_cast<int32>(ChordValue.bShift) +
			static_cast<int32>(ChordValue.bControl) +
			static_cast<int32>(ChordValue.bAlt) +
			static_cast<int32>(ChordValue.bCommand);
	}
}

void FAcInputPressBuffer::Record(FName ActionId, uint64 FrameNumber,
	double SourceSeconds)
{
	if (!ActionId.IsNone())
	{
		FPress Press;
		Press.FrameNumber = FrameNumber;
		Press.SourceSeconds = SourceSeconds;
		PressFrames.Add(ActionId, Press);
	}
}

bool FAcInputPressBuffer::HasPress(FName ActionId, uint64 FrameNumber) const
{
	const FPress* Press = PressFrames.Find(ActionId);
	return Press && Press->FrameNumber == FrameNumber;
}

bool FAcInputPressBuffer::Consume(FName ActionId, uint64 FrameNumber,
	double* OutSourceSeconds)
{
	const FPress* Press = PressFrames.Find(ActionId);
	if (Press == nullptr)
	{
		return false;
	}
	const bool bCurrentFrame = Press->FrameNumber == FrameNumber;
	if (bCurrentFrame && OutSourceSeconds != nullptr)
	{
		*OutSourceSeconds = Press->SourceSeconds;
	}
	PressFrames.Remove(ActionId);
	if (!bCurrentFrame)
	{
		++StaleDropCount;
	}
	return bCurrentFrame;
}

void FAcInputPressBuffer::DiscardBefore(uint64 FrameNumber)
{
	for (auto It = PressFrames.CreateIterator(); It; ++It)
	{
		if (It.Value().FrameNumber < FrameNumber)
		{
			It.RemoveCurrent();
			++StaleDropCount;
		}
	}
}

bool FAcInputChord::Equals(const FAcInputChord& Other) const
{
	return Key == Other.Key && bShift == Other.bShift &&
		bControl == Other.bControl && bAlt == Other.bAlt &&
		bCommand == Other.bCommand;
}

bool FAcInputChord::MatchesModifiers(const FModifierKeysState& Modifiers,
	bool bAllowAdditionalModifiers) const
{
	if (bAllowAdditionalModifiers)
	{
		return (!bShift || Modifiers.IsShiftDown()) &&
			(!bControl || Modifiers.IsControlDown()) &&
			(!bAlt || Modifiers.IsAltDown()) &&
			(!bCommand || Modifiers.IsCommandDown());
	}
	return bShift == Modifiers.IsShiftDown() &&
		bControl == Modifiers.IsControlDown() &&
		bAlt == Modifiers.IsAltDown() &&
		bCommand == Modifiers.IsCommandDown();
}

FString FAcInputChord::ToDisplayString() const
{
	if (!IsValid())
	{
		return TEXT("None");
	}
	FString Result;
	if (bControl) { Result += TEXT("Ctrl+"); }
	if (bShift) { Result += TEXT("Shift+"); }
	if (bAlt) { Result += TEXT("Alt+"); }
	if (bCommand) { Result += TEXT("Command+"); }
	Result += Key.GetDisplayName().ToString();
	return Result;
}

/**
 * A key in a key cap's words: Mattekar's short name where the engine's long one would not fit a binding button
 * ("Middle Mouse Button", "Gamepad Face Button Bottom"), else the engine's own short name (LMB, Esc, PgUp, Del) or,
 * without one, its name.
 */
static FText ShortKeyName(const FKey& Key)
{
	static const TMap<FKey, FText> Names = {
		{EKeys::MiddleMouseButton, NSLOCTEXT("MattekarInput", "KeyShortMiddleMouse", "MMB")},
		{EKeys::ThumbMouseButton, NSLOCTEXT("MattekarInput", "KeyShortThumbMouse", "Mouse 4")},
		{EKeys::ThumbMouseButton2, NSLOCTEXT("MattekarInput", "KeyShortThumbMouse2", "Mouse 5")},
		{EKeys::MouseWheelAxis, NSLOCTEXT("MattekarInput", "KeyShortWheel", "Wheel")},
		{EKeys::MouseScrollUp, NSLOCTEXT("MattekarInput", "KeyShortWheelUp", "Wheel Up")},
		{EKeys::MouseScrollDown, NSLOCTEXT("MattekarInput", "KeyShortWheelDown", "Wheel Down")},
		{EKeys::ScrollLock, NSLOCTEXT("MattekarInput", "KeyShortScrollLock", "ScrLk")},
		{EKeys::NumLock, NSLOCTEXT("MattekarInput", "KeyShortNumLock", "NumLk")},
		// XInput's names for the gamepad's buttons; a face button keeps "Pad", which a slot's corner (with no device
		// column above it) needs to tell it from a keyboard letter.
		{EKeys::Gamepad_FaceButton_Bottom, NSLOCTEXT("MattekarInput", "KeyShortPadA", "Pad A")},
		{EKeys::Gamepad_FaceButton_Right, NSLOCTEXT("MattekarInput", "KeyShortPadB", "Pad B")},
		{EKeys::Gamepad_FaceButton_Left, NSLOCTEXT("MattekarInput", "KeyShortPadX", "Pad X")},
		{EKeys::Gamepad_FaceButton_Top, NSLOCTEXT("MattekarInput", "KeyShortPadY", "Pad Y")},
		{EKeys::Gamepad_Special_Left, NSLOCTEXT("MattekarInput", "KeyShortPadBack", "Back")},
		{EKeys::Gamepad_Special_Right, NSLOCTEXT("MattekarInput", "KeyShortPadStart", "Start")},
		{EKeys::Gamepad_LeftShoulder, NSLOCTEXT("MattekarInput", "KeyShortPadLeftShoulder", "LB")},
		{EKeys::Gamepad_RightShoulder, NSLOCTEXT("MattekarInput", "KeyShortPadRightShoulder", "RB")},
		{EKeys::Gamepad_LeftTrigger, NSLOCTEXT("MattekarInput", "KeyShortPadLeftTrigger", "LT")},
		{EKeys::Gamepad_RightTrigger, NSLOCTEXT("MattekarInput", "KeyShortPadRightTrigger", "RT")},
		{EKeys::Gamepad_LeftTriggerAxis, NSLOCTEXT("MattekarInput", "KeyShortPadLeftTriggerAxis", "LT Axis")},
		{EKeys::Gamepad_RightTriggerAxis, NSLOCTEXT("MattekarInput", "KeyShortPadRightTriggerAxis", "RT Axis")},
		{EKeys::Gamepad_LeftThumbstick, NSLOCTEXT("MattekarInput", "KeyShortPadLeftStick", "LS")},
		{EKeys::Gamepad_RightThumbstick, NSLOCTEXT("MattekarInput", "KeyShortPadRightStick", "RS")},
		{EKeys::Gamepad_DPad_Up, NSLOCTEXT("MattekarInput", "KeyShortPadDPadUp", "D-Pad Up")},
		{EKeys::Gamepad_DPad_Down, NSLOCTEXT("MattekarInput", "KeyShortPadDPadDown", "D-Pad Down")},
		{EKeys::Gamepad_DPad_Left, NSLOCTEXT("MattekarInput", "KeyShortPadDPadLeft", "D-Pad Left")},
		{EKeys::Gamepad_DPad_Right, NSLOCTEXT("MattekarInput", "KeyShortPadDPadRight", "D-Pad Right")},
		{EKeys::Gamepad_LeftStick_Up, NSLOCTEXT("MattekarInput", "KeyShortPadLeftStickUp", "LS Up")},
		{EKeys::Gamepad_LeftStick_Down, NSLOCTEXT("MattekarInput", "KeyShortPadLeftStickDown", "LS Down")},
		{EKeys::Gamepad_LeftStick_Left, NSLOCTEXT("MattekarInput", "KeyShortPadLeftStickLeft", "LS Left")},
		{EKeys::Gamepad_LeftStick_Right, NSLOCTEXT("MattekarInput", "KeyShortPadLeftStickRight", "LS Right")},
		{EKeys::Gamepad_RightStick_Up, NSLOCTEXT("MattekarInput", "KeyShortPadRightStickUp", "RS Up")},
		{EKeys::Gamepad_RightStick_Down, NSLOCTEXT("MattekarInput", "KeyShortPadRightStickDown", "RS Down")},
		{EKeys::Gamepad_RightStick_Left, NSLOCTEXT("MattekarInput", "KeyShortPadRightStickLeft", "RS Left")},
		{EKeys::Gamepad_RightStick_Right, NSLOCTEXT("MattekarInput", "KeyShortPadRightStickRight", "RS Right")},
		{EKeys::Gamepad_Left2D, NSLOCTEXT("MattekarInput", "KeyShortPadLeft2D", "Left Stick")},
		{EKeys::Gamepad_Right2D, NSLOCTEXT("MattekarInput", "KeyShortPadRight2D", "Right Stick")},
		{EKeys::Gamepad_LeftX, NSLOCTEXT("MattekarInput", "KeyShortPadLeftX", "LS X")},
		{EKeys::Gamepad_LeftY, NSLOCTEXT("MattekarInput", "KeyShortPadLeftY", "LS Y")},
		{EKeys::Gamepad_RightX, NSLOCTEXT("MattekarInput", "KeyShortPadRightX", "RS X")},
		{EKeys::Gamepad_RightY, NSLOCTEXT("MattekarInput", "KeyShortPadRightY", "RS Y")},
	};
	if (const FText* Name = Names.Find(Key))
	{
		return *Name;
	}
	return Key.GetDisplayName(false);
}

FString FAcInputChord::ToShortDisplayString() const
{
	if (!IsValid())
	{
		return TEXT("None");
	}
	FString Result;
	if (bControl) { Result += TEXT("Ctrl+"); }
	if (bShift) { Result += TEXT("Shift+"); }
	if (bAlt) { Result += TEXT("Alt+"); }
	if (bCommand) { Result += TEXT("Cmd+"); }
	Result += ShortKeyName(Key).ToString();
	return Result;
}

FString FAcInputChord::ToConfigString() const
{
	return FString::Printf(TEXT("%s|S=%d|C=%d|A=%d|M=%d"),
		IsValid() ? *Key.GetFName().ToString() : TEXT("None"),
		bShift ? 1 : 0, bControl ? 1 : 0, bAlt ? 1 : 0, bCommand ? 1 : 0);
}

bool FAcInputChord::FromConfigString(const FString& Text, FAcInputChord& OutChord)
{
	TArray<FString> Parts;
	Text.ParseIntoArray(Parts, TEXT("|"), false);
	if (Parts.Num() != 5)
	{
		return false;
	}
	FAcInputChord Parsed;
	if (!Parts[0].Equals(TEXT("None"), ESearchCase::IgnoreCase))
	{
		Parsed.Key = FKey(FName(*Parts[0]));
		if (!Parsed.Key.IsValid())
		{
			return false;
		}
	}
	auto ParseFlag = [&Parts](int32 Index, const TCHAR* Prefix, bool& OutValue)
	{
		if (!Parts.IsValidIndex(Index) || !Parts[Index].StartsWith(Prefix))
		{
			return false;
		}
		const FString Value = Parts[Index].Mid(2);
		if (Value != TEXT("0") && Value != TEXT("1"))
		{
			return false;
		}
		OutValue = Value == TEXT("1");
		return true;
	};
	if (!ParseFlag(1, TEXT("S="), Parsed.bShift) ||
		!ParseFlag(2, TEXT("C="), Parsed.bControl) ||
		!ParseFlag(3, TEXT("A="), Parsed.bAlt) ||
		!ParseFlag(4, TEXT("M="), Parsed.bCommand))
	{
		return false;
	}
	if (!Parsed.Key.IsValid() &&
		(Parsed.bShift || Parsed.bControl || Parsed.bAlt || Parsed.bCommand))
	{
		return false;
	}
	OutChord = Parsed;
	return true;
}

const FAcInputChord* FAcInputBindingSet::Find(FName ActionId,
	EAcInputBindingDevice Device, EAcInputBindingSlot Slot) const
{
	for (const FAcInputBindingEntry& Entry : Entries)
	{
		if (Entry.ActionId == ActionId && Entry.Device == Device && Entry.Slot == Slot)
		{
			return &Entry.Chord;
		}
	}
	return nullptr;
}

bool FAcInputBindingSet::MatchesKeyboardPress(FName ActionId, const FKey& Key, const FModifierKeysState& Modifiers) const
{
	for (const EAcInputBindingSlot Slot : {EAcInputBindingSlot::Primary, EAcInputBindingSlot::Secondary})
	{
		const FAcInputChord* Chord = Find(ActionId, EAcInputBindingDevice::KeyboardMouse, Slot);
		if (Chord && Chord->IsValid() && Chord->Key == Key && Chord->MatchesModifiers(Modifiers, false))
		{
			return true;
		}
	}
	return false;
}

bool FAcInputBindingSet::HasKeyboardBinding(FName ActionId) const
{
	for (const EAcInputBindingSlot Slot : {EAcInputBindingSlot::Primary, EAcInputBindingSlot::Secondary})
	{
		const FAcInputChord* Chord = Find(ActionId, EAcInputBindingDevice::KeyboardMouse, Slot);
		if (Chord && Chord->IsValid())
		{
			return true;
		}
	}
	return false;
}

FAcInputChord* FAcInputBindingSet::FindMutable(FName ActionId,
	EAcInputBindingDevice Device, EAcInputBindingSlot Slot)
{
	for (FAcInputBindingEntry& Entry : Entries)
	{
		if (Entry.ActionId == ActionId && Entry.Device == Device && Entry.Slot == Slot)
		{
			return &Entry.Chord;
		}
	}
	return nullptr;
}

void FAcInputBindingSet::ResetToDefaults()
{
	Entries.Reset();
	for (const FAcInputActionDefinition& Definition : AcInputActionCatalog::Definitions())
	{
		if (!Definition.bRebindable)
		{
			continue;
		}
		for (EAcInputBindingDevice Device : {
			EAcInputBindingDevice::KeyboardMouse, EAcInputBindingDevice::Gamepad})
		{
			for (EAcInputBindingSlot Slot : {
				EAcInputBindingSlot::Primary, EAcInputBindingSlot::Secondary})
			{
				FAcInputBindingEntry Entry;
				Entry.ActionId = Definition.Id;
				Entry.Device = Device;
				Entry.Slot = Slot;
				for (const FAcInputDefaultBinding& DefaultBinding : Definition.Defaults)
				{
					if (DefaultBinding.Device == Device && DefaultBinding.Slot == Slot)
					{
						Entry.Chord = DefaultBinding.Chord;
						break;
					}
				}
				Entries.Add(MoveTemp(Entry));
			}
		}
	}
}

namespace
{
	/** #3699: an action's keys in the Classic preset; an unset chord is unbound there. */
	struct FAcClassicBinding
	{
		const TCHAR* ActionId = nullptr;
		FAcInputChord Primary;
		FAcInputChord Secondary;
	};
}

/**
 * #3699: retail's factory keymap (re/offsets/retail-keymap.md "Factory bindings") on the catalog's actions, where
 * Modern's keys differ. Retail binds a third chord to strafing (Alt+Left / Alt+Right); a catalog action has two
 * keyboard slots, so Alt+Left turns left here as Left does. The rest already match it (the combat, magic, item
 * shortcut, panel and camera keys) or have no retail key. The view toggle takes F7, which retail leaves free (#5940).
 */
static const TArray<FAcClassicBinding>& ClassicBindings()
{
	static const TArray<FAcClassicBinding> Bindings = {
		{TEXT("move.forward"), Chord(EKeys::W), Chord(EKeys::Up)},
		{TEXT("move.backward"), Chord(EKeys::X), Chord(EKeys::Down)},
		{TEXT("move.turn_left"), Chord(EKeys::A), Chord(EKeys::Left)},
		{TEXT("move.turn_right"), Chord(EKeys::D), Chord(EKeys::Right)},
		{TEXT("move.strafe_left"), Chord(EKeys::Z), Chord(EKeys::A, false, false, true)},
		{TEXT("move.strafe_right"), Chord(EKeys::C), Chord(EKeys::D, false, false, true)},
		{TEXT("move.autorun"), Chord(EKeys::Q)},
		{TEXT("move.stop"), Chord(EKeys::S)},
		{TEXT("combat.sit"), Chord(EKeys::G)},
		{TEXT("posture.ready"), Chord(EKeys::Y)},
		{TEXT("posture.crouch"), Chord(EKeys::H)},
		{TEXT("posture.sleep"), Chord(EKeys::B)},
		{TEXT("camera.look"), Chord(EKeys::MiddleMouseButton)},
		{TEXT("selected.use"), Chord(EKeys::R)},
		{TEXT("selected.examine"), Chord(EKeys::E)},
		{TEXT("selected.pick_up"), Chord(EKeys::F)},
		{TEXT("selected.split_stack"), Chord(EKeys::T)},
		{TEXT("item_shortcut.create"), Chord(EKeys::Zero), Chord(EKeys::Zero, false, true)},
		{TEXT("select.previous_selection"), Chord(EKeys::P)},
		{TEXT("select.closest_monster"), Chord(EKeys::Apostrophe)},
		{TEXT("select.previous_monster"), Chord(EKeys::L)},
		{TEXT("select.next_monster"), Chord(EKeys::Semicolon)},
		{TEXT("select.closest_player"), Chord(EKeys::Slash)},
		{TEXT("select.previous_fellow"), Chord(EKeys::N)},
		{TEXT("select.next_fellow"), Chord(EKeys::M)},
		{TEXT("emote.cheer"), Chord(EKeys::O)},
		{TEXT("emote.cry"), Chord(EKeys::U)},
		{TEXT("emote.laugh"), Chord(EKeys::I)},
		{TEXT("emote.point"), Chord(EKeys::K)},
		{TEXT("emote.wave"), Chord(EKeys::J)},
		{TEXT("ui.inventory"), Chord(EKeys::F12)},
		{TEXT("ui.magic"), Chord(EKeys::F5)},
		{TEXT("ui.chat_entry_toggle"), Chord(EKeys::Tab)},
		{TEXT("ui.floating_chat.1"), Chord(EKeys::One, false, false, true)},
		{TEXT("ui.floating_chat.2"), Chord(EKeys::Two, false, false, true)},
		{TEXT("ui.floating_chat.3"), Chord(EKeys::Three, false, false, true)},
		{TEXT("ui.floating_chat.4"), Chord(EKeys::Four, false, false, true)},
		// Retail's F10 panel has no Mattekar window (docs/settings-catalog.md); the free key opens the map.
		{TEXT("ui.map"), Chord(EKeys::F10)},
		{TEXT("original_view.toggle"), Chord(EKeys::F7)},
		// #5942 / #5943: retail's F6 Components tab and its held F2 / Num / alternate camera.
		{TEXT("ui.spell_components"), Chord(EKeys::F6)},
		{TEXT("camera.alternate_mode"), Chord(EKeys::F2), Chord(EKeys::Divide)},
	};
	return Bindings;
}

void FAcInputBindingSet::ResetToPreset(EAcInputPreset Preset)
{
	ResetToDefaults();
	if (Preset != EAcInputPreset::Classic)
	{
		return;
	}
	// Retail's keys first, then each other action's Modern keys, in catalog order, where nothing took them.
	TArray<FAcInputBindingEntry> Modern;
	for (FAcInputBindingEntry& Entry : Entries)
	{
		if (Entry.Device == EAcInputBindingDevice::KeyboardMouse)
		{
			Modern.Add(Entry);
			Entry.Chord = FAcInputChord();
		}
	}
	TSet<FName> ClassicActions;
	for (const FAcClassicBinding& Classic : ClassicBindings())
	{
		const FName ActionId(Classic.ActionId);
		ClassicActions.Add(ActionId);
		for (const TPair<EAcInputBindingSlot, const FAcInputChord*> Slot : {
			TPair<EAcInputBindingSlot, const FAcInputChord*>(EAcInputBindingSlot::Primary, &Classic.Primary),
			TPair<EAcInputBindingSlot, const FAcInputChord*>(EAcInputBindingSlot::Secondary, &Classic.Secondary)})
		{
			FAcInputChord* Target = FindMutable(ActionId, EAcInputBindingDevice::KeyboardMouse, Slot.Key);
			if (ensureMsgf(Target != nullptr, TEXT("Classic preset names unknown action %s"), Classic.ActionId))
			{
				*Target = *Slot.Value;
			}
		}
	}
	for (const FAcInputBindingEntry& ModernEntry : Modern)
	{
		if (ClassicActions.Contains(ModernEntry.ActionId) || !ModernEntry.Chord.IsValid())
		{
			continue;
		}
		FName ConflictAction;
		EAcInputBindingDevice ConflictDevice = EAcInputBindingDevice::KeyboardMouse;
		EAcInputBindingSlot ConflictSlot = EAcInputBindingSlot::Primary;
		TryAssign(ModernEntry.ActionId, ModernEntry.Device, ModernEntry.Slot, ModernEntry.Chord, ConflictAction,
			ConflictDevice, ConflictSlot);
	}
}

void FAcInputBindingSet::ResetToOriginalView(const FAcInputBindingSet& PlayerBindings,
	const FAcOriginalViewKeymap* RetailKeymap)
{
	ResetToPreset(EAcInputPreset::Classic);
	for (FAcInputBindingEntry& Entry : Entries)
	{
		// #10577: a mod's hotkeys are not mapped here, so they must not hold a key.
		const FAcInputActionDefinition* Definition = AcInputActionCatalog::Find(Entry.ActionId);
		if (Definition && Definition->bModAction)
		{
			Entry.Chord = {};
		}
	}
	// Original View reserves G for the Modern toggle. Plain V takes Sit, replacing the
	// shoulder binding Classic inherited from Modern (re/offsets/retail-keymap.md).
	constexpr EAcInputBindingDevice Keyboard = EAcInputBindingDevice::KeyboardMouse;
	const FName ViewToggle(TEXT("original_view.toggle"));
	ReplaceConflictAndAssign(TEXT("combat.sit"), Keyboard, EAcInputBindingSlot::Primary, Chord(EKeys::V));
	// Stock also mouse-looks on the right button outside the configurable middle-button binding.
	ReplaceConflictAndAssign(TEXT("camera.look"), Keyboard, EAcInputBindingSlot::Secondary,
		Chord(EKeys::RightMouseButton));
	// #8410: retail's factory map walks on LeftShift only; RightShift is the player presets' addition.
	if (FAcInputChord* RunSecondary = FindMutable(TEXT("move.run"), Keyboard, EAcInputBindingSlot::Secondary))
	{
		*RunSecondary = FAcInputChord();
	}
	if (RetailKeymap)
	{
		RetailKeymap->ApplyKeyboard(*this);
	}
	TSet<FKey> OccupiedKeys;
	for (FAcInputBindingEntry& Entry : Entries)
	{
		if (Entry.Device == EAcInputBindingDevice::Gamepad)
		{
			if (const FAcInputChord* Own = PlayerBindings.Find(Entry.ActionId, Entry.Device, Entry.Slot))
			{
				Entry.Chord = *Own;
			}
		}
		else if (Entry.ActionId == ViewToggle)
		{
			Entry.Chord = {};
		}
		else if ((Entry.ActionId == AcInputActionCatalog::ChatStartSlashAction ||
			Entry.ActionId == AcInputActionCatalog::ChatStartAtAction) && !PlayerBindings.HasKeyboardBinding(Entry.ActionId))
		{
			// #8569: a chat start key the player unbound stays unbound here too (chat drawn over by another program).
			Entry.Chord = {};
		}
		else if (Entry.Chord.IsValid())
		{
			OccupiedKeys.Add(Entry.Chord.Key);
		}
	}
	if (RetailKeymap)
	{
		RetailKeymap->ForEachThirdChord([&OccupiedKeys](FName, const FAcInputChord& Third)
		{
			OccupiedKeys.Add(Third.Key);
		});
	}
	// A retail key keeps all its modifier combinations. An injected toggle could
	// otherwise win the press over the retail chord by being a more specific match.
	bool bHasKeyboardToggle = false;
	for (const EAcInputBindingSlot Slot : {EAcInputBindingSlot::Primary, EAcInputBindingSlot::Secondary})
	{
		const FAcInputChord* Own = PlayerBindings.Find(ViewToggle, Keyboard, Slot);
		if (Own && Own->IsValid() && !OccupiedKeys.Contains(Own->Key))
		{
			FName ConflictAction;
			EAcInputBindingDevice ConflictDevice = Keyboard;
			EAcInputBindingSlot ConflictSlot = Slot;
			bHasKeyboardToggle |= TryAssign(ViewToggle, Keyboard, Slot, *Own, ConflictAction, ConflictDevice, ConflictSlot);
		}
	}
	if (!bHasKeyboardToggle)
	{
		*FindMutable(ViewToggle, Keyboard, EAcInputBindingSlot::Primary) = Chord(EKeys::F7);
	}
}

bool FAcInputBindingSet::Equals(const FAcInputBindingSet& Other) const
{
	if (Entries.Num() != Other.Entries.Num())
	{
		return false;
	}
	for (const FAcInputBindingEntry& Entry : Entries)
	{
		const FAcInputChord* OtherChord = Other.Find(
			Entry.ActionId, Entry.Device, Entry.Slot);
		if (OtherChord == nullptr || !Entry.Chord.Equals(*OtherChord))
		{
			return false;
		}
	}
	return true;
}

bool FAcInputBindingSet::ValidateAndRepair()
{
	FAcInputBindingSet Defaults;
	Defaults.ResetToDefaults();
	bool bRepaired = false;
	TMap<FString, FAcInputChord> Existing;
	for (const FAcInputBindingEntry& Entry : Entries)
	{
		const FAcInputActionDefinition* Definition = AcInputActionCatalog::Find(Entry.ActionId);
		if (Definition != nullptr && Definition->bRebindable &&
			(Entry.Chord.IsValid() || !Entry.Chord.Key.IsValid()))
		{
			Existing.Add(EntryKey(Entry.ActionId, Entry.Device, Entry.Slot), Entry.Chord);
		}
	}
	Entries = Defaults.Entries;
	for (FAcInputBindingEntry& Entry : Entries)
	{
		if (const FAcInputChord* Found = Existing.Find(
			EntryKey(Entry.ActionId, Entry.Device, Entry.Slot)))
		{
			if ((Found->IsValid() && Found->IsGamepad() !=
				(Entry.Device == EAcInputBindingDevice::Gamepad)) ||
				!AcInputActionCatalog::IsChordAllowed(Entry.ActionId, *Found))
			{
				bRepaired = true;
				continue;
			}
			Entry.Chord = *Found;
		}
	}
	// Resolve malformed duplicate conflicts deterministically: catalog/slot order wins.
	for (int32 Index = 0; Index < Entries.Num(); ++Index)
	{
		if (!Entries[Index].Chord.IsValid())
		{
			continue;
		}
		const FAcInputActionDefinition* Current =
			AcInputActionCatalog::Find(Entries[Index].ActionId);
		for (int32 Earlier = 0; Current != nullptr && Earlier < Index; ++Earlier)
		{
			const FAcInputActionDefinition* Previous =
				AcInputActionCatalog::Find(Entries[Earlier].ActionId);
			if (Previous != nullptr && ChordConflicts(
				Entries[Earlier], *Previous, Entries[Index].Chord, *Current))
			{
				Entries[Index].Chord = FAcInputChord();
				// #10577: a mod's hotkey giving way to the player's key is the rule, not damage to report.
				bRepaired |= !Current->bModAction;
				break;
			}
		}
	}
	return bRepaired;
}

bool FAcInputBindingSet::TryAssign(FName ActionId, EAcInputBindingDevice Device,
	EAcInputBindingSlot Slot, const FAcInputChord& ChordValue,
	FName& OutConflictAction, EAcInputBindingDevice& OutConflictDevice,
	EAcInputBindingSlot& OutConflictSlot)
{
	OutConflictAction = NAME_None;
	const FAcInputActionDefinition* Candidate = AcInputActionCatalog::Find(ActionId);
	FAcInputChord* Target = FindMutable(ActionId, Device, Slot);
	if (Candidate == nullptr || !Candidate->bRebindable || Target == nullptr ||
		(ChordValue.IsValid() && ChordValue.IsGamepad() !=
			(Device == EAcInputBindingDevice::Gamepad)) ||
		!AcInputActionCatalog::IsChordAllowed(ActionId, ChordValue))
	{
		return false;
	}
	if (ChordValue.IsValid())
	{
		FName Reserved;
		if (AcInputActionCatalog::IsReservedChord(ChordValue, Reserved))
		{
			OutConflictAction = Reserved;
			return false;
		}
		for (const FAcInputBindingEntry& Entry : Entries)
		{
			if (Entry.ActionId == ActionId && Entry.Device == Device && Entry.Slot == Slot)
			{
				continue;
			}
			const FAcInputActionDefinition* Existing =
				AcInputActionCatalog::Find(Entry.ActionId);
			if (Existing != nullptr && ChordConflicts(Entry, *Existing, ChordValue, *Candidate))
			{
				OutConflictAction = Entry.ActionId;
				OutConflictDevice = Entry.Device;
				OutConflictSlot = Entry.Slot;
				return false;
			}
		}
	}
	*Target = ChordValue;
	return true;
}

bool FAcInputBindingSet::ReplaceConflictAndAssign(FName ActionId,
	EAcInputBindingDevice Device, EAcInputBindingSlot Slot, const FAcInputChord& ChordValue)
{
	const FAcInputActionDefinition* Candidate = AcInputActionCatalog::Find(ActionId);
	FAcInputChord* Target = FindMutable(ActionId, Device, Slot);
	if (Candidate == nullptr || !Candidate->bRebindable || Target == nullptr ||
		!ChordValue.IsValid() || ChordValue.IsGamepad() !=
			(Device == EAcInputBindingDevice::Gamepad) ||
		!AcInputActionCatalog::IsChordAllowed(ActionId, ChordValue))
	{
		return false;
	}
	FName Reserved;
	if (AcInputActionCatalog::IsReservedChord(ChordValue, Reserved))
	{
		return false;
	}
	for (FAcInputBindingEntry& Entry : Entries)
	{
		if (Entry.ActionId == ActionId && Entry.Device == Device && Entry.Slot == Slot)
		{
			continue;
		}
		const FAcInputActionDefinition* Existing = AcInputActionCatalog::Find(Entry.ActionId);
		if (Existing != nullptr && ChordConflicts(Entry, *Existing, ChordValue, *Candidate))
		{
			Entry.Chord = FAcInputChord();
		}
	}
	*Target = ChordValue;
	return true;
}

namespace AcInputActionCatalog
{
	static TArray<FAcInputActionDefinition>& LiveCatalog();
	static TArray<int32>& LivePresentationOrder();
}

const TArray<FAcInputActionDefinition>& AcInputActionCatalog::Definitions()
{
	return LiveCatalog();
}

void AcInputActionCatalog::SetModActions(TConstArrayView<FAcInputActionDefinition> Actions)
{
	TArray<FAcInputActionDefinition>& Catalog = LiveCatalog();
	Catalog.RemoveAll([](const FAcInputActionDefinition& Definition) { return Definition.bModAction; });
	for (FAcInputActionDefinition Action : Actions)
	{
		Action.bModAction = true;
		Action.Category = EAcInputCategory::Mods;
		Action.Defaults.RemoveAll([&Catalog, &Action](const FAcInputDefaultBinding& Default)
		{
			FName Reserved;
			return !IsChordAllowed(Action.Id, Default.Chord) || IsReservedChord(Default.Chord, Reserved) ||
				Catalog.ContainsByPredicate([&Default](const FAcInputActionDefinition& Existing)
				{
					return Existing.Defaults.ContainsByPredicate([&Default](const FAcInputDefaultBinding& Taken)
					{
						return Taken.Chord.Equals(Default.Chord);
					});
				});
		});
		Catalog.Add(MoveTemp(Action));
	}
	LivePresentationOrder().Reset();
}

TArray<FAcInputActionDefinition>& AcInputActionCatalog::LiveCatalog()
{
	// Catalog order is the repair order (ValidateAndRepair: an earlier binding wins a conflict), so a new action goes
	// after every older one; the Settings rows follow Category instead (PresentationOrder).
	static TArray<FAcInputActionDefinition> Catalog = []
	{
		TArray<FAcInputActionDefinition> Result;
		Add(Result, TEXT("move.forward"), NSLOCTEXT("MattekarInput", "MoveForward", "Move Forward"), EAcInputCategory::Movement, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::W), {}, AC_IN_FORWARD);
		Add(Result, TEXT("move.backward"), NSLOCTEXT("MattekarInput", "MoveBackward", "Move Backward"), EAcInputCategory::Movement, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::S), {}, AC_IN_BACKWARD);
		Add(Result, TEXT("move.turn_left"), NSLOCTEXT("MattekarInput", "TurnLeft", "Turn Left"), EAcInputCategory::Movement, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::A), {}, AC_IN_TURN_LEFT);
		Add(Result, TEXT("move.turn_right"), NSLOCTEXT("MattekarInput", "TurnRight", "Turn Right"), EAcInputCategory::Movement, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::D), {}, AC_IN_TURN_RIGHT);
		Add(Result, TEXT("move.strafe_left"), NSLOCTEXT("MattekarInput", "StrafeLeft", "Strafe Left"), EAcInputCategory::Movement, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::Q), {}, AC_IN_STRAFE_LEFT);
		Add(Result, TEXT("move.strafe_right"), NSLOCTEXT("MattekarInput", "StrafeRight", "Strafe Right"), EAcInputCategory::Movement, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::E), {}, AC_IN_STRAFE_RIGHT);
		// #8410: either Shift walks, as players expect; retail's factory map bound only LeftShift.
		Add(Result, TEXT("move.run"), NSLOCTEXT("MattekarInput", "Run", "Gait Modifier"), EAcInputCategory::Movement, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::LeftShift), Chord(EKeys::RightShift), AC_IN_RUN);
		Add(Result, TEXT("move.jump"), NSLOCTEXT("MattekarInput", "Jump", "Jump"), EAcInputCategory::Movement, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::SpaceBar), {}, AC_IN_JUMP);
		Add(Result, TEXT("combat.toggle"), NSLOCTEXT("MattekarInput", "CombatToggle", "Toggle Combat"), EAcInputCategory::Combat, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::Tilde), Chord(EKeys::X), AC_IN_COMBAT_TOGGLE);
		Add(Result, TEXT("combat.sit"), NSLOCTEXT("MattekarInput", "Sit", "Sit or Stand"), EAcInputCategory::Movement, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::C), {}, AC_IN_SIT);
		Add(Result, TEXT("world.use"), NSLOCTEXT("MattekarInput", "Use", "Use"), EAcInputCategory::Interaction, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::F));
		// #3699: rebindable to a mouse button only (IsChordAllowed). On the right button it is the Slate-preprocessor
		// examine-vs-drag gesture; on another button the preprocessor runs the look and a right click examines.
		Add(Result, TEXT("camera.look"), NSLOCTEXT("MattekarInput", "MouseLook", "Mouse Look"), EAcInputCategory::Camera, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::RightMouseButton));
		Add(Result, TEXT("camera.zoom"), NSLOCTEXT("MattekarInput", "CameraZoom", "Camera Zoom"), EAcInputCategory::Camera, EAcInputContext::Gameplay, EAcInputValueType::Axis1D, Chord(EKeys::MouseWheelAxis));
		Add(Result, TEXT("camera.shoulder"), NSLOCTEXT("MattekarInput", "CameraShoulder", "Cycle Camera Shoulder"), EAcInputCategory::Camera, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::V));
		// #5940: F7 switches views in both directions (retail's keymap leaves it free; Original View's keys carry it too).
		Add(Result, TEXT("original_view.toggle"), NSLOCTEXT("MattekarInput", "OriginalViewToggle", "Toggle Original View"), EAcInputCategory::Camera, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::G), Chord(EKeys::F7));
		Add(Result, TEXT("ui.inventory"), NSLOCTEXT("MattekarInput", "Inventory", "Inventory"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital, Chord(EKeys::B));
		Add(Result, TEXT("ui.character_sheet"), NSLOCTEXT("MattekarInput", "CharacterSheet", "Character Sheet"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital, Chord(EKeys::K));
		Add(Result, TEXT("ui.social"), NSLOCTEXT("MattekarInput", "Social", "Social"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital, Chord(EKeys::O));
		Add(Result, TEXT("ui.magic"), NSLOCTEXT("MattekarInput", "Magic", "Spellbook & Effects"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital, Chord(EKeys::P));
		Add(Result, TEXT("ui.journal"), NSLOCTEXT("MattekarInput", "Journal", "Contracts & Journal"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital, Chord(EKeys::L));
		Add(Result, TEXT("ui.chat_focus"), NSLOCTEXT("MattekarInput", "ChatFocus", "Focus Chat"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital, Chord(EKeys::Enter));
		Add(Result, TEXT("ui.map"), NSLOCTEXT("MattekarInput", "WorldMap", "World Map"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital, Chord(EKeys::M));
		const FKey NumberKeys[] = {EKeys::One, EKeys::Two, EKeys::Three,
			EKeys::Four, EKeys::Five, EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine};
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(NumberKeys); ++Index)
		{
			// #3698: retail's UseSpellSlot_N, bound only in MagicCombat: the spell bar's cell N.
			Add(Result, *FString::Printf(TEXT("action_bar.%d"), Index + 1),
				FText::Format(NSLOCTEXT("MattekarInput", "SpellBarCell", "Spell Bar Slot {0}"),
					FText::AsNumber(Index + 1)), EAcInputCategory::Magic, EAcInputContext::Gameplay,
				EAcInputValueType::Digital, Chord(NumberKeys[Index])).CombatModes = EAcInputCombatModes::Magic;
			// #3698: retail's UseQuickSlot_N on N and Ctrl+N. Plain N layers under the spell bar's magic-only N, so
			// outside magic mode it uses the shortcut.
			Add(Result, *FString::Printf(TEXT("item_shortcut.%d"), Index + 1),
				FText::Format(NSLOCTEXT("MattekarInput", "ItemShortcutSlot", "Item Shortcut {0}"),
					FText::AsNumber(Index + 1)), EAcInputCategory::ItemShortcuts, EAcInputContext::Gameplay,
				EAcInputValueType::Digital, Chord(NumberKeys[Index], false, true), Chord(NumberKeys[Index]));
		}
		// ADR 0046 section 6: focuses the search field of the topmost open window that has
		// one (UAcUiWindowManager::FocusTopmostSearchField). Cataloged after every older action
		// so a repaired conflict with an existing user binding keeps the user's choice.
		Add(Result, TEXT("ui.window_search"), NSLOCTEXT("MattekarInput", "WindowSearch", "Search Open Window"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital, Chord(EKeys::F, false, true));
		// #2227: retail's spell-tab keys (input actions 0x10000063/64 and 0x10000104/05, run only in magic
		// stance; re/offsets/action-bar.md "Selecting a tab") with retail's default keys. Cataloged after
		// the older actions so a repaired conflict keeps the player's existing binding.
		Add(Result, TEXT("spell_tab.previous"), NSLOCTEXT("MattekarInput", "SpellTabPrevious", "Previous Spell Tab"), EAcInputCategory::Magic, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::Insert)).CombatModes = EAcInputCombatModes::Magic;
		Add(Result, TEXT("spell_tab.next"), NSLOCTEXT("MattekarInput", "SpellTabNext", "Next Spell Tab"), EAcInputCategory::Magic, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::PageUp)).CombatModes = EAcInputCombatModes::Magic;
		Add(Result, TEXT("spell_tab.first"), NSLOCTEXT("MattekarInput", "SpellTabFirst", "First Spell Tab"), EAcInputCategory::Magic, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::Insert, false, true)).CombatModes = EAcInputCombatModes::Magic;
		Add(Result, TEXT("spell_tab.last"), NSLOCTEXT("MattekarInput", "SpellTabLast", "Last Spell Tab"), EAcInputCategory::Magic, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::PageUp, false, true)).CombatModes = EAcInputCombatModes::Magic;
		// ADR 0046 P5-1 (#2304, the user's Q1(a)): enters Edit HUD mode, and pressed again is Done. Ctrl+H, which
		// no other action binds; cataloged after the older actions so a repaired conflict keeps the player's binding.
		Add(Result, TEXT("ui.edit_hud"), NSLOCTEXT("MattekarInput", "EditHud", "Edit HUD"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital, Chord(EKeys::H, false, true));
		Add(Result, TEXT("ui.enter_status_only"), NSLOCTEXT("MattekarInput", "EnterStatusOnly", "Enter Status Only"),
			EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital);
		Add(Result, TEXT("shell.system_menu"), NSLOCTEXT("MattekarInput", "SystemMenu", "System Menu"), EAcInputCategory::Interface, EAcInputContext::Shell, EAcInputValueType::Digital, Chord(EKeys::Escape), {}, 0, false, false);
		AddGamepadDefault(Result, TEXT("shell.system_menu"),
			EKeys::Gamepad_Special_Right);
		Add(Result, TEXT("shell.character_select"), NSLOCTEXT("MattekarInput", "CharacterSelect", "Return to Character Select"), EAcInputCategory::Interface, EAcInputContext::Shell, EAcInputValueType::Digital, Chord(EKeys::Escape, true), {}, 0, false, false);
		Add(Result, TEXT("shell.developer_console"), NSLOCTEXT("MattekarInput", "DeveloperConsole", "Developer Console"), EAcInputCategory::Interface, EAcInputContext::Shell, EAcInputValueType::Digital, Chord(EKeys::Tilde, true), {}, 0, false, false);
		// #2590 PR6: retail's spell-selection keys (PrevSpellSelection, NextSpellSelection and CastCurrentSpell, with
		// retail's keys Delete, Page Down and End; re/offsets/action-bar.md "Selecting a tab"), run only in magic stance
		// on the spell bar window last used. Cataloged after the older actions so a repaired conflict keeps the
		// player's existing binding.
		Add(Result, TEXT("spell.select_previous"), NSLOCTEXT("MattekarInput", "SpellSelectPrevious", "Select Previous Spell"), EAcInputCategory::Magic, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::Delete)).CombatModes = EAcInputCombatModes::Magic;
		Add(Result, TEXT("spell.select_next"), NSLOCTEXT("MattekarInput", "SpellSelectNext", "Select Next Spell"), EAcInputCategory::Magic, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::PageDown)).CombatModes = EAcInputCombatModes::Magic;
		Add(Result, TEXT("spell.cast_selected"), NSLOCTEXT("MattekarInput", "SpellCastSelected", "Cast Selected Spell"), EAcInputCategory::Magic, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::End)).CombatModes = EAcInputCombatModes::Magic;
		// #2590 PR6 (the user's decision: keys per tab, twelve slots each): each casts the spell in that slot of its
		// tab, whatever it is, opening the tab first when it is not open. Unbound by default.
		for (int32 Tab = 0; Tab < AcInputActionCatalog::SpellBarSlotKeyTabs; ++Tab)
		{
			for (int32 Slot = 0; Slot < AcInputActionCatalog::SpellBarSlotKeysPerTab; ++Slot)
			{
				Add(Result, *AcInputActionCatalog::SpellBarSlotKeyId(Tab, Slot).ToString(),
					FText::Format(NSLOCTEXT("MattekarInput", "SpellBarSlot", "Spell Tab {0}, Slot {1}"),
						FText::AsNumber(Tab + 1), FText::AsNumber(Slot + 1)),
					EAcInputCategory::SpellTabKeys, EAcInputContext::Gameplay, EAcInputValueType::Digital).CombatModes = EAcInputCombatModes::Magic;
			}
		}
		// #3698: retail's CombatFirstSpell / CombatLastSpell (MagicCombat, Ctrl+Delete / Ctrl+Page Down).
		Add(Result, TEXT("spell.select_first"), NSLOCTEXT("MattekarInput", "SpellSelectFirst", "Select First Spell"), EAcInputCategory::Magic, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::Delete, false, true)).CombatModes = EAcInputCombatModes::Magic;
		Add(Result, TEXT("spell.select_last"), NSLOCTEXT("MattekarInput", "SpellSelectLast", "Select Last Spell"), EAcInputCategory::Magic, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::PageDown, false, true)).CombatModes = EAcInputCombatModes::Magic;
		// #3698: retail's melee attack keys (CombatLow/Medium/HighAttack) and missile aim keys (CombatAimLow/Medium/
		// High) are one action each: both hold the attack at that height (press builds, release attacks), on the
		// same keys. So are the power and accuracy keys, which step the one desired-power bar.
		Add(Result, TEXT("combat.attack_low"), NSLOCTEXT("MattekarInput", "AttackLow", "Attack Low"), EAcInputCategory::Combat, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::Delete)).CombatModes = EAcInputCombatModes::MeleeOrMissile;
		Add(Result, TEXT("combat.attack_medium"), NSLOCTEXT("MattekarInput", "AttackMedium", "Attack Medium"), EAcInputCategory::Combat, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::End)).CombatModes = EAcInputCombatModes::MeleeOrMissile;
		Add(Result, TEXT("combat.attack_high"), NSLOCTEXT("MattekarInput", "AttackHigh", "Attack High"), EAcInputCategory::Combat, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::PageDown)).CombatModes = EAcInputCombatModes::MeleeOrMissile;
		Add(Result, TEXT("combat.power_decrease"), NSLOCTEXT("MattekarInput", "PowerDecrease", "Decrease Power"), EAcInputCategory::Combat, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::Insert)).CombatModes = EAcInputCombatModes::MeleeOrMissile;
		Add(Result, TEXT("combat.power_increase"), NSLOCTEXT("MattekarInput", "PowerIncrease", "Increase Power"), EAcInputCategory::Combat, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::PageUp)).CombatModes = EAcInputCombatModes::MeleeOrMissile;
		// #3698: retail's item shortcut slots 10 to 18; 14 to 18 have retail's Alt+5 to Alt+9, 10 to 13 no key.
		const FKey AltKeys[] = {EKeys::Five, EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine};
		for (int32 Number = 10; Number <= AcInputActionCatalog::ItemShortcutKeyCount; ++Number)
		{
			const int32 AltIndex = Number - 14;
			Add(Result, *FString::Printf(TEXT("item_shortcut.%d"), Number),
				FText::Format(NSLOCTEXT("MattekarInput", "ItemShortcutSlot", "Item Shortcut {0}"),
					FText::AsNumber(Number)), EAcInputCategory::ItemShortcuts, EAcInputContext::Gameplay, EAcInputValueType::Digital,
				AltIndex >= 0 ? Chord(AltKeys[AltIndex], false, false, true) : FAcInputChord());
		}
		// #3698: retail's own keymap actions, run by the client's handler (v154; re/offsets/retail-input-actions.md),
		// so each does exactly what retail's does. Modern keys only where one is free; retail's punctuation keys
		// are, and keep their retail meaning.
		using AcRetailInputMap::MovementCommands;
		using AcRetailInputMap::ItemSelectionCommands;
		using AcRetailInputMap::UiCommands;
		AddRetail(Result, TEXT("item_shortcut.create"), NSLOCTEXT("MattekarInput", "CreateItemShortcut", "Create Item Shortcut"), EAcInputCategory::ItemShortcuts, 0x1000010Du, AcRetailInputMap::QuickslotCommands);
		AddRetail(Result, TEXT("move.autorun"), NSLOCTEXT("MattekarInput", "Autorun", "Autorun"), EAcInputCategory::Movement, 0x30u, MovementCommands, Chord(EKeys::NumLock));
		AddRetail(Result, TEXT("move.stop"), NSLOCTEXT("MattekarInput", "Stop", "Stop"), EAcInputCategory::Movement, 0x2Bu, MovementCommands);
		AddRetail(Result, TEXT("selected.use"), NSLOCTEXT("MattekarInput", "UseSelected", "Use Selected"), EAcInputCategory::Interaction, 0x10000025u, UiCommands, Chord(EKeys::R));
		AddRetail(Result, TEXT("selected.examine"), NSLOCTEXT("MattekarInput", "ExamineSelected", "Examine Selected"), EAcInputCategory::Interaction, 0x1000002Bu, UiCommands, Chord(EKeys::T));
		AddRetail(Result, TEXT("selected.pick_up"), NSLOCTEXT("MattekarInput", "PickUpSelected", "Pick Up Selected"), EAcInputCategory::Interaction, 0x1000002Cu, ItemSelectionCommands);
		Add(Result, TEXT("selected.split_stack"), NSLOCTEXT("MattekarInput", "SplitSelectedStack", "Edit Selected Stack Split"), EAcInputCategory::Interaction, EAcInputContext::Gameplay, EAcInputValueType::Digital);
		AddRetail(Result, TEXT("select.previous_selection"), NSLOCTEXT("MattekarInput", "PreviousSelection", "Previous Selection"), EAcInputCategory::Selection, 0x1000002Eu, ItemSelectionCommands);
		AddRetail(Result, TEXT("select.closest_monster"), NSLOCTEXT("MattekarInput", "ClosestMonster", "Closest Monster"), EAcInputCategory::Selection, 0x10000035u, ItemSelectionCommands, Chord(EKeys::Apostrophe));
		AddRetail(Result, TEXT("select.previous_monster"), NSLOCTEXT("MattekarInput", "PreviousMonster", "Previous Monster"), EAcInputCategory::Selection, 0x10000036u, ItemSelectionCommands, Chord(EKeys::Tab, true));
		AddRetail(Result, TEXT("select.next_monster"), NSLOCTEXT("MattekarInput", "NextMonster", "Next Monster"), EAcInputCategory::Selection, 0x10000037u, ItemSelectionCommands, Chord(EKeys::Tab), Chord(EKeys::Semicolon));
		AddRetail(Result, TEXT("select.last_attacker"), NSLOCTEXT("MattekarInput", "LastAttacker", "Last Attacker"), EAcInputCategory::Selection, 0x10000038u, ItemSelectionCommands, Chord(EKeys::Home));
		AddRetail(Result, TEXT("select.closest_player"), NSLOCTEXT("MattekarInput", "ClosestPlayer", "Closest Player"), EAcInputCategory::Selection, 0x10000039u, ItemSelectionCommands);
		AddRetail(Result, TEXT("select.previous_player"), NSLOCTEXT("MattekarInput", "PreviousPlayer", "Previous Player"), EAcInputCategory::Selection, 0x1000003Au, ItemSelectionCommands, Chord(EKeys::Comma));
		AddRetail(Result, TEXT("select.next_player"), NSLOCTEXT("MattekarInput", "NextPlayer", "Next Player"), EAcInputCategory::Selection, 0x1000003Bu, ItemSelectionCommands, Chord(EKeys::Period));
		AddRetail(Result, TEXT("select.previous_fellow"), NSLOCTEXT("MattekarInput", "PreviousFellow", "Previous Fellow"), EAcInputCategory::Selection, 0x1000003Cu, ItemSelectionCommands, Chord(EKeys::N));
		AddRetail(Result, TEXT("select.next_fellow"), NSLOCTEXT("MattekarInput", "NextFellow", "Next Fellow"), EAcInputCategory::Selection, 0x1000003Du, ItemSelectionCommands);
		AddRetail(Result, TEXT("select.closest_item"), NSLOCTEXT("MattekarInput", "ClosestItem", "Closest Item"), EAcInputCategory::Selection, 0x10000032u, ItemSelectionCommands, Chord(EKeys::Backslash));
		AddRetail(Result, TEXT("select.previous_item"), NSLOCTEXT("MattekarInput", "PreviousItem", "Previous Item"), EAcInputCategory::Selection, 0x10000033u, ItemSelectionCommands, Chord(EKeys::LeftBracket));
		AddRetail(Result, TEXT("select.next_item"), NSLOCTEXT("MattekarInput", "NextItem", "Next Item"), EAcInputCategory::Selection, 0x10000034u, ItemSelectionCommands, Chord(EKeys::RightBracket));
		AddRetail(Result, TEXT("select.closest_compass"), NSLOCTEXT("MattekarInput", "ClosestCompassItem", "Closest Compass Item"), EAcInputCategory::Selection, 0x1000002Fu, ItemSelectionCommands, Chord(EKeys::BackSpace));
		AddRetail(Result, TEXT("select.previous_compass"), NSLOCTEXT("MattekarInput", "PreviousCompassItem", "Previous Compass Item"), EAcInputCategory::Selection, 0x10000030u, ItemSelectionCommands, Chord(EKeys::Hyphen));
		AddRetail(Result, TEXT("select.next_compass"), NSLOCTEXT("MattekarInput", "NextCompassItem", "Next Compass Item"), EAcInputCategory::Selection, 0x10000031u, ItemSelectionCommands, Chord(EKeys::Equals));
		// #8489: retail's four unopened-corpse actions (no factory default keys in client_portal.dat).
		AddRetail(Result, TEXT("select.closest_unopened_corpse"), NSLOCTEXT("MattekarInput", "SelectClosestUnopenedCorpse", "Select Closest Unopened Corpse"), EAcInputCategory::Selection, 0x10000121u, ItemSelectionCommands);
		AddRetail(Result, TEXT("select.next_unopened_corpse"), NSLOCTEXT("MattekarInput", "SelectNextUnopenedCorpse", "Select Next Unopened Corpse"), EAcInputCategory::Selection, 0x10000122u, ItemSelectionCommands);
		AddRetail(Result, TEXT("select.use_closest_unopened_corpse"), NSLOCTEXT("MattekarInput", "UseClosestUnopenedCorpse", "Use Closest Unopened Corpse"), EAcInputCategory::Selection, 0x1000003Eu, ItemSelectionCommands);
		AddRetail(Result, TEXT("select.use_next_unopened_corpse"), NSLOCTEXT("MattekarInput", "UseNextUnopenedCorpse", "Use Next Unopened Corpse"), EAcInputCategory::Selection, 0x1000003Fu, ItemSelectionCommands);
		// #3698: retail's emote and posture keys (sitting is combat.sit), on their retail keys where Modern left them free.
		using AcRetailInputMap::Emotes;
		AddRetail(Result, TEXT("emote.cheer"), NSLOCTEXT("MattekarInput", "EmoteCheer", "Cheer"), EAcInputCategory::Emotes, 0x100000A2u, Emotes);
		AddRetail(Result, TEXT("emote.cry"), NSLOCTEXT("MattekarInput", "EmoteCry", "Cry"), EAcInputCategory::Emotes, 0x100000A7u, Emotes, Chord(EKeys::U));
		AddRetail(Result, TEXT("emote.laugh"), NSLOCTEXT("MattekarInput", "EmoteLaugh", "Laugh"), EAcInputCategory::Emotes, 0x100000B2u, Emotes, Chord(EKeys::I));
		AddRetail(Result, TEXT("emote.point"), NSLOCTEXT("MattekarInput", "EmotePoint", "Point"), EAcInputCategory::Emotes, 0x100000BEu, Emotes);
		AddRetail(Result, TEXT("emote.wave"), NSLOCTEXT("MattekarInput", "EmoteWave", "Wave"), EAcInputCategory::Emotes, 0x100000E5u, Emotes, Chord(EKeys::J));
		AddRetail(Result, TEXT("posture.ready"), NSLOCTEXT("MattekarInput", "PostureReady", "Stand Ready"), EAcInputCategory::Movement, 0x10000094u, MovementCommands, Chord(EKeys::Y));
		AddRetail(Result, TEXT("posture.crouch"), NSLOCTEXT("MattekarInput", "PostureCrouch", "Crouch"), EAcInputCategory::Movement, 0x10000095u, MovementCommands, Chord(EKeys::H));
		AddRetail(Result, TEXT("posture.sleep"), NSLOCTEXT("MattekarInput", "PostureSleep", "Sleep"), EAcInputCategory::Movement, 0x10000097u, MovementCommands);
		// #3698: retail's F-key panels as Mattekar's windows (a tab's key opens its window there, or closes it when it
		// shows that tab), its screenshot key, and its keyboard camera, all on retail's keys.
		Add(Result, TEXT("ui.allegiance"), NSLOCTEXT("MattekarInput", "Allegiance", "Allegiance"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital, Chord(EKeys::F3));
		Add(Result, TEXT("ui.fellowship"), NSLOCTEXT("MattekarInput", "Fellowship", "Fellowship"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital, Chord(EKeys::F4));
		Add(Result, TEXT("ui.attributes"), NSLOCTEXT("MattekarInput", "Attributes", "Attributes"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital, Chord(EKeys::F8));
		Add(Result, TEXT("ui.skills"), NSLOCTEXT("MattekarInput", "Skills", "Skills"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital, Chord(EKeys::F9));
		Add(Result, TEXT("ui.options"), NSLOCTEXT("MattekarInput", "Options", "Settings"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital, Chord(EKeys::F11));
		Add(Result, TEXT("ui.screenshot"), NSLOCTEXT("MattekarInput", "Screenshot", "Screenshot"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital, Chord(EKeys::Multiply));
		// #6065: a bug report's screenshot and game state in one folder. Ctrl+Shift+F12 is free in Modern, Classic and
		// retail's keymap (Ctrl+F12 alone stops PIE in the editor).
		Add(Result, TEXT("ui.bug_snapshot"), NSLOCTEXT("MattekarInput", "BugSnapshot", "Bug Snapshot"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital, Chord(EKeys::F12, true, true));
		Add(Result, TEXT("camera.rotate_left"), NSLOCTEXT("MattekarInput", "CameraRotateLeft", "Rotate Camera Left"), EAcInputCategory::Camera, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::NumPadFour));
		Add(Result, TEXT("camera.rotate_right"), NSLOCTEXT("MattekarInput", "CameraRotateRight", "Rotate Camera Right"), EAcInputCategory::Camera, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::NumPadSix));
		Add(Result, TEXT("camera.rotate_up"), NSLOCTEXT("MattekarInput", "CameraRotateUp", "Rotate Camera Up"), EAcInputCategory::Camera, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::NumPadEight));
		Add(Result, TEXT("camera.rotate_down"), NSLOCTEXT("MattekarInput", "CameraRotateDown", "Rotate Camera Down"), EAcInputCategory::Camera, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::NumPadTwo));
		Add(Result, TEXT("camera.move_toward"), NSLOCTEXT("MattekarInput", "CameraMoveToward", "Move Camera In"), EAcInputCategory::Camera, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::Subtract));
		Add(Result, TEXT("camera.move_away"), NSLOCTEXT("MattekarInput", "CameraMoveAway", "Move Camera Out"), EAcInputCategory::Camera, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::Add));
		Add(Result, TEXT("camera.view_default"), NSLOCTEXT("MattekarInput", "CameraViewDefault", "Default Camera View"), EAcInputCategory::Camera, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::NumPadZero));
		Add(Result, TEXT("camera.look_down"), NSLOCTEXT("MattekarInput", "CameraLookDown", "Look Down"), EAcInputCategory::Camera, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::NumPadFive));
		// #3713: retail's first-person and map views, on its keys.
		Add(Result, TEXT("camera.first_person"), NSLOCTEXT("MattekarInput", "CameraFirstPerson", "First Person View"), EAcInputCategory::Camera, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(EKeys::Decimal));
		Add(Result, TEXT("camera.map_view"), NSLOCTEXT("MattekarInput", "CameraMapView", "Map View"), EAcInputCategory::Camera, EAcInputContext::Gameplay, EAcInputValueType::Digital, Chord(AcInputKeys::NumPadEnter));
		// #5942: retail's ToggleSpellComponentsPanel, the spellbook's Components tab (re/wire/ui-spellbook.md, "The F5
		// and F6 keys"). Unbound by default; Original View's retail keys bind it.
		Add(Result, TEXT("ui.spell_components"), NSLOCTEXT("MattekarInput", "SpellComponents", "Spell Components"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital);
		// #5943: retail's CameraActivateAlternateMode, a hold: while it is down the arrow keys turn and tilt the camera
		// instead of what they are bound to (re/wire/original-view-camera.md, "The alternate camera keys"). Unbound by
		// default; Original View's retail keys bind it.
		Add(Result, TEXT("camera.alternate_mode"), NSLOCTEXT("MattekarInput", "CameraAlternateMode", "Arrow Keys Turn Camera (Hold)"), EAcInputCategory::Camera, EAcInputContext::Gameplay, EAcInputValueType::Digital);
		Add(Result, TEXT("ui.chat_entry_toggle"), NSLOCTEXT("MattekarInput", "ChatEntryToggle", "Toggle Chat Entry"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital);
		// #8565: hides and shows the Chat window, saved as Edit HUD's "Show on the HUD" (UAcChatDomain). Unbound by
		// default in every preset.
		Add(Result, TEXT("ui.chat_window_toggle"), NSLOCTEXT("MattekarInput", "ChatWindowToggle", "Toggle Chat Window"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital);
		for (int32 Index = 1; Index <= 4; ++Index)
		{
			Add(Result, *FString::Printf(TEXT("ui.floating_chat.%d"), Index),
				FText::Format(NSLOCTEXT("MattekarInput", "FloatingChatToggle", "Toggle Chat Window {0}"), FText::AsNumber(Index)),
				EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital);
		}
		// #8743: opens and closes Find Target (find_target.md). Unbound by default in every preset: Ctrl+F, the spec's key,
		// is ui.window_search's.
		Add(Result, TEXT("ui.find_target"), NSLOCTEXT("MattekarInput", "FindTarget", "Find Target"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital);
		// #8743: turns the Remote Arrow on or off, as the Compass's menu and ACUI's ring gem do (UAcRadarDomain). Unbound by
		// default in every preset.
		Add(Result, TEXT("ui.remote_arrow_toggle"), NSLOCTEXT("MattekarInput", "RemoteArrowToggle", "Toggle Remote Arrow"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital);
		// #8413: hides and shows Settings > Accessibility's terrain highlights for the session (UAcTerrainHighlightDomain).
		// Unbound by default in every preset.
		Add(Result, TEXT("view.terrain_highlights"), NSLOCTEXT("MattekarInput", "TerrainHighlightsToggle", "Toggle Terrain Highlights"), EAcInputCategory::Interface, EAcInputContext::Gameplay, EAcInputValueType::Digital);
		// #8569 (review C9-3): "/" and "@" open the chat entry typed with their character. Bound by default to the key
		// that types it on the player's keyboard layout (US Shift+2 for "@", German AltGr+Q), in every preset; a
		// player may unbind them (the key then reaches the game) or bind another key (UAcChatDomain::HandleStartKeyDown).
		Add(Result, *AcInputActionCatalog::ChatStartSlashAction.ToString(), NSLOCTEXT("MattekarInput", "ChatStartSlash", "Start Chat Command (/)"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital, Chord(AcInputKeys::TypedSlash));
		Add(Result, *AcInputActionCatalog::ChatStartAtAction.ToString(), NSLOCTEXT("MattekarInput", "ChatStartAt", "Start Chat Tell (@)"), EAcInputCategory::Interface, EAcInputContext::Ui, EAcInputValueType::Digital, Chord(AcInputKeys::TypedAt));
		// #9506: gamepad play. Their pad buttons are AcGamepad::DefaultButtons, laid over the player's set at run time
		// and never saved, so none is a default here.
		const auto AddGamepadPlay = [&Result](const TCHAR* Id, const FText& Label, EAcInputCategory Category,
			EAcInputValueType Type = EAcInputValueType::Digital) -> FAcInputActionDefinition&
		{
			FAcInputActionDefinition& Definition = Add(Result, Id, Label, Category, EAcInputContext::Gameplay, Type);
			Definition.bGamepadPlay = true;
			return Definition;
		};
		AddGamepadPlay(TEXT("gamepad.move"), NSLOCTEXT("MattekarInput", "GamepadMove", "Move (Stick)"), EAcInputCategory::Movement, EAcInputValueType::Axis2D);
		AddGamepadPlay(TEXT("gamepad.look"), NSLOCTEXT("MattekarInput", "GamepadLook", "Look Around (Stick)"), EAcInputCategory::Camera, EAcInputValueType::Axis2D);
		AddGamepadPlay(TEXT("gamepad.use"), NSLOCTEXT("MattekarInput", "GamepadUse", "Use Target or What Is in Front"), EAcInputCategory::Interaction);
		AddGamepadPlay(TEXT("gamepad.cancel"), NSLOCTEXT("MattekarInput", "GamepadCancel", "Close Window or Clear Target"), EAcInputCategory::Interaction);
		AddGamepadPlay(TEXT("gamepad.target_nearest"), NSLOCTEXT("MattekarInput", "GamepadTargetNearest", "Nearest Target (by Stance)"), EAcInputCategory::Selection);
		AddGamepadPlay(TEXT("gamepad.target_previous"), NSLOCTEXT("MattekarInput", "GamepadTargetPrevious", "Previous Target (by Stance)"), EAcInputCategory::Selection);
		AddGamepadPlay(TEXT("gamepad.target_next"), NSLOCTEXT("MattekarInput", "GamepadTargetNext", "Next Target (by Stance)"), EAcInputCategory::Selection);
		AddGamepadPlay(TEXT("gamepad.cross_left"), NSLOCTEXT("MattekarInput", "GamepadCrossLeft", "Left Shortcuts (Hold)"), EAcInputCategory::Interaction);
		AddGamepadPlay(TEXT("gamepad.cross_right"), NSLOCTEXT("MattekarInput", "GamepadCrossRight", "Right Shortcuts (Hold)"), EAcInputCategory::Interaction);
		AddGamepadPlay(TEXT("gamepad.spell_previous"), NSLOCTEXT("MattekarInput", "GamepadSpellPrevious", "Previous Spell"), EAcInputCategory::Magic).CombatModes = EAcInputCombatModes::Magic;
		AddGamepadPlay(TEXT("gamepad.spell_next"), NSLOCTEXT("MattekarInput", "GamepadSpellNext", "Next Spell"), EAcInputCategory::Magic).CombatModes = EAcInputCombatModes::Magic;
		AddGamepadPlay(TEXT("gamepad.spell_tabs"), NSLOCTEXT("MattekarInput", "GamepadSpellTabs", "Spell Tabs (Hold)"), EAcInputCategory::Magic).CombatModes = EAcInputCombatModes::Magic;
		AddGamepadPlay(TEXT("gamepad.cursor"), NSLOCTEXT("MattekarInput", "GamepadCursor", "Window Cursor On or Off"), EAcInputCategory::Interface);
		AddGamepadPlay(TEXT("gamepad.windows"), NSLOCTEXT("MattekarInput", "GamepadWindows", "Window Wheel (Hold)"), EAcInputCategory::Interface).bSharesButton = true;
		AddGamepadPlay(TEXT("camera.recenter"), NSLOCTEXT("MattekarInput", "CameraRecenter", "Lock On or Recenter Camera"), EAcInputCategory::Camera);
		return Result;
	}();
	return Catalog;
}

const FAcInputActionDefinition* AcInputActionCatalog::Find(FName ActionId)
{
	for (const FAcInputActionDefinition& Definition : Definitions())
	{
		if (Definition.Id == ActionId)
		{
			return &Definition;
		}
	}
	return nullptr;
}

bool AcInputActionCatalog::IsMapped(const FAcInputActionDefinition& Definition, bool bOriginalView)
{
	// #9506: Original View keeps retail's controls.
	return Definition.bEnhancedInput && (!Definition.bGamepadPlay || (AcGamepad::IsEnabled() && !bOriginalView)) &&
		(!Definition.bModAction || (AcUiThemeOverlays::AreModsEnabled() && !bOriginalView));
}

bool AcInputActionCatalog::IsListedInSettings(const FAcInputActionDefinition& Definition)
{
	return Definition.bRebindable && (!Definition.bGamepadPlay || AcGamepad::IsEnabled()) &&
		(!Definition.bModAction || AcUiThemeOverlays::AreModsEnabled());
}

bool AcInputActionCatalog::ContextsOverlap(EAcInputContext A, EAcInputContext B)
{
	if (A == EAcInputContext::Shell || B == EAcInputContext::Shell)
	{
		return A == B;
	}
	return true;
}

bool AcInputActionCatalog::IsReservedChord(const FAcInputChord& ChordValue,
	FName& OutActionId)
{
	OutActionId = NAME_None;
	for (const FAcInputActionDefinition& Definition : Definitions())
	{
		if (Definition.bRebindable)
		{
			continue;
		}
		for (const FAcInputDefaultBinding& DefaultBinding : Definition.Defaults)
		{
			if (DefaultBinding.Chord.Equals(ChordValue) ||
				(DefaultBinding.Chord.Key.IsMouseButton() &&
				 DefaultBinding.Chord.Key == ChordValue.Key))
			{
				OutActionId = Definition.Id;
				return true;
			}
		}
	}
	return false;
}

bool AcInputActionCatalog::MatchesReservedAction(FName ActionId, const FKey& Key,
	const FModifierKeysState& Modifiers)
{
	const FAcInputActionDefinition* Definition = Find(ActionId);
	if (Definition == nullptr || Definition->bRebindable)
	{
		return false;
	}
	for (const FAcInputDefaultBinding& DefaultBinding : Definition->Defaults)
	{
		if (DefaultBinding.Chord.Key == Key &&
			DefaultBinding.Chord.MatchesModifiers(Modifiers, false))
		{
			return true;
		}
	}
	return false;
}

bool AcInputActionCatalog::IsModifierKey(const FKey& Key)
{
	return Key == EKeys::LeftShift || Key == EKeys::RightShift ||
		Key == EKeys::LeftControl || Key == EKeys::RightControl ||
		Key == EKeys::LeftAlt || Key == EKeys::RightAlt ||
		Key == EKeys::LeftCommand || Key == EKeys::RightCommand;
}

bool AcInputActionCatalog::TryBuildCaptureChord(
	const FKeyEvent& Event, FAcInputChord& OutChord)
{
	OutChord = FAcInputChord();
	const FKey Key = Event.GetKey();
	if (!Key.IsValid() || IsModifierKey(Key))
	{
		return false;
	}
	OutChord.Key = Key;
	const FModifierKeysState& Modifiers = Event.GetModifierKeys();
	OutChord.bShift = Modifiers.IsShiftDown();
	OutChord.bControl = Modifiers.IsControlDown();
	OutChord.bAlt = Modifiers.IsAltDown();
	OutChord.bCommand = Modifiers.IsCommandDown();
	return true;
}

bool AcInputActionCatalog::IsBestModifierMatch(const FAcInputChord& Candidate,
	TConstArrayView<FAcInputChord> SameKeyChords,
	const FModifierKeysState& Modifiers)
{
	if (!Candidate.IsValid() ||
		!Candidate.MatchesModifiers(Modifiers, /*bAllowAdditionalModifiers=*/true))
	{
		return false;
	}
	int32 BestSpecificity = ModifierCount(Candidate);
	for (const FAcInputChord& Other : SameKeyChords)
	{
		if (Other.Key == Candidate.Key &&
			Other.MatchesModifiers(Modifiers, /*bAllowAdditionalModifiers=*/true))
		{
			BestSpecificity = FMath::Max(BestSpecificity, ModifierCount(Other));
		}
	}
	return ModifierCount(Candidate) == BestSpecificity;
}

bool AcInputActionCatalog::IsAuxiliaryMouseButton(const FKey& Key)
{
	return Key == EKeys::MiddleMouseButton ||
		Key == EKeys::ThumbMouseButton || Key == EKeys::ThumbMouseButton2;
}

bool AcInputActionCatalog::IsMouseLookButton(const FKey& Key)
{
	return Key == EKeys::RightMouseButton || IsAuxiliaryMouseButton(Key);
}

bool AcInputActionCatalog::IsChordAllowed(FName ActionId, const FAcInputChord& ChordValue)
{
	if (!ChordValue.IsValid())
	{
		return true;
	}
	// #8569: a typed character's key is its chat start action's alone, with no modifiers (the layout holds them).
	const FName TypedOwner = AcInputKeys::TypedCharacterAction(ChordValue.Key);
	if (!TypedOwner.IsNone())
	{
		return ActionId == TypedOwner && !ChordValue.bShift && !ChordValue.bControl && !ChordValue.bAlt &&
			!ChordValue.bCommand;
	}
	// #9506: a stick action takes a whole stick, and only a stick action does.
	const FAcInputActionDefinition* Definition = Find(ActionId);
	const bool bStickAction = Definition && Definition->ValueType == EAcInputValueType::Axis2D;
	if (bStickAction || AcGamepad::IsWholeStick(ChordValue.Key))
	{
		return bStickAction && AcGamepad::IsWholeStick(ChordValue.Key);
	}
	static const FName Look(TEXT("camera.look"));
	const bool bLookButton = IsMouseLookButton(ChordValue.Key);
	if (ActionId == Look)
	{
		return bLookButton && !ChordValue.bShift && !ChordValue.bControl && !ChordValue.bAlt && !ChordValue.bCommand;
	}
	return ChordValue.Key != EKeys::RightMouseButton;
}

bool AcInputActionCatalog::CombatModesConflict(EAcInputCombatModes A, EAcInputCombatModes B)
{
	if (A == EAcInputCombatModes::Any || B == EAcInputCombatModes::Any)
	{
		return A == B;
	}
	return EnumHasAnyFlags(A, B);
}

bool AcInputActionCatalog::RunsInCombatMode(EAcInputCombatModes Modes, EAcInputCombatModes Current)
{
	return Modes == EAcInputCombatModes::Any || EnumHasAnyFlags(Modes, Current);
}

EAcInputCombatModes AcInputActionCatalog::CombatModeFromRetail(uint32 RetailCombatMode)
{
	switch (RetailCombatMode)
	{
	case 2u:
		return EAcInputCombatModes::Melee;
	case 4u:
		return EAcInputCombatModes::Missile;
	case 8u:
		return EAcInputCombatModes::Magic;
	default:
		return EAcInputCombatModes::Peace;
	}
}

static bool MatchesInputCandidateModifiers(const AcInputActionCatalog::FAcInputKeyCandidate& Candidate,
	const FModifierKeysState& Modifiers)
{
	// Decal hotkeys are outside the Native resolver's list of more specific bindings.
	static const FName Options(TEXT("ui.options"));
	return Candidate.Chord.MatchesModifiers(Modifiers, Candidate.ActionId != Options || Candidate.Chord.Key.IsGamepadKey());
}

bool AcInputActionCatalog::WinsKeyPress(const FAcInputKeyCandidate& Candidate,
	TConstArrayView<FAcInputKeyCandidate> SameKey, const FModifierKeysState& Modifiers,
	EAcInputCombatModes Current)
{
	if (!RunsInCombatMode(Candidate.CombatModes, Current) || !MatchesInputCandidateModifiers(Candidate, Modifiers))
	{
		return false;
	}
	TArray<FAcInputChord, TInlineAllocator<8>> Running;
	for (const FAcInputKeyCandidate& Other : SameKey)
	{
		if (RunsInCombatMode(Other.CombatModes, Current) && MatchesInputCandidateModifiers(Other, Modifiers))
		{
			Running.Add(Other.Chord);
		}
	}
	if (!IsBestModifierMatch(Candidate.Chord, Running, Modifiers))
	{
		return false;
	}
	if (Candidate.CombatModes != EAcInputCombatModes::Any)
	{
		return true;
	}
	// A mode-independent binding gives way to a mode-specific one that is as good a match in this mode.
	for (const FAcInputKeyCandidate& Other : SameKey)
	{
		if (Other.CombatModes != EAcInputCombatModes::Any && RunsInCombatMode(Other.CombatModes, Current) &&
			Other.Chord.Key == Candidate.Chord.Key && ModifierCount(Other.Chord) == ModifierCount(Candidate.Chord) &&
			MatchesInputCandidateModifiers(Other, Modifiers))
		{
			return false;
		}
	}
	return true;
}

TArray<AcInputActionCatalog::FAcInputLayeredBinding> AcInputActionCatalog::FindLayeredBindings(
	const FAcInputBindingSet& Bindings, FName ActionId)
{
	TArray<FAcInputLayeredBinding> Layered;
	const FAcInputActionDefinition* Definition = Find(ActionId);
	if (Definition == nullptr || Definition->CombatModes != EAcInputCombatModes::Any)
	{
		return Layered;
	}
	for (const FAcInputBindingEntry& Entry : Bindings.Entries)
	{
		if (Entry.ActionId != ActionId || !Entry.Chord.IsValid())
		{
			continue;
		}
		for (const FAcInputBindingEntry& Other : Bindings.Entries)
		{
			const FAcInputActionDefinition* OtherDefinition = Find(Other.ActionId);
			if (OtherDefinition != nullptr && OtherDefinition->CombatModes != EAcInputCombatModes::Any &&
				Other.Chord.Equals(Entry.Chord) && ContextsOverlap(Definition->Context, OtherDefinition->Context))
			{
				FAcInputLayeredBinding Found;
				Found.Chord = Entry.Chord;
				Found.OverridingAction = Other.ActionId;
				Found.Modes = OtherDefinition->CombatModes;
				Layered.Add(Found);
			}
		}
	}
	return Layered;
}

TArray<int32>& AcInputActionCatalog::LivePresentationOrder()
{
	static TArray<int32> Order;
	return Order;
}

const TArray<int32>& AcInputActionCatalog::PresentationOrder()
{
	TArray<int32>& Order = LivePresentationOrder();
	if (Order.IsEmpty())
	{
		const TArray<FAcInputActionDefinition>& All = Definitions();
		for (int32 Index = 0; Index < All.Num(); ++Index)
		{
			Order.Add(Index);
		}
		Algo::StableSortBy(Order, [&All](int32 Index)
		{
			return static_cast<uint8>(All[Index].Category);
		});
	}
	return Order;
}

int32 AcInputActionCatalog::AttackHeightOfAction(FName ActionId)
{
	static const FName Low(TEXT("combat.attack_low"));
	static const FName Medium(TEXT("combat.attack_medium"));
	static const FName High(TEXT("combat.attack_high"));
	if (ActionId == Low)
	{
		return AC_ATK_HEIGHT_LOW;
	}
	if (ActionId == Medium)
	{
		return AC_ATK_HEIGHT_MEDIUM;
	}
	return ActionId == High ? AC_ATK_HEIGHT_HIGH : 0;
}

bool AcInputActionCatalog::ValidateCatalog(FString& OutError)
{
	OutError.Reset();
	TSet<FName> Ids;
	for (const FAcInputActionDefinition& Definition : Definitions())
	{
		const FString Id = Definition.Id.ToString();
		bool bAscii = true;
		for (TCHAR Character : Id)
		{
			bAscii = bAscii && Character >= 0 && Character <= 0x7f;
		}
		if (Definition.Id.IsNone() || !bAscii || Ids.Contains(Definition.Id))
		{
			OutError = FString::Printf(TEXT("invalid or duplicate action id: %s"), *Id);
			return false;
		}
		Ids.Add(Definition.Id);
	}
	return true;
}

const TCHAR* AcInputActionCatalog::DeviceName(EAcInputBindingDevice Device)
{
	return Device == EAcInputBindingDevice::Gamepad ? TEXT("Gamepad") : TEXT("KeyboardMouse");
}

const TCHAR* AcInputActionCatalog::SlotName(EAcInputBindingSlot Slot)
{
	return Slot == EAcInputBindingSlot::Secondary ? TEXT("Secondary") : TEXT("Primary");
}

FName AcInputActionCatalog::SpellBarSlotKeyId(int32 Tab, int32 Slot)
{
	static const TArray<FName> Ids = []()
	{
		TArray<FName> Made;
		for (int32 TabIndex = 0; TabIndex < SpellBarSlotKeyTabs; ++TabIndex)
		{
			for (int32 SlotIndex = 0; SlotIndex < SpellBarSlotKeysPerTab; ++SlotIndex)
			{
				Made.Add(FName(*FString::Printf(TEXT("spell_bar.%d.%d"), TabIndex + 1, SlotIndex + 1)));
			}
		}
		return Made;
	}();
	if (Tab < 0 || Tab >= SpellBarSlotKeyTabs || Slot < 0 || Slot >= SpellBarSlotKeysPerTab)
	{
		return NAME_None;
	}
	return Ids[Tab * SpellBarSlotKeysPerTab + Slot];
}

bool AcInputActionCatalog::ParseSpellBarSlotKey(FName ActionId, int32& OutTab, int32& OutSlot)
{
	OutTab = INDEX_NONE;
	OutSlot = INDEX_NONE;
	const FString Id = ActionId.ToString();
	const FString Prefix = TEXT("spell_bar.");
	FString TabPart;
	FString SlotPart;
	if (!Id.StartsWith(Prefix, ESearchCase::CaseSensitive) ||
		!Id.RightChop(Prefix.Len()).Split(TEXT("."), &TabPart, &SlotPart) ||
		!TabPart.IsNumeric() || !SlotPart.IsNumeric())
	{
		return false;
	}
	const int32 Tab = FCString::Atoi(*TabPart) - 1;
	const int32 Slot = FCString::Atoi(*SlotPart) - 1;
	if (SpellBarSlotKeyId(Tab, Slot) != ActionId)
	{
		return false;
	}
	OutTab = Tab;
	OutSlot = Slot;
	return true;
}
