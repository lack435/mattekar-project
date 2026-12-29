#include "MattekarSettingsApplyTransaction.h"
#include "MattekarPlayerSettings.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace
{
	const TArray<uint8> TransactionBaseGame = {
		'[', 'G', 'a', 'm', 'e', ']', '\n', 'B', 'a', 's', 'e', '=', '1', '\n'};
	const TArray<uint8> TransactionBaseMattekar = {
		'[', 'M', 'a', 't', 't', 'e', 'k', 'a', 'r', ']', '\n',
		'B', 'a', 's', 'e', '=', '1', '\n'};
	const TArray<uint8> TransactionCandidateGame = {
		'[', 'G', 'a', 'm', 'e', ']', '\n', 'C', 'a', 'n', 'd', '=', '2', '\n'};
	const TArray<uint8> TransactionCandidateMattekar = {
		'[', 'M', 'a', 't', 't', 'e', 'k', 'a', 'r', ']', '\n',
		'C', 'a', 'n', 'd', '=', '2', '\n'};
	const TArray<uint8> TransactionDefaultGame = {
		'[', 'G', 'a', 'm', 'e', ']', '\n', 'D', 'e', 'f', 'a', 'u', 'l', 't', '=', '1', '\n'};
	const TArray<uint8> TransactionDefaultMattekar = {
		'[', 'M', 'a', 't', 't', 'e', 'k', 'a', 'r', ']', '\n',
		'D', 'e', 'f', 'a', 'u', 'l', 't', '=', '1', '\n'};

	struct FScopedTransactionRoot
	{
		FScopedTransactionRoot()
		{
			Path = FPaths::Combine(
				FPlatformProcess::UserTempDir(),
				TEXT("MattekarSettingsApplyTests"),
				FGuid::NewGuid().ToString(EGuidFormats::Digits));
			IFileManager::Get().MakeDirectory(*Path, true);
		}

		~FScopedTransactionRoot()
		{
			IFileManager::Get().DeleteDirectory(*Path, false, true);
		}

		FString Path;
	};

	FString TransactionPath(const FString& Root, const FString& Name)
	{
		return FPaths::Combine(Root, Name);
	}

	bool WriteTransactionFile(
		const FString& Root, const FString& Name, const TArray<uint8>& Bytes)
	{
		return FFileHelper::SaveArrayToFile(Bytes, *TransactionPath(Root, Name));
	}

	bool WriteTransactionActivePair(
		const FString& Root,
		const TArray<uint8>& Game,
		const TArray<uint8>& Mattekar)
	{
		return WriteTransactionFile(
			Root, FMattekarSettingsApplyJournal::GameUserName(), Game) &&
			WriteTransactionFile(
				Root, FMattekarSettingsApplyJournal::MattekarUserName(), Mattekar);
	}

	bool ReadTransactionFile(
		const FString& Root, const FString& Name, TArray<uint8>& Out)
	{
		return FFileHelper::LoadFileToArray(Out, *TransactionPath(Root, Name));
	}

	bool TransactionActiveEquals(
		const FString& Root,
		const TArray<uint8>& Game,
		const TArray<uint8>& Mattekar)
	{
		TArray<uint8> ActualGame;
		TArray<uint8> ActualMattekar;
		return ReadTransactionFile(
				Root, FMattekarSettingsApplyJournal::GameUserName(), ActualGame) &&
			ReadTransactionFile(
				Root, FMattekarSettingsApplyJournal::MattekarUserName(), ActualMattekar) &&
			ActualGame == Game && ActualMattekar == Mattekar;
	}

	bool TransactionActiveAbsent(const FString& Root)
	{
		return !IFileManager::Get().FileExists(*TransactionPath(
			Root, FMattekarSettingsApplyJournal::GameUserName())) &&
			!IFileManager::Get().FileExists(*TransactionPath(
				Root, FMattekarSettingsApplyJournal::MattekarUserName()));
	}

	void RemoveTransactionAuthority(const FString& Root)
	{
		IFileManager::Get().Delete(
			*TransactionPath(Root, FMattekarSettingsApplyJournal::JournalName()),
			false, true, true);
		IFileManager::Get().DeleteDirectory(
			*TransactionPath(Root, FMattekarSettingsApplyJournal::WorkDirectoryName()),
			false, true);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarSettingsApplyTransactionNormalTest,
	"Mattekar.Presentation.Settings.ApplyTransaction.NormalAndMonotonic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsApplyTransactionNormalTest::RunTest(const FString&)
{
	FScopedTransactionRoot Root;
	TestTrue(TEXT("baseline pair is staged"), WriteTransactionActivePair(
		Root.Path, TransactionBaseGame, TransactionBaseMattekar));
	FMattekarSettingsApplyRecord Record;
	FString Error;
	TestTrue(TEXT("normal pair commit succeeds"),
		FMattekarSettingsApplyTransaction::CommitPair(
			Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
			7, Record, Error));
	TestTrue(TEXT("normal commit publishes the complete candidate"),
		TransactionActiveEquals(
			Root.Path, TransactionCandidateGame, TransactionCandidateMattekar));
	TestEqual(TEXT("normal commit reaches Committed"),
		Record.Phase, EMattekarSettingsApplyPhase::Committed);
	TestEqual(TEXT("normal commit selects Candidate"),
		Record.CommittedPair, EMattekarSettingsCommittedPair::Candidate);
	FMattekarSettingsApplyRecord Advanced;
	TestTrue(TEXT("stale generation advances under the writer lock"),
		FMattekarSettingsApplyTransaction::CommitPair(
			Root.Path, TransactionBaseGame, TransactionBaseMattekar,
			7, Advanced, Error));
	TestEqual(TEXT("writer-lock generation follows the committed journal"),
		Advanced.SettingsCommitGeneration, static_cast<uint64>(8));
	FMattekarSettingsRecoveryResult Recovery;
	TestTrue(TEXT("committed startup validates"),
		FMattekarSettingsApplyTransaction::Recover(
			Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
			Recovery, Error));
	TestEqual(TEXT("committed recovery outcome"),
		Recovery.Outcome, EMattekarSettingsRecoveryOutcome::ValidatedCommitted);
	TestTrue(TEXT("journal is removed to isolate directory lineage"),
		IFileManager::Get().Delete(
			*TransactionPath(
				Root.Path, FMattekarSettingsApplyJournal::JournalName()),
			false, true, true));
	FMattekarSettingsApplyRecord SecondRecord;
	TestTrue(TEXT("second monotonic commit succeeds"),
		FMattekarSettingsApplyTransaction::CommitPair(
			Root.Path, TransactionBaseGame, TransactionBaseMattekar,
			8, SecondRecord, Error));
	TestEqual(TEXT("directory enumeration sees the raw Windows transaction lineage"),
		SecondRecord.TransactionId, Advanced.TransactionId + 1);
	return true;
}

#if PLATFORM_WINDOWS
// #9058: a writer lock file an elevated run left unwritable to this account no longer stops every save:
// it is set aside and a fresh lock taken.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarSettingsApplyTransactionDeniedLockTest,
	"Mattekar.Presentation.Settings.ApplyTransaction.DeniedWriterLock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsApplyTransactionDeniedLockTest::RunTest(const FString&)
{
	FScopedTransactionRoot Root;
	TestTrue(TEXT("baseline pair is staged"), WriteTransactionActivePair(
		Root.Path, TransactionBaseGame, TransactionBaseMattekar));
	const FString Lock = FPaths::ConvertRelativePathToFull(
		TransactionPath(Root.Path, TEXT("MattekarSettingsApplyV1.lock"))).Replace(TEXT("/"), TEXT("\\"));
	TestTrue(TEXT("a lock file is left behind"), WriteTransactionFile(Root.Path, TEXT("MattekarSettingsApplyV1.lock"), {0}));
	const FString Account = FPlatformMisc::GetEnvironmentVariable(TEXT("USERDOMAIN")) + TEXT("\\") +
		FPlatformMisc::GetEnvironmentVariable(TEXT("USERNAME"));
	int32 ReturnCode = -1;
	FPlatformProcess::ExecProcess(TEXT("icacls.exe"),
		*FString::Printf(TEXT("\"%s\" /deny \"%s\":(WD,AD,WEA,WA)"), *Lock, *Account), &ReturnCode, nullptr, nullptr);
	if (!TestEqual(TEXT("write is denied to this account"), ReturnCode, 0))
	{
		return false;
	}
	AddExpectedMessagePlain(TEXT("not writable by this account"), ELogVerbosity::Warning,
		EAutomationExpectedMessageFlags::Contains, 1);
	FMattekarSettingsApplyRecord Record;
	FString Error;
	TestTrue(TEXT("the commit succeeds past the denied lock"),
		FMattekarSettingsApplyTransaction::CommitPair(
			Root.Path, TransactionCandidateGame, TransactionCandidateMattekar, 1, Record, Error));
	TestTrue(TEXT("and publishes the candidate"),
		TransactionActiveEquals(Root.Path, TransactionCandidateGame, TransactionCandidateMattekar));
	TestTrue(TEXT("a fresh, writable lock file replaced the denied one"),
		FFileHelper::SaveArrayToFile(TArray<uint8>{0}, *Lock));
	return true;
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarSettingsApplyTransactionCrashMatrixTest,
	"Mattekar.Presentation.Settings.ApplyTransaction.CommitCrashMatrix",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsApplyTransactionCrashMatrixTest::RunTest(const FString&)
{
	struct FCase
	{
		EMattekarSettingsApplyFailpoint Failpoint;
		bool bExpectCandidate;
	};
	const FCase Cases[] = {
		{EMattekarSettingsApplyFailpoint::AfterPrepared, false},
		{EMattekarSettingsApplyFailpoint::AfterFirstReplace, false},
		{EMattekarSettingsApplyFailpoint::AfterSecondReplace, true},
		{EMattekarSettingsApplyFailpoint::AfterFilesReplaced, true},
		{EMattekarSettingsApplyFailpoint::AfterCommitted, true}};
	for (const FCase& Case : Cases)
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("crash baseline pair is staged"), WriteTransactionActivePair(
			Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		FMattekarSettingsApplyRecord Interrupted;
		FString Error;
		TestFalse(TEXT("injected commit crash interrupts publication"),
			FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
				2, Interrupted, Error, nullptr, Case.Failpoint));
		FMattekarSettingsRecoveryResult Recovery;
		TestTrue(TEXT("startup recovery converges after commit crash"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestTrue(TEXT("recovered active pair is complete and expected"),
			Case.bExpectCandidate
				? TransactionActiveEquals(
					Root.Path, TransactionCandidateGame, TransactionCandidateMattekar)
				: TransactionActiveEquals(
					Root.Path, TransactionBaseGame, TransactionBaseMattekar));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarSettingsApplyTransactionWholeDraftSaveFailureTest,
	"Mattekar.Rendition.P1D.Offline.WholeDraftSaveFailure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsApplyTransactionWholeDraftSaveFailureTest::RunTest(
	const FString&)
{
	FScopedTransactionRoot Root;
	TestTrue(TEXT("whole-draft baseline pair is staged"), WriteTransactionActivePair(
		Root.Path, TransactionBaseGame, TransactionBaseMattekar));
	FMattekarSettingsApplyRecord Interrupted;
	FString Error;
	EMattekarSettingsApplyFailure Failure = EMattekarSettingsApplyFailure::None;
	TestFalse(TEXT("prepared-journal failure rejects the whole draft"),
		FMattekarSettingsApplyTransaction::CommitPair(
			Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
			2, Interrupted, Error, &Failure,
			EMattekarSettingsApplyFailpoint::AfterPrepared));
	TestEqual(TEXT("save failure is visible through the typed result"), Failure,
		EMattekarSettingsApplyFailure::InjectedCrash);
	TestTrue(TEXT("failed whole draft leaves the settings pair byte-identical"),
		TransactionActiveEquals(
			Root.Path, TransactionBaseGame, TransactionBaseMattekar));
	TestEqual(TEXT("failed whole draft never selects a committed pair"),
		Interrupted.CommittedPair, EMattekarSettingsCommittedPair::None);
	TestEqual(TEXT("failed whole draft remains in the prepared phase"),
		Interrupted.Phase, EMattekarSettingsApplyPhase::Prepared);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarSettingsApplyTransactionRecoveryTest,
	"Mattekar.Presentation.Settings.ApplyTransaction.RecoveryAuthority",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsApplyTransactionRecoveryTest::RunTest(const FString&)
{
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("corruption baseline is staged"), WriteTransactionActivePair(
			Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		FMattekarSettingsApplyRecord Record;
		FString Error;
		TestTrue(TEXT("corruption seed commits"),
			FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
				3, Record, Error));
		TestTrue(TEXT("active candidate is drifted"), WriteTransactionFile(
			Root.Path, FMattekarSettingsApplyJournal::GameUserName(), {'b', 'a', 'd'}));
		FMattekarSettingsRecoveryResult Recovery;
		TestTrue(TEXT("committed corruption recovers"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("complete committed drift is preserved"), Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::CommittedActivePreserved);
		TestTrue(TEXT("the player is told a kept edit came from outside"),
			UMattekarPlayerSettings::GetRecoveryNotice(Recovery.Outcome).Contains(TEXT("changed outside the game")));
		TestTrue(TEXT("drifted active pair remains byte-identical"),
			TransactionActiveEquals(
				Root.Path, {'b', 'a', 'd'}, TransactionCandidateMattekar));
	}
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("incomplete-active baseline is staged"), WriteTransactionActivePair(
			Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		FMattekarSettingsApplyRecord Record;
		FString Error;
		TestTrue(TEXT("incomplete-active seed commits"),
			FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
				3, Record, Error));
		TestTrue(TEXT("committed active pair is made incomplete"),
			IFileManager::Get().Delete(
				*TransactionPath(
					Root.Path, FMattekarSettingsApplyJournal::MattekarUserName()),
				false, true, true));
		FMattekarSettingsRecoveryResult Recovery;
		TestTrue(TEXT("committed incomplete state recovers"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("incomplete active state restores retained baseline"),
			Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::CommittedCorruptionRestoredBaseline);
		TestTrue(TEXT("retained baseline is installed as one pair"),
			TransactionActiveEquals(
				Root.Path, TransactionBaseGame, TransactionBaseMattekar));
	}
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("zero-byte baseline is staged"), WriteTransactionActivePair(
			Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		FMattekarSettingsApplyRecord Record;
		FString Error;
		TestTrue(TEXT("zero-byte seed commits"),
			FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
				3, Record, Error));
		TestTrue(TEXT("committed active file is truncated to zero bytes"),
			WriteTransactionFile(
				Root.Path, FMattekarSettingsApplyJournal::GameUserName(), {}));
		FMattekarSettingsRecoveryResult Recovery;
		TestTrue(TEXT("committed zero-byte state recovers"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("zero-byte active state restores retained baseline"),
			Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::CommittedCorruptionRestoredBaseline);
		TestFalse(TEXT("an emptied file is not called an outside change"),
			UMattekarPlayerSettings::GetRecoveryNotice(Recovery.Outcome).Contains(TEXT("changed outside the game")));
		TestTrue(TEXT("zero-byte recovery installs the retained baseline pair"),
			TransactionActiveEquals(
				Root.Path, TransactionBaseGame, TransactionBaseMattekar));
	}
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("orphan baseline is staged"), WriteTransactionActivePair(
			Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		FMattekarSettingsApplyRecord Record;
		FString Error;
		TestFalse(TEXT("orphan seed interrupts after first active replacement"),
			FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
				4, Record, Error, nullptr,
				EMattekarSettingsApplyFailpoint::AfterFirstReplace));
		IFileManager::Get().Delete(
			*TransactionPath(Root.Path, FMattekarSettingsApplyJournal::JournalName()),
			false, true, true);
		FMattekarSettingsRecoveryResult Recovery;
		TestTrue(TEXT("lost journal uses retained orphan authority"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("partial orphan restores backup"), Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::OrphanedTransactionRestoredBackup);
		TestTrue(TEXT("orphan recovery never accepts the half pair"),
			TransactionActiveEquals(
				Root.Path, TransactionBaseGame, TransactionBaseMattekar));
	}
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("invalid-journal active pair is staged"), WriteTransactionActivePair(
			Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		TestTrue(TEXT("invalid journal is staged"), WriteTransactionFile(
			Root.Path, FMattekarSettingsApplyJournal::JournalName(), {'b', 'a', 'd'}));
		FMattekarSettingsRecoveryResult Recovery;
		FString Error;
		TestTrue(TEXT("invalid journal preserves a complete active pair"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("invalid journal preservation outcome"), Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::InvalidJournalActivePreserved);
		TestTrue(TEXT("preserved active pair remains byte-identical"),
			TransactionActiveEquals(
				Root.Path, TransactionBaseGame, TransactionBaseMattekar));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarSettingsApplyTransactionRecoveryCrashTest,
	"Mattekar.Presentation.Settings.ApplyTransaction.RecoveryCrashConvergence",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsApplyTransactionRecoveryCrashTest::RunTest(const FString&)
{
	for (const EMattekarSettingsApplyFailpoint Failpoint : {
		EMattekarSettingsApplyFailpoint::AfterRecoveryFirstReplace,
		EMattekarSettingsApplyFailpoint::AfterRecoverySecondReplace})
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("recovery crash baseline is staged"), WriteTransactionActivePair(
			Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		FMattekarSettingsApplyRecord Record;
		FString Error;
		TestFalse(TEXT("seed commit leaves a half pair"),
			FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
				2, Record, Error, nullptr,
				EMattekarSettingsApplyFailpoint::AfterFirstReplace));
		FMattekarSettingsRecoveryResult Interrupted;
		TestFalse(TEXT("injected recovery crash interrupts baseline reinstall"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Interrupted, Error, nullptr, Failpoint));
		FMattekarSettingsRecoveryResult Recovery;
		TestTrue(TEXT("second startup recovery converges"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestTrue(TEXT("recovery crash never leaves the accepted half pair"),
			TransactionActiveEquals(
				Root.Path, TransactionBaseGame, TransactionBaseMattekar));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarSettingsApplyTransactionFreshAndFallbackTest,
	"Mattekar.Presentation.Settings.ApplyTransaction.FreshAndFallbacks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsApplyTransactionFreshAndFallbackTest::RunTest(const FString&)
{
	{
		FScopedTransactionRoot Root;
		FMattekarSettingsApplyRecord Interrupted;
		FString Error;
		TestFalse(TEXT("fresh commit interrupts with one active file"),
			FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
				1, Interrupted, Error, nullptr,
				EMattekarSettingsApplyFailpoint::AfterFirstReplace));
		FMattekarSettingsRecoveryResult Recovery;
		TestTrue(TEXT("fresh recovery restores the absent baseline"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("fresh recovery outcome"), Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::RestoredBaseline);
		TestTrue(TEXT("fresh recovery removes both active files"),
			TransactionActiveAbsent(Root.Path));
		TestTrue(TEXT("fresh absent baseline validates on the next startup"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("fresh absent committed journal validates"), Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::ValidatedCommitted);
	}
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("half-pair baseline is staged"), WriteTransactionFile(
			Root.Path, FMattekarSettingsApplyJournal::GameUserName(),
			TransactionBaseGame));
		FMattekarSettingsRecoveryResult Recovery;
		FString Error;
		TestTrue(TEXT("unjournaled half pair completes without discarding its survivor"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("half-pair completion outcome"), Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::CompletedUnjournaledPair);
		TestFalse(TEXT("a valid legacy half pair is not reported as corruption"),
			Recovery.bReportedCorruption);
		TestTrue(TEXT("half-pair completion preserves GameUserSettings"),
			TransactionActiveEquals(
				Root.Path, TransactionBaseGame, TransactionDefaultMattekar));
		TestTrue(TEXT("half-pair completion publishes generation one"),
			Recovery.Record.IsSet() &&
			Recovery.Record->SettingsCommitGeneration == 1);
	}
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("Mattekar-only half pair is staged"), WriteTransactionFile(
			Root.Path, FMattekarSettingsApplyJournal::MattekarUserName(),
			TransactionBaseMattekar));
		FMattekarSettingsRecoveryResult Recovery;
		FString Error;
		TestTrue(TEXT("Mattekar-only half pair completes"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("Mattekar-only completion outcome"), Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::CompletedUnjournaledPair);
		TestTrue(TEXT("Mattekar-only completion preserves the user layer"),
			TransactionActiveEquals(
				Root.Path, TransactionDefaultGame, TransactionBaseMattekar));
	}
	{
		FScopedTransactionRoot Root;
		const TArray<uint8> Empty;
		TestTrue(TEXT("zero-byte half pair is staged"), WriteTransactionFile(
			Root.Path, FMattekarSettingsApplyJournal::GameUserName(), Empty));
		FMattekarSettingsRecoveryResult Recovery;
		FString Error;
		TestTrue(TEXT("zero-byte half pair repairs instead of poisoning startup"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("zero-byte half pair uses the invalid-half outcome"), Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::IncompleteUnjournaledPairDefaults);
		TestTrue(TEXT("zero-byte half pair is replaced by complete defaults"),
			TransactionActiveEquals(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar));
	}
	{
		FScopedTransactionRoot Root;
		const TArray<uint8> Empty;
		TestTrue(TEXT("zero-byte complete unjournaled pair is staged"),
			WriteTransactionActivePair(
				Root.Path, Empty, TransactionBaseMattekar));
		FMattekarSettingsRecoveryResult Recovery;
		FString Error;
		TestTrue(TEXT("zero-byte complete unjournaled pair repairs"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("zero-byte unjournaled outcome"), Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::IncompleteUnjournaledPairDefaults);
		TestTrue(TEXT("zero-byte unjournaled pair is replaced by defaults"),
			TransactionActiveEquals(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar));
	}
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("invalid-journal half pair is staged"), WriteTransactionFile(
			Root.Path, FMattekarSettingsApplyJournal::GameUserName(),
			TransactionBaseGame));
		const TArray<uint8> InvalidJournal = {'b', 'a', 'd'};
		TestTrue(TEXT("invalid journal bytes are staged"), WriteTransactionFile(
			Root.Path, FMattekarSettingsApplyJournal::JournalName(), InvalidJournal));
		FMattekarSettingsRecoveryResult Recovery;
		FString Error;
		TestTrue(TEXT("invalid journal and half pair repair to defaults"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("invalid-journal default outcome"), Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::InvalidJournalDefaults);
		TestTrue(TEXT("invalid-journal repair publishes complete defaults"),
			TransactionActiveEquals(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar));
	}
	{
		FScopedTransactionRoot Root;
		const TArray<uint8> Empty;
		TestTrue(TEXT("invalid-journal zero-byte pair is staged"),
			WriteTransactionActivePair(
				Root.Path, Empty, TransactionBaseMattekar));
		const TArray<uint8> InvalidJournal = {'b', 'a', 'd'};
		TestTrue(TEXT("invalid journal for zero-byte pair is staged"),
			WriteTransactionFile(
				Root.Path, FMattekarSettingsApplyJournal::JournalName(), InvalidJournal));
		FMattekarSettingsRecoveryResult Recovery;
		FString Error;
		TestTrue(TEXT("invalid journal and zero-byte pair repair to defaults"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("invalid-journal zero-byte outcome"), Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::InvalidJournalDefaults);
		TestTrue(TEXT("invalid-journal zero-byte repair publishes defaults"),
			TransactionActiveEquals(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar));
	}
	{
		FScopedTransactionRoot Root;
		FMattekarSettingsApplyRecord First;
		FString Error;
		TestTrue(TEXT("replacement-drift baseline commit succeeds"),
			FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
				1, First, Error));
		TestTrue(TEXT("replacement drift is staged"), WriteTransactionFile(
			Root.Path, FMattekarSettingsApplyJournal::GameUserName(),
			TransactionBaseGame));
		FMattekarSettingsApplyRecord Rejected;
		TestFalse(TEXT("ordinary commit detects replacement drift"),
			FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				2, Rejected, Error));
		FMattekarSettingsApplyRecord Rebased;
		TestTrue(TEXT("replacement drift re-baselines without restoring old bytes"),
			FMattekarSettingsApplyTransaction::RebaselineAndCommitPair(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				2, Rebased, Error));
		TestEqual(TEXT("replacement drift baseline preserves the staged game file"),
			Rebased.Baseline.GameUser.Sha256,
			FMattekarSettingsApplyJournal::HashBytes(TransactionBaseGame));
		TestEqual(TEXT("replacement drift baseline preserves its surviving peer"),
			Rebased.Baseline.MattekarUser.Sha256,
			FMattekarSettingsApplyJournal::HashBytes(TransactionCandidateMattekar));
		TestTrue(TEXT("replacement drift publishes the new candidate"),
			TransactionActiveEquals(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar));
	}
	{
		FScopedTransactionRoot Root;
		FMattekarSettingsApplyRecord First;
		FString Error;
		TestTrue(TEXT("deletion-drift baseline commit succeeds"),
			FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
				1, First, Error));
		TestTrue(TEXT("deletion drift is staged"), IFileManager::Get().Delete(
			*TransactionPath(
				Root.Path, FMattekarSettingsApplyJournal::GameUserName()),
			false, true, true));
		FMattekarSettingsApplyRecord Rejected;
		TestFalse(TEXT("ordinary commit detects deletion drift"),
			FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, TransactionBaseGame, TransactionBaseMattekar,
				2, Rejected, Error));
		FMattekarSettingsApplyRecord Rebased;
		TestTrue(TEXT("deletion drift fills only the missing peer then re-baselines"),
			FMattekarSettingsApplyTransaction::RebaselineAndCommitPair(
				Root.Path, TransactionBaseGame, TransactionBaseMattekar,
				2, Rebased, Error));
		TestEqual(TEXT("deletion drift baseline keeps the surviving Mattekar file"),
			Rebased.Baseline.MattekarUser.Sha256,
			FMattekarSettingsApplyJournal::HashBytes(TransactionCandidateMattekar));
		TestTrue(TEXT("deletion drift publishes the new candidate"),
			TransactionActiveEquals(
				Root.Path, TransactionBaseGame, TransactionBaseMattekar));
	}
	{
		const EMattekarSettingsApplyFailpoint Failpoints[] = {
			EMattekarSettingsApplyFailpoint::AfterPrepared,
			EMattekarSettingsApplyFailpoint::AfterFirstReplace,
			EMattekarSettingsApplyFailpoint::AfterSecondReplace,
			EMattekarSettingsApplyFailpoint::AfterFilesReplaced,
			EMattekarSettingsApplyFailpoint::AfterCommitted};
		for (const EMattekarSettingsApplyFailpoint Failpoint : Failpoints)
		{
			FScopedTransactionRoot Root;
			FMattekarSettingsApplyRecord Seed;
			FString Error;
			TestTrue(TEXT("re-baseline crash seed commits"),
				FMattekarSettingsApplyTransaction::CommitPair(
					Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
					7, Seed, Error));
			TestTrue(TEXT("re-baseline crash drift is staged"),
				WriteTransactionActivePair(
					Root.Path, TransactionBaseGame, TransactionBaseMattekar));
			FMattekarSettingsApplyRecord Interrupted;
			TestFalse(TEXT("re-baseline crash interrupts publication"),
				FMattekarSettingsApplyTransaction::RebaselineAndCommitPair(
					Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
					7, Interrupted, Error, nullptr, Failpoint));
			FMattekarSettingsRecoveryResult Recovery;
			TestTrue(TEXT("re-baseline crash converges"),
				FMattekarSettingsApplyTransaction::Recover(
					Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
					Recovery, Error));
			TestTrue(TEXT("re-baseline crash leaves one complete known pair"),
				TransactionActiveEquals(
					Root.Path, TransactionBaseGame, TransactionBaseMattekar) ||
				TransactionActiveEquals(
					Root.Path, TransactionDefaultGame, TransactionDefaultMattekar));
		}
	}
	{
		FScopedTransactionRoot Root;
		FMattekarSettingsApplyRecord Seed;
		FString Error;
		TestTrue(TEXT("peer-fill crash seed commits"),
			FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
				20, Seed, Error));
		TestTrue(TEXT("peer-fill crash deletes GameUserSettings"),
			IFileManager::Get().Delete(
				*TransactionPath(
					Root.Path, FMattekarSettingsApplyJournal::GameUserName()),
				false, true, true));
		FMattekarSettingsApplyRecord Interrupted;
		TestFalse(TEXT("peer-fill crash interrupts before the new journal"),
			FMattekarSettingsApplyTransaction::RebaselineAndCommitPair(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				20, Interrupted, Error, nullptr,
				EMattekarSettingsApplyFailpoint::AfterRebaselinePeerFill));
		FMattekarSettingsRecoveryResult Recovery;
		TestTrue(TEXT("peer-fill crash converges through startup preservation"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("peer-fill crash preservation outcome"), Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::CommittedActivePreserved);
		TestTrue(TEXT("peer-fill crash preserves the completed active pair"),
			TransactionActiveEquals(
				Root.Path, TransactionDefaultGame, TransactionCandidateMattekar));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarSettingsApplyTransactionOrphanCandidateTest,
	"Mattekar.Presentation.Settings.ApplyTransaction.OrphanCandidate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsApplyTransactionOrphanCandidateTest::RunTest(const FString&)
{
	for (const bool bFreshProfile : {false, true})
	{
		for (const bool bInvalidJournal : {false, true})
		{
			FScopedTransactionRoot Root;
			if (!bFreshProfile)
			{
				TestTrue(TEXT("orphan candidate baseline is staged"),
					WriteTransactionActivePair(
						Root.Path, TransactionBaseGame, TransactionBaseMattekar));
			}
			FMattekarSettingsApplyRecord Record;
			FString Error;
			TestTrue(TEXT("orphan candidate seed commits"),
				FMattekarSettingsApplyTransaction::CommitPair(
					Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
					5, Record, Error));
			const FString TransactionJournalPath = TransactionPath(
				Root.Path, FMattekarSettingsApplyJournal::JournalName());
			if (bInvalidJournal)
			{
				const TArray<uint8> Invalid = {'b', 'a', 'd'};
				TestTrue(TEXT("orphan journal is invalidated"),
					FFileHelper::SaveArrayToFile(Invalid, *TransactionJournalPath));
			}
			else
			{
				TestTrue(TEXT("orphan journal is removed"),
					IFileManager::Get().Delete(*TransactionJournalPath, false, true, true));
			}
			FMattekarSettingsRecoveryResult Recovery;
			TestTrue(TEXT("orphan candidate is republished"),
				FMattekarSettingsApplyTransaction::Recover(
					Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
					Recovery, Error));
			TestEqual(TEXT("orphan candidate outcome"), Recovery.Outcome,
				bInvalidJournal
					? EMattekarSettingsRecoveryOutcome::InvalidJournalRepublishedOrphanedCandidate
					: EMattekarSettingsRecoveryOutcome::OrphanedTransactionRepublishedCandidate);
			TestTrue(TEXT("orphan candidate remains byte-identical"),
				TransactionActiveEquals(
					Root.Path, TransactionCandidateGame, TransactionCandidateMattekar));
			TestTrue(TEXT("orphan candidate publishes a fresh recovery epoch"),
				Recovery.Record.IsSet() &&
				Recovery.Record->SettingsCommitGeneration == 1);
			TArray<FString> ActiveQuarantines;
			IFileManager::Get().FindFiles(
				ActiveQuarantines,
				*FPaths::Combine(Root.Path, TEXT("*.ini.quarantine.*")),
				true, false);
			TestEqual(TEXT("healthy orphan candidate is not quarantined"),
				ActiveQuarantines.Num(), 0);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarSettingsApplyTransactionOutcomeCoverageTest,
	"Mattekar.Presentation.Settings.ApplyTransaction.OutcomeCoverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsApplyTransactionOutcomeCoverageTest::RunTest(const FString&)
{
	const TArray<uint8> CorruptBytes = {'b', 'a', 'd'};
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("legacy active pair is staged"), WriteTransactionActivePair(
			Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		FMattekarSettingsRecoveryResult Recovery;
		FString Error;
		TestTrue(TEXT("healthy unjournaled pair recovers"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("healthy unjournaled outcome"), Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::NoJournal);
		TestTrue(TEXT("healthy unjournaled pair remains byte-identical"),
			TransactionActiveEquals(
				Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		const TOptional<uint64> Generation =
			FMattekarSettingsApplyTransaction::NextCommitGeneration(Recovery);
		TestTrue(TEXT("no-journal next generation is one"),
			Generation.IsSet() && Generation.GetValue() == 1);
		FMattekarSettingsApplyRecord Record;
		TestTrue(TEXT("first commit after no-journal recovery succeeds"),
			Generation.IsSet() && FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
				Generation.GetValue(), Record, Error));
	}
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("reclassification baseline is staged"), WriteTransactionActivePair(
			Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		FMattekarSettingsApplyRecord Record;
		FString Error;
		TestTrue(TEXT("reclassification seed commits"),
			FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
				3, Record, Error));
		TestTrue(TEXT("active baseline is restored externally"), WriteTransactionActivePair(
			Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		TestTrue(TEXT("retained baseline is corrupted"), WriteTransactionFile(
			Root.Path, Record.Backup.GameUser.Path, CorruptBytes));
		const FString StaleDirectory = FPaths::Combine(
			Root.Path, FMattekarSettingsApplyJournal::WorkDirectoryName(),
			TEXT("00000000000000000000"));
		TestTrue(TEXT("stale transaction directory is staged"),
			IFileManager::Get().MakeDirectory(*StaleDirectory, true));
		FMattekarSettingsRecoveryResult Recovery;
		TestTrue(TEXT("committed baseline is reclassified"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("baseline reclassification outcome"), Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::CommittedBaselineReclassified);
		TestTrue(TEXT("the player is told an old copy came from outside"),
			UMattekarPlayerSettings::GetRecoveryNotice(Recovery.Outcome).Contains(TEXT("changed outside the game")));
		TestFalse(TEXT("baseline reclassification bounds transaction retention"),
			IFileManager::Get().DirectoryExists(*StaleDirectory));
	}
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("unrecoverable baseline is staged"), WriteTransactionActivePair(
			Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		FMattekarSettingsApplyRecord Record;
		FString Error;
		TestFalse(TEXT("unrecoverable seed leaves a half pair"),
			FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
				4, Record, Error, nullptr,
				EMattekarSettingsApplyFailpoint::AfterFirstReplace));
		TestTrue(TEXT("unrecoverable retained baseline is corrupted"),
			WriteTransactionFile(Root.Path, Record.Backup.GameUser.Path, CorruptBytes));
		FMattekarSettingsRecoveryResult Recovery;
		TestTrue(TEXT("unrecoverable incomplete transaction repairs"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("unrecoverable incomplete outcome"), Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::IncompletePairDefaults);
		TestTrue(TEXT("unrecoverable incomplete transaction installs defaults"),
			TransactionActiveEquals(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar));
	}
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("committed-default baseline is staged"), WriteTransactionActivePair(
			Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		FMattekarSettingsApplyRecord Record;
		FString Error;
		TestTrue(TEXT("committed-default seed commits"),
			FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
				6, Record, Error));
		TestTrue(TEXT("committed active GameUserSettings is corrupted"), WriteTransactionFile(
			Root.Path, FMattekarSettingsApplyJournal::GameUserName(), CorruptBytes));
		TestTrue(TEXT("committed active pair is made incomplete"),
			IFileManager::Get().Delete(
				*TransactionPath(
					Root.Path, FMattekarSettingsApplyJournal::MattekarUserName()),
				false, true, true));
		TestTrue(TEXT("committed retained baseline is corrupted"), WriteTransactionFile(
			Root.Path, Record.Backup.GameUser.Path, CorruptBytes));
		FMattekarSettingsRecoveryResult Recovery;
		TestTrue(TEXT("unrecoverable committed transaction repairs"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("unrecoverable committed outcome"), Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::CommittedCorruptionDefaults);
	}
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("oversized-journal active pair is staged"),
			WriteTransactionActivePair(
				Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		TArray<uint8> OversizedJournal;
		OversizedJournal.SetNumZeroed(static_cast<int32>(
			FMattekarSettingsApplyJournal::MaximumJournalBytes + 1));
		TestTrue(TEXT("oversized journal is staged"), WriteTransactionFile(
			Root.Path, FMattekarSettingsApplyJournal::JournalName(), OversizedJournal));
		FMattekarSettingsRecoveryResult Recovery;
		FString Error;
		TestTrue(TEXT("oversized journal preserves bounded active pair"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("oversized journal preservation outcome"), Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::InvalidJournalActivePreserved);
		TestTrue(TEXT("oversized journal does not rewrite healthy active bytes"),
			TransactionActiveEquals(
				Root.Path, TransactionBaseGame, TransactionBaseMattekar));
	}
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("invalid-orphan baseline is staged"), WriteTransactionActivePair(
			Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		FMattekarSettingsApplyRecord Record;
		FString Error;
		TestFalse(TEXT("invalid-orphan seed leaves a half pair"),
			FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
				8, Record, Error, nullptr,
				EMattekarSettingsApplyFailpoint::AfterFirstReplace));
		TestTrue(TEXT("invalid-orphan journal is corrupted"), WriteTransactionFile(
			Root.Path, FMattekarSettingsApplyJournal::JournalName(), CorruptBytes));
		FMattekarSettingsRecoveryResult Recovery;
		TestTrue(TEXT("invalid orphan restores retained backup"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("invalid orphan backup outcome"), Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::InvalidJournalRestoredOrphanedBackup);
		TestTrue(TEXT("invalid orphan backup is installed as one pair"),
			TransactionActiveEquals(
				Root.Path, TransactionBaseGame, TransactionBaseMattekar));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarSettingsApplyTransactionRetentionTest,
	"Mattekar.Presentation.Settings.ApplyTransaction.QuarantineRetention",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsApplyTransactionRetentionTest::RunTest(const FString&)
{
	FScopedTransactionRoot Root;
	for (int32 Event = 0; Event < 3; ++Event)
	{
		RemoveTransactionAuthority(Root.Path);
		TArray<uint8> EventBytes;
		EventBytes.SetNumZeroed(static_cast<int32>(
			FMattekarSettingsApplyJournal::MaximumSettingsFileBytes + 1));
		EventBytes.Last() = static_cast<uint8>('0' + Event);
		const FString GamePath = TransactionPath(
			Root.Path, FMattekarSettingsApplyJournal::GameUserName());
		IFileManager::Get().Delete(*GamePath, false, true, true);
		if (Event == 1)
		{
			TestTrue(TEXT("directory-shaped retention event is staged"),
				IFileManager::Get().MakeDirectory(*GamePath, true));
#if PLATFORM_WINDOWS
			HANDLE Directory = ::CreateFileW(
				*GamePath, FILE_WRITE_ATTRIBUTES,
				FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
				nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
			TestTrue(TEXT("directory timestamp handle is acquired"),
				Directory != INVALID_HANDLE_VALUE);
			if (Directory != INVALID_HANDLE_VALUE)
			{
				SYSTEMTIME OldSystemTime = {};
				OldSystemTime.wYear = 2000;
				OldSystemTime.wMonth = 1;
				OldSystemTime.wDay = 1;
				FILETIME OldTime;
				TestTrue(TEXT("old directory timestamp is represented"),
					::SystemTimeToFileTime(&OldSystemTime, &OldTime) != 0);
				TestTrue(TEXT("old directory timestamp is staged"),
					::SetFileTime(Directory, nullptr, nullptr, &OldTime) != 0);
				::CloseHandle(Directory);
			}
#endif
		}
		else
		{
			TestTrue(TEXT("corrupt retention event is staged"), WriteTransactionFile(
				Root.Path, FMattekarSettingsApplyJournal::GameUserName(), EventBytes));
		}
		IFileManager::Get().Delete(
			*TransactionPath(
				Root.Path, FMattekarSettingsApplyJournal::MattekarUserName()),
			false, true, true);
		FMattekarSettingsRecoveryResult Recovery;
		FString Error;
		TestTrue(TEXT("corrupt retention event repairs"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
	}
	TArray<FString> Quarantines;
	IFileManager::Get().FindFiles(
		Quarantines,
		*FPaths::Combine(
			Root.Path,
			FMattekarSettingsApplyJournal::GameUserName() + TEXT(".quarantine.*")),
		true, false);
	TArray<FString> QuarantineDirectories;
	IFileManager::Get().FindFiles(
		QuarantineDirectories,
		*FPaths::Combine(
			Root.Path,
			FMattekarSettingsApplyJournal::GameUserName() + TEXT(".quarantine.*")),
		false, true);
	Quarantines.Append(QuarantineDirectories);
	TestEqual(TEXT("only two newest quarantine events remain"), Quarantines.Num(), 2);
	TestFalse(TEXT("oldest unsuffixed corrupt event is reaped"),
		IFileManager::Get().FileExists(*TransactionPath(
			Root.Path,
			FMattekarSettingsApplyJournal::GameUserName() + TEXT(".quarantine.corrupt"))));
	TestTrue(TEXT("newer directory-shaped event survives the following cleanup"),
		IFileManager::Get().DirectoryExists(*TransactionPath(
			Root.Path,
			FMattekarSettingsApplyJournal::GameUserName() +
			TEXT(".quarantine.corrupt.1"))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarSettingsApplyTransactionBoundsAndLockTest,
	"Mattekar.Presentation.Settings.ApplyTransaction.BoundsAndLock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsApplyTransactionBoundsAndLockTest::RunTest(const FString&)
{
	{
		FMattekarSettingsApplyRecord Record;
		FString Error;
		TestFalse(TEXT("empty root is rejected before path normalization"),
			FMattekarSettingsApplyTransaction::CommitPair(
				FString(), TransactionCandidateGame, TransactionCandidateMattekar,
				1, Record, Error));
		TestEqual(TEXT("empty root failure is explicit"), Error,
			FString(TEXT("settings root must be an absolute path")));
	}
	{
		FScopedTransactionRoot Root;
		const FString FileRoot = TransactionPath(Root.Path, TEXT("file-root"));
		TestTrue(TEXT("file-shaped settings root is staged"), WriteTransactionFile(
			Root.Path, TEXT("file-root"), TransactionBaseGame));
		FMattekarSettingsApplyRecord Record;
		FString Error;
		EMattekarSettingsApplyFailure Failure = EMattekarSettingsApplyFailure::None;
		TestFalse(TEXT("file-shaped root blocks commit"),
			FMattekarSettingsApplyTransaction::CommitPair(
				FileRoot, TransactionCandidateGame, TransactionCandidateMattekar,
				1, Record, Error, &Failure));
		TestEqual(TEXT("file-shaped commit root is terminal structural corruption"),
			Failure, EMattekarSettingsApplyFailure::CorruptState);
		FMattekarSettingsRecoveryResult Recovery;
		Failure = EMattekarSettingsApplyFailure::None;
		TestFalse(TEXT("file-shaped root blocks recovery"),
			FMattekarSettingsApplyTransaction::Recover(
				FileRoot, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error, &Failure));
		TestEqual(TEXT("file-shaped recovery root is terminal structural corruption"),
			Failure, EMattekarSettingsApplyFailure::CorruptState);
	}
	{
		FScopedTransactionRoot Root;
		TArray<uint8> Oversized;
		Oversized.SetNumZeroed(
			static_cast<int32>(
				FMattekarSettingsApplyJournal::MaximumSettingsFileBytes + 1));
		FMattekarSettingsApplyRecord Record;
		FString Error;
		TestFalse(TEXT("oversized candidate is rejected"),
			FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, Oversized, TransactionCandidateMattekar,
				1, Record, Error));
		TestFalse(TEXT("bounds failure publishes no journal"),
			IFileManager::Get().FileExists(*TransactionPath(
				Root.Path, FMattekarSettingsApplyJournal::JournalName())));
	}
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("terminal half baseline is staged"), WriteTransactionFile(
			Root.Path, FMattekarSettingsApplyJournal::GameUserName(),
			TransactionBaseGame));
		FMattekarSettingsApplyRecord Record;
		FString Error;
		EMattekarSettingsApplyFailure Failure = EMattekarSettingsApplyFailure::None;
		TestFalse(TEXT("half baseline cannot begin a commit"),
			FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
				1, Record, Error, &Failure));
		TestEqual(TEXT("half baseline is terminal corrupt state"), Failure,
			EMattekarSettingsApplyFailure::CorruptState);
	}
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("directory-shaped active path is staged"),
			IFileManager::Get().MakeDirectory(
				*TransactionPath(
					Root.Path, FMattekarSettingsApplyJournal::GameUserName()),
				true));
		TestTrue(TEXT("directory-shaped peer file is staged"), WriteTransactionFile(
			Root.Path, FMattekarSettingsApplyJournal::MattekarUserName(),
			TransactionBaseMattekar));
		FMattekarSettingsRecoveryResult Recovery;
		FString Error;
		TestTrue(TEXT("directory-shaped corruption repairs to defaults"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error));
		TestEqual(TEXT("directory-shaped corruption outcome"), Recovery.Outcome,
			EMattekarSettingsRecoveryOutcome::IncompleteUnjournaledPairDefaults);
		TestTrue(TEXT("directory-shaped corruption installs complete defaults"),
			TransactionActiveEquals(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar));
	}
	{
		FScopedTransactionRoot Root;
		TArray<uint8> Oversized;
		Oversized.SetNumZeroed(static_cast<int32>(
			FMattekarSettingsApplyJournal::MaximumSettingsFileBytes + 1));
		TestTrue(TEXT("rollback half pair is staged"), WriteTransactionFile(
			Root.Path, FMattekarSettingsApplyJournal::GameUserName(),
			Oversized));
		TestTrue(TEXT("transaction work path is blocked by a file"), WriteTransactionFile(
			Root.Path, FMattekarSettingsApplyJournal::WorkDirectoryName(),
			TransactionBaseMattekar));
		FMattekarSettingsRecoveryResult Recovery;
		FString Error;
		EMattekarSettingsApplyFailure Failure = EMattekarSettingsApplyFailure::None;
		TestFalse(TEXT("post-quarantine publication failure aborts recovery"),
			FMattekarSettingsApplyTransaction::Recover(
				Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
				Recovery, Error, &Failure));
		TestEqual(TEXT("blocked work directory is terminal structural corruption"),
			Failure, EMattekarSettingsApplyFailure::CorruptState);
		TestTrue(TEXT("failed repair reports successful quarantine rollback"),
			Error.Contains(TEXT("quarantined settings were restored")));
		TArray<uint8> RestoredGame;
		TestTrue(TEXT("failed repair restores the quarantined game settings"),
			ReadTransactionFile(
				Root.Path, FMattekarSettingsApplyJournal::GameUserName(), RestoredGame) &&
			RestoredGame == Oversized);
		TestFalse(TEXT("failed repair preserves the absent peer"),
			IFileManager::Get().FileExists(*TransactionPath(
				Root.Path, FMattekarSettingsApplyJournal::MattekarUserName())));
	}
#if PLATFORM_WINDOWS
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("shared-write active pair is staged"), WriteTransactionActivePair(
			Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		const FString GamePath = TransactionPath(
			Root.Path, FMattekarSettingsApplyJournal::GameUserName());
		HANDLE SharedWriter = ::CreateFileW(
			*GamePath, GENERIC_WRITE,
			FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		TestTrue(TEXT("shared writer is acquired"), SharedWriter != INVALID_HANDLE_VALUE);
		if (SharedWriter != INVALID_HANDLE_VALUE)
		{
			FMattekarSettingsRecoveryResult Recovery;
			FString Error;
			TestTrue(TEXT("bounded read tolerates a shared writer"),
				FMattekarSettingsApplyTransaction::Recover(
					Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
					Recovery, Error));
			::CloseHandle(SharedWriter);
			TestEqual(TEXT("shared-writer recovery remains no-journal"), Recovery.Outcome,
				EMattekarSettingsRecoveryOutcome::NoJournal);
			TestTrue(TEXT("shared writer never causes a defaults reset"),
				TransactionActiveEquals(
					Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		}
	}
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("unavailable-read active pair is staged"), WriteTransactionActivePair(
			Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		const FString GamePath = TransactionPath(
			Root.Path, FMattekarSettingsApplyJournal::GameUserName());
		HANDLE ExclusiveFile = ::CreateFileW(
			*GamePath, GENERIC_READ | GENERIC_WRITE, 0, nullptr,
			OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		TestTrue(TEXT("exclusive active-file handle is acquired"),
			ExclusiveFile != INVALID_HANDLE_VALUE);
		if (ExclusiveFile != INVALID_HANDLE_VALUE)
		{
			FMattekarSettingsRecoveryResult Recovery;
			FString Error;
			EMattekarSettingsApplyFailure Failure = EMattekarSettingsApplyFailure::None;
			TestFalse(TEXT("temporarily unavailable active file aborts recovery"),
				FMattekarSettingsApplyTransaction::Recover(
					Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
					Recovery, Error, &Failure));
			::CloseHandle(ExclusiveFile);
			TestEqual(TEXT("unavailable active file has a typed failure"), Failure,
				EMattekarSettingsApplyFailure::Unavailable);
			TestFalse(TEXT("failed recovery exposes no next generation"),
				FMattekarSettingsApplyTransaction::NextCommitGeneration(Recovery).IsSet());
			TestTrue(TEXT("unavailable active file is never reset to defaults"),
				TransactionActiveEquals(
					Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		}
	}
	{
		FScopedTransactionRoot Root;
		TestTrue(TEXT("retained-read baseline is staged"), WriteTransactionActivePair(
			Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		FMattekarSettingsApplyRecord Record;
		FString Error;
		TestFalse(TEXT("retained-read seed leaves a half pair"),
			FMattekarSettingsApplyTransaction::CommitPair(
				Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
				9, Record, Error, nullptr,
				EMattekarSettingsApplyFailpoint::AfterFirstReplace));
		TestTrue(TEXT("retained-read journal is removed"),
			IFileManager::Get().Delete(
				*TransactionPath(
					Root.Path, FMattekarSettingsApplyJournal::JournalName()),
				false, true, true));
		const FString RetainedBackupPath = TransactionPath(
			Root.Path, Record.Backup.GameUser.Path);
		HANDLE ExclusiveBackup = ::CreateFileW(
			*RetainedBackupPath, GENERIC_READ | GENERIC_WRITE, 0, nullptr,
			OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		TestTrue(TEXT("exclusive retained-backup handle is acquired"),
			ExclusiveBackup != INVALID_HANDLE_VALUE);
		if (ExclusiveBackup != INVALID_HANDLE_VALUE)
		{
			FMattekarSettingsRecoveryResult Recovery;
			EMattekarSettingsApplyFailure Failure = EMattekarSettingsApplyFailure::None;
			TestFalse(TEXT("temporarily unavailable retained backup aborts recovery"),
				FMattekarSettingsApplyTransaction::Recover(
					Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
					Recovery, Error, &Failure));
			TestEqual(TEXT("unavailable retained backup has a typed failure"), Failure,
				EMattekarSettingsApplyFailure::Unavailable);
			TArray<uint8> ActiveGame;
			TArray<uint8> ActiveMattekar;
			TestTrue(TEXT("unavailable retained backup leaves active game untouched"),
				ReadTransactionFile(
					Root.Path, FMattekarSettingsApplyJournal::GameUserName(), ActiveGame) &&
				ActiveGame == TransactionCandidateGame);
			TestTrue(TEXT("unavailable retained backup leaves active Mattekar untouched"),
				ReadTransactionFile(
					Root.Path, FMattekarSettingsApplyJournal::MattekarUserName(), ActiveMattekar) &&
				ActiveMattekar == TransactionBaseMattekar);
			::CloseHandle(ExclusiveBackup);
			TestTrue(TEXT("retained backup recovery succeeds after contention clears"),
				FMattekarSettingsApplyTransaction::Recover(
					Root.Path, TransactionDefaultGame, TransactionDefaultMattekar,
					Recovery, Error));
			TestTrue(TEXT("retained backup recovery restores the complete baseline"),
				TransactionActiveEquals(
					Root.Path, TransactionBaseGame, TransactionBaseMattekar));
		}
	}
	{
		FScopedTransactionRoot Root;
		const FString LockPath = TransactionPath(
			Root.Path, TEXT("MattekarSettingsApplyV1.lock"));
		HANDLE Contended = ::CreateFileW(
			*LockPath, GENERIC_READ | GENERIC_WRITE, 0, nullptr,
			OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		TestTrue(TEXT("exclusive test lock is acquired"),
			Contended != INVALID_HANDLE_VALUE);
		if (Contended != INVALID_HANDLE_VALUE)
		{
			FMattekarSettingsApplyRecord Record;
			FString Error;
			EMattekarSettingsApplyFailure Failure = EMattekarSettingsApplyFailure::None;
			TestFalse(TEXT("writer lock contention aborts commit"),
				FMattekarSettingsApplyTransaction::CommitPair(
					Root.Path, TransactionCandidateGame, TransactionCandidateMattekar,
					1, Record, Error, &Failure));
			TestTrue(TEXT("lock contention is reported"),
				Error.Contains(TEXT("writer lock"), ESearchCase::CaseSensitive));
			TestEqual(TEXT("lock contention has a typed retryable failure"), Failure,
				EMattekarSettingsApplyFailure::LockContention);
			::CloseHandle(Contended);
			TestFalse(TEXT("lock contention publishes no journal"),
				IFileManager::Get().FileExists(*TransactionPath(
					Root.Path, FMattekarSettingsApplyJournal::JournalName())));
		}
	}
#endif
	return true;
}

#endif
