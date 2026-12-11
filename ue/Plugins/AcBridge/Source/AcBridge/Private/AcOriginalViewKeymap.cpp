#include "AcOriginalViewKeymap.h"

#include "AcLegacyViewUtilities.h"
#include "MattekarPlayerSettings.h"
#include "Misc/ConfigCacheIni.h"

static constexpr TCHAR OriginalViewKeymapSection[] = TEXT("Mattekar.OriginalView.Keymap");
static constexpr TCHAR OriginalViewOverridesKey[] = TEXT("Overrides");

static int32 OriginalViewSlotIndex(EAcInputBindingSlot Slot)
{
	return Slot == EAcInputBindingSlot::Primary ? 0 : 1;
}

FAcOriginalViewKeymap::FAcOriginalViewKeymap()
{
	FAcInputBindingSet Defaults;
	Defaults.ResetToOriginalView(FAcInputBindingSet{});
	for (const FAcInputBindingEntry& Entry : Defaults.Entries)
	{
		if (Entry.Device == EAcInputBindingDevice::KeyboardMouse &&
			Entry.ActionId != AcLegacyViewPrivate::OriginalViewToggleAction)
		{
			Keys.FindOrAdd(Entry.ActionId)[OriginalViewSlotIndex(Entry.Slot)] = Entry.Chord;
		}
	}
	// Retail's factory strafe commands each have a third chord (re/wire/ui-keyboard.md).
	FAcInputChord Left;
	Left.Key = EKeys::Left;
	Left.bAlt = true;
	Keys.FindChecked(TEXT("move.strafe_left"))[2] = Left;
	FAcInputChord Right = Left;
	Right.Key = EKeys::Right;
	Keys.FindChecked(TEXT("move.strafe_right"))[2] = Right;
}

bool FAcOriginalViewKeymap::IsEditable(FName Action, int32 Slot)
{
	const FAcInputActionDefinition* Definition = AcInputActionCatalog::Find(Action);
	// Retail exposes one Mouse Look binding, in addition to its fixed right-button steering.
	return Definition && Definition->bRebindable && Definition->bEnhancedInput &&
		Definition->ValueType == EAcInputValueType::Digital &&
		Action != AcLegacyViewPrivate::OriginalViewToggleAction &&
		(Action != TEXT("camera.look") || Slot == 0);
}

const FAcInputChord* FAcOriginalViewKeymap::Find(FName Action, int32 Slot) const
{
	const FSlots* Slots = Keys.Find(Action);
	return Slots && Slot >= 0 && Slot < SlotCount ? &(*Slots)[Slot] : nullptr;
}

static bool IsOriginalViewChordAllowed(FName Action, const FAcInputChord& Chord)
{
	if (Chord.Key == EKeys::MouseScrollUp || Chord.Key == EKeys::MouseScrollDown)
	{
		return !Chord.bShift && !Chord.bControl && !Chord.bAlt && !Chord.bCommand &&
			Action == (Chord.Key == EKeys::MouseScrollUp ? TEXT("camera.move_toward") : TEXT("camera.move_away"));
	}
	FName Reserved;
	// Keep the Modern G shortcut available and leave F7 free for the exit fallback.
	return !Chord.Key.IsValid() ||
		(!Chord.Key.IsGamepadKey() && !Chord.Key.IsAnalog() &&
			(!Chord.Key.IsMouseButton() || AcInputActionCatalog::IsAuxiliaryMouseButton(Chord.Key)) &&
			Chord.Key != EKeys::G && Chord.Key != EKeys::F7 &&
			AcInputActionCatalog::IsChordAllowed(Action, Chord) &&
			!AcInputActionCatalog::IsReservedChord(Chord, Reserved));
}

FAcOriginalViewKeymap::EAssignment FAcOriginalViewKeymap::TryAssign(FName Action, int32 Slot,
	const FAcInputChord& Chord, bool bReplaceConflicts, FName& OutConflictAction)
{
	OutConflictAction = NAME_None;
	FSlots* Slots = Keys.Find(Action);
	if (!Slots || Slot < 0 || Slot >= SlotCount || !IsEditable(Action, Slot) ||
		!IsOriginalViewChordAllowed(Action, Chord))
	{
		return EAssignment::Invalid;
	}
	FAcInputChord& Target = (*Slots)[Slot];
	if (Chord.IsValid())
	{
		const FAcInputActionDefinition& Definition = *AcInputActionCatalog::Find(Action);
		for (TPair<FName, FSlots>& Entry : Keys)
		{
			const FAcInputActionDefinition* Existing = AcInputActionCatalog::Find(Entry.Key);
			if (!Existing || !AcInputActionCatalog::ContextsOverlap(Definition.Context, Existing->Context) ||
				!AcInputActionCatalog::CombatModesConflict(Definition.CombatModes, Existing->CombatModes))
			{
				continue;
			}
			for (FAcInputChord& ExistingChord : Entry.Value)
			{
				if (&ExistingChord == &Target || !ExistingChord.Equals(Chord))
				{
					continue;
				}
				if (!bReplaceConflicts)
				{
					OutConflictAction = Entry.Key;
					return EAssignment::Conflict;
				}
				ExistingChord = {};
			}
		}
	}
	Target = Chord.IsValid() ? Chord : FAcInputChord{};
	return EAssignment::Applied;
}

void FAcOriginalViewKeymap::ApplyMouseTurningPreset()
{
	// #7207: retail captures the wheel into each zoom command's first binding, as a keypress into slot 0 would
	// (re/wire/ui-options.md). Its list has no gaps, so its first entry is our first bound slot. The other chords
	// stay, and a command that already has its wheel direction is left alone.
	for (const bool bZoomIn : {true, false})
	{
		if (HasWheelZoomBinding(bZoomIn))
		{
			continue;
		}
		FSlots& Slots = Keys.FindChecked(bZoomIn ? TEXT("camera.move_toward") : TEXT("camera.move_away"));
		int32 Target = 0;
		while (Target < SlotCount - 1 && !Slots[Target].IsValid())
		{
			++Target;
		}
		Target = Slots[Target].IsValid() ? Target : 0;
		Slots[Target] = FAcInputChord{};
		Slots[Target].Key = bZoomIn ? EKeys::MouseScrollUp : EKeys::MouseScrollDown;
	}
}

bool FAcOriginalViewKeymap::HasWheelZoomBinding(bool bZoomIn) const
{
	const FSlots& Slots = Keys.FindChecked(bZoomIn ? TEXT("camera.move_toward") : TEXT("camera.move_away"));
	const FKey& WheelKey = bZoomIn ? EKeys::MouseScrollUp : EKeys::MouseScrollDown;
	return Slots[0].Key == WheelKey || Slots[1].Key == WheelKey || Slots[2].Key == WheelKey;
}

bool FAcOriginalViewKeymap::Equals(const FAcOriginalViewKeymap& Other) const
{
	for (const TPair<FName, FSlots>& Entry : Keys)
	{
		for (int32 Slot = 0; Slot < SlotCount; ++Slot)
		{
			const FAcInputChord* Chord = Other.Find(Entry.Key, Slot);
			if (!Chord || !Chord->Equals(Entry.Value[Slot]))
			{
				return false;
			}
		}
	}
	return true;
}

void FAcOriginalViewKeymap::ApplyKeyboard(FAcInputBindingSet& OutProjection) const
{
	for (FAcInputBindingEntry& Entry : OutProjection.Entries)
	{
		if (Entry.Device == EAcInputBindingDevice::KeyboardMouse)
		{
			if (const FAcInputChord* Chord = Find(Entry.ActionId, OriginalViewSlotIndex(Entry.Slot)))
			{
				Entry.Chord = *Chord;
			}
		}
	}
}

void FAcOriginalViewKeymap::ForEachThirdChord(TFunctionRef<void(FName, const FAcInputChord&)> Visit) const
{
	for (const TPair<FName, FSlots>& Entry : Keys)
	{
		const FAcInputChord& Chord = Entry.Value[2];
		if (Chord.IsValid())
		{
			Visit(Entry.Key, Chord);
		}
	}
}

void FAcOriginalViewKeymap::ApplySavedOverrides(const FString& Serialized)
{
	TArray<FString> Rows;
	Serialized.ParseIntoArray(Rows, TEXT(","), true);
	for (const FString& Row : Rows)
	{
		FString Name, Tail, SlotText, Encoded;
		int32 Slot = INDEX_NONE;
		FAcInputChord Chord;
		if (Row.Split(TEXT(":"), &Name, &Tail) && Tail.Split(TEXT(":"), &SlotText, &Encoded) &&
			LexTryParseString(Slot, *SlotText) && FAcInputChord::FromConfigString(Encoded, Chord))
		{
			FName Conflict;
			TryAssign(FName(*Name), Slot, Chord, true, Conflict);
		}
	}
}

FString FAcOriginalViewKeymap::SerializeOverrides() const
{
	const FAcOriginalViewKeymap Defaults;
	TArray<FString> Rows;
	for (const FAcInputActionDefinition& Definition : AcInputActionCatalog::Definitions())
	{
		for (int32 Slot = 0; Slot < SlotCount; ++Slot)
		{
			const FAcInputChord* Chord = Find(Definition.Id, Slot);
			const FAcInputChord* Default = Defaults.Find(Definition.Id, Slot);
			if (Chord && Default && !Chord->Equals(*Default))
			{
				Rows.Add(FString::Printf(TEXT("%s:%d:%s"), *Definition.Id.ToString(), Slot, *Chord->ToConfigString()));
			}
		}
	}
	return FString::Join(Rows, TEXT(","));
}

void FAcOriginalViewKeymap::Load()
{
	const FString& Filename = UMattekarPlayerSettings::GetUserConfigFilename();
	FString Serialized;
	if (GConfig && !Filename.IsEmpty() &&
		GConfig->GetString(OriginalViewKeymapSection, OriginalViewOverridesKey, Serialized, Filename))
	{
		ApplySavedOverrides(Serialized);
	}
}

bool FAcOriginalViewKeymap::Save(FString& OutError) const
{
	const FString& Filename = UMattekarPlayerSettings::GetUserConfigFilename();
	if (!GConfig || Filename.IsEmpty())
	{
		OutError = TEXT("The local Mattekar profile is unavailable.");
		return false;
	}
	FString Before;
	const bool bHadOverrides = GConfig->GetString(OriginalViewKeymapSection, OriginalViewOverridesKey, Before, Filename);
	const FString Serialized = SerializeOverrides();
	GConfig->SetString(OriginalViewKeymapSection, OriginalViewOverridesKey, *Serialized, Filename);
	if (UMattekarPlayerSettings::FlushUserConfig(OutError))
	{
		return true;
	}
	if (bHadOverrides)
	{
		GConfig->SetString(OriginalViewKeymapSection, OriginalViewOverridesKey, *Before, Filename);
	}
	else
	{
		GConfig->RemoveKey(OriginalViewKeymapSection, OriginalViewOverridesKey, Filename);
	}
	return false;
}
