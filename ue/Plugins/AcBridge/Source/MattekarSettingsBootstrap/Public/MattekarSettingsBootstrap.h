#pragma once

#include "CoreMinimal.h"
#include "MattekarSettingsApplyTransaction.h"

/** Process-lifetime state established before Unreal preloads GameUserSettings.ini. */
struct FMattekarSettingsBootstrapStatus
{
	bool bRecoveryAttempted = false;
	bool bAvailable = false;
	bool bReportedCorruption = false;
	EMattekarSettingsRecoveryOutcome RecoveryOutcome =
		EMattekarSettingsRecoveryOutcome::NoJournal;
	EMattekarSettingsApplyFailure Failure = EMattekarSettingsApplyFailure::Unavailable;
	FString RootDirectory;
	FString Error;
	TOptional<uint64> NextCommitGeneration;
	/** Most recent phase-committed recovery or process-local pair, for provenance and proof. */
	TOptional<FMattekarSettingsApplyRecord> LastCommittedPair;
};

/** Early recovery authority and monotonic commit-generation owner for the settings pair. */
class MATTEKARSETTINGSBOOTSTRAP_API FMattekarSettingsBootstrap final
{
public:
	static const FMattekarSettingsBootstrapStatus& GetStatus();
	/** Resolve the one generated-config directory owned by both settings files. */
	static bool ResolveGeneratedConfigRoot(FString& OutRoot, FString& OutError);
	/** Prove the config-cache keys used by the runtime target the owned generated files. */
	static bool ValidateConfigCachePaths(
		const FString& GameUserKey,
		const FString& MattekarUserKey,
		FString& OutError);

	/**
	 * Commit one complete GameUserSettings.ini + MattekarUser.ini candidate pair.
	 * Lock contention is retryable. Corrupt active drift receives one non-destructive
	 * re-baseline attempt; any remaining non-contention failure disables publication.
	 */
	static bool CommitPair(
		const TArray<uint8>& GameUserBytes,
		const TArray<uint8>& MattekarUserBytes,
		FMattekarSettingsApplyRecord& OutRecord,
		FString& OutError,
		EMattekarSettingsApplyFailure& OutFailure);
private:
	friend class FMattekarSettingsBootstrapModule;
	static void RecoverBeforeConfigConsumers();
};
