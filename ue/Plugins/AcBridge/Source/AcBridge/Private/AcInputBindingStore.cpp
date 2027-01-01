#include "AcInputBindingStore.h"

#include "MattekarPlayerSettings.h"
#include "Misc/ConfigCacheIni.h"

static constexpr int32 CurrentBindingSchema = 8;
/** #7757: the first schema that saves named keybind profiles; every later one does too. */
static constexpr int32 NamedProfilesBindingSchema = 6;
/** The built-in Classic profile's place (FAcInputBindingProfiles: Modern, then Classic). */
static constexpr int32 ClassicProfileIndex = 1;

static FString ProfilePrefix(int32 Index)
{
	return FString::Printf(TEXT("Profile.%d."), Index);
}

bool FAcInputBindingStore::MigrateExamineKey(int32 FromSchema, FAcInputBindingSet& Bindings)
{
	// #10473: schema 8 gave Examine Selected its first Modern key, T. A profile saved before has both slots written as
	// None: it gets T where Examine still has no key and nothing the player bound conflicts. The built-in
	// Classic profile is never asked (LoadBindings): its keys are retail's, or what the player made of them.
	static const FName Examine(TEXT("selected.examine"));
	if (FromSchema >= 8 || Bindings.HasKeyboardBinding(Examine))
	{
		return false;
	}
	FAcInputChord ExamineChord;
	ExamineChord.Key = EKeys::T;
	FName ConflictAction;
	EAcInputBindingDevice ConflictDevice = EAcInputBindingDevice::KeyboardMouse;
	EAcInputBindingSlot ConflictSlot = EAcInputBindingSlot::Primary;
	return Bindings.TryAssign(Examine, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary, ExamineChord,
		ConflictAction, ConflictDevice, ConflictSlot);
}

bool FAcInputBindingStore::MigrateRightShiftGaitModifier(int32 FromSchema, FAcInputBindingSet& Bindings)
{
	// #8410: schema 7 gave the gait modifier RightShift as its second key. A profile saved before has that slot
	// written as None: it gets RightShift where the slot is still empty and nothing the player bound conflicts.
	if (FromSchema >= 7)
	{
		return false;
	}
	static const FName Run(TEXT("move.run"));
	const FAcInputChord* Secondary = Bindings.Find(Run, EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Secondary);
	if (Secondary == nullptr || Secondary->IsValid())
	{
		return false;
	}
	FAcInputChord RightShift;
	RightShift.Key = EKeys::RightShift;
	FName ConflictAction;
	EAcInputBindingDevice ConflictDevice = EAcInputBindingDevice::KeyboardMouse;
	EAcInputBindingSlot ConflictSlot = EAcInputBindingSlot::Primary;
	return Bindings.TryAssign(Run, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Secondary, RightShift,
		ConflictAction, ConflictDevice, ConflictSlot);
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

bool FAcInputBindingStore::Load(FAcInputBindingProfiles& OutProfiles, FString& OutWarning)
{
	OutWarning.Reset();
	Scope = AcLocalSettingsScope::ResolveAccountScope();
	bHasSavedBindings = false;
	const EAcInputPreset BasePreset = GetDefault<UMattekarPlayerSettings>()->GetDefaultKeybindPreset();
	if (!Scope.bWritable || GConfig == nullptr)
	{
		OutProfiles = FAcInputBindingProfiles(BasePreset);
		OutWarning = Scope.Diagnostic;
		return false;
	}
	const FString& Filename = UMattekarPlayerSettings::GetUserConfigFilename();
	if (Filename.IsEmpty())
	{
		OutProfiles = FAcInputBindingProfiles(BasePreset);
		OutWarning = TEXT("MattekarUser config branch unavailable; input defaults are active");
		return false;
	}
	bHasSavedBindings = GConfig->GetSection(*Scope.Section, false, Filename) != nullptr;
	if (!LoadSection(*GConfig, Scope.Section, Filename, BasePreset, OutProfiles, OutWarning))
	{
		Scope.bWritable = false;
		Scope.Diagnostic = OutWarning;
		return false;
	}
	return true;
}

bool FAcInputBindingStore::LoadSection(FConfigCacheIni& Config, const FString& Section,
	const FString& Filename, EAcInputPreset BasePreset, FAcInputBindingProfiles& OutProfiles, FString& OutWarning)
{
	OutWarning.Reset();
	OutProfiles = FAcInputBindingProfiles(BasePreset);
	if (Config.GetSection(*Section, false, Filename) == nullptr)
	{
		return true;
	}
	int32 SchemaVersion = 0;
	if (!Config.GetInt(*Section, TEXT("SchemaVersion"),
		SchemaVersion, Filename) ||
		SchemaVersion < 1 || SchemaVersion > CurrentBindingSchema)
	{
		OutWarning = TEXT("Unknown account binding schema; per-action defaults are active");
		return false;
	}
	if (SchemaVersion >= NamedProfilesBindingSchema)
	{
		return LoadNamedProfiles(Config, Section, Filename, SchemaVersion, OutProfiles, OutWarning);
	}

	// Legacy migrations use Modern as their baseline. The old format never stored the chosen preset.
	FAcInputBindingSet Legacy;
	Legacy.ResetToDefaults();
	LoadBindings(Config, Section, Filename, FString(), SchemaVersion, Legacy, OutWarning);
	OutProfiles.ActiveIndex = OutProfiles.Profiles.Add({TEXT("Saved bindings"), MoveTemp(Legacy)});
	return true;
}

bool FAcInputBindingStore::LoadNamedProfiles(FConfigCacheIni& Config, const FString& Section,
	const FString& Filename, int32 SchemaVersion, FAcInputBindingProfiles& OutProfiles, FString& OutWarning)
{
	FAcInputBindingProfiles Loaded = OutProfiles;
	int32 Count = 0;
	int32 Active = INDEX_NONE;
	const FString InvalidProfiles = TEXT("Saved keybind profiles could not be read; input defaults are active");
	if (!Config.GetInt(*Section, TEXT("ProfileCount"), Count, Filename) ||
		Count < Loaded.Num() || Count > FAcInputBindingProfiles::MaximumProfiles ||
		!Config.GetInt(*Section, TEXT("ActiveProfile"), Active, Filename) || Active < 0 || Active >= Count)
	{
		OutWarning = InvalidProfiles;
		return false;
	}
	const int32 BuiltInCount = Loaded.Num();
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const FString Prefix = ProfilePrefix(Index);
		FString Name;
		if (!Config.GetString(*Section, *(Prefix + TEXT("Name")), Name, Filename) ||
			!FAcInputBindingProfiles::IsUsableName(Name))
		{
			OutWarning = InvalidProfiles;
			return false;
		}
		if (Index < BuiltInCount ? !Name.Equals(Loaded.Profiles[Index].Name, ESearchCase::CaseSensitive) :
			Loaded.HasName(Name))
		{
			OutWarning = InvalidProfiles;
			return false;
		}
		if (Index >= BuiltInCount)
		{
			FAcInputBindingProfiles::FProfile& Profile = Loaded.Profiles.AddDefaulted_GetRef();
			Profile.Name = MoveTemp(Name);
			Profile.Bindings.ResetToDefaults();
		}
		LoadBindings(Config, Section, Filename, Prefix, SchemaVersion,
			Loaded.Profiles[Index].Bindings, OutWarning);
	}
	Loaded.Select(Active);
	OutProfiles = MoveTemp(Loaded);
	return true;
}

void FAcInputBindingStore::LoadBindings(FConfigCacheIni& Config, const FString& Section,
	const FString& Filename, const FString& Prefix, int32 SchemaVersion, FAcInputBindingSet& OutBindings,
	FString& OutWarning)
{
	// Only read catalog actions. StageSection drops keys for retired actions on the next save.
	for (FAcInputBindingEntry& Entry : OutBindings.Entries)
	{
		FString Encoded;
		if (!Config.GetString(*Section,
			*(Prefix + ConfigKey(Entry.ActionId, Entry.Device, Entry.Slot)), Encoded, Filename))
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
	MigrateRightShiftGaitModifier(SchemaVersion, OutBindings);
	if (Prefix != ProfilePrefix(ClassicProfileIndex))
	{
		MigrateExamineKey(SchemaVersion, OutBindings);
	}
	if (OutBindings.ValidateAndRepair())
	{
		OutWarning = TEXT("Some conflicting or malformed bindings were repaired safely");
	}
}

bool FAcInputBindingStore::StageForSave(
	const FAcInputBindingProfiles& Profiles, FString& OutError) const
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
	StageSection(*GConfig, Scope.Section, Filename, Profiles);
	return true;
}

namespace
{
	/** A saved key of a UI mod that is not installed now, and the profile it was saved in. */
	struct FKeptBinding
	{
		FString ProfileName;
		FString Key;
		FString Value;
	};
}

/**
 * #10577: the bindings saved for hotkeys the catalog does not have (the mod is away or needs a newer game), so a player
 * who puts the mod back finds their keys. Bounded, because nothing else ever removes one.
 */
static TArray<FKeptBinding> CollectAbsentModBindings(FConfigCacheIni& Config, const FString& Section,
	const FString& Filename)
{
	constexpr int32 MaximumKept = 512;
	TArray<FKeptBinding> Kept;
	const FConfigSection* Saved = Config.GetSection(*Section, false, Filename);
	if (!Saved)
	{
		return Kept;
	}
	const FString BindingPrefix = FString(TEXT("Binding.")) + AcInputActionCatalog::ModActionPrefix;
	for (const TPair<FName, FConfigValue>& Pair : *Saved)
	{
		const FString Key = Pair.Key.ToString();
		const int32 Start = Key.Find(BindingPrefix, ESearchCase::IgnoreCase);
		FString Action;
		FString Slot;
		FString Device;
		FAcInputChord Parsed;
		// <profile prefix>Binding.<action>.<device>.<slot>
		if (Start <= 0 || !Key.Mid(Start + 8).Split(TEXT("."), &Action, &Slot, ESearchCase::IgnoreCase, ESearchDir::FromEnd) ||
			!Action.Split(TEXT("."), &Action, &Device, ESearchCase::IgnoreCase, ESearchDir::FromEnd) ||
			AcInputActionCatalog::Find(FName(*Action)) ||
			!FAcInputChord::FromConfigString(Pair.Value.GetValue(), Parsed))
		{
			continue;
		}
		FString ProfileName;
		if (Kept.Num() < MaximumKept &&
			Config.GetString(*Section, *(Key.Left(Start) + TEXT("Name")), ProfileName, Filename))
		{
			Kept.Add({ProfileName, Key.Mid(Start), Pair.Value.GetValue()});
		}
	}
	return Kept;
}

void FAcInputBindingStore::StageSection(FConfigCacheIni& Config, const FString& Section,
	const FString& Filename, const FAcInputBindingProfiles& Profiles)
{
	const TArray<FKeptBinding> Kept = CollectAbsentModBindings(Config, Section, Filename);
	Config.EmptySection(*Section, Filename);
	Config.SetInt(*Section, TEXT("SchemaVersion"), CurrentBindingSchema, Filename);
	Config.SetInt(*Section, TEXT("ProfileCount"), Profiles.Num(), Filename);
	Config.SetInt(*Section, TEXT("ActiveProfile"), Profiles.GetActiveIndex(), Filename);
	for (int32 Index = 0; Index < Profiles.Num(); ++Index)
	{
		const FString Prefix = ProfilePrefix(Index);
		const FAcInputBindingProfiles::FProfile& Profile = Profiles.Profiles[Index];
		Config.SetString(*Section, *(Prefix + TEXT("Name")), *Profile.Name, Filename);
		StageBindings(Config, Section, Filename, Prefix, Profile.Bindings);
		for (const FKeptBinding& Binding : Kept)
		{
			if (Binding.ProfileName == Profile.Name)
			{
				Config.SetString(*Section, *(Prefix + Binding.Key), *Binding.Value, Filename);
			}
		}
	}
}

void FAcInputBindingStore::StageBindings(FConfigCacheIni& Config, const FString& Section,
	const FString& Filename, const FString& Prefix, const FAcInputBindingSet& Bindings)
{
	FAcInputBindingSet Validated = Bindings;
	Validated.ValidateAndRepair();
	for (const FAcInputBindingEntry& Entry : Validated.Entries)
	{
		Config.SetString(*Section,
			*(Prefix + ConfigKey(Entry.ActionId, Entry.Device, Entry.Slot)),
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
