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
	/** CommitPair calls this process has made, committed or not: what a settings write by this
	 *  process looks like to the test isolation, as against one by another editor (#7470). */
	uint64 CommitAttempts = 0;
};

/** Early recovery authority and monotonic commit-generation owner for the settings pair. */
class MATTEKARSETTINGSBOOTSTRAP_API FMattekarSettingsBootstrap final
{
public:
	static const FMattekarSettingsBootstrapStatus& GetStatus();
	/**
	 * Whether Windows left display scaling to this process before the game asked it to: the player ticked "Override high
	 * DPI scaling behavior" on the exe, so their saved sizes were in real pixels before #10487 too.
	 */
	static bool HadScalingOverride();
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
