#pragma once

#include "CoreMinimal.h"
#include "MattekarSettingsApplyJournal.h"

enum class EMattekarSettingsApplyFailpoint : uint8
{
	None,
	AfterPrepared,
	AfterFirstReplace,
	AfterSecondReplace,
	AfterFilesReplaced,
	AfterCommitted,
	AfterRebaselinePeerFill,
	AfterRecoveryFirstReplace,
	AfterRecoverySecondReplace
};

enum class EMattekarSettingsRecoveryOutcome : uint8
{
	NoJournal,
	ValidatedCommitted,
	CompletedCandidate,
	RestoredBaseline,
	CommittedCorruptionRestoredBaseline,
	CommittedBaselineReclassified,
	IncompletePairDefaults,
	CommittedCorruptionDefaults,
	CommittedActivePreserved,
	CompletedUnjournaledPair,
	IncompleteUnjournaledPairDefaults,
	OrphanedTransactionRepublishedCandidate,
	OrphanedTransactionRestoredBackup,
	OrphanedTransactionDefaults,
	InvalidJournalRepublishedOrphanedCandidate,
	InvalidJournalRestoredOrphanedBackup,
	InvalidJournalActivePreserved,
	InvalidJournalDefaults
};

enum class EMattekarSettingsApplyFailure : uint8
{
	None,
	InvalidInput,
	LockContention,
	Unavailable,
	CorruptState,
	InjectedCrash
};

struct FMattekarSettingsRecoveryResult
{
	EMattekarSettingsRecoveryOutcome Outcome = EMattekarSettingsRecoveryOutcome::NoJournal;
	TOptional<FMattekarSettingsApplyRecord> Record;
	bool bSucceeded = false;
	bool bReportedCorruption = false;
};

/** Windows-durable two-file transaction and startup recovery from ADR 0028 P1D. */
class MATTEKARSETTINGSBOOTSTRAP_API FMattekarSettingsApplyTransaction final
{
public:
	/**
	 * Returns the generation the settings owner must use for its next CommitPair.
	 * Call only after Recover returned true. A successful result without a journal
	 * record starts at one; a failed recovery or exhausted lineage returns unset.
	 */
	static TOptional<uint64> NextCommitGeneration(
		const FMattekarSettingsRecoveryResult& RecoveryResult);

	static bool CommitPair(
		const FString& RootDirectory,
		const TArray<uint8>& GameUserBytes,
		const TArray<uint8>& MattekarUserBytes,
		uint64 SettingsCommitGeneration,
		FMattekarSettingsApplyRecord& OutRecord,
		FString& OutError,
		EMattekarSettingsApplyFailure* OutFailure = nullptr
#if !UE_BUILD_SHIPPING
		, EMattekarSettingsApplyFailpoint Failpoint = EMattekarSettingsApplyFailpoint::None
#endif
		);

	/**
	 * Replace a committed journal whose active files drifted after startup. The current
	 * readable active state becomes the new baseline; no older backup or default pair is
	 * installed before the validated candidate commits.
	 */
	static bool RebaselineAndCommitPair(
		const FString& RootDirectory,
		const TArray<uint8>& GameUserBytes,
		const TArray<uint8>& MattekarUserBytes,
		uint64 SettingsCommitGeneration,
		FMattekarSettingsApplyRecord& OutRecord,
		FString& OutError,
		EMattekarSettingsApplyFailure* OutFailure = nullptr
#if !UE_BUILD_SHIPPING
		, EMattekarSettingsApplyFailpoint Failpoint = EMattekarSettingsApplyFailpoint::None
#endif
		);

	static bool Recover(
		const FString& RootDirectory,
		const TArray<uint8>& DefaultGameUserBytes,
		const TArray<uint8>& DefaultMattekarUserBytes,
		FMattekarSettingsRecoveryResult& OutResult,
		FString& OutError,
		EMattekarSettingsApplyFailure* OutFailure = nullptr
#if !UE_BUILD_SHIPPING
		, EMattekarSettingsApplyFailpoint Failpoint = EMattekarSettingsApplyFailpoint::None
#endif
		);
};
