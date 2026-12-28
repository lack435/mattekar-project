#include "MattekarSettingsSubsystem.h"
#include "AcHudLayoutTestViewport.h"
#include "AcSettingsModel.h"
#include "AcSettingsWidgetTestAccess.h"
#include "MattekarGameUserSettings.h"
#include "MattekarHardwareBenchmark.h"
#include "MattekarPlayerSettings.h"
#include "MattekarPlayerSettingsMigration.h"
#include "MattekarQuietGpuCheck.h"
#include "MattekarSettingsApplyJournal.h"
#include "MattekarSettingsBootstrap.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigContext.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RHI.h"
#include "RenderingThread.h"
#include "UObject/UnrealType.h"

#include <limits>

#if WITH_DEV_AUTOMATION_TESTS

// A fresh checkout has not necessarily saved either generated file yet. Publish that fixture through
// the pair owner; automatic test isolation puts the original files (including their absence) back.
static bool PrepareStartupTestPair(FAutomationTestBase& Test)
{
	FString MigrationError;
	FString MigrationWarning;
	if (!UMattekarPlayerSettings::LoadAndMigrate(MigrationError, MigrationWarning))
	{
		Test.AddError(TEXT("Could not prepare the startup settings: ") + MigrationError);
		return false;
	}
	if (!MigrationWarning.IsEmpty())
	{
		Test.AddWarning(MigrationWarning);
	}
	const FString Root = FMattekarSettingsBootstrap::GetStatus().RootDirectory;
	UMattekarGameUserSettings* EngineSettings = GEngine
		? Cast<UMattekarGameUserSettings>(GEngine->GetGameUserSettings()) : nullptr;
	if (!Test.TestNotNull(TEXT("the settings fixture has a pair owner"), EngineSettings))
	{
		return false;
	}
	// Settle the engine's first-load validation before testing a deliberately untouched profile.
	EngineSettings->AdoptPairScalabilityInEditor();
	EngineSettings->ValidateSettings();
	FString Error;
	if (!EngineSettings->CommitMattekarValidationRepairs(Error))
	{
		Test.AddError(TEXT("Could not settle the startup settings fixture: ") + Error);
		return false;
	}
	if (FPaths::FileExists(FPaths::Combine(Root, FMattekarSettingsApplyJournal::GameUserName())) &&
		FPaths::FileExists(FPaths::Combine(Root, FMattekarSettingsApplyJournal::MattekarUserName())))
	{
		return true;
	}
	if (!EngineSettings->SaveMattekarPair(Error))
	{
		Test.AddError(TEXT("Could not prepare the startup settings pair: ") + Error);
		return false;
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarSettingsUntouchedProfileTest,
	"Mattekar.Settings.Startup.UntouchedProfile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsUntouchedProfileTest::RunTest(const FString&)
{
	if (!PrepareStartupTestPair(*this))
	{
		return false;
	}
	// Exercise the process-lifetime pair owner, as Owner.CommitAndBootstrap does.
	// Publish and restore through that owner so the journal always describes the files.
	UMattekarPlayerSettings::GetUserConfigFilename();
	const FString Root = FMattekarSettingsBootstrap::GetStatus().RootDirectory;
	const FString Filename = FPaths::Combine(Root, FMattekarSettingsApplyJournal::MattekarUserName());
	const FString GameFilename = FPaths::Combine(Root, FMattekarSettingsApplyJournal::GameUserName());
	TArray<uint8> OriginalGameBytes;
	TArray<uint8> OriginalPlayerBytes;
	if (!TestTrue(TEXT("snapshot the owned pair"),
		FFileHelper::LoadFileToArray(OriginalGameBytes, *GameFilename) &&
		FFileHelper::LoadFileToArray(OriginalPlayerBytes, *Filename)))
	{
		return false;
	}
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	const FMattekarLocalSettingsValues OriginalValues =
		FMattekarLocalSettingsValues::FromSettings(*Settings);
	const auto Publish = [this, &OriginalGameBytes](const TArray<uint8>& PlayerBytes)
	{
		FMattekarSettingsApplyRecord Record;
		FString Error;
		EMattekarSettingsApplyFailure Failure = EMattekarSettingsApplyFailure::Unavailable;
		const bool bPublished = FMattekarSettingsBootstrap::CommitPair(
			OriginalGameBytes, PlayerBytes, Record, Error, Failure);
		TestTrue(TEXT("publish the test pair through its owner"), bPublished);
		if (!Error.IsEmpty())
		{
			AddError(Error);
		}
		return bPublished;
	};
	const auto Reload = [this]()
	{
		return TestTrue(TEXT("reload the real config hierarchy without generation"),
			UMattekarPlayerSettings::ReloadUserLayerForProof());
	};
	ON_SCOPE_EXIT
	{
		Publish(OriginalPlayerBytes);
		Reload();
		OriginalValues.ApplyTo(*Settings);
	};

	FString Contents;
	if (!TestTrue(TEXT("read the profile fixture"), FFileHelper::LoadFileToString(Contents, *Filename)))
	{
		return false;
	}
	TArray<FString> Lines;
	Contents.ParseIntoArrayLines(Lines, false);
	Lines.RemoveAll([](const FString& Line)
	{
		const FString Trimmed = Line.TrimStart();
		return Trimmed.StartsWith(TEXT("WorldTooltipAnchor=")) ||
			Trimmed.StartsWith(TEXT("bItemTooltipComparison=")) ||
			Trimmed.StartsWith(TEXT("ExamineSpellDescriptions=")) ||
			Trimmed.StartsWith(TEXT("bDungeonMapRevealAll=")) ||
			Trimmed.StartsWith(TEXT("bLetScreenTurnOff=")) ||
			Trimmed.StartsWith(TEXT("bWindowDocking=")) ||
			Trimmed.StartsWith(TEXT("bOpenInventoryWhenLooting=")) ||
			Trimmed.StartsWith(TEXT("bHudLayoutLocked=")) ||
			Trimmed.StartsWith(TEXT("FloatingCombatText=")) ||
			Trimmed.StartsWith(TEXT("bFloatingCombatTextMisses=")) ||
			Trimmed.StartsWith(TEXT("bFloatingCombatTextHideSelfEvades=")) ||
			Trimmed.StartsWith(TEXT("bFloatingCombatTextHideNoDamageTaken=")) ||
			Trimmed.StartsWith(TEXT("bFloatingCombatTextHideSelfResists=")) ||
			Trimmed.StartsWith(TEXT("bFloatingCombatTextHideTargetEvades=")) ||
			Trimmed.StartsWith(TEXT("bFloatingCombatTextHideNoDamageDealt=")) ||
			Trimmed.StartsWith(TEXT("bFloatingCombatTextHideTargetResists=")) ||
			Trimmed.StartsWith(TEXT("bNameplateHostiles=")) ||
			Trimmed.StartsWith(TEXT("bNameplatePlayers=")) ||
			Trimmed.StartsWith(TEXT("bNameplateNpcs=")) ||
			Trimmed.StartsWith(TEXT("NameplateVisibility=")) ||
			Trimmed.StartsWith(TEXT("NameplateDistance=")) ||
			Trimmed.StartsWith(TEXT("bLowHealthWarning=")) ||
			Trimmed.StartsWith(TEXT("LowHealthWarningThreshold=")) ||
			Trimmed.StartsWith(TEXT("SlopeHighlightColor=")) ||
			Trimmed.StartsWith(TEXT("WaterHighlightColor=")) ||
			Trimmed.StartsWith(TEXT("TerrainHighlightOpacity=")) ||
			Trimmed.StartsWith(TEXT("DefaultCameraDistance=")) ||
			Trimmed.StartsWith(TEXT("GamepadLookSensitivity=")) ||
			Trimmed.StartsWith(TEXT("bGamepadInvertVerticalLook=")) ||
			Trimmed.StartsWith(TEXT("GamepadStickDeadZone=")) ||
			Trimmed.StartsWith(TEXT("GamepadVibrationStrength=")) ||
			Trimmed.StartsWith(TEXT("bGamepadLockOnInCombat=")) ||
			Trimmed.StartsWith(TEXT("bGamepadLightPushWalks=")) ||
			Trimmed.StartsWith(TEXT("bGamepadShowUse=")) ||
			// ADR 0060: a missing switch reads ticked, while one of the old three-way values migrates and saves.
			Trimmed.StartsWith(TEXT("Modern."));
	});
	Contents = TEXT("; Keep this player comment and formatting on startup.\r\n\r\n") +
		FString::Join(Lines, TEXT("\r\n")) + TEXT("\r\n");
	TestEqual(TEXT("missing additive keys do not require migration"),
		MattekarPlayerSettingsMigration::Classify(
			MattekarPlayerSettingsMigration::ProbeUserLayerContents(true, true, Contents)),
		EMattekarProfileLoadAction::PreserveV7);
	const FTCHARToUTF8 Utf8(*Contents);
	TArray<uint8> BeforeBytes;
	BeforeBytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	if (!Publish(BeforeBytes) || !Reload())
	{
		return false;
	}

	FString Error;
	FString Warning;
	if (!TestTrue(TEXT("load the profile without additive keys"),
		UMattekarPlayerSettings::LoadAndMigrate(Error, Warning)))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("missing tooltip anchor inherits Bottom Right"),
		Settings->GetWorldTooltipAnchor(), EAcWorldTooltipAnchor::BottomRight);
	TestFalse(TEXT("missing item comparisons inherit Off"), Settings->GetItemTooltipComparison());
	TestEqual(TEXT("missing examine spell descriptions inherit At the End"),
		Settings->GetExamineSpellDescriptions(), EAcExamineSpellDescriptions::AtEnd);
	TestFalse(TEXT("missing dungeon map reveal inherits Off"), Settings->GetDungeonMapRevealAll());
	TestFalse(TEXT("missing window docking inherits Off"), Settings->GetWindowDocking());
	TestTrue(TEXT("missing open-inventory-when-looting inherits On"), Settings->GetOpenInventoryWhenLooting());
	TestTrue(TEXT("older additive HUD lock still inherits its default"), Settings->GetHudLayoutLocked());
	TestEqual(TEXT("missing floating combat text inherits Both"),
		Settings->GetFloatingCombatText(), EAcFloatingCombatText::Both);
	TestTrue(TEXT("missing floating combat misses inherits On"), Settings->GetFloatingCombatTextMisses());
	TestFalse(TEXT("missing hide-your-evades inherits Off"), Settings->GetFloatingCombatTextHideSelfEvades());
	TestFalse(TEXT("missing hide-0-damage-taken inherits Off"), Settings->GetFloatingCombatTextHideNoDamageTaken());
	TestFalse(TEXT("missing hide-your-resists inherits Off"), Settings->GetFloatingCombatTextHideSelfResists());
	TestFalse(TEXT("missing target filters inherit Off"), Settings->GetFloatingCombatTextHideTargetEvades() ||
		Settings->GetFloatingCombatTextHideNoDamageDealt() || Settings->GetFloatingCombatTextHideTargetResists());
	TestTrue(TEXT("missing hostile nameplates inherit On"), Settings->GetNameplateHostiles());
	TestEqual(TEXT("missing nameplate visibility inherits Line of Sight and Hurt"),
		Settings->GetNameplateVisibility(), EAcNameplateVisibility::LineOfSightAndHurt);
	TestTrue(TEXT("missing low-health warning inherits On"), Settings->GetLowHealthWarning());
	TestEqual(TEXT("missing low-health threshold inherits 50%"), Settings->GetLowHealthWarningThreshold(), 50.0f);
	TestEqual(TEXT("missing default camera distance inherits 6 m"), Settings->GetDefaultCameraDistance(), 6.0f);
	TestEqual(TEXT("missing highlight opacity inherits 100%"), Settings->GetTerrainHighlightOpacity(), 100.0f);
	TestTrue(TEXT("missing gamepad keys inherit the defaults"), Settings->GetGamepad().Equals({}));

	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Subsystem = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	Subsystem->SettingsModel = NewObject<UAcSettingsModel>(Subsystem);
	Subsystem->SettingsModel->SetCommitted(FMattekarLocalSettingsValues::FromSettings(*Settings));
	ON_SCOPE_EXIT { Subsystem->Deinitialize(); };
	Subsystem->TickCore(0.0f);
	Subsystem->TickCore(1.0f / 60.0f);

	TArray<uint8> AfterBytes;
	TestTrue(TEXT("read the profile after load and subsystem ticks"),
		FFileHelper::LoadFileToArray(AfterBytes, *Filename));
	TestTrue(TEXT("untouched profile stays byte-identical, including comments and absent keys"),
		BeforeBytes == AfterBytes);
	return true;
}

// The config properties of an object as text, so a test that loads a profile into the settings
// singleton can put every field back afterwards, not only the local-settings subset.
static TArray<TPair<const FProperty*, FString>> SnapshotConfigProperties(const UObject& Object)
{
	TArray<TPair<const FProperty*, FString>> Snapshot;
	for (TFieldIterator<FProperty> It(Object.GetClass()); It; ++It)
	{
		if (It->HasAnyPropertyFlags(CPF_Config))
		{
			FString Value;
			It->ExportTextItem_InContainer(Value, &Object, nullptr, nullptr, PPF_None);
			Snapshot.Emplace(*It, MoveTemp(Value));
		}
	}
	return Snapshot;
}

static void RestoreConfigProperties(UObject& Object, const TArray<TPair<const FProperty*, FString>>& Snapshot)
{
	for (const TPair<const FProperty*, FString>& Entry : Snapshot)
	{
		Entry.Key->ImportText_InContainer(*Entry.Value, &Object, &Object, PPF_None);
	}
}

// #4537: a reload classifies the file it reads. A profile published behind the owner and missing a
// durable key must recover to Classic, not inherit the classification of the file before it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarSettingsReloadClassifiesFileTest,
	"Mattekar.Settings.Startup.ReloadClassifiesTheFileItReads",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsReloadClassifiesFileTest::RunTest(const FString&)
{
	if (!PrepareStartupTestPair(*this))
	{
		return false;
	}
	UMattekarPlayerSettings::GetUserConfigFilename();
	const FString Root = FMattekarSettingsBootstrap::GetStatus().RootDirectory;
	const FString Filename = FPaths::Combine(Root, FMattekarSettingsApplyJournal::MattekarUserName());
	const FString GameFilename = FPaths::Combine(Root, FMattekarSettingsApplyJournal::GameUserName());
	TArray<uint8> OriginalGameBytes;
	TArray<uint8> OriginalPlayerBytes;
	FString Contents;
	if (!TestTrue(TEXT("snapshot the owned pair"),
		FFileHelper::LoadFileToArray(OriginalGameBytes, *GameFilename) &&
		FFileHelper::LoadFileToArray(OriginalPlayerBytes, *Filename) &&
		FFileHelper::LoadFileToString(Contents, *Filename)))
	{
		return false;
	}
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	const TArray<TPair<const FProperty*, FString>> OriginalProperties = SnapshotConfigProperties(*Settings);
	const auto Publish = [this, &OriginalGameBytes](const TArray<uint8>& PlayerBytes)
	{
		FMattekarSettingsApplyRecord Record;
		FString Error;
		EMattekarSettingsApplyFailure Failure = EMattekarSettingsApplyFailure::Unavailable;
		const bool bPublished = FMattekarSettingsBootstrap::CommitPair(
			OriginalGameBytes, PlayerBytes, Record, Error, Failure);
		TestTrue(TEXT("publish the test pair through its owner"), bPublished);
		if (!Error.IsEmpty())
		{
			AddError(Error);
		}
		return bPublished;
	};
	ON_SCOPE_EXIT
	{
		// Put back the original files, the probe, both cached branches (the load adopted a candidate
		// into GameUserSettings) and every config field. No load runs here: one could publish a
		// migration over the files just restored.
		Publish(OriginalPlayerBytes);
		UMattekarPlayerSettings::ReloadUserLayerForProof();
		FConfigContext GameContext = FConfigContext::ForceReloadIntoGConfig();
		GameContext.bWriteDestIni = false;
		TestTrue(TEXT("reload the restored GameUserSettings branch"), GameContext.Load(TEXT("GameUserSettings")));
		RestoreConfigProperties(*Settings, OriginalProperties);
	};

	TArray<FString> Lines;
	Contents.ParseIntoArrayLines(Lines, false);
	const int32 Removed = Lines.RemoveAll([](const FString& Line)
	{
		return Line.TrimStart().StartsWith(TEXT("bSurfaceDetailEnabled="));
	});
	if (!TestEqual(TEXT("the current profile carries the durable surface-detail key"), Removed, 1))
	{
		return false;
	}
	const FString MissingKeyContents = FString::Join(Lines, TEXT("\r\n")) + TEXT("\r\n");
	const FTCHARToUTF8 Utf8(*MissingKeyContents);
	TArray<uint8> MissingKeyBytes;
	MissingKeyBytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	if (!Publish(MissingKeyBytes) ||
		!TestTrue(TEXT("reload the published profile"), UMattekarPlayerSettings::ReloadUserLayerForProof()))
	{
		return false;
	}

	FString Error;
	FString Warning;
	if (!TestTrue(TEXT("load the profile missing a durable key"),
		UMattekarPlayerSettings::LoadAndMigrate(Error, Warning)))
	{
		AddError(Error);
		return false;
	}
	const TOptional<EMattekarProfileLoadAction> Action =
		MattekarPlayerSettingsMigration::GetLastProfileLoadActionForProof();
	TestTrue(TEXT("the load classified the file on disk as unsupported"),
		Action.IsSet() && Action.GetValue() == EMattekarProfileLoadAction::RecoverClassic);
	TestTrue(TEXT("the player is told Classic was recovered"), Warning.Contains(TEXT("Classic rendition values")));
	return true;
}

// #8025: a legacy-only Winter profile that gets an unrelated startup repair is published without a SeasonChoice
// token, so an older build's later checkbox change still decides when the player comes back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarSettingsLegacySeasonRepairTest,
	"Mattekar.Settings.Startup.LegacySeasonSurvivesRepair",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsLegacySeasonRepairTest::RunTest(const FString&)
{
	if (!PrepareStartupTestPair(*this))
	{
		return false;
	}
	UMattekarPlayerSettings::GetUserConfigFilename();
	const FString Root = FMattekarSettingsBootstrap::GetStatus().RootDirectory;
	const FString Filename = FPaths::Combine(Root, FMattekarSettingsApplyJournal::MattekarUserName());
	const FString GameFilename = FPaths::Combine(Root, FMattekarSettingsApplyJournal::GameUserName());
	TArray<uint8> OriginalGameBytes;
	TArray<uint8> OriginalPlayerBytes;
	FString Contents;
	if (!TestTrue(TEXT("snapshot the owned pair"),
		FFileHelper::LoadFileToArray(OriginalGameBytes, *GameFilename) &&
		FFileHelper::LoadFileToArray(OriginalPlayerBytes, *Filename) &&
		FFileHelper::LoadFileToString(Contents, *Filename)))
	{
		return false;
	}
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	const TArray<TPair<const FProperty*, FString>> OriginalProperties = SnapshotConfigProperties(*Settings);
	const FAcSeasonSetting OriginalSeason = Settings->GetSeasonSetting();
	const FAcSeasonPreservedTokens OriginalSeasonTokens = Settings->GetPreservedSeasonTokens();
	const auto Publish = [this, &OriginalGameBytes](const TArray<uint8>& PlayerBytes)
	{
		FMattekarSettingsApplyRecord Record;
		FString Error;
		EMattekarSettingsApplyFailure Failure = EMattekarSettingsApplyFailure::Unavailable;
		const bool bPublished = FMattekarSettingsBootstrap::CommitPair(
			OriginalGameBytes, PlayerBytes, Record, Error, Failure);
		TestTrue(TEXT("publish the test pair through its owner"), bPublished);
		if (!Error.IsEmpty())
		{
			AddError(Error);
		}
		return bPublished;
	};
	ON_SCOPE_EXIT
	{
		Publish(OriginalPlayerBytes);
		UMattekarPlayerSettings::ReloadUserLayerForProof();
		FConfigContext GameContext = FConfigContext::ForceReloadIntoGConfig();
		GameContext.bWriteDestIni = false;
		TestTrue(TEXT("reload the restored GameUserSettings branch"), GameContext.Load(TEXT("GameUserSettings")));
		RestoreConfigProperties(*Settings, OriginalProperties);
		// The choice and its provenance (token on disk, legacy season) come back from the restored file.
		TestTrue(TEXT("re-read the restored Season choice"), UMattekarPlayerSettings::ReadSeasonChoiceForProof());
		TestTrue(TEXT("the season setting is restored"), Settings->GetSeasonSetting() == OriginalSeason);
		TestTrue(TEXT("the preserved tokens are restored"), Settings->GetPreservedSeasonTokens() == OriginalSeasonTokens);
	};

	// The legacy checkbox on, no token, and a threshold off the slider that startup repairs and publishes.
	TArray<FString> Lines;
	Contents.ParseIntoArrayLines(Lines, false);
	Lines.RemoveAll([](const FString& Line)
	{
		const FString Trimmed = Line.TrimStart();
		return Trimmed.StartsWith(TEXT("SeasonChoice=")) || Trimmed.StartsWith(TEXT("SeasonSchedule=")) ||
			Trimmed.StartsWith(TEXT("SeasonPace=")) || Trimmed.StartsWith(TEXT("bWinterEnabled="));
	});
	const int32 ThresholdIndex = Lines.IndexOfByPredicate([](const FString& Line)
	{
		return Line.TrimStart().StartsWith(TEXT("LowHealthWarningThreshold="));
	});
	if (!TestTrue(TEXT("the current profile carries the low-health threshold"), ThresholdIndex != INDEX_NONE))
	{
		return false;
	}
	Lines[ThresholdIndex] = TEXT("LowHealthWarningThreshold=95.000000");
	Lines.Insert(TEXT("bWinterEnabled=True"), ThresholdIndex + 1);
	const FString LegacyContents = FString::Join(Lines, TEXT("\r\n")) + TEXT("\r\n");
	const FTCHARToUTF8 Utf8(*LegacyContents);
	TArray<uint8> LegacyBytes;
	LegacyBytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	if (!Publish(LegacyBytes) ||
		!TestTrue(TEXT("reload the published profile"), UMattekarPlayerSettings::ReloadUserLayerForProof()))
	{
		return false;
	}

	FString Error;
	FString Warning;
	if (!TestTrue(TEXT("load the legacy profile"), UMattekarPlayerSettings::LoadAndMigrate(Error, Warning)))
	{
		AddError(Error);
		return false;
	}
	TestTrue(TEXT("the legacy checkbox resolves Choose Winter"),
		Settings->GetSeasonSetting().Mode == EAcSeasonMode::Choose &&
		Settings->GetSeasonSetting().Chosen == EAcCalendarSeason::Winter);
	FString After;
	if (!TestTrue(TEXT("read the published profile"), FFileHelper::LoadFileToString(After, *Filename)))
	{
		return false;
	}
	TestFalse(TEXT("the repair was published"), After.Contains(TEXT("LowHealthWarningThreshold=95")));
	TestFalse(TEXT("the publication adds no season token"),
		After.Contains(TEXT("SeasonChoice=")) || After.Contains(TEXT("SeasonSchedule=")));
	TestTrue(TEXT("the legacy checkbox is kept"), After.Contains(TEXT("bWinterEnabled=True")));
	return true;
}

// #2341 S2: interface.floating_combat_text and interface.floating_combat_text_misses are additive
// MattekarUser.ini keys. Their defaults, a round trip of both, and an older file without them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarSettingsFloatingCombatTextKeysTest,
	"Mattekar.Settings.Startup.FloatingCombatTextKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsFloatingCombatTextKeysTest::RunTest(const FString&)
{
	UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
	Settings->ResetPlayerFacingDefaults();
	TestEqual(TEXT("floating combat text defaults to Both"), Settings->GetFloatingCombatText(),
		EAcFloatingCombatText::Both);
	TestTrue(TEXT("floating combat misses default to On"), Settings->GetFloatingCombatTextMisses());
	// #2409: the three filters for numbers on you default to Off (everything shows).
	TestFalse(TEXT("hide your evades defaults to Off"), Settings->GetFloatingCombatTextHideSelfEvades());
	TestFalse(TEXT("hide 0 damage taken defaults to Off"), Settings->GetFloatingCombatTextHideNoDamageTaken());
	TestFalse(TEXT("hide your resists defaults to Off"), Settings->GetFloatingCombatTextHideSelfResists());

	// The same UObject config serialization as CommitCurrentPair, in an isolated temporary cache.
	FConfigCacheIni Cache(EConfigCacheType::Temporary);
	const FString Filename(TEXT("FloatingCombatTextKeysTest.ini"));
	FConfigFile Empty;
	Cache.SetFile(Filename, &Empty);
	Settings->SetFloatingCombatText(EAcFloatingCombatText::OutgoingOnly);
	Settings->SetFloatingCombatTextMisses(false);
	Settings->SetFloatingCombatTextHideSelfEvades(true);
	Settings->SetFloatingCombatTextHideNoDamageTaken(true);
	Settings->SetFloatingCombatTextHideSelfResists(true);
	Settings->SetFloatingCombatTextHideTargetEvades(true);
	Settings->SetFloatingCombatTextHideNoDamageDealt(true);
	Settings->SetFloatingCombatTextHideTargetResists(true);
	Settings->SaveConfig(CPF_Config, *Filename, &Cache, false);
	UObject::FLoadConfigParams Load;
	Load.ConfigSystem = &Cache;
	Load.Filename = Filename;
	Settings->ResetPlayerFacingDefaults();
	Settings->LoadConfig(Load);
	TestEqual(TEXT("the direction round-trips"), Settings->GetFloatingCombatText(),
		EAcFloatingCombatText::OutgoingOnly);
	TestFalse(TEXT("misses off round-trips"), Settings->GetFloatingCombatTextMisses());
	TestTrue(TEXT("hide your evades round-trips"), Settings->GetFloatingCombatTextHideSelfEvades());
	TestTrue(TEXT("hide 0 damage taken round-trips"), Settings->GetFloatingCombatTextHideNoDamageTaken());
	TestTrue(TEXT("hide your resists round-trips"), Settings->GetFloatingCombatTextHideSelfResists());
	TestTrue(TEXT("the target filters round-trip"), Settings->GetFloatingCombatTextHideTargetEvades() &&
		Settings->GetFloatingCombatTextHideNoDamageDealt() && Settings->GetFloatingCombatTextHideTargetResists());

	// An older profile: the same file with the two keys taken out reads the defaults; its other keys stay.
	Settings->SetWorldTooltipAnchor(EAcWorldTooltipAnchor::AtCursor);
	Settings->SaveConfig(CPF_Config, *Filename, &Cache, false);
	FConfigFile* Saved = Cache.FindConfigFile(Filename);
	if (!TestNotNull(TEXT("the saved test profile"), Saved))
	{
		return false;
	}
	const FString Section = UMattekarPlayerSettings::StaticClass()->GetPathName();
	TestTrue(TEXT("the direction was written"), Saved->RemoveKeyFromSection(*Section, TEXT("FloatingCombatText")));
	TestTrue(TEXT("misses were written"), Saved->RemoveKeyFromSection(*Section, TEXT("bFloatingCombatTextMisses")));
	for (const TCHAR* Key : {TEXT("bFloatingCombatTextHideSelfEvades"), TEXT("bFloatingCombatTextHideNoDamageTaken"),
		TEXT("bFloatingCombatTextHideSelfResists"), TEXT("bFloatingCombatTextHideTargetEvades"),
		TEXT("bFloatingCombatTextHideNoDamageDealt"), TEXT("bFloatingCombatTextHideTargetResists")})
	{
		TestTrue(FString::Printf(TEXT("%s was written"), Key), Saved->RemoveKeyFromSection(*Section, Key));
	}
	Settings->ResetPlayerFacingDefaults();
	Settings->LoadConfig(Load);
	TestEqual(TEXT("an older profile reads Both"), Settings->GetFloatingCombatText(), EAcFloatingCombatText::Both);
	TestTrue(TEXT("an older profile reads misses On"), Settings->GetFloatingCombatTextMisses());
	TestFalse(TEXT("and every filter on you Off"), Settings->GetFloatingCombatTextHideSelfEvades() ||
		Settings->GetFloatingCombatTextHideNoDamageTaken() || Settings->GetFloatingCombatTextHideSelfResists() ||
		Settings->GetFloatingCombatTextHideTargetEvades() || Settings->GetFloatingCombatTextHideNoDamageDealt() ||
		Settings->GetFloatingCombatTextHideTargetResists());
	TestEqual(TEXT("its other keys still load"), Settings->GetWorldTooltipAnchor(), EAcWorldTooltipAnchor::AtCursor);

	FMattekarLocalSettingsValues Broken = FMattekarLocalSettingsValues::FromSettings(*Settings);
	Broken.FloatingCombatText = static_cast<EAcFloatingCombatText>(9);
	Broken.Validate();
	TestEqual(TEXT("an unknown direction repairs to Both"), Broken.FloatingCombatText, EAcFloatingCombatText::Both);

	UAcSettingsModel* Model = NewObject<UAcSettingsModel>();
	Model->SetCommitted(FMattekarLocalSettingsValues::FromSettings(*Settings));
	Model->EditDraft().FloatingCombatText = EAcFloatingCombatText::Off;
	Model->EditDraft().bFloatingCombatTextMisses = false;
	Model->EditDraft().bFloatingCombatTextHideNoDamageTaken = true;
	Model->RefreshDirty();
	TestTrue(TEXT("a change marks the draft dirty"), Model->IsDirty());
	Model->GetDraft().ApplyTo(*Settings);
	TestEqual(TEXT("apply reaches the direction"), Settings->GetFloatingCombatText(), EAcFloatingCombatText::Off);
	TestFalse(TEXT("apply reaches misses"), Settings->GetFloatingCombatTextMisses());
	TestTrue(TEXT("apply reaches a filter"), Settings->GetFloatingCombatTextHideNoDamageTaken());
	Model->SetDefaultsDraft();
	TestEqual(TEXT("Reset to defaults restores Both"), Model->GetDraft().FloatingCombatText, EAcFloatingCombatText::Both);
	TestTrue(TEXT("Reset to defaults restores misses On"), Model->GetDraft().bFloatingCombatTextMisses);
	TestFalse(TEXT("and the filter Off"), Model->GetDraft().bFloatingCombatTextHideNoDamageTaken);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarSettingsNameplateKeysTest,
	"Mattekar.Settings.Startup.NameplateKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsNameplateKeysTest::RunTest(const FString&)
{
	// #2340: the user's defaults -- hostiles only, in line of sight and hurt -- and the 40 m distance.
	UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
	Settings->ResetPlayerFacingDefaults();
	TestTrue(TEXT("hostile nameplates default On"), Settings->GetNameplateHostiles());
	TestFalse(TEXT("player nameplates default Off"), Settings->GetNameplatePlayers());
	TestFalse(TEXT("NPC nameplates default Off"), Settings->GetNameplateNpcs());
	TestEqual(TEXT("visibility defaults to Line of Sight and Hurt"), Settings->GetNameplateVisibility(),
		EAcNameplateVisibility::LineOfSightAndHurt);
	TestEqual(TEXT("distance defaults to 40 m"), Settings->GetNameplateDistance(), 40.0f);

	// The same UObject config serialization as CommitCurrentPair, in an isolated temporary cache.
	FConfigCacheIni Cache(EConfigCacheType::Temporary);
	const FString Filename(TEXT("NameplateKeysTest.ini"));
	FConfigFile Empty;
	Cache.SetFile(Filename, &Empty);
	Settings->SetNameplateHostiles(false);
	Settings->SetNameplatePlayers(true);
	Settings->SetNameplateNpcs(true);
	Settings->SetNameplateVisibility(EAcNameplateVisibility::Always);
	Settings->SetNameplateDistance(85.0f);
	Settings->SaveConfig(CPF_Config, *Filename, &Cache, false);
	UObject::FLoadConfigParams Load;
	Load.ConfigSystem = &Cache;
	Load.Filename = Filename;
	Settings->ResetPlayerFacingDefaults();
	Settings->LoadConfig(Load);
	TestFalse(TEXT("hostiles off round-trips"), Settings->GetNameplateHostiles());
	TestTrue(TEXT("players on round-trips"), Settings->GetNameplatePlayers());
	TestTrue(TEXT("NPCs on round-trips"), Settings->GetNameplateNpcs());
	TestEqual(TEXT("visibility round-trips"), Settings->GetNameplateVisibility(), EAcNameplateVisibility::Always);
	TestEqual(TEXT("distance round-trips"), Settings->GetNameplateDistance(), 85.0f);

	// An older profile: the keys taken out read the defaults.
	FConfigFile* Saved = Cache.FindConfigFile(Filename);
	if (!TestNotNull(TEXT("the saved test profile"), Saved))
	{
		return false;
	}
	const FString Section = UMattekarPlayerSettings::StaticClass()->GetPathName();
	for (const TCHAR* Key : {TEXT("bNameplateHostiles"), TEXT("bNameplatePlayers"), TEXT("bNameplateNpcs"),
		TEXT("NameplateVisibility"), TEXT("NameplateDistance")})
	{
		TestTrue(FString::Printf(TEXT("%s was written"), Key), Saved->RemoveKeyFromSection(*Section, Key));
	}
	Settings->ResetPlayerFacingDefaults();
	Settings->LoadConfig(Load);
	TestTrue(TEXT("an older profile reads hostiles On"), Settings->GetNameplateHostiles());
	TestEqual(TEXT("an older profile reads 40 m"), Settings->GetNameplateDistance(), 40.0f);

	// Repairs: an unknown visibility and an out-of-range or broken distance.
	FMattekarLocalSettingsValues Broken = FMattekarLocalSettingsValues::FromSettings(*Settings);
	Broken.NameplateVisibility = static_cast<EAcNameplateVisibility>(9);
	Broken.NameplateDistance = 500.0f;
	Broken.Validate();
	TestEqual(TEXT("an unknown visibility repairs to the default"), Broken.NameplateVisibility,
		EAcNameplateVisibility::LineOfSightAndHurt);
	TestEqual(TEXT("a distance past the slider clamps to 100 m"), Broken.NameplateDistance, 100.0f);
	Broken.NameplateDistance = 2.0f;
	Broken.Validate();
	TestEqual(TEXT("a distance under the slider clamps to 10 m"), Broken.NameplateDistance, 10.0f);
	Broken.NameplateDistance = std::numeric_limits<float>::quiet_NaN();
	Broken.Validate();
	TestEqual(TEXT("a broken distance repairs to 40 m"), Broken.NameplateDistance, 40.0f);

	UAcSettingsModel* Model = NewObject<UAcSettingsModel>();
	Model->SetCommitted(FMattekarLocalSettingsValues::FromSettings(*Settings));
	Model->EditDraft().bNameplatePlayers = true;
	Model->EditDraft().NameplateVisibility = EAcNameplateVisibility::WhenHurt;
	Model->EditDraft().NameplateDistance = 60.0f;
	Model->RefreshDirty();
	TestTrue(TEXT("a change marks the draft dirty"), Model->IsDirty());
	Model->GetDraft().ApplyTo(*Settings);
	TestTrue(TEXT("apply reaches players"), Settings->GetNameplatePlayers());
	TestEqual(TEXT("apply reaches visibility"), Settings->GetNameplateVisibility(), EAcNameplateVisibility::WhenHurt);
	TestEqual(TEXT("apply reaches distance"), Settings->GetNameplateDistance(), 60.0f);
	Model->SetDefaultsDraft();
	TestFalse(TEXT("Reset to defaults restores players Off"), Model->GetDraft().bNameplatePlayers);
	TestEqual(TEXT("Reset to defaults restores 40 m"), Model->GetDraft().NameplateDistance, 40.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarSettingsLowHealthWarningKeysTest,
	"Mattekar.Settings.Startup.LowHealthWarningKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsLowHealthWarningKeysTest::RunTest(const FString&)
{
	// #2400: the user's defaults -- on, under 50% health.
	UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
	Settings->ResetPlayerFacingDefaults();
	TestTrue(TEXT("the warning defaults On"), Settings->GetLowHealthWarning());
	TestEqual(TEXT("the threshold defaults to 50%"), Settings->GetLowHealthWarningThreshold(), 50.0f);

	// The same UObject config serialization as CommitCurrentPair, in an isolated temporary cache.
	FConfigCacheIni Cache(EConfigCacheType::Temporary);
	const FString Filename(TEXT("LowHealthWarningKeysTest.ini"));
	FConfigFile Empty;
	Cache.SetFile(Filename, &Empty);
	Settings->SetLowHealthWarning(false);
	Settings->SetLowHealthWarningThreshold(70.0f);
	Settings->SaveConfig(CPF_Config, *Filename, &Cache, false);
	UObject::FLoadConfigParams Load;
	Load.ConfigSystem = &Cache;
	Load.Filename = Filename;
	Settings->ResetPlayerFacingDefaults();
	Settings->LoadConfig(Load);
	TestFalse(TEXT("off round-trips"), Settings->GetLowHealthWarning());
	TestEqual(TEXT("the threshold round-trips"), Settings->GetLowHealthWarningThreshold(), 70.0f);

	// An older profile: the keys taken out read the defaults.
	FConfigFile* Saved = Cache.FindConfigFile(Filename);
	if (!TestNotNull(TEXT("the saved test profile"), Saved))
	{
		return false;
	}
	const FString Section = UMattekarPlayerSettings::StaticClass()->GetPathName();
	for (const TCHAR* Key : {TEXT("bLowHealthWarning"), TEXT("LowHealthWarningThreshold")})
	{
		TestTrue(FString::Printf(TEXT("%s was written"), Key), Saved->RemoveKeyFromSection(*Section, Key));
	}
	Settings->ResetPlayerFacingDefaults();
	Settings->LoadConfig(Load);
	TestTrue(TEXT("an older profile reads On"), Settings->GetLowHealthWarning());
	TestEqual(TEXT("an older profile reads 50%"), Settings->GetLowHealthWarningThreshold(), 50.0f);

	// Repairs: a threshold off the slider either way, or broken.
	FMattekarLocalSettingsValues Broken = FMattekarLocalSettingsValues::FromSettings(*Settings);
	Broken.LowHealthWarningThreshold = 95.0f;
	Broken.Validate();
	TestEqual(TEXT("a threshold past the slider clamps to 75%"), Broken.LowHealthWarningThreshold, 75.0f);
	Broken.LowHealthWarningThreshold = 5.0f;
	Broken.Validate();
	TestEqual(TEXT("a threshold under the slider clamps to 25%"), Broken.LowHealthWarningThreshold, 25.0f);
	Broken.LowHealthWarningThreshold = std::numeric_limits<float>::quiet_NaN();
	Broken.Validate();
	TestEqual(TEXT("a broken threshold repairs to 50%"), Broken.LowHealthWarningThreshold, 50.0f);

	UAcSettingsModel* Model = NewObject<UAcSettingsModel>();
	Model->SetCommitted(FMattekarLocalSettingsValues::FromSettings(*Settings));
	Model->EditDraft().bLowHealthWarning = false;
	Model->EditDraft().LowHealthWarningThreshold = 30.0f;
	Model->RefreshDirty();
	TestTrue(TEXT("a change marks the draft dirty"), Model->IsDirty());
	Model->GetDraft().ApplyTo(*Settings);
	TestFalse(TEXT("apply reaches the switch"), Settings->GetLowHealthWarning());
	TestEqual(TEXT("apply reaches the threshold"), Settings->GetLowHealthWarningThreshold(), 30.0f);
	Model->SetDefaultsDraft();
	TestTrue(TEXT("Reset to defaults restores On"), Model->GetDraft().bLowHealthWarning);
	TestEqual(TEXT("Reset to defaults restores 50%"), Model->GetDraft().LowHealthWarningThreshold, 50.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarSettingsTerrainHighlightDistanceTest,
	"Mattekar.Settings.Startup.TerrainHighlightDistance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsTerrainHighlightDistanceTest::RunTest(const FString&)
{
	UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
	FConfigCacheIni Cache(EConfigCacheType::Temporary);
	const FString Filename(TEXT("TerrainHighlightDistanceTest.ini"));
	FConfigFile Empty;
	Cache.SetFile(Filename, &Empty);
	UObject::FLoadConfigParams Load;
	Load.ConfigSystem = &Cache;
	Load.Filename = Filename;
	Settings->ResetPlayerFacingDefaults();
	Settings->LoadConfig(Load);
	TestEqual(TEXT("profiles without a distance use 60 m"), Settings->GetTerrainHighlightDistance(), 60.0f);
	TestTrue(TEXT("and without colours, red, magenta and the normal opacity"),
		Settings->GetSlopeHighlightColor() == EAcTerrainHighlightColor::Red &&
		Settings->GetWaterHighlightColor() == EAcTerrainHighlightColor::Magenta &&
		Settings->GetTerrainHighlightOpacity() == 100.0f);

	UAcSettingsModel* Model = NewObject<UAcSettingsModel>();
	Model->SetCommitted(FMattekarLocalSettingsValues::FromSettings(*Settings));
	Model->EditDraft().TerrainHighlightDistance = 95.0f;
	Model->RefreshDirty();
	TestTrue(TEXT("changing the radius marks the draft dirty"), Model->IsDirty());
	Model->SetCommitted(Model->GetDraft());
	Model->EditDraft().SlopeHighlightColor = EAcTerrainHighlightColor::SkyBlue;
	Model->RefreshDirty();
	TestTrue(TEXT("so does a colour"), Model->IsDirty());
	Model->EditDraft().WaterHighlightColor = EAcTerrainHighlightColor::Orange;
	Model->EditDraft().TerrainHighlightOpacity = 70.0f;
	Model->GetDraft().ApplyTo(*Settings);
	Settings->SaveConfig(CPF_Config, *Filename, &Cache, false);
	Settings->ResetPlayerFacingDefaults();
	Settings->LoadConfig(Load);
	const FMattekarLocalSettingsValues Reloaded = FMattekarLocalSettingsValues::FromSettings(*Settings);
	TestEqual(TEXT("the saved radius loads into Settings"), Reloaded.TerrainHighlightDistance, 95.0f);
	TestTrue(TEXT("and so do the colours and the opacity"),
		Reloaded.SlopeHighlightColor == EAcTerrainHighlightColor::SkyBlue &&
		Reloaded.WaterHighlightColor == EAcTerrainHighlightColor::Orange && Reloaded.TerrainHighlightOpacity == 70.0f);
	Settings->SetSlopeHighlightColor(static_cast<EAcTerrainHighlightColor>(9));
	Settings->SetWaterHighlightColor(static_cast<EAcTerrainHighlightColor>(9));
	TestTrue(TEXT("a value that is no colour reads as the default"),
		Settings->GetSlopeHighlightColor() == EAcTerrainHighlightColor::Red &&
		Settings->GetWaterHighlightColor() == EAcTerrainHighlightColor::Magenta);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarSettingsDefaultCameraDistanceKeyTest,
	"Mattekar.Settings.Startup.DefaultCameraDistanceKey",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsDefaultCameraDistanceKeyTest::RunTest(const FString&)
{
	// #8415: the follow camera's default distance, 6 m (the distance it always had), saved with the player's settings.
	UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
	Settings->ResetPlayerFacingDefaults();
	TestEqual(TEXT("the distance defaults to 6 m"), Settings->GetDefaultCameraDistance(), 6.0f);

	FConfigCacheIni Cache(EConfigCacheType::Temporary);
	const FString Filename(TEXT("DefaultCameraDistanceKeyTest.ini"));
	FConfigFile Empty;
	Cache.SetFile(Filename, &Empty);
	Settings->SetDefaultCameraDistance(3.6f);
	Settings->SaveConfig(CPF_Config, *Filename, &Cache, false);
	UObject::FLoadConfigParams Load;
	Load.ConfigSystem = &Cache;
	Load.Filename = Filename;
	Settings->ResetPlayerFacingDefaults();
	Settings->LoadConfig(Load);
	TestEqual(TEXT("the distance round-trips (a relog keeps it)"), Settings->GetDefaultCameraDistance(), 3.6f);

	FMattekarLocalSettingsValues Broken = FMattekarLocalSettingsValues::FromSettings(*Settings);
	TestEqual(TEXT("the settings page reads it"), Broken.DefaultCameraDistance, 3.6f);
	Broken.DefaultCameraDistance = 40.0f;
	Broken.Validate();
	TestEqual(TEXT("a distance past the zoom clamps to 12 m"), Broken.DefaultCameraDistance, 12.0f);
	Broken.DefaultCameraDistance = std::numeric_limits<float>::quiet_NaN();
	Broken.Validate();
	TestEqual(TEXT("a broken distance repairs to 6 m"), Broken.DefaultCameraDistance, 6.0f);

	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Subsystem = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	Subsystem->SettingsModel = NewObject<UAcSettingsModel>(Subsystem);
	Subsystem->SettingsModel->SetCommitted(FMattekarLocalSettingsValues::FromSettings(*Settings));
	ON_SCOPE_EXIT { Subsystem->Deinitialize(); };
	Subsystem->SetDraftDefaultCameraDistance(4.47f);
	TestEqual(TEXT("a drag lands on a 0.2 m step"), Subsystem->SettingsModel->GetDraft().DefaultCameraDistance, 4.4f,
		0.001f);
	TestTrue(TEXT("a change marks the draft dirty"), Subsystem->SettingsModel->IsDirty());
	Subsystem->SetDraftDefaultCameraDistance(0.5f);
	TestEqual(TEXT("and never under the closest view"), Subsystem->SettingsModel->GetDraft().DefaultCameraDistance,
		1.2f, 0.001f);
	float Current = 0.0f;
	TestFalse(TEXT("with no camera there is no current distance to use"), Subsystem->GetCurrentCameraDistance(Current));
	Subsystem->SettingsModel->GetDraft().ApplyTo(*Settings);
	TestEqual(TEXT("apply reaches the saved setting"), Settings->GetDefaultCameraDistance(), 1.2f, 0.001f);
	Subsystem->SettingsModel->SetDefaultsDraft();
	TestEqual(TEXT("Reset to defaults restores 6 m"), Subsystem->SettingsModel->GetDraft().DefaultCameraDistance, 6.0f);
	return true;
}

// #10102: the check finds the engine benchmark's shaders and reports without anyone waiting for it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarSettingsQuietGpuCheckTest,
	"Mattekar.Settings.Startup.QuietGpuCheck",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsQuietGpuCheckTest::RunTest(const FString&)
{
	using EState = FMattekarQuietGpuCheck::EState;
	FMattekarQuietGpuCheck Check;
	TestTrue(TEXT("nothing is measured before it begins"), Check.Poll() == (FApp::CanEverRender() ? EState::Idle : EState::Unavailable));
	if (GUsingNullRHI || !FApp::CanEverRender())
	{
		AddInfo(TEXT("No graphics card in this run: the measuring half is skipped."));
		return true;
	}
	Check.Sample();
	Check.Sample();
	const double Deadline = FPlatformTime::Seconds() + 30.0;
	while (Check.Poll() == EState::Running && FPlatformTime::Seconds() < Deadline)
	{
		FlushRenderingCommands();
		FPlatformProcess::Sleep(0.01f);
	}
	TestTrue(TEXT("it reports"), Check.Poll() == EState::Done);
	TestTrue(TEXT("a GPU index"), Check.GetGpuPerfIndex() > 0.0f);
	return true;
}

// #10112: a first check that landed on the lowest tier is repeated once, unless the player changed the graphics since.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarSettingsHardwareCheckRepeatTest,
	"Mattekar.Settings.Startup.HardwareCheckRepeat",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsHardwareCheckRepeatTest::RunTest(const FString&)
{
	UMattekarPlayerSettings* Settings = NewObject<UMattekarPlayerSettings>();
	FConfigCacheIni Cache(EConfigCacheType::Temporary);
	const FString Filename(TEXT("HardwareCheckRepeatTest.ini"));
	FConfigFile Empty;
	Cache.SetFile(Filename, &Empty);
	UObject::FLoadConfigParams Load;
	Load.ConfigSystem = &Cache;
	Load.Filename = Filename;
	Settings->SetHardwareChecksLeft(1);
	Settings->SaveConfig(CPF_Config, *Filename, &Cache, false);
	Settings->SetHardwareChecksLeft(0);
	Settings->LoadConfig(Load);
	TestEqual(TEXT("the next start still knows of the repeat"), Settings->GetHardwareChecksLeft(), 1);

	using namespace MattekarHardwareBenchmark;
	const FIntPoint FullHd(1920, 1080);
	TestTrue(TEXT("a card just under High is measured again"), NeedsSecondSample(200.0f, FullHd, true));
	TestFalse(TEXT("one far under Medium is not"), NeedsSecondSample(36.0f, FullHd, true));
	TestFalse(TEXT("nor one that is on Epic already"), NeedsSecondSample(1000.0f, FullHd, true));
	const int32 AfterFirstStart = ChecksLeftAfter(UMattekarPlayerSettings::FirstStartHardwareChecksLeft, 0);
	TestEqual(TEXT("a first check on the lowest tier leaves one more"), AfterFirstStart, 1);
	TestEqual(TEXT("which is the last, whatever it finds"), ChecksLeftAfter(AfterFirstStart - 1, 0), 0);
	TestEqual(TEXT("and any other tier leaves none"), ChecksLeftAfter(UMattekarPlayerSettings::FirstStartHardwareChecksLeft, 1), 0);

	const FMattekarLocalSettingsValues Before;
	FMattekarLocalSettingsValues After;
	After.BrightnessEV = 0.4f;
	After.MusicVolume = 0.2f;
	TestTrue(TEXT("the first start's Brightness question and other pages are no graphics change"), Before.GraphicsEquals(After));
	After.WaterQuality = EAcWaterQuality::Low;
	TestFalse(TEXT("a quality row is"), Before.GraphicsEquals(After));
	After = Before;
	After.bDepthOfFieldEnabled = !Before.bDepthOfFieldEnabled;
	TestFalse(TEXT("and so is a switch on the Graphics page"), Before.GraphicsEquals(After));

	UMattekarSettingsSubsystem* Subsystem = NewObject<UMattekarSettingsSubsystem>(NewObject<UGameInstance>());
	ON_SCOPE_EXIT { Subsystem->Deinitialize(); };
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Subsystem);
	Model->SetDraftOverallPreset(1);
	Model->SetCommitted(Model->GetDraft());
	Model->SetEngineCommitted(Model->GetDraftEngine());
	FAcSettingsWidgetTestAccess::FinishStartupCheck(*Subsystem, *Model, 1);
	TestEqual(TEXT("a check that agrees changes nothing"), Model->GetDraftOverallPreset(), 1);
	TestTrue(TEXT("and says nothing"), Model->GetStatusText().IsEmpty());
	return true;
}

#endif
