#include "MattekarPlayerSettings.h"

#include "AcBridgeLog.h"
#include "AcSettingsModel.h"
#include "AcUiPresentation.h"
#include "MattekarGameUserSettings.h"
#include "MattekarPlayerSettingsMigration.h"
#include "MattekarSeasonChoice.h"
#include "MattekarSettingsBootstrap.h"

#include "CoreGlobals.h"
#include "Engine/Engine.h"
#include "Scalability.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigContext.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace
{
	FString MattekarUserIni;
	bool bMattekarUserIniLoaded = false;
	bool bSettingsMigrationCompleted = false;
	TOptional<FMattekarProfileProbe> PreGenerationProfileProbe;
	TOptional<EMattekarProfileLoadAction> LastProfileLoadAction;
	// Retains the branch-specific error from the last LoadAndMigrate failure so a later
	// SaveValidated can name the real startup cause instead of the bare migration line.
	// Cleared on a successful load. In the packaged player this failure has no other
	// surface (the status text set in the subsystem is never rendered), so it is also
	// logged at Error level at each failure site (issue #1449).
	FString LastLoadError;
	const TCHAR* LegacyWeatherSection = TEXT("/Script/AcBridge.AcWeatherUserSettings");
	const TCHAR* HudLayoutSection = TEXT("Mattekar.HudLayout");
	const TCHAR* CharacterSheetSection = TEXT("Mattekar.CharacterSheet");

	void ApplyScalabilityState(FConfigCacheIni& Config, const FString& Filename)
	{
		// Mattekar's pair is player authority even when exercised through PIE. Persist to
		// the candidate GameUserSettings.ini deliberately; GEditorSettingsIni is not part
		// of the runtime pair and must never become a third settings owner.
		const Scalability::FQualityLevels State = Scalability::GetQualityLevels();
		const TCHAR* Section = TEXT("ScalabilityGroups");
		Config.SetFloat(Section, TEXT("sg.ResolutionQuality"),
			MattekarResolutionScale::Normalize(State.ResolutionQuality), Filename);
		Config.SetInt(Section, TEXT("sg.ViewDistanceQuality"), State.ViewDistanceQuality, Filename);
		Config.SetInt(Section, TEXT("sg.AntiAliasingQuality"), State.AntiAliasingQuality, Filename);
		Config.SetInt(Section, TEXT("sg.ShadowQuality"), State.ShadowQuality, Filename);
		Config.SetInt(Section, TEXT("sg.GlobalIlluminationQuality"), State.GlobalIlluminationQuality, Filename);
		Config.SetInt(Section, TEXT("sg.ReflectionQuality"), State.ReflectionQuality, Filename);
		Config.SetInt(Section, TEXT("sg.PostProcessQuality"), State.PostProcessQuality, Filename);
		Config.SetInt(Section, TEXT("sg.TextureQuality"), State.TextureQuality, Filename);
		Config.SetInt(Section, TEXT("sg.EffectsQuality"), State.EffectsQuality, Filename);
		Config.SetInt(Section, TEXT("sg.FoliageQuality"), State.FoliageQuality, Filename);
		Config.SetInt(Section, TEXT("sg.ShadingQuality"), State.ShadingQuality, Filename);
		Config.SetInt(Section, TEXT("sg.LandscapeQuality"), State.LandscapeQuality, Filename);
	}

	void AdoptCandidate(FConfigFile& Cached, const FConfigFile& Candidate)
	{
		FConfigBranch* Branch = Cached.Branch;
		Cached = Candidate;
		Cached.Branch = Branch;
		Cached.Dirty = false;
		Cached.NoSave = true;
	}

	// #8707: only the journaled commit writes the pair. An engine flush of either branch (the editor's
	// exit flush, a GConfig->Flush of GameUserSettings) would write it behind the journal, in the
	// engine's diff-only form, and the next launch would report the drift as settings corruption.
	void KeepPairOutOfEngineFlush(FConfigFile& Game, FConfigFile& Mattekar)
	{
		Game.NoSave = true;
		Mattekar.NoSave = true;
	}
}

// Loads the player's file into GConfig without generation. LoadAndMigrate classifies the
// load from PreGenerationProfileProbe, so whoever calls this must have probed the same
// bytes first (ResolveMattekarUserIni, ReloadUserLayerForProof).
static bool LoadUserLayerIntoConfig()
{
	FConfigContext Context = FConfigContext::ForceReloadIntoGConfig();
	Context.bWriteDestIni = false;
	FString LoadedFilename;
	if (!Context.Load(TEXT("MattekarUser"), LoadedFilename))
	{
		return false;
	}
	MattekarUserIni = MoveTemp(LoadedFilename);
	FPaths::NormalizeFilename(MattekarUserIni);
	return true;
}

namespace
{
	bool ResolveMattekarUserIni()
	{
		if (bMattekarUserIniLoaded)
		{
			return true;
		}
		if (MattekarUserIni.IsEmpty())
		{
			MattekarUserIni = FConfigCacheIni::GetDestIniFilename(
				TEXT("MattekarUser"), nullptr, *FPaths::GeneratedConfigDir());
			FPaths::NormalizeFilename(MattekarUserIni);
		}
		if (!PreGenerationProfileProbe.IsSet())
		{
			PreGenerationProfileProbe =
				MattekarPlayerSettingsMigration::ProbeUserLayer(MattekarUserIni);
		}
		bMattekarUserIniLoaded = LoadUserLayerIntoConfig();
		return bMattekarUserIniLoaded;
	}

	bool ParseLegacyQuality(const FString& Value, EAcWeatherQuality& OutQuality)
	{
		FString Normalized = Value;
		Normalized.TrimStartAndEndInline();
		Normalized.ToLowerInline();
		if (Normalized.EndsWith(TEXT("off")) || Normalized == TEXT("0"))
		{
			OutQuality = EAcWeatherQuality::Off;
			return true;
		}
		if (Normalized.EndsWith(TEXT("low")) || Normalized == TEXT("1"))
		{
			OutQuality = EAcWeatherQuality::Low;
			return true;
		}
		if (Normalized.EndsWith(TEXT("high")) || Normalized == TEXT("2"))
		{
			OutQuality = EAcWeatherQuality::High;
			return true;
		}
		if (Normalized.EndsWith(TEXT("ultra")) || Normalized == TEXT("3"))
		{
			OutQuality = EAcWeatherQuality::Ultra;
			return true;
		}
		return false;
	}

	bool CopyPanelSection(FConfigFile& Source, FConfigFile& Target, const TCHAR* SectionName)
	{
		const FString Name(SectionName);
		const FConfigSection* Existing = Source.FindSection(Name);
		if (Existing == nullptr)
		{
			return false;
		}
		if (!Target.Contains(Name))
		{
			Target.Add(Name, *Existing);
		}
		return true;
	}
}

UMattekarPlayerSettings* UMattekarPlayerSettings::Get()
{
	UMattekarPlayerSettings* Settings = GetMutableDefault<UMattekarPlayerSettings>();
	Settings->ValidateValues();
	return Settings;
}

const FString& UMattekarPlayerSettings::GetUserConfigFilename()
{
	ResolveMattekarUserIni();
	return MattekarUserIni;
}

FString UMattekarPlayerSettings::GetRecoveryNotice(const EMattekarSettingsRecoveryOutcome Outcome)
{
	// Both files were whole and only differed from the last save: an edit by hand or an old copy put back.
	if (Outcome == EMattekarSettingsRecoveryOutcome::CommittedActivePreserved ||
		Outcome == EMattekarSettingsRecoveryOutcome::CommittedBaselineReclassified)
	{
		return TEXT("Your settings files were changed outside the game. "
			"Please check that your settings are as you want them.");
	}
	return TEXT("Some of your settings files were missing or damaged and had to be repaired. "
		"Please check that your settings are as you want them.");
}

bool UMattekarPlayerSettings::LoadAndMigrate(
	FString& OutError,
	FString& OutWarning)
{
	OutError.Reset();
	OutWarning.Reset();
	LastLoadError.Reset();
	// Every failure return logs at Error level and retains the message: in the packaged
	// player this is the only surface for a startup load failure (issue #1449).
	auto FailLoad = [&OutError]() -> bool
	{
		UE_LOG(LogAcUi, Error,
			TEXT("Mattekar settings LoadAndMigrate failed: %s"), *OutError);
		LastLoadError = OutError;
		return false;
	};
	const FMattekarSettingsBootstrapStatus& Bootstrap =
		FMattekarSettingsBootstrap::GetStatus();
	if (!Bootstrap.bRecoveryAttempted || !Bootstrap.bAvailable)
	{
		OutError = Bootstrap.Error.IsEmpty()
			? TEXT("Settings persistence is unavailable until Mattekar restarts")
			: FString::Printf(
				TEXT("Settings persistence is unavailable until Mattekar restarts: %s"),
				*Bootstrap.Error);
		return FailLoad();
	}
	if (GConfig == nullptr || !ResolveMattekarUserIni())
	{
		OutError = TEXT("MattekarUser config branch is unavailable");
		return FailLoad();
	}
	check(PreGenerationProfileProbe.IsSet());
	const FMattekarProfileProbe& ProfileProbe = PreGenerationProfileProbe.GetValue();
	const EMattekarProfileLoadAction ProfileLoadAction =
		MattekarPlayerSettingsMigration::Classify(ProfileProbe);
	LastProfileLoadAction = ProfileLoadAction;
	const bool bRecoveredProfile =
		ProfileLoadAction == EMattekarProfileLoadAction::RecoverClassic;

	UMattekarPlayerSettings* Settings = GetMutableDefault<UMattekarPlayerSettings>();
	UMattekarGameUserSettings* EngineSettings = GEngine != nullptr
		? Cast<UMattekarGameUserSettings>(GEngine->GetGameUserSettings()) : nullptr;
	if (EngineSettings == nullptr)
	{
		OutError = TEXT("Mattekar GameUserSettings owner is unavailable");
		return FailLoad();
	}
	Settings->LoadConfig(Settings->GetClass(), *MattekarUserIni);
	// ADR 0060: the switches are plain keys, not UPROPERTYs. A missing key reads ticked; an old
	// three-way value migrates and an unknown one repairs, each publishing once.
	bool bModernSettingsRepaired = false;
	if (const FConfigFile* UserLayer = GConfig->Find(MattekarUserIni))
	{
		Settings->SetModernSettings(MattekarModernBehaviours::ReadFromConfig(*UserLayer,
			MattekarPlayerSettingsCodec::SettingsSection, MattekarModernBehaviours::Registered(),
			bModernSettingsRepaired));
		Settings->ReadSeasonChoice(*UserLayer);
	}
	if (ProfileLoadAction == EMattekarProfileLoadAction::PreserveV7 ||
		ProfileLoadAction == EMattekarProfileLoadAction::MigrateV6ToV7)
	{
		if (ProfileProbe.bV6BiomeQualityRepaired)
		{
			Settings->BiomeDressingQuality = EAcBiomeDressingQuality::High;
		}
		if (ProfileProbe.bV6WaterQualityRepaired)
		{
			Settings->WaterQuality = EAcWaterQuality::High;
		}
		// #4534: a profile written before Character Detail existed keeps the detail its Overall Quality implies
		// rather than everyone jumping to High; an invalid value repairs the same way.
		Settings->CharacterDetail = MattekarPlayerSettingsCodec::ResolveLoadedCharacterDetail(
			ProfileProbe, Settings->CharacterDetail, EngineSettings->GetOverallScalabilityLevel());
	}
	if (ProfileLoadAction == EMattekarProfileLoadAction::FreshV7)
	{
		Settings->SetRenditionSelection(FMattekarRenditionSelection::Uniform(
			MattekarFreshProfileRendition));
		Settings->bReduceEnvironmentalMotion = false;
		Settings->ProfileOriginV1 = EMattekarProfileOriginV1::FreshV5;
		Settings->BiomeDressingQuality = EAcBiomeDressingQuality::High;
		Settings->WaterQuality = EAcWaterQuality::High;
		Settings->CharacterDetail = EAcCharacterDetail::High;
		Settings->bSurfaceDetailEnabled = true;
	}
	else if (ProfileLoadAction == EMattekarProfileLoadAction::MigrateV5ToV7)
	{
		MattekarPlayerSettingsCodec::ApplyV5QualityMigration(
			MattekarUserIni, EngineSettings->GetOverallScalabilityLevel(), *Settings);
		Settings->bSurfaceDetailEnabled = true;
	}
	else if (ProfileLoadAction == EMattekarProfileLoadAction::MigrateV6ToV7)
	{
		Settings->bSurfaceDetailEnabled = true;
	}
	else if (ProfileLoadAction == EMattekarProfileLoadAction::MigratePreV5 ||
		ProfileLoadAction == EMattekarProfileLoadAction::RecoverClassic)
	{
		Settings->SetRenditionSelection(FMattekarRenditionSelection::Uniform(
			EMattekarRendition::Classic));
		Settings->bReduceEnvironmentalMotion = false;
		Settings->ProfileOriginV1 = EMattekarProfileOriginV1::MigratedPreV5;
		Settings->BiomeDressingQuality = EAcBiomeDressingQuality::High;
		Settings->WaterQuality = EAcWaterQuality::High;
		Settings->CharacterDetail = EAcCharacterDetail::High;
		Settings->bSurfaceDetailEnabled = true;
	}

	FConfigFile* Source = GConfig->Find(GGameUserSettingsIni);
	FConfigFile* Target = GConfig->Find(MattekarUserIni);
	if (Source == nullptr || Target == nullptr)
	{
		OutError = TEXT("settings migration could not load both config files");
		Settings->ValidateValues();
		return FailLoad();
	}
	KeepPairOutOfEngineFlush(*Source, *Target);

	const bool bHadHudLayout = CopyPanelSection(*Source, *Target, HudLayoutSection);
	const bool bHadCharacterSheet =
		CopyPanelSection(*Source, *Target, CharacterSheetSection);
	const bool bHadLegacyWeather = Source->Contains(FString(LegacyWeatherSection));
	if (bHadHudLayout || bHadCharacterSheet)
	{
		Target->Dirty = true;
	}

	FString ExistingWeatherQuality;
	if (!GConfig->GetString(MattekarPlayerSettingsCodec::SettingsSection, TEXT("WeatherQuality"),
		ExistingWeatherQuality, MattekarUserIni))
	{
		FString LegacyQuality;
		EAcWeatherQuality ParsedQuality = EAcWeatherQuality::High;
		if (GConfig->GetString(LegacyWeatherSection, TEXT("Quality"),
			LegacyQuality, GGameUserSettingsIni) &&
			ParseLegacyQuality(LegacyQuality, ParsedQuality))
		{
			Settings->WeatherQuality = ParsedQuality;
		}
	}

	bool ExistingReducedFlashes = false;
	if (!GConfig->GetBool(MattekarPlayerSettingsCodec::SettingsSection, TEXT("bReduceLightningFlashes"),
		ExistingReducedFlashes, MattekarUserIni))
	{
		bool LegacyReducedFlashes = false;
		if (GConfig->GetBool(LegacyWeatherSection, TEXT("bReduceLightningFlashes"),
			LegacyReducedFlashes, GGameUserSettingsIni))
		{
			Settings->bReduceLightningFlashes = LegacyReducedFlashes;
		}
	}

	const FMattekarLocalSettingsValues LoadedValues =
		FMattekarLocalSettingsValues::FromSettings(*Settings);
	Settings->ValidateValues();
	const bool bValuesRepaired =
		!LoadedValues.Equals(FMattekarLocalSettingsValues::FromSettings(*Settings));
	Settings->SettingsSchemaVersion = CurrentSchemaVersion;
	if (bHadHudLayout)
	{
		Source->Remove(FString(HudLayoutSection));
	}
	if (bHadCharacterSheet)
	{
		Source->Remove(FString(CharacterSheetSection));
	}
	Source->Remove(FString(LegacyWeatherSection));
	if (bHadHudLayout || bHadCharacterSheet || bHadLegacyWeather)
	{
		Source->Dirty = true;
	}
	bSettingsMigrationCompleted = true;
	// Additive defaults are inherited in memory. A current profile needs no startup
	// publication: serializing the whole object would add keys (and discard comments)
	// even though the player changed nothing. Real migrations and repairs still commit.
	const bool bNeedsPublication = ProfileLoadAction != EMattekarProfileLoadAction::PreserveV7 ||
		bHadHudLayout || bHadCharacterSheet || bHadLegacyWeather || bValuesRepaired || bModernSettingsRepaired ||
		ProfileProbe.bV6BiomeQualityRepaired || ProfileProbe.bV6WaterQualityRepaired ||
		ProfileProbe.bCharacterDetailDerived;
	if (bNeedsPublication && !CommitCurrentPair(*EngineSettings, OutError))
	{
		bSettingsMigrationCompleted = false;
		return FailLoad();
	}
	// The pre-generation classification is consumed once. Refresh it from the
	// transaction-published v7 user layer so an explicit second load in this process
	// is idempotent and preserves any subsequently committed child choices.
	PreGenerationProfileProbe =
		MattekarPlayerSettingsMigration::ProbeUserLayer(MattekarUserIni);

	if (bRecoveredProfile)
	{
		OutWarning = TEXT("Existing presentation settings were corrupt or unsupported; "
			"Classic rendition values were recovered");
	}
	if (ProfileProbe.bV6BiomeQualityRepaired || ProfileProbe.bV6WaterQualityRepaired)
	{
		const FString RepairWarning = FString::Printf(
			TEXT("Invalid %s quality value%s repaired to High"),
			ProfileProbe.bV6BiomeQualityRepaired && ProfileProbe.bV6WaterQualityRepaired
				? TEXT("biome and water")
				: ProfileProbe.bV6BiomeQualityRepaired ? TEXT("biome") : TEXT("water"),
			ProfileProbe.bV6BiomeQualityRepaired && ProfileProbe.bV6WaterQualityRepaired
				? TEXT("s were") : TEXT(" was"));
		OutWarning = OutWarning.IsEmpty()
			? RepairWarning : OutWarning + TEXT(". ") + RepairWarning;
	}
	if (Bootstrap.bReportedCorruption)
	{
		const FString RecoveryWarning = GetRecoveryNotice(Bootstrap.RecoveryOutcome);
		OutWarning = OutWarning.IsEmpty()
			? RecoveryWarning : OutWarning + TEXT(". ") + RecoveryWarning;
	}
	return true;
}

bool UMattekarPlayerSettings::SaveValidated(FString& OutError)
{
	OutError.Reset();
	if (!bSettingsMigrationCompleted)
	{
		OutError = LastLoadError.IsEmpty()
			? FString(TEXT("MattekarUser settings must finish migration before saving"))
			: FString::Printf(
				TEXT("MattekarUser settings must finish migration before saving; "
					"startup load failed: %s"),
				*LastLoadError);
		return false;
	}
	if (GConfig == nullptr || !ResolveMattekarUserIni())
	{
		OutError = TEXT("MattekarUser config branch is unavailable");
		return false;
	}
	ValidateValues();
	SettingsSchemaVersion = CurrentSchemaVersion;
	UMattekarGameUserSettings* EngineSettings = GEngine != nullptr
		? Cast<UMattekarGameUserSettings>(GEngine->GetGameUserSettings()) : nullptr;
	if (EngineSettings == nullptr)
	{
		OutError = TEXT("Mattekar GameUserSettings owner is unavailable");
		return false;
	}
	return CommitCurrentPair(*EngineSettings, OutError);
}

bool UMattekarPlayerSettings::FlushUserConfig(FString& OutError)
{
	OutError.Reset();
	if (GConfig == nullptr || !ResolveMattekarUserIni())
	{
		OutError = TEXT("MattekarUser config branch is unavailable");
		UE_LOG(LogAcUi, Error, TEXT("%s"), *OutError);
		return false;
	}
	UMattekarGameUserSettings* EngineSettings = GEngine != nullptr
		? Cast<UMattekarGameUserSettings>(GEngine->GetGameUserSettings()) : nullptr;
	if (EngineSettings == nullptr)
	{
		OutError = TEXT("Mattekar GameUserSettings owner is unavailable");
		UE_LOG(LogAcUi, Error, TEXT("%s"), *OutError);
		return false;
	}
	return CommitCurrentPair(*EngineSettings, OutError);
}

bool UMattekarPlayerSettings::CommitCurrentPair(
	UMattekarGameUserSettings& EngineSettings,
	FString& OutError)
{
	OutError.Reset();
	if (GConfig == nullptr || !ResolveMattekarUserIni())
	{
		OutError = TEXT("both settings config branches must be available before publication");
		return false;
	}
	FConfigFile* CachedGame = GConfig->Find(GGameUserSettingsIni);
	FConfigFile* CachedMattekar = GConfig->Find(MattekarUserIni);
	if (CachedGame == nullptr || CachedMattekar == nullptr)
	{
		OutError = TEXT("both settings config files must be loaded before publication");
		return false;
	}
	// A reload since the load replaced the branches.
	KeepPairOutOfEngineFlush(*CachedGame, *CachedMattekar);
	UMattekarPlayerSettings* PlayerSettings =
		GetMutableDefault<UMattekarPlayerSettings>();
	if (!bSettingsMigrationCompleted)
	{
		OutError = TEXT("MattekarUser settings must finish migration before publication");
		return false;
	}
	const FMattekarSettingsBootstrapStatus& Bootstrap =
		FMattekarSettingsBootstrap::GetStatus();
	FString GeneratedConfigRoot;
	if (!FMattekarSettingsBootstrap::ResolveGeneratedConfigRoot(
			GeneratedConfigRoot, OutError))
	{
		return false;
	}
	FString OwnerRoot = Bootstrap.RootDirectory;
	FPaths::NormalizeDirectoryName(OwnerRoot);
	if (!GeneratedConfigRoot.Equals(OwnerRoot, ESearchCase::IgnoreCase))
	{
		OutError = FString::Printf(
			TEXT("generated config root does not match the transaction owner: %s vs %s"),
			*GeneratedConfigRoot, *OwnerRoot);
		return false;
	}
	if (!FMattekarSettingsBootstrap::ValidateConfigCachePaths(
			GGameUserSettingsIni, MattekarUserIni, OutError))
	{
		return false;
	}
	const FString RuntimeGameKey =
		GConfig->GetConfigFilename(TEXT("GameUserSettings"));
	const FString RuntimeMattekarKey =
		GConfig->GetConfigFilename(TEXT("MattekarUser"));
	if (GConfig->Find(RuntimeGameKey) != CachedGame ||
		GConfig->Find(RuntimeMattekarKey) != CachedMattekar)
	{
		OutError = FString::Printf(
			TEXT("runtime config-cache branches do not match the pair candidates: %s, %s"),
			*RuntimeGameKey, *RuntimeMattekarKey);
		return false;
	}

	if (!GIsAutomationTesting)
	{
		// Between two automation tests the theme in memory is the tests' own, not the developer's.
		AcUiPresentation::ReleaseTestThemeHold();
	}
	FConfigCacheIni CandidateCache(EConfigCacheType::Temporary);
	CandidateCache.DisableFileOperations();
	ON_SCOPE_EXIT
	{
		// Temporary caches never flush to disk, but their destructor still asks Flush()
		// to discard cached branches. Re-enable operations so that teardown stays silent.
		CandidateCache.EnableFileOperations();
	};
	CandidateCache.SetFile(GGameUserSettingsIni, CachedGame);
	CandidateCache.SetFile(MattekarUserIni, CachedMattekar);
	EngineSettings.SaveConfig(CPF_Config, *GGameUserSettingsIni, &CandidateCache, false);
	PlayerSettings->SaveConfig(CPF_Config, *MattekarUserIni, &CandidateCache, false);
	ApplyScalabilityState(CandidateCache, GGameUserSettingsIni);

	FConfigFile* CandidateGame = CandidateCache.Find(GGameUserSettingsIni);
	FConfigFile* CandidateMattekar = CandidateCache.Find(MattekarUserIni);
	if (CandidateGame == nullptr || CandidateMattekar == nullptr)
	{
		OutError = TEXT("settings candidates could not be materialized in memory");
		return false;
	}
	MattekarModernBehaviours::WriteToConfig(*CandidateMattekar, MattekarPlayerSettingsCodec::SettingsSection,
		MattekarModernBehaviours::Registered(), PlayerSettings->GetModernSettings());
	if (PlayerSettings->HasExplicitSeasonChoice())
	{
		MattekarSeasonChoice::Write(*CandidateMattekar, MattekarPlayerSettingsCodec::SettingsSection,
			PlayerSettings->GetSeasonSetting(), PlayerSettings->GetPreservedSeasonTokens());
	}
	const FMattekarV7UserLayer V7Values =
		MattekarPlayerSettingsCodec::CaptureV7UserLayer(*PlayerSettings);
	MattekarPlayerSettingsCodec::ApplyDurableV7Keys(*CandidateMattekar, V7Values);

	TArray<uint8> GameBytes;
	TArray<uint8> MattekarBytes;
	if (!MattekarPlayerSettingsCodec::SerializeConfigCandidate(
			*CandidateGame, GGameUserSettingsIni, nullptr, GameBytes, OutError) ||
		!MattekarPlayerSettingsCodec::SerializeConfigCandidate(
			*CandidateMattekar, MattekarUserIni, &V7Values, MattekarBytes, OutError))
	{
		return false;
	}

	FMattekarSettingsApplyRecord Record;
	EMattekarSettingsApplyFailure Failure = EMattekarSettingsApplyFailure::Unavailable;
	if (!FMattekarSettingsBootstrap::CommitPair(
		GameBytes, MattekarBytes, Record, OutError, Failure))
	{
		if (Failure == EMattekarSettingsApplyFailure::LockContention)
		{
			OutError = FString::Printf(
				TEXT("another settings writer is busy; retry Apply: %s"), *OutError);
		}
		else
		{
			CachedGame->Dirty = false;
			CachedMattekar->Dirty = false;
			OutError = FString::Printf(
				TEXT("settings persistence is unavailable until Mattekar restarts: %s"),
				*OutError);
		}
		return false;
	}

	AdoptCandidate(*CachedGame, *CandidateGame);
	AdoptCandidate(*CachedMattekar, *CandidateMattekar);
	// Once written, the token stays authoritative: later saves must keep it current, not leave it stale.
	PlayerSettings->bSeasonTokenOnDisk = PlayerSettings->HasExplicitSeasonChoice();
	PreGenerationProfileProbe =
		MattekarPlayerSettingsMigration::ProbeUserLayer(MattekarUserIni);
	return true;
}

bool UMattekarPlayerSettings::IsMigrationCompleted()
{
	return bSettingsMigrationCompleted;
}

void UMattekarPlayerSettings::ReadSeasonChoice(const FConfigFile& UserLayer)
{
	// #8025, ADR 0062 section 11: the season setting by actual key presence. Nothing is rewritten for it: the next
	// real save writes the explicit tokens.
	const MattekarSeasonChoice::FResolved Season =
		MattekarSeasonChoice::Resolve(UserLayer, MattekarPlayerSettingsCodec::SettingsSection, bWinterEnabled);
	const bool bLegacyWinter = bWinterEnabled;
	SetSeasonSetting(Season.Setting, Season.Preserved);
	// Keep the loaded checkbox as it was until a save writes the mirror, so loading alone changes nothing.
	bWinterEnabled = bLegacyWinter;
	// A legacy-only profile stays token-free through a startup publication (a migration or an unrelated repair),
	// so an older build's later checkbox change still decides when the player comes back.
	bSeasonTokenOnDisk = Season.bExplicit;
	LegacySeasonSetting = Season.Setting;
}

#if WITH_DEV_AUTOMATION_TESTS
bool UMattekarPlayerSettings::ReadSeasonChoiceForProof()
{
	const FConfigFile* UserLayer = GConfig->Find(MattekarUserIni);
	if (!UserLayer)
	{
		return false;
	}
	Get()->ReadSeasonChoice(*UserLayer);
	return true;
}

bool UMattekarPlayerSettings::ReloadUserLayerForProof()
{
	// #4537: a pair published behind the owner's back (FMattekarSettingsBootstrap::CommitPair
	// directly) leaves the cached probe describing the previous file. Probe and load together, as
	// the first resolve does, so the next LoadAndMigrate classifies the file it reads.
	if (!bMattekarUserIniLoaded)
	{
		return ResolveMattekarUserIni();
	}
	PreGenerationProfileProbe =
		MattekarPlayerSettingsMigration::ProbeUserLayer(MattekarUserIni);
	return LoadUserLayerIntoConfig();
}

bool UMattekarPlayerSettings::ReadUserLayerForProof(
	const FString& Filename,
	FMattekarRenditionSelection& OutRenditions,
	EMattekarProfileOriginV1& OutOrigin)
{
	FMattekarV7UserLayer UserLayer;
	if (!MattekarPlayerSettingsMigration::ReadUserLayer(Filename, UserLayer))
	{
		return false;
	}
	OutRenditions = UserLayer.Renditions;
	OutOrigin = UserLayer.Origin;
	return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
TOptional<EMattekarProfileLoadAction>
MattekarPlayerSettingsMigration::GetLastProfileLoadActionForProof()
{
	return LastProfileLoadAction;
}
#endif
