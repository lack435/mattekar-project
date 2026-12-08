#include "MattekarSettingsBootstrap.h"

#include "MattekarSettingsTestIsolation.h"
#include "MattekarSwapchainProviderArbiter.h"

#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigContext.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogMattekarSettingsBootstrapOwner, Log, All);

namespace
{
	FMattekarSettingsBootstrapStatus BootstrapStatus;

	// The cookless raster renderer profile (dynamic GI / reflections / mesh distance fields off)
	// is a single source of truth in DefaultEngine.ini's [/Script/Engine.RendererSettings], read
	// identically by editor, Development, and Shipping. It used to be re-established here under
	// UE_BUILD_SHIPPING (and via a command-line -ini profile for the editor/Development launchers);
	// that per-config branching diverged -- a bare editor launch got neither -- so it now lives in
	// the INI alone. See ADR 0033.

	const TCHAR* DefaultGameUserIni =
		TEXT("[/Script/AcBridge.MattekarGameUserSettings]\n")
		TEXT("bUseVSync=False\n")
		TEXT("ResolutionSizeX=1280\n")
		TEXT("ResolutionSizeY=720\n")
		TEXT("LastUserConfirmedResolutionSizeX=1280\n")
		TEXT("LastUserConfirmedResolutionSizeY=720\n")
		TEXT("FullscreenMode=1\n")
		TEXT("LastConfirmedFullscreenMode=1\n")
		TEXT("PreferredFullscreenMode=1\n")
		TEXT("Version=5\n")
		TEXT("FrameRateLimit=0.000000\n")
		TEXT("\n")
		TEXT("[ScalabilityGroups]\n")
		TEXT("sg.ResolutionQuality=100.000000\n")
		TEXT("sg.ViewDistanceQuality=2\n")
		TEXT("sg.AntiAliasingQuality=2\n")
		TEXT("sg.ShadowQuality=2\n")
		TEXT("sg.GlobalIlluminationQuality=2\n")
		TEXT("sg.ReflectionQuality=2\n")
		TEXT("sg.PostProcessQuality=2\n")
		TEXT("sg.TextureQuality=2\n")
		TEXT("sg.EffectsQuality=2\n")
		TEXT("sg.FoliageQuality=2\n")
		TEXT("sg.ShadingQuality=2\n")
		TEXT("sg.LandscapeQuality=2\n");

	const TCHAR* ConservativeRepairMattekarUserTemplate =
		TEXT("[/Script/AcBridge.MattekarPlayerSettings]\n")
		TEXT("SettingsSchemaVersion=7\n")
		TEXT("BiomeDressingQuality=High\n")
		TEXT("WaterQuality=High\n")
		TEXT("CharacterDetail=High\n")
		TEXT("bSurfaceDetailEnabled=True\n")
		TEXT("WorldArtRendition=Classic\n")
		TEXT("CharactersRendition=Classic\n")
		TEXT("AnimationRendition=Classic\n")
		TEXT("EffectsRendition=Classic\n")
		TEXT("InterfaceArtRendition=Classic\n")
		TEXT("AudioSourcesRendition=Classic\n")
		TEXT("EnvironmentRendition=Classic\n")
		TEXT("WaterRendition=Classic\n")
		TEXT("bReduceEnvironmentalMotion=False\n")
		TEXT("ProfileOriginV1=MigratedPreV5\n");

	FString ConservativeRepairMattekarUserIni()
	{
		// Repair material pins only the durable v5 rendition identity. Omitting ordinary
		// settings is deliberate: class defaults supply them, while a surviving pre-v5
		// GameUserSettings.ini can still migrate legacy weather and accessibility values.
		return FString(ConservativeRepairMattekarUserTemplate);
	}

	TArray<uint8> Utf8Bytes(const FString& Text)
	{
		FTCHARToUTF8 Utf8(*Text);
		TArray<uint8> Bytes;
		Bytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		return Bytes;
	}

	void ResolveGeneratedConfigPaths(
		FString& OutGameUserPath,
		FString& OutMattekarUserPath)
	{
		OutGameUserPath = FConfigCacheIni::GetDestIniFilename(
			TEXT("GameUserSettings"), nullptr, *FPaths::GeneratedConfigDir());
		OutGameUserPath = FPaths::ConvertRelativePathToFull(OutGameUserPath);
		FPaths::NormalizeFilename(OutGameUserPath);
		OutMattekarUserPath = FConfigCacheIni::GetDestIniFilename(
			TEXT("MattekarUser"), nullptr, *FPaths::GeneratedConfigDir());
		OutMattekarUserPath = FPaths::ConvertRelativePathToFull(OutMattekarUserPath);
		FPaths::NormalizeFilename(OutMattekarUserPath);
	}

	bool ConfigCacheKeyTargets(
		const FString& Key,
		const TCHAR* BaseName,
		const FString& ExpectedPath,
		bool bAllowBaseName)
	{
		// Known configs may use their base name as the cache key. Custom configs use the
		// generated destination path. The config cache stores that path absolute in the
		// editor but relative to the process base directory in a packaged build (e.g.
		// "../../../Mattekar/Saved/Config/Windows/MattekarUser.ini"). Resolve either form
		// to a full path -- exactly as ResolveGeneratedConfigPaths produced ExpectedPath --
		// before comparing, so the packaged relative key is validated rather than rejected
		// (issue #1449).
		if (bAllowBaseName && Key.Equals(BaseName, ESearchCase::IgnoreCase))
		{
			return true;
		}
		FString NormalizedKey = FConfigCacheIni::NormalizeConfigIniPath(Key);
		NormalizedKey = FPaths::ConvertRelativePathToFull(NormalizedKey);
		FPaths::NormalizeFilename(NormalizedKey);
		return NormalizedKey.Equals(ExpectedPath, ESearchCase::IgnoreCase);
	}

	bool ReloadGameUserSettingsBranch(FString& OutError)
	{
		if (GConfig == nullptr)
		{
			OutError = TEXT("global config cache is unavailable after settings recovery");
			return false;
		}
		FConfigContext Context = FConfigContext::ForceReloadIntoGConfig();
		Context.bWriteDestIni = false;
		if (!Context.Load(TEXT("GameUserSettings")))
		{
			OutError = TEXT("GameUserSettings config branch could not reload after recovery");
			return false;
		}
		return true;
	}
}

const FMattekarSettingsBootstrapStatus& FMattekarSettingsBootstrap::GetStatus()
{
	return BootstrapStatus;
}

bool FMattekarSettingsBootstrap::ResolveGeneratedConfigRoot(
	FString& OutRoot,
	FString& OutError)
{
	OutError.Reset();
	FString GameUserPath;
	FString MattekarUserPath;
	ResolveGeneratedConfigPaths(GameUserPath, MattekarUserPath);
	FString GameRoot = FPaths::GetPath(GameUserPath);
	FString MattekarRoot = FPaths::GetPath(MattekarUserPath);
	FPaths::NormalizeDirectoryName(GameRoot);
	FPaths::NormalizeDirectoryName(MattekarRoot);
	if (!GameRoot.Equals(MattekarRoot, ESearchCase::IgnoreCase))
	{
		OutError = FString::Printf(
			TEXT("settings files do not share one generated config root: %s vs %s"),
			*GameRoot, *MattekarRoot);
		return false;
	}
	OutRoot = MoveTemp(GameRoot);
	return true;
}

bool FMattekarSettingsBootstrap::ValidateConfigCachePaths(
	const FString& GameUserKey,
	const FString& MattekarUserKey,
	FString& OutError)
{
	OutError.Reset();
	FString GameUserPath;
	FString MattekarUserPath;
	ResolveGeneratedConfigPaths(GameUserPath, MattekarUserPath);
	if (!ConfigCacheKeyTargets(
			GameUserKey, TEXT("GameUserSettings"), GameUserPath, true) ||
		!ConfigCacheKeyTargets(
			MattekarUserKey, TEXT("MattekarUser"), MattekarUserPath, false))
	{
		OutError = FString::Printf(
			TEXT("config-cache settings keys do not target the transaction files: %s, %s"),
			*GameUserKey, *MattekarUserKey);
		return false;
	}
	return true;
}

void FMattekarSettingsBootstrap::RecoverBeforeConfigConsumers()
{
	BootstrapStatus = {};
	BootstrapStatus.bRecoveryAttempted = true;
	if (!ResolveGeneratedConfigRoot(BootstrapStatus.RootDirectory, BootstrapStatus.Error))
	{
		UE_LOG(LogMattekarSettingsBootstrapOwner, Error, TEXT("%s"), *BootstrapStatus.Error);
		return;
	}

	FMattekarSettingsRecoveryResult Recovery;
	if (!FMattekarSettingsApplyTransaction::Recover(
		BootstrapStatus.RootDirectory,
		Utf8Bytes(FString(DefaultGameUserIni)),
		Utf8Bytes(ConservativeRepairMattekarUserIni()),
		Recovery,
		BootstrapStatus.Error,
		&BootstrapStatus.Failure))
	{
		UE_LOG(LogMattekarSettingsBootstrapOwner, Error,
			TEXT("Settings startup recovery failed: %s"), *BootstrapStatus.Error);
		return;
	}

	BootstrapStatus.RecoveryOutcome = Recovery.Outcome;
	BootstrapStatus.bReportedCorruption = Recovery.bReportedCorruption;
	if (Recovery.Record.IsSet() &&
		Recovery.Record->Phase == EMattekarSettingsApplyPhase::Committed)
	{
		BootstrapStatus.LastCommittedPair = Recovery.Record;
	}
	BootstrapStatus.NextCommitGeneration =
		FMattekarSettingsApplyTransaction::NextCommitGeneration(Recovery);
	if (!BootstrapStatus.NextCommitGeneration.IsSet())
	{
		BootstrapStatus.Failure = EMattekarSettingsApplyFailure::CorruptState;
		BootstrapStatus.Error = TEXT("settings commit generation is exhausted");
		UE_LOG(LogMattekarSettingsBootstrapOwner, Error, TEXT("%s"), *BootstrapStatus.Error);
		return;
	}
	if (!ReloadGameUserSettingsBranch(BootstrapStatus.Error))
	{
		BootstrapStatus.Failure = EMattekarSettingsApplyFailure::Unavailable;
		UE_LOG(LogMattekarSettingsBootstrapOwner, Error, TEXT("%s"), *BootstrapStatus.Error);
		return;
	}
	BootstrapStatus.Failure = EMattekarSettingsApplyFailure::None;
	BootstrapStatus.bAvailable = true;
	if (BootstrapStatus.bReportedCorruption)
	{
		UE_LOG(LogMattekarSettingsBootstrapOwner, Warning,
			TEXT("Settings startup recovery repaired or reclassified corrupt state"));
	}
}

bool FMattekarSettingsBootstrap::CommitPair(
	const TArray<uint8>& GameUserBytes,
	const TArray<uint8>& MattekarUserBytes,
	FMattekarSettingsApplyRecord& OutRecord,
	FString& OutError,
	EMattekarSettingsApplyFailure& OutFailure)
{
	OutRecord = {};
	OutError.Reset();
	OutFailure = EMattekarSettingsApplyFailure::Unavailable;
	++BootstrapStatus.CommitAttempts;
	if (!BootstrapStatus.bAvailable || !BootstrapStatus.NextCommitGeneration.IsSet())
	{
		OutError = BootstrapStatus.Error.IsEmpty()
			? TEXT("settings persistence is unavailable until restart")
			: BootstrapStatus.Error;
		return false;
	}
	uint64 Generation = BootstrapStatus.NextCommitGeneration.GetValue();
	auto TryCommit = [&]()
	{
		return FMattekarSettingsApplyTransaction::CommitPair(
			BootstrapStatus.RootDirectory,
			GameUserBytes,
			MattekarUserBytes,
			Generation,
			OutRecord,
			OutError,
			&OutFailure);
	};
	bool bCommitted = TryCommit();
	if (!bCommitted && OutFailure == EMattekarSettingsApplyFailure::CorruptState)
	{
		// Unreal validation and retained non-shipping proofs can replace or delete the
		// active GameUserSettings file after startup. Re-baseline directly from the current
		// readable state and commit the already-serialized candidate once. This preserves
		// every surviving player byte and never installs an older backup or defaults before
		// the replacement is durable.
		bCommitted = FMattekarSettingsApplyTransaction::RebaselineAndCommitPair(
			BootstrapStatus.RootDirectory,
			GameUserBytes,
			MattekarUserBytes,
			Generation,
			OutRecord,
			OutError,
			&OutFailure);
	}
	if (!bCommitted)
	{
		if (OutFailure != EMattekarSettingsApplyFailure::LockContention)
		{
			BootstrapStatus.bAvailable = false;
			BootstrapStatus.Failure = OutFailure;
			BootstrapStatus.Error = OutError.IsEmpty()
				? TEXT("settings persistence is unavailable until restart")
				: OutError;
		}
		return false;
	}
	BootstrapStatus.Failure = EMattekarSettingsApplyFailure::None;
	BootstrapStatus.Error.Reset();
	BootstrapStatus.LastCommittedPair = OutRecord;
	const uint64 CommittedGeneration = OutRecord.SettingsCommitGeneration;
	if (CommittedGeneration == MAX_uint64)
	{
		BootstrapStatus.bAvailable = false;
		BootstrapStatus.Failure = EMattekarSettingsApplyFailure::CorruptState;
		BootstrapStatus.Error = TEXT("settings commit generation is exhausted");
		BootstrapStatus.NextCommitGeneration.Reset();
	}
	else
	{
		BootstrapStatus.NextCommitGeneration = CommittedGeneration + 1;
	}
	OutFailure = EMattekarSettingsApplyFailure::None;
	return true;
}

class FMattekarSettingsBootstrapModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		FMattekarSettingsBootstrap::RecoverBeforeConfigConsumers();
		// Before the vendor RHI modules (PostSplashScreen) register their swapchain providers and the
		// pre-init game window takes one of them (ADR 0042 stage 4).
		FMattekarSwapchainProviderArbiter::Install();
#if WITH_DEV_AUTOMATION_TESTS
		FMattekarSettingsTestIsolation::Install();
#endif
	}

	virtual void ShutdownModule() override
	{
#if WITH_DEV_AUTOMATION_TESTS
		FMattekarSettingsTestIsolation::Uninstall();
#endif
		FMattekarSwapchainProviderArbiter::Shutdown();
	}
};

IMPLEMENT_MODULE(FMattekarSettingsBootstrapModule, MattekarSettingsBootstrap);
