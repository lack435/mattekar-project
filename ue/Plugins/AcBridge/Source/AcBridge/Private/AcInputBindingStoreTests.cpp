#include "AcInputBindingStore.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcSettingsModel.h"
#include "AcUiModTestActions.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"

/** The store's section-level load and save, against a config cache the test owns. */
struct FAcInputBindingStoreTestAccess
{
	static bool Load(FConfigCacheIni& Config, const FString& Section, const FString& Filename,
		FAcInputBindingSet& OutBindings, FString& OutWarning)
	{
		return LoadFromPreset(Config, Section, Filename, EAcInputPreset::Modern, OutBindings, OutWarning);
	}

	static bool LoadFromPreset(FConfigCacheIni& Config, const FString& Section, const FString& Filename,
		EAcInputPreset BasePreset, FAcInputBindingSet& OutBindings, FString& OutWarning)
	{
		FAcInputBindingProfiles Profiles;
		const bool bLoaded = LoadProfiles(Config, Section, Filename, BasePreset, Profiles, OutWarning);
		OutBindings = Profiles.GetActive();
		return bLoaded;
	}

	static bool LoadProfiles(FConfigCacheIni& Config, const FString& Section, const FString& Filename,
		EAcInputPreset BasePreset, FAcInputBindingProfiles& OutProfiles, FString& OutWarning)
	{
		return FAcInputBindingStore::LoadSection(Config, Section, Filename, BasePreset, OutProfiles, OutWarning);
	}

	static void Stage(FConfigCacheIni& Config, const FString& Section, const FString& Filename,
		const FAcInputBindingSet& Bindings)
	{
		FAcInputBindingProfiles Profiles(EAcInputPreset::Modern);
		Profiles.EditActive() = Bindings;
		StageProfiles(Config, Section, Filename, Profiles);
	}

	static void StageProfiles(FConfigCacheIni& Config, const FString& Section, const FString& Filename,
		const FAcInputBindingProfiles& Profiles)
	{
		FAcInputBindingStore::StageSection(Config, Section, Filename, Profiles);
	}

	static void StageLegacy(FConfigCacheIni& Config, const FString& Section, const FString& Filename,
		int32 Schema, const FAcInputBindingSet& Bindings)
	{
		Config.SetInt(*Section, TEXT("SchemaVersion"), Schema, Filename);
		FAcInputBindingStore::StageBindings(Config, Section, Filename, FString(), Bindings);
	}
};

namespace AcInputBindingStoreTests
{
	FAcInputChord KeyChord(const FKey& Key, bool bControl = false)
	{
		FAcInputChord Chord;
		Chord.Key = Key;
		Chord.bControl = bControl;
		return Chord;
	}

	FAcInputChord* SocialPrimary(FAcInputBindingSet& Bindings)
	{
		return Bindings.FindMutable(TEXT("ui.social"), EAcInputBindingDevice::KeyboardMouse,
			EAcInputBindingSlot::Primary);
	}

	/** A loaded profile: the defaults, with Social's persisted chord (as Load sets it before migrating). */
	FAcInputBindingSet ProfileWithSocial(const FAcInputChord& Social)
	{
		FAcInputBindingSet Bindings;
		Bindings.ResetToDefaults();
		*SocialPrimary(Bindings) = Social;
		return Bindings;
	}
}

// Social opens on O, the MMO convention (Magic keeps P, the Journal L, the map M). A profile saved under
// an older schema moves only its unchanged old default (P in schema 1, J in schema 2) onto O; a chord the
// player chose stays, and a player's own binding on O is kept, leaving Social visibly unbound.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputSocialDefaultMigrationTest,
	"Mattekar.Input.Bindings.SocialDefaultMigration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputSocialDefaultMigrationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInputBindingStoreTests;
	FAcInputBindingSet Defaults;
	Defaults.ResetToDefaults();
	TestTrue(TEXT("Social defaults to O"), SocialPrimary(Defaults)->Equals(KeyChord(EKeys::O)));
	TestTrue(TEXT("and no other action has O"), !Defaults.Entries.ContainsByPredicate(
		[](const FAcInputBindingEntry& Entry)
		{
			return Entry.ActionId != TEXT("ui.social") && Entry.Chord.Equals(KeyChord(EKeys::O));
		}));
	TestFalse(TEXT("the defaults need no repair"), Defaults.ValidateAndRepair());

	FString Warning;
	FAcInputBindingSet Schema2 = ProfileWithSocial(KeyChord(EKeys::J));
	TestTrue(TEXT("schema 2's J default migrates"), FAcInputBindingStore::MigrateOldSocialDefault(2, Schema2, Warning));
	TestTrue(TEXT("onto O"), SocialPrimary(Schema2)->Equals(KeyChord(EKeys::O)));
	TestEqual(TEXT("and says so"), Warning, FString(TEXT("Input defaults updated: Social is now O")));

	Warning.Reset();
	FAcInputBindingSet Schema1 = ProfileWithSocial(KeyChord(EKeys::P));
	TestTrue(TEXT("schema 1's P default migrates"), FAcInputBindingStore::MigrateOldSocialDefault(1, Schema1, Warning));
	TestTrue(TEXT("onto O, with Magic on P"), SocialPrimary(Schema1)->Equals(KeyChord(EKeys::O)) &&
		Schema1.Find(TEXT("ui.magic"), EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary)
			->Equals(KeyChord(EKeys::P)));
	TestFalse(TEXT("leaving nothing to repair"), Schema1.ValidateAndRepair());

	// The player's own choices stay.
	Warning.Reset();
	FAcInputBindingSet Chosen = ProfileWithSocial(KeyChord(EKeys::H));
	TestFalse(TEXT("a chord the player chose is not migrated"), FAcInputBindingStore::MigrateOldSocialDefault(2, Chosen, Warning));
	TestTrue(TEXT("and stays"), SocialPrimary(Chosen)->Equals(KeyChord(EKeys::H)) && Warning.IsEmpty());
	FAcInputBindingSet ModifiedJ = ProfileWithSocial(KeyChord(EKeys::J, true));
	TestFalse(TEXT("Ctrl+J is not the old default"), FAcInputBindingStore::MigrateOldSocialDefault(2, ModifiedJ, Warning));
	FAcInputBindingSet Current = ProfileWithSocial(KeyChord(EKeys::J));
	TestFalse(TEXT("J saved under schema 3 is the player's choice"),
		FAcInputBindingStore::MigrateOldSocialDefault(3, Current, Warning));

	// Social's own second key already O: it becomes the first, with nothing left to repair.
	Warning.Reset();
	FAcInputBindingSet SecondO = ProfileWithSocial(KeyChord(EKeys::J));
	*SecondO.FindMutable(TEXT("ui.social"), EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Secondary) =
		KeyChord(EKeys::O);
	TestTrue(TEXT("with O as Social's second key the old default moves"),
		FAcInputBindingStore::MigrateOldSocialDefault(2, SecondO, Warning));
	TestTrue(TEXT("O is Social's first key, once"), SocialPrimary(SecondO)->Equals(KeyChord(EKeys::O)) &&
		!SecondO.Find(TEXT("ui.social"), EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Secondary)->IsValid());
	TestFalse(TEXT("and the repair finds nothing"), SecondO.ValidateAndRepair());
	TestEqual(TEXT("so the migration's message stands"), Warning, FString(TEXT("Input defaults updated: Social is now O")));

	// O already the player's: it is kept, and Social is left unbound to reassign.
	Warning.Reset();
	FAcInputBindingSet Taken = ProfileWithSocial(KeyChord(EKeys::J));
	*Taken.FindMutable(TEXT("ui.map"), EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Secondary) =
		KeyChord(EKeys::O);
	TestTrue(TEXT("with O taken the old default still moves"), FAcInputBindingStore::MigrateOldSocialDefault(2, Taken, Warning));
	TestFalse(TEXT("off, to no binding"), SocialPrimary(Taken)->IsValid());
	TestTrue(TEXT("the player's O stays"), Taken.Find(TEXT("ui.map"), EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Secondary)->Equals(KeyChord(EKeys::O)));
	TestEqual(TEXT("and it says Social needs a key"), Warning,
		FString(TEXT("Social needs a new binding because O is already assigned")));
	return true;
}

// P3-26 retired the Map's keyboard actions (map.*). A profile that saved bindings for them still loads:
// the saved chords are ignored (their keys are free for other actions), the rest of the profile loads,
// and the next save drops the stale keys.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputRemovedActionIgnoredTest,
	"Mattekar.Input.Bindings.RemovedActionIgnored",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputRemovedActionIgnoredTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInputBindingStoreTests;
	FConfigCacheIni Cache(EConfigCacheType::Temporary);
	Cache.DisableFileOperations();
	const FString Filename(TEXT("RemovedInputActionTest.ini"));
	const FString Section(TEXT("Account.Test"));
	FConfigFile Empty;
	Cache.SetFile(Filename, &Empty);
	Cache.SetInt(*Section, TEXT("SchemaVersion"), 3, Filename);
	Cache.SetString(*Section, TEXT("Binding.map.pan_up.KeyboardMouse.Primary"),
		*KeyChord(EKeys::Up).ToConfigString(), Filename);
	Cache.SetString(*Section, TEXT("Binding.map.delete_marker.KeyboardMouse.Primary"),
		*KeyChord(EKeys::F2).ToConfigString(), Filename);
	Cache.SetString(*Section, TEXT("Binding.ui.map.KeyboardMouse.Primary"),
		*KeyChord(EKeys::F10).ToConfigString(), Filename);

	TestNull(TEXT("the catalog has no map.pan_up"), AcInputActionCatalog::Find(TEXT("map.pan_up")));
	TestNull(TEXT("the catalog has no map.delete_marker"), AcInputActionCatalog::Find(TEXT("map.delete_marker")));

	FAcInputBindingSet Bindings;
	FString Warning;
	TestTrue(TEXT("the profile loads"),
		FAcInputBindingStoreTestAccess::Load(Cache, Section, Filename, Bindings, Warning));
	TestEqual(TEXT("with no warning"), Warning, FString());
	const FAcInputChord* Map = Bindings.Find(TEXT("ui.map"), EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Primary);
	TestTrue(TEXT("the World Map key the player chose loads"), Map != nullptr && Map->Equals(KeyChord(EKeys::F10)));
	TestFalse(TEXT("nothing is bound to Up or F2"), Bindings.Entries.ContainsByPredicate(
		[](const FAcInputBindingEntry& Entry)
		{
			return Entry.Chord.Key == EKeys::Up || Entry.Chord.Key == EKeys::F2;
		}));
	FName ConflictAction;
	EAcInputBindingDevice ConflictDevice = EAcInputBindingDevice::KeyboardMouse;
	EAcInputBindingSlot ConflictSlot = EAcInputBindingSlot::Primary;
	TestTrue(TEXT("Up is free for Turn Left"), Bindings.TryAssign(TEXT("move.turn_left"),
		EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary, KeyChord(EKeys::Up),
		ConflictAction, ConflictDevice, ConflictSlot));
	TestTrue(TEXT("with no conflict"), ConflictAction.IsNone());

	FAcInputBindingStoreTestAccess::Stage(Cache, Section, Filename, Bindings);
	TArray<FString> Lines;
	Cache.GetSection(*Section, Lines, Filename);
	TestTrue(TEXT("the save writes the current schema"), Lines.Contains(TEXT("SchemaVersion=8")));
	TestFalse(TEXT("the save drops the retired map.* keys"), Lines.ContainsByPredicate(
		[](const FString& Line) { return Line.Contains(TEXT("Binding.map.")); }));
	TestTrue(TEXT("the save keeps the World Map key"), Lines.ContainsByPredicate(
		[](const FString& Line) { return Line.Contains(TEXT("Binding.ui.map.KeyboardMouse.Primary=F10|")); }));
	return true;
}

// #3699: an account with no bindings saved starts from the machine's preset (the first-run prompt's choice); one with
// bindings saved loads its own, whatever the preset.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputPresetSeedsNewAccountTest,
	"Mattekar.Input.Bindings.PresetSeedsNewAccount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputPresetSeedsNewAccountTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInputBindingStoreTests;
	FConfigCacheIni Cache(EConfigCacheType::Temporary);
	Cache.DisableFileOperations();
	const FString Filename(TEXT("PresetSeedTest.ini"));
	FConfigFile Empty;
	Cache.SetFile(Filename, &Empty);
	FAcInputBindingSet Classic;
	Classic.ResetToPreset(EAcInputPreset::Classic);
	FAcInputBindingSet Modern;
	Modern.ResetToPreset(EAcInputPreset::Modern);

	FAcInputBindingSet Bindings;
	FString Warning;
	TestTrue(TEXT("a new account loads"), FAcInputBindingStoreTestAccess::LoadFromPreset(Cache,
		TEXT("Account.New"), Filename, EAcInputPreset::Classic, Bindings, Warning));
	TestTrue(TEXT("on the machine's Classic keys"), Bindings.Equals(Classic));

	FAcInputBindingStoreTestAccess::Stage(Cache, TEXT("Account.Saved"), Filename, Modern);
	TestTrue(TEXT("a saved account loads"), FAcInputBindingStoreTestAccess::LoadFromPreset(Cache,
		TEXT("Account.Saved"), Filename, EAcInputPreset::Classic, Bindings, Warning));
	TestTrue(TEXT("on its own keys"), Bindings.Equals(Modern));

	// A schema 2 profile under a Classic machine: Classic's O (Cheer) is not the player's, so Social still moves to O.
	Cache.SetInt(TEXT("Account.Legacy"), TEXT("SchemaVersion"), 2, Filename);
	Cache.SetString(TEXT("Account.Legacy"), TEXT("Binding.ui.social.KeyboardMouse.Primary"),
		*KeyChord(EKeys::J).ToConfigString(), Filename);
	TestTrue(TEXT("a legacy account loads"), FAcInputBindingStoreTestAccess::LoadFromPreset(Cache,
		TEXT("Account.Legacy"), Filename, EAcInputPreset::Classic, Bindings, Warning));
	TestTrue(TEXT("over Modern, so its Social migrates to O"), Bindings.Find(TEXT("ui.social"),
		EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary)->Equals(KeyChord(EKeys::O)));

	Warning.Reset();
	FAcInputBindingStoreTestAccess::Stage(Cache, TEXT("Account.Classic"), Filename, Classic);
	TestTrue(TEXT("and a saved Classic account"), FAcInputBindingStoreTestAccess::LoadFromPreset(Cache,
		TEXT("Account.Classic"), Filename, EAcInputPreset::Modern, Bindings, Warning));
	TestTrue(TEXT("loads unrepaired"), Bindings.Equals(Classic) && Warning.IsEmpty());
	return true;
}

// #5940: a profile saved before schema 5 gets F7 for the view toggle in its first empty slot (Modern's second key,
// Classic's first), as a new one has it; F7 the player gave another action stays theirs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputOriginalViewToggleMigrationTest,
	"Mattekar.Input.Bindings.OriginalViewToggleMigration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputOriginalViewToggleMigrationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInputBindingStoreTests;
	FConfigCacheIni Cache(EConfigCacheType::Temporary);
	Cache.DisableFileOperations();
	const FString Filename(TEXT("OriginalViewToggleMigrationTest.ini"));
	FConfigFile Empty;
	Cache.SetFile(Filename, &Empty);
	const FName Toggle(TEXT("original_view.toggle"));
	// A schema 4 save: every slot written, the toggle's F7 slot as None.
	const auto SaveSchema4 = [&Cache, &Filename, Toggle](const TCHAR* Section, EAcInputPreset Preset,
		const TCHAR* OtherAction)
	{
		FAcInputBindingSet Saved;
		Saved.ResetToPreset(Preset);
		for (FAcInputBindingEntry& Entry : Saved.Entries)
		{
			if (Entry.ActionId == Toggle && Entry.Chord.Key == EKeys::F7)
			{
				Entry.Chord = FAcInputChord();
			}
		}
		if (OtherAction)
		{
			*Saved.FindMutable(OtherAction, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary) =
				KeyChord(EKeys::F7);
		}
		FAcInputBindingStoreTestAccess::StageLegacy(Cache, Section, Filename, 4, Saved);
	};
	const auto Slot = [Toggle](const FAcInputBindingSet& Bindings, EAcInputBindingSlot Which)
	{
		return *Bindings.Find(Toggle, EAcInputBindingDevice::KeyboardMouse, Which);
	};
	FAcInputBindingSet Bindings;
	FString Warning;

	SaveSchema4(TEXT("Account.Modern"), EAcInputPreset::Modern, nullptr);
	FAcInputBindingStoreTestAccess::Load(Cache, TEXT("Account.Modern"), Filename, Bindings, Warning);
	FAcInputBindingSet Modern;
	Modern.ResetToPreset(EAcInputPreset::Modern);
	TestTrue(TEXT("a Modern profile keeps G and gains F7"), Slot(Bindings, EAcInputBindingSlot::Primary).Equals(
		KeyChord(EKeys::G)) && Slot(Bindings, EAcInputBindingSlot::Secondary).Equals(KeyChord(EKeys::F7)));
	TestTrue(TEXT("which is today's Modern set"), Bindings.Equals(Modern));

	SaveSchema4(TEXT("Account.Classic"), EAcInputPreset::Classic, nullptr);
	FAcInputBindingStoreTestAccess::Load(Cache, TEXT("Account.Classic"), Filename, Bindings, Warning);
	FAcInputBindingSet Classic;
	Classic.ResetToPreset(EAcInputPreset::Classic);
	TestTrue(TEXT("a Classic profile gains F7 as its first key"), Bindings.Equals(Classic));

	SaveSchema4(TEXT("Account.Own"), EAcInputPreset::Modern, TEXT("ui.journal"));
	FAcInputBindingStoreTestAccess::Load(Cache, TEXT("Account.Own"), Filename, Bindings, Warning);
	TestFalse(TEXT("F7 the player gave the journal is not taken"), Slot(Bindings, EAcInputBindingSlot::Secondary).IsValid());
	TestTrue(TEXT("and stays the journal's"), Bindings.Find(TEXT("ui.journal"), EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Primary)->Equals(KeyChord(EKeys::F7)));

	FAcInputBindingSet Current = Modern;
	*Current.FindMutable(Toggle, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Secondary) = FAcInputChord();
	TestFalse(TEXT("schema 5 is left as saved"), FAcInputBindingStore::MigrateOriginalViewToggleKey(5, Current));
	return true;
}

// #8410: a named-profiles save from schema 6 wrote the gait modifier's empty second slot as None. It loads with
// RightShift there, as a new profile has it, unless the player gave RightShift to another action.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputRightShiftGaitMigrationTest,
	"Mattekar.Input.Bindings.RightShiftGaitMigration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputRightShiftGaitMigrationTest::RunTest(const FString&)
{
	using namespace AcInputBindingStoreTests;
	using FStore = FAcInputBindingStoreTestAccess;
	FConfigCacheIni Cache(EConfigCacheType::Temporary);
	Cache.DisableFileOperations();
	const FString Filename(TEXT("RightShiftGaitMigrationTest.ini"));
	FConfigFile Empty;
	Cache.SetFile(Filename, &Empty);
	const FName Run(TEXT("move.run"));
	const auto RunSlot = [Run](const FAcInputBindingSet& Bindings, EAcInputBindingSlot Which)
	{
		return *Bindings.Find(Run, EAcInputBindingDevice::KeyboardMouse, Which);
	};
	// A schema 6 save with Classic active: every slot written, the gait modifier's second as None.
	const auto SaveSchema6 = [&Cache, &Filename, Run](const TCHAR* Section, const TCHAR* RightShiftAction)
	{
		FAcInputBindingProfiles Profiles(EAcInputPreset::Modern);
		Profiles.SelectPreset(EAcInputPreset::Classic);
		FAcInputBindingSet& Active = Profiles.EditActive();
		*Active.FindMutable(Run, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Secondary) = FAcInputChord();
		if (RightShiftAction)
		{
			*Active.FindMutable(RightShiftAction, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Secondary) =
				KeyChord(EKeys::RightShift);
		}
		FStore::StageProfiles(Cache, Section, Filename, Profiles);
		Cache.SetInt(Section, TEXT("SchemaVersion"), 6, Filename);
	};
	FAcInputBindingSet Bindings;
	FString Warning;

	SaveSchema6(TEXT("Account.Classic"), nullptr);
	TestTrue(TEXT("a schema 6 profile loads"), FStore::Load(Cache, TEXT("Account.Classic"), Filename, Bindings, Warning));
	FAcInputBindingSet Classic;
	Classic.ResetToPreset(EAcInputPreset::Classic);
	TestTrue(TEXT("its gait modifier gains RightShift"),
		RunSlot(Bindings, EAcInputBindingSlot::Primary).Equals(KeyChord(EKeys::LeftShift)) &&
		RunSlot(Bindings, EAcInputBindingSlot::Secondary).Equals(KeyChord(EKeys::RightShift)));
	TestTrue(TEXT("which is today's Classic set"), Bindings.Equals(Classic));

	SaveSchema6(TEXT("Account.Own"), TEXT("move.jump"));
	FStore::Load(Cache, TEXT("Account.Own"), Filename, Bindings, Warning);
	TestFalse(TEXT("RightShift the player gave jumping is not taken"),
		RunSlot(Bindings, EAcInputBindingSlot::Secondary).IsValid());
	TestTrue(TEXT("and stays jumping's"), Bindings.Find(TEXT("move.jump"), EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Secondary)->Equals(KeyChord(EKeys::RightShift)));

	FAcInputBindingSet Current = Classic;
	*Current.FindMutable(Run, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Secondary) = FAcInputChord();
	TestFalse(TEXT("schema 7 is left as saved"), FAcInputBindingStore::MigrateRightShiftGaitModifier(7, Current));
	return true;
}

// #10473: a profile saved before schema 8 gets T for Examine Selected where it has no key; a T the player gave another
// action stays theirs, a key they gave Examine stays its only one, and Classic keeps retail's E.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputExamineKeyMigrationTest,
	"Mattekar.Input.Bindings.ExamineKeyMigration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputExamineKeyMigrationTest::RunTest(const FString&)
{
	using namespace AcInputBindingStoreTests;
	using FStore = FAcInputBindingStoreTestAccess;
	const FName Examine(TEXT("selected.examine"));
	const FString Filename(TEXT("ExamineKeyMigrationTest.ini"));
	FConfigCacheIni Cache(EConfigCacheType::Temporary);
	Cache.DisableFileOperations();
	FConfigFile Empty;
	Cache.SetFile(Filename, &Empty);
	const auto Load = [&](const TCHAR* Section, EAcInputPreset Preset, const FKey& ExamineKey, const TCHAR* ActionOnT)
	{
		FAcInputBindingSet Saved;
		Saved.ResetToPreset(Preset);
		*Saved.FindMutable(Examine, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary) = KeyChord(ExamineKey);
		if (ActionOnT)
		{
			*Saved.FindMutable(ActionOnT, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary) =
				KeyChord(EKeys::T);
		}
		FStore::StageLegacy(Cache, Section, Filename, 5, Saved);
		FAcInputBindingSet Bindings;
		FString Warning;
		TestTrue(TEXT("the saved profile loads"), FStore::Load(Cache, Section, Filename, Bindings, Warning));
		TestTrue(TEXT("with nothing repaired"), Warning.IsEmpty());
		return Bindings;
	};
	const auto Key = [](const FAcInputBindingSet& Bindings, FName Action, EAcInputBindingSlot Slot)
	{
		return Bindings.Find(Action, EAcInputBindingDevice::KeyboardMouse, Slot)->Key;
	};

	FAcInputBindingSet Modern;
	Modern.ResetToPreset(EAcInputPreset::Modern);
	TestTrue(TEXT("a Modern profile gains T, which is today's Modern set"),
		Load(TEXT("Account.Modern"), EAcInputPreset::Modern, FKey(), nullptr).Equals(Modern));

	const FAcInputBindingSet Taken = Load(TEXT("Account.Taken"), EAcInputPreset::Modern, FKey(), TEXT("ui.map"));
	TestTrue(TEXT("a T the player gave the map stays the map's"),
		Key(Taken, TEXT("ui.map"), EAcInputBindingSlot::Primary) == EKeys::T);
	TestFalse(TEXT("and Examine stays without a key"), Taken.HasKeyboardBinding(Examine));

	const FAcInputBindingSet Own = Load(TEXT("Account.Own"), EAcInputPreset::Modern, EKeys::Z, nullptr);
	TestTrue(TEXT("a key the player gave Examine stays its only one"),
		Key(Own, Examine, EAcInputBindingSlot::Primary) == EKeys::Z &&
		!Key(Own, Examine, EAcInputBindingSlot::Secondary).IsValid());

	FAcInputBindingSet Classic;
	Classic.ResetToPreset(EAcInputPreset::Classic);
	TestTrue(TEXT("Classic keeps E"),
		Load(TEXT("Account.Classic"), EAcInputPreset::Classic, EKeys::E, nullptr).Equals(Classic));

	// Classic with neither E for Examine nor T for the stack split, both cleared by the player: T is not filled in.
	{
		FAcInputBindingProfiles Profiles(EAcInputPreset::Modern);
		Profiles.SelectPreset(EAcInputPreset::Classic);
		for (const FName Action : {Examine, FName(TEXT("selected.split_stack"))})
		{
			*Profiles.EditActive().FindMutable(Action, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary) =
				FAcInputChord();
		}
		const FAcInputBindingSet Saved = Profiles.GetActive();
		FStore::StageProfiles(Cache, TEXT("Account.ClassicCleared"), Filename, Profiles);
		Cache.SetInt(TEXT("Account.ClassicCleared"), TEXT("SchemaVersion"), 7, Filename);
		FAcInputBindingSet Bindings;
		FString Warning;
		FStore::Load(Cache, TEXT("Account.ClassicCleared"), Filename, Bindings, Warning);
		TestTrue(TEXT("a Classic profile with its keys cleared stays as saved"), Bindings.Equals(Saved));
		TestTrue(TEXT("where T was free to take"), FAcInputBindingStore::MigrateExamineKey(7, Bindings));
	}

	FAcInputBindingSet Cleared = Modern;
	*Cleared.FindMutable(Examine, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary) = FAcInputChord();
	TestFalse(TEXT("schema 8 is left as saved"), FAcInputBindingStore::MigrateExamineKey(8, Cleared));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputNamedProfilesRoundTripTest,
	"Mattekar.Input.Bindings.NamedProfilesRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputNamedProfilesRoundTripTest::RunTest(const FString&)
{
	using namespace AcInputBindingStoreTests;
	using FStore = FAcInputBindingStoreTestAccess;
	const FString Filename(TEXT("NamedProfilesTest.ini"));
	const FString Section(TEXT("Account.Profiles"));
	FConfigCacheIni Cache(EConfigCacheType::Temporary);
	Cache.DisableFileOperations();
	FConfigFile Empty;
	Cache.SetFile(Filename, &Empty);
	const auto SetMapKey = [](FAcInputBindingSet& Bindings, const FKey& Key)
	{
		*Bindings.FindMutable(TEXT("ui.map"), EAcInputBindingDevice::KeyboardMouse,
			EAcInputBindingSlot::Primary) = KeyChord(Key, true);
	};
	const auto MapKeyIs = [](const FAcInputBindingSet& Bindings, const FKey& Key)
	{
		const FAcInputChord* Map = Bindings.Find(TEXT("ui.map"), EAcInputBindingDevice::KeyboardMouse,
			EAcInputBindingSlot::Primary);
		return Map && Map->Equals(KeyChord(Key, true));
	};
	FAcInputBindingSet Legacy;
	Legacy.ResetToDefaults();
	SetMapKey(Legacy, EKeys::F10);
	FStore::StageLegacy(Cache, Section, Filename, 5, Legacy);
	FAcInputBindingProfiles Profiles;
	FString Warning;
	TestTrue(TEXT("a legacy profile loads"), FStore::LoadProfiles(Cache, Section, Filename,
		EAcInputPreset::Classic, Profiles, Warning));
	TestTrue(TEXT("the player's old bindings stay selected"), Profiles.GetActiveIndex() == 2 &&
		MapKeyIs(Profiles.GetActive(), EKeys::F10));
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>();
	Model->SetBindingProfilesCommitted(MoveTemp(Profiles));
	Model->SelectDraftBindingProfile(0);
	Model->EditDraftBindings([&](FAcInputBindingSet& Bindings) { SetMapKey(Bindings, EKeys::F11); });
	Model->SelectDraftBindingProfile(1);
	Model->EditDraftBindings([&](FAcInputBindingSet& Bindings) { SetMapKey(Bindings, EKeys::F12); });
	Model->SelectDraftBindingProfile(0);
	TestTrue(TEXT("switching back to Modern preserves its draft"), MapKeyIs(Model->GetDraftBindings(), EKeys::F11));
	Model->SetBindingProfilesCommitted(Model->GetDraftBindingProfiles());
	Model->EditDraftBindings([&](FAcInputBindingSet& Bindings) { SetMapKey(Bindings, EKeys::F8); });
	TestFalse(TEXT("Save As cannot overwrite a name, regardless of case"), Model->SaveDraftBindingProfile(TEXT("classic")));
	TestFalse(TEXT("Save As requires a name"), Model->SaveDraftBindingProfile(TEXT("   ")));
	TestTrue(TEXT("Save As selects the copy"), Model->SaveDraftBindingProfile(TEXT(" My Modern ")) &&
		MapKeyIs(Model->GetDraftBindings(), EKeys::F8));
	FStore::StageProfiles(Cache, Section, Filename, Model->GetDraftBindingProfiles());

	FString SavedIni;
	Cache.FindConfigFile(Filename)->WriteToString(SavedIni);
	FConfigFile Reloaded;
	Reloaded.ProcessInputFileContents(SavedIni, Filename);
	FConfigCacheIni NewCache(EConfigCacheType::Temporary);
	NewCache.DisableFileOperations();
	NewCache.SetFile(Filename, &Reloaded);
	TestTrue(TEXT("the profile collection reloads without repair"), FStore::LoadProfiles(NewCache, Section, Filename,
		EAcInputPreset::Modern, Profiles, Warning) && Warning.IsEmpty());
	TestTrue(TEXT("the named copy is still selected"), Profiles.GetActiveIndex() == 3 &&
		Profiles.GetDisplayName(3).ToString() == TEXT("My Modern") && MapKeyIs(Profiles.GetActive(), EKeys::F8));
	TestTrue(TEXT("Modern keeps its previously committed customization"), Profiles.Select(0) &&
		MapKeyIs(Profiles.GetActive(), EKeys::F11));
	TestTrue(TEXT("Classic keeps its independent customization"), Profiles.Select(1) &&
		MapKeyIs(Profiles.GetActive(), EKeys::F12));
	TestTrue(TEXT("the migrated profile survives the save too"), Profiles.Select(2) &&
		MapKeyIs(Profiles.GetActive(), EKeys::F10));
	Model->SetBindingProfilesCommitted(MoveTemp(Profiles));
	TestTrue(TEXT("a new copy makes the draft dirty"), Model->SaveDraftBindingProfile(TEXT("Discard me")) && Model->IsDirty());
	Model->RestoreDraft();
	TestTrue(TEXT("Cancel restores the collection and selection"), !Model->IsDirty() &&
		Model->GetDraftBindingProfiles().Num() == 4 && MapKeyIs(Model->GetDraftBindings(), EKeys::F10));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputPressObservationTest,
	"Mattekar.Input.OriginalViewTogglePressObservation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputPressObservationTest::RunTest(const FString&)
{
	FAcInputPressBuffer Buffer;
	const FName Toggle(TEXT("original_view.toggle"));
	Buffer.Record(Toggle, 10, 2.5);
	TestFalse(TEXT("the press is absent on the wrong frame"), Buffer.HasPress(Toggle, 11));
	TestTrue(TEXT("the press is visible to the frame reader"), Buffer.HasPress(Toggle, 10));
	double SourceSeconds = 0.0;
	TestTrue(TEXT("the view can still consume the observed press"), Buffer.Consume(Toggle, 10, &SourceSeconds));
	TestEqual(TEXT("observation preserves the input timestamp"), SourceSeconds, 2.5);
	TestFalse(TEXT("consumption clears the observed press"), Buffer.HasPress(Toggle, 10));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputKeyboardPressMatchTest,
	"Mattekar.Input.KeyboardPressMatchesRebind",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputKeyboardPressMatchTest::RunTest(const FString&)
{
	// Character select reads the toggle's keys itself: a rebind moves it there too.
	const FName Toggle(TEXT("original_view.toggle"));
	FAcInputBindingSet Bindings;
	Bindings.ResetToPreset(EAcInputPreset::Modern);
	const FModifierKeysState None;
	const FModifierKeysState Shift(true, false, false, false, false, false, false, false, false);
	TestTrue(TEXT("Modern's G toggles"), Bindings.MatchesKeyboardPress(Toggle, EKeys::G, None));
	TestFalse(TEXT("a modifier the chord lacks does not"), Bindings.MatchesKeyboardPress(Toggle, EKeys::G, Shift));
	TestTrue(TEXT("a rebind takes the new key"),
		Bindings.ReplaceConflictAndAssign(Toggle, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary,
			FAcInputChord{EKeys::H}));
	TestTrue(TEXT("the new key toggles"), Bindings.MatchesKeyboardPress(Toggle, EKeys::H, None));
	TestFalse(TEXT("the old key no longer does"), Bindings.MatchesKeyboardPress(Toggle, EKeys::G, None));
	TestTrue(TEXT("the secondary key still does"), Bindings.MatchesKeyboardPress(Toggle, EKeys::F7, None));
	for (const EAcInputBindingSlot Slot : {EAcInputBindingSlot::Primary, EAcInputBindingSlot::Secondary})
	{
		*Bindings.FindMutable(Toggle, EAcInputBindingDevice::KeyboardMouse, Slot) = FAcInputChord{};
	}
	TestFalse(TEXT("an unbound action has no keyboard binding"), Bindings.HasKeyboardBinding(Toggle));
	return true;
}


// #10577: a mod taken away and put back finds the keys the player gave it, in the profile they gave them in.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInputAbsentModBindingsTest,
	"Mattekar.Input.Bindings.AbsentModKeysAreKept",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInputAbsentModBindingsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcInputBindingStoreTests;
	using FStore = FAcInputBindingStoreTestAccess;
	const FString Section = TEXT("Mattekar.Input.Account.Test");
	const FString Filename = TEXT("AbsentModBindingsTest.ini");
	const FName Hotkey(TEXT("mod.TestMod.Toggle"));
	FConfigCacheIni Config(EConfigCacheType::Temporary);
	Config.DisableFileOperations();
	FConfigFile Empty;
	Config.SetFile(Filename, &Empty);
	FString Warning;
	FAcInputBindingSet Bindings;
	{
		const FScopedAcModActions Installed({{TEXT("Toggle"), TEXT("Toggle"), TEXT("Ctrl+Shift+F8")}});
		Bindings.ResetToDefaults();
		*Bindings.FindMutable(Hotkey, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary) =
			KeyChord(EKeys::F9, true);
		FStore::Stage(Config, Section, Filename, Bindings);
	}
	TestTrue(TEXT("without the mod the keys load"), FStore::Load(Config, Section, Filename, Bindings, Warning));
	TestTrue(TEXT("with no word about it"), Warning.IsEmpty());
	TestNull(TEXT("and the hotkey is gone"),
		Bindings.Find(Hotkey, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary));
	FStore::Stage(Config, Section, Filename, Bindings);
	FStore::Stage(Config, Section, Filename, Bindings);

	const FScopedAcModActions Installed({{TEXT("Toggle"), TEXT("Toggle"), TEXT("Ctrl+Shift+F8")}});
	TestTrue(TEXT("with the mod back they load"), FStore::Load(Config, Section, Filename, Bindings, Warning));
	const FAcInputChord* Key = Bindings.Find(Hotkey, EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary);
	TestTrue(TEXT("and the hotkey has the player's key"), Key && Key->Equals(KeyChord(EKeys::F9, true)));
	return true;
}

#endif
