#include "AcInputBindingStore.h"

#include "MattekarPlayerSettings.h"
#include "Misc/ConfigCacheIni.h"

namespace
{
	constexpr int32 CurrentBindingSchema = 5;
}

bool FAcInputBindingStore::MigrateOriginalViewToggleKey(int32 FromSchema, FAcInputBindingSet& Bindings)
{
	// #5940: schema 5 put the view toggle on F7 too (Modern's second key, Classic's first). An account saved before
	// has its empty slots written as None: the first of them gets F7 where nothing the player bound conflicts with it.
	if (FromSchema >= 5)
	{
		return false;
	}
	static const FName Toggle(TEXT("original_view.toggle"));
	FAcInputChord F7;
	F7.Key = EKeys::F7;
	for (const EAcInputBindingSlot Slot : {EAcInputBindingSlot::Primary, EAcInputBindingSlot::Secondary})
	{
		const FAcInputChord* Existing = Bindings.Find(Toggle, EAcInputBindingDevice::KeyboardMouse, Slot);
		if (Existing == nullptr || Existing->Equals(F7))
		{
			return false;
		}
		if (Existing->IsValid())
		{
			continue;
		}
		FName ConflictAction;
		EAcInputBindingDevice ConflictDevice = EAcInputBindingDevice::KeyboardMouse;
		EAcInputBindingSlot ConflictSlot = EAcInputBindingSlot::Primary;
		return Bindings.TryAssign(Toggle, EAcInputBindingDevice::KeyboardMouse, Slot, F7, ConflictAction,
			ConflictDevice, ConflictSlot);
	}
	return false;
}

bool FAcInputBindingStore::MigrateItemShortcutNumberKeys(int32 FromSchema, FAcInputBindingSet& Bindings)
{
	// #3698: schema 4 gave item_shortcut.1-9 retail's plain 1-9 as their second key (outside magic mode; the spell
	// bar's 1-9 layer over them in it). An account saved before has that slot written as None: it gets the key only
	// where the slot is still empty and nothing the player bound conflicts with it.
	if (FromSchema >= 4)
	{
		return false;
	}
	static const FKey NumberKeys[] = {EKeys::One, EKeys::Two, EKeys::Three,
		EKeys::Four, EKeys::Five, EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine};
	bool bChanged = false;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(NumberKeys); ++Index)
	{
		const FName ActionId(*FString::Printf(TEXT("item_shortcut.%d"), Index + 1));
		const FAcInputChord* Secondary = Bindings.Find(ActionId, EAcInputBindingDevice::KeyboardMouse,
			EAcInputBindingSlot::Secondary);
		if (Secondary == nullptr || Secondary->IsValid())
		{
			continue;
		}
		FAcInputChord NumberChord;
		NumberChord.Key = NumberKeys[Index];
		FName ConflictAction;
		EAcInputBindingDevice ConflictDevice = EAcInputBindingDevice::KeyboardMouse;
		EAcInputBindingSlot ConflictSlot = EAcInputBindingSlot::Primary;
		bChanged |= Bindings.TryAssign(ActionId, EAcInputBindingDevice::KeyboardMouse,
			EAcInputBindingSlot::Secondary, NumberChord, ConflictAction, ConflictDevice, ConflictSlot);
	}
	return bChanged;
}

bool FAcInputBindingStore::MigrateOldSocialDefault(int32 FromSchema, FAcInputBindingSet& Bindings,
	FString& OutWarning)
{
	// Social shipped on P (schema 1, before Magic existed), then J (schema 2); the MMO convention O
	// since schema 3. Only an unchanged old default moves: any other chord is the player's choice.
	const FKey OldDefault = FromSchema == 1 ? EKeys::P : FromSchema == 2 ? EKeys::J : FKey();
	FAcInputChord* Social = Bindings.FindMutable(TEXT("ui.social"), EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Primary);
	if (!OldDefault.IsValid() || Social == nullptr || Social->Key != OldDefault ||
		Social->bShift || Social->bControl || Social->bAlt || Social->bCommand)
	{
		return false;
	}
	FAcInputChord SocialChord;
	SocialChord.Key = EKeys::O;
	// The player already gave Social O as its second key: it becomes the first, once.
	FAcInputChord* SocialSecondary = Bindings.FindMutable(TEXT("ui.social"),
		EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Secondary);
	if (SocialSecondary != nullptr && SocialSecondary->Equals(SocialChord))
	{
		*SocialSecondary = FAcInputChord{};
	}
	// A player's own binding on O is kept, and Social is left visibly unbound instead of displacing it.
	const bool bOAlreadyUsed = Bindings.Entries.ContainsByPredicate(
		[&SocialChord](const FAcInputBindingEntry& Entry)
		{
			return Entry.ActionId != TEXT("ui.social") &&
				Entry.Device == EAcInputBindingDevice::KeyboardMouse &&
				Entry.Chord.Equals(SocialChord);
		});
	*Social = bOAlreadyUsed ? FAcInputChord{} : SocialChord;
	if (FromSchema == 1)
	{
		OutWarning = bOAlreadyUsed
			? TEXT("Spellbook is now P; Social needs a new binding because O is already assigned")
			: TEXT("Input defaults updated: Spellbook is now P and Social is O");
	}
	else
	{
		OutWarning = bOAlreadyUsed
			? TEXT("Social needs a new binding because O is already assigned")
			: TEXT("Input defaults updated: Social is now O");
	}
	return true;
}

FString FAcInputBindingStore::ConfigKey(FName ActionId,
	EAcInputBindingDevice Device, EAcInputBindingSlot Slot)
{
	return FString::Printf(TEXT("Binding.%s.%s.%s"), *ActionId.ToString(),
		AcInputActionCatalog::DeviceName(Device), AcInputActionCatalog::SlotName(Slot));
}

bool FAcInputBindingStore::Load(FAcInputBindingSet& OutBindings, FString& OutWarning)
{
	OutWarning.Reset();
	Scope = AcLocalSettingsScope::ResolveAccountScope();
	bHasSavedBindings = false;
	const EAcInputPreset BasePreset = GetDefault<UMattekarPlayerSettings>()->GetDefaultKeybindPreset();
	OutBindings.ResetToPreset(BasePreset);
	if (!Scope.bWritable || GConfig == nullptr)
	{
		OutWarning = Scope.Diagnostic;
		return false;
	}
	const FString& Filename = UMattekarPlayerSettings::GetUserConfigFilename();
	if (Filename.IsEmpty())
	{
		OutWarning = TEXT("MattekarUser config branch unavailable; input defaults are active");
		return false;
	}
	bHasSavedBindings = GConfig->GetSection(*Scope.Section, false, Filename) != nullptr;
	return LoadSection(*GConfig, Scope.Section, Filename, BasePreset, OutBindings, OutWarning);
}

bool FAcInputBindingStore::LoadSection(FConfigCacheIni& Config, const FString& Section,
	const FString& Filename, EAcInputPreset BasePreset, FAcInputBindingSet& OutBindings, FString& OutWarning)
{
	// Only the catalog's actions are read: a saved binding for an action the catalog no longer has
	// (P3-26 retired map.*) is ignored here, and StageSection's EmptySection drops it on the next save.
	// #3699: only an account with nothing saved starts from the machine's preset. A saved profile loads over Modern,
	// the baseline its schema migrations were written against (a Classic key must not read as the player's own).
	if (Config.GetSection(*Section, false, Filename) == nullptr)
	{
		OutBindings.ResetToPreset(BasePreset);
		return true;
	}
	OutBindings.ResetToDefaults();
	int32 SchemaVersion = 0;
	if (!Config.GetInt(*Section, TEXT("SchemaVersion"),
		SchemaVersion, Filename) ||
		SchemaVersion < 1 || SchemaVersion > CurrentBindingSchema)
	{
		OutWarning = TEXT("Unknown account binding schema; per-action defaults are active");
		return false;
	}
	for (FAcInputBindingEntry& Entry : OutBindings.Entries)
	{
		FString Encoded;
		if (!Config.GetString(*Section,
			*ConfigKey(Entry.ActionId, Entry.Device, Entry.Slot), Encoded, Filename))
		{
			continue;
		}
		FAcInputChord Parsed;
		if (!FAcInputChord::FromConfigString(Encoded, Parsed) ||
			(Parsed.IsValid() && Parsed.IsGamepad() !=
				(Entry.Device == EAcInputBindingDevice::Gamepad)))
		{
			OutWarning = TEXT("Some invalid bindings were replaced by per-action defaults");
			continue;
		}
		Entry.Chord = Parsed;
	}
	// After every persisted chord has loaded, so a player's own binding on O is seen and kept.
	MigrateOldSocialDefault(SchemaVersion, OutBindings, OutWarning);
	MigrateItemShortcutNumberKeys(SchemaVersion, OutBindings);
	MigrateOriginalViewToggleKey(SchemaVersion, OutBindings);
	if (OutBindings.ValidateAndRepair())
	{
		OutWarning = TEXT("Some conflicting or malformed bindings were repaired safely");
	}
	return true;
}

bool FAcInputBindingStore::StageForSave(
	const FAcInputBindingSet& Bindings, FString& OutError) const
{
	OutError.Reset();
	if (!Scope.bWritable || Scope.Section.IsEmpty() || GConfig == nullptr)
	{
		OutError = Scope.Diagnostic.IsEmpty()
			? TEXT("account binding scope is unavailable") : Scope.Diagnostic;
		return false;
	}
	const FString& Filename = UMattekarPlayerSettings::GetUserConfigFilename();
	if (Filename.IsEmpty())
	{
		OutError = TEXT("MattekarUser config branch is unavailable");
		return false;
	}
	StageSection(*GConfig, Scope.Section, Filename, Bindings);
	return true;
}

void FAcInputBindingStore::StageSection(FConfigCacheIni& Config, const FString& Section,
	const FString& Filename, const FAcInputBindingSet& Bindings)
{
	FAcInputBindingSet Validated = Bindings;
	Validated.ValidateAndRepair();
	Config.EmptySection(*Section, Filename);
	Config.SetInt(*Section, TEXT("SchemaVersion"), CurrentBindingSchema, Filename);
	for (const FAcInputBindingEntry& Entry : Validated.Entries)
	{
		Config.SetString(*Section,
			*ConfigKey(Entry.ActionId, Entry.Device, Entry.Slot),
			*Entry.Chord.ToConfigString(), Filename);
	}
}

FString FAcInputBindingStore::DescribeResolvedBindings(
	const FAcInputBindingSet& Bindings) const
{
	TArray<FString> Lines;
	Lines.Add(FString::Printf(TEXT("scope=%s"), *Scope.Diagnostic));
	for (const FAcInputActionDefinition& Definition : AcInputActionCatalog::Definitions())
	{
		TArray<FString> Slots;
		if (!Definition.bRebindable)
		{
			for (const FAcInputDefaultBinding& DefaultBinding : Definition.Defaults)
			{
				Slots.Add(DefaultBinding.Chord.ToDisplayString());
			}
		}
		else
		{
			for (EAcInputBindingDevice Device : {
				EAcInputBindingDevice::KeyboardMouse, EAcInputBindingDevice::Gamepad})
			{
				for (EAcInputBindingSlot Slot : {
					EAcInputBindingSlot::Primary, EAcInputBindingSlot::Secondary})
				{
					if (const FAcInputChord* ChordValue = Bindings.Find(
						Definition.Id, Device, Slot); ChordValue != nullptr && ChordValue->IsValid())
					{
						Slots.Add(FString::Printf(TEXT("%s.%s=%s"),
							AcInputActionCatalog::DeviceName(Device),
							AcInputActionCatalog::SlotName(Slot),
							*ChordValue->ToDisplayString()));
					}
				}
			}
		}
		Lines.Add(FString::Printf(TEXT("%s: %s"), *Definition.Id.ToString(),
			Slots.Num() > 0 ? *FString::Join(Slots, TEXT(", ")) : TEXT("None")));
	}
	return FString::Join(Lines, TEXT("\n"));
}
