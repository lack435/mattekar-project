#include "MattekarSettingsApplyTransaction.h"
#include "MattekarSettingsApplyStorage.h"
#include "MattekarSettingsApplyTransactionInternal.h"

#include "HAL/FileManager.h"
#include "Misc/DateTime.h"
#include "Misc/Paths.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#if !PLATFORM_WINDOWS
#error FMattekarSettingsApplyTransaction is a Windows-only durability implementation.
#endif

namespace
{
	constexpr int32 MaximumQuarantineSets = 2;

	namespace Storage = MattekarSettingsApplyStorage;
	using MattekarSettingsApplyStorage::FOptionalBytes;
	using MattekarSettingsApplyStorage::FPairBytes;
	using MattekarSettingsApplyStorage::ActiveMatches;
	using MattekarSettingsApplyStorage::CleanupOldTransactions;
	using MattekarSettingsApplyStorage::CommitLocked;
	using MattekarSettingsApplyStorage::CrashAt;
	using MattekarSettingsApplyStorage::EMatchResult;
	using MattekarSettingsApplyStorage::FindTransactionDirectories;
	using MattekarSettingsApplyStorage::FWriterLock;
	using MattekarSettingsApplyStorage::Materialize;
	using MattekarSettingsApplyStorage::PairMatches;
	using MattekarSettingsApplyStorage::ValidateCandidatePair;

	struct FOrphanedPair
	{
		uint64 TransactionId = 0;
		bool bCandidate = false;
		TOptional<FPairBytes> Bytes;
	};

	bool LoadPair(
		const FString& Root,
		const FMattekarSettingsPairRef& Pair,
		FPairBytes& Out,
		EMattekarSettingsApplyFailure& OutFailure,
		FString& OutError)
	{
		bool bCorrupt = false;
		if (!Storage::ReadOptionalFile(
				Storage::RootPath(Root, Pair.GameUser.Path),
				FMattekarSettingsApplyJournal::MaximumSettingsFileBytes,
				Out.GameUser, OutError, &bCorrupt))
		{
			OutFailure = bCorrupt
				? EMattekarSettingsApplyFailure::CorruptState
				: EMattekarSettingsApplyFailure::Unavailable;
			return false;
		}
		bCorrupt = false;
		if (
			!Storage::ReadOptionalFile(
				Storage::RootPath(Root, Pair.MattekarUser.Path),
				FMattekarSettingsApplyJournal::MaximumSettingsFileBytes,
				Out.MattekarUser, OutError, &bCorrupt))
		{
			OutFailure = bCorrupt
				? EMattekarSettingsApplyFailure::CorruptState
				: EMattekarSettingsApplyFailure::Unavailable;
			return false;
		}
		auto MatchesIdentity = [](const FOptionalBytes& Bytes,
			const FMattekarSettingsFileRef& Ref)
		{
			if (!Ref.bExists) { return !Bytes.IsSet(); }
			return Bytes.IsSet() &&
				static_cast<uint64>(Bytes->Num()) == Ref.ByteCount &&
				FMattekarSettingsApplyJournal::HashBytes(Bytes.GetValue()).Equals(
					Ref.Sha256, ESearchCase::CaseSensitive);
		};
		if (!MatchesIdentity(Out.GameUser, Pair.GameUser) ||
			!MatchesIdentity(Out.MattekarUser, Pair.MattekarUser))
		{
			OutFailure = EMattekarSettingsApplyFailure::CorruptState;
			return Storage::TransactionFail(OutError, TEXT("retained settings pair is corrupt"));
		}
		return true;
	}

	bool InstallActive(
		const FString& Root,
		const FMattekarSettingsPairRef& Source,
		EMattekarSettingsApplyFailpoint Failpoint,
		EMattekarSettingsApplyFailure& OutFailure,
		FString& OutError)
	{
		FPairBytes Bytes;
		if (!LoadPair(Root, Source, Bytes, OutFailure, OutError)) { return false; }
		FMattekarSettingsFileRef ActiveGame = Source.GameUser;
		ActiveGame.Path = FMattekarSettingsApplyJournal::GameUserName();
		if (!Materialize(
				Root, ActiveGame, Bytes.GameUser, OutError, &OutFailure)) { return false; }
		if (CrashAt(Failpoint,
			EMattekarSettingsApplyFailpoint::AfterRecoveryFirstReplace,
			OutFailure, OutError))
		{
			return false;
		}
		FMattekarSettingsFileRef ActiveMattekar = Source.MattekarUser;
		ActiveMattekar.Path = FMattekarSettingsApplyJournal::MattekarUserName();
		if (!Materialize(
				Root, ActiveMattekar, Bytes.MattekarUser, OutError, &OutFailure)) { return false; }
		return !CrashAt(Failpoint,
			EMattekarSettingsApplyFailpoint::AfterRecoverySecondReplace,
			OutFailure, OutError);
	}

	enum class EActivePairState : uint8 { Absent, Complete, Incomplete, Invalid, Unavailable };

	EActivePairState ReadActiveState(
		const FString& Root,
		FPairBytes& OutBytes,
		FString& OutError)
	{
		bool bCorrupt = false;
		if (!Storage::ReadActivePair(Root, OutBytes, OutError, &bCorrupt))
		{
			return bCorrupt ? EActivePairState::Invalid : EActivePairState::Unavailable;
		}
		if (!OutBytes.GameUser.IsSet() && !OutBytes.MattekarUser.IsSet())
		{
			return EActivePairState::Absent;
		}
		if ((OutBytes.GameUser.IsSet() && OutBytes.GameUser->IsEmpty()) ||
			(OutBytes.MattekarUser.IsSet() && OutBytes.MattekarUser->IsEmpty()))
		{
			return EActivePairState::Invalid;
		}
		return OutBytes.GameUser.IsSet() == OutBytes.MattekarUser.IsSet()
			? EActivePairState::Complete : EActivePairState::Incomplete;
	}

	bool EqualPairBytes(const FPairBytes& Left, const FPairBytes& Right)
	{
		return Left.GameUser.IsSet() && Left.MattekarUser.IsSet() &&
			Right.GameUser.IsSet() && Right.MattekarUser.IsSet() &&
			Left.GameUser.GetValue() == Right.GameUser.GetValue() &&
			Left.MattekarUser.GetValue() == Right.MattekarUser.GetValue();
	}

	bool FindOrphanedPair(
		const FString& Root,
		FOrphanedPair& OutResult,
		FString& OutError)
	{
		OutResult = {};
		TMap<uint64, FString> Directories;
		FindTransactionDirectories(Root, Directories);
		for (const TPair<uint64, FString>& Entry : Directories)
		{
			OutResult.TransactionId = FMath::Max(OutResult.TransactionId, Entry.Key);
		}
		if (OutResult.TransactionId == 0) { return true; }
		FPairBytes Active;
		const EActivePairState ActiveState = ReadActiveState(Root, Active, OutError);
		if (ActiveState == EActivePairState::Unavailable) { return false; }
		FPairBytes Candidate;
		if (ActiveState == EActivePairState::Complete &&
			!Storage::ReadRetainedPair(
				Root, OutResult.TransactionId, TEXT("candidate"), Candidate, OutError))
		{
			return false;
		}
		if (ActiveState == EActivePairState::Complete &&
			Candidate.GameUser.IsSet() && !Candidate.GameUser->IsEmpty() &&
			Candidate.MattekarUser.IsSet() && !Candidate.MattekarUser->IsEmpty() &&
			EqualPairBytes(Active, Candidate))
		{
			OutResult.bCandidate = true;
			OutResult.Bytes = MoveTemp(Candidate);
			return true;
		}
		FPairBytes Backup;
		if (!Storage::ReadRetainedPair(
				Root, OutResult.TransactionId, TEXT("backup"), Backup, OutError))
		{
			return false;
		}
		if (
			Backup.GameUser.IsSet() && !Backup.GameUser->IsEmpty() &&
			Backup.MattekarUser.IsSet() && !Backup.MattekarUser->IsEmpty())
		{
			OutResult.Bytes = MoveTemp(Backup);
		}
		return true;
	}

	bool ExtractQuarantineSuffix(const FString& Name, FString& OutSuffix)
	{
		const FString Names[] = {
			FMattekarSettingsApplyJournal::GameUserName(),
			FMattekarSettingsApplyJournal::MattekarUserName(),
			FMattekarSettingsApplyJournal::JournalName()};
		for (const FString& SourceName : Names)
		{
			const FString Prefix = SourceName + TEXT(".quarantine.");
			if (!Name.StartsWith(Prefix, ESearchCase::CaseSensitive)) { continue; }
			const FString Suffix = Name.Mid(Prefix.Len());
			if (Suffix.EndsWith(TEXT("."), ESearchCase::CaseSensitive)) { return false; }
			TArray<FString> Parts;
			Suffix.ParseIntoArray(Parts, TEXT("."), false);
			if (Parts.Num() < 1 || Parts.Num() > 2) { return false; }
			auto Digits = [](const FString& Value)
			{
				if (Value.IsEmpty()) { return false; }
				for (const TCHAR Character : Value)
				{
					if (Character < TEXT('0') || Character > TEXT('9')) { return false; }
				}
				return true;
			};
			if (!Parts[0].Equals(TEXT("corrupt"), ESearchCase::CaseSensitive) &&
				!Digits(Parts[0]))
			{
				return false;
			}
			if (Parts.Num() == 2 && !Digits(Parts[1])) { return false; }
			OutSuffix = Suffix;
			return true;
		}
		return false;
	}

	struct FQuarantineGroup
	{
		FString Suffix;
		TArray<FString> Files;
		FDateTime Modified = FDateTime::MinValue();
		bool bCorrupt = false;
		uint64 Base = 0;
		uint64 Discriminator = 0;
	};

	void CleanupQuarantine(const FString& Root, const FString& ProtectSuffix)
	{
		TArray<FString> Files;
		IFileManager::Get().FindFiles(Files, *FPaths::Combine(Root, TEXT("*")), true, false);
		TArray<FString> Directories;
		IFileManager::Get().FindFiles(
			Directories, *FPaths::Combine(Root, TEXT("*")), false, true);
		Files.Append(Directories);
		TMap<FString, FQuarantineGroup> BySuffix;
		for (const FString& Name : Files)
		{
			FString Suffix;
			if (!ExtractQuarantineSuffix(Name, Suffix)) { continue; }
			FQuarantineGroup& Group = BySuffix.FindOrAdd(Suffix);
			Group.Suffix = Suffix;
			Group.Files.Add(Name);
			Group.Modified = FMath::Max(
				Group.Modified, IFileManager::Get().GetTimeStamp(*Storage::RootPath(Root, Name)));
		}
		if (BySuffix.Num() <= MaximumQuarantineSets) { return; }
		TArray<FQuarantineGroup> Groups;
		BySuffix.GenerateValueArray(Groups);
		for (FQuarantineGroup& Group : Groups)
		{
			TArray<FString> Parts;
			Group.Suffix.ParseIntoArray(Parts, TEXT("."), false);
			Group.bCorrupt = Parts[0].Equals(TEXT("corrupt"), ESearchCase::CaseSensitive);
			if (!Group.bCorrupt) { LexTryParseString(Group.Base, *Parts[0]); }
			if (Parts.Num() == 2) { LexTryParseString(Group.Discriminator, *Parts[1]); }
		}
		Groups.Sort([](const FQuarantineGroup& Left, const FQuarantineGroup& Right)
		{
			if (Left.Modified != Right.Modified) { return Left.Modified > Right.Modified; }
			if (Left.bCorrupt != Right.bCorrupt) { return !Left.bCorrupt; }
			if (Left.Base != Right.Base) { return Left.Base > Right.Base; }
			return Left.Discriminator > Right.Discriminator;
		});
		TSet<FString> Keep;
		if (BySuffix.Contains(ProtectSuffix)) { Keep.Add(ProtectSuffix); }
		for (const FQuarantineGroup& Group : Groups)
		{
			if (Keep.Num() >= MaximumQuarantineSets) { break; }
			Keep.Add(Group.Suffix);
		}
		for (const FQuarantineGroup& Group : Groups)
		{
			if (Keep.Contains(Group.Suffix)) { continue; }
			for (const FString& Name : Group.Files)
			{
				const FString Path = Storage::RootPath(Root, Name);
				if (IFileManager::Get().DirectoryExists(*Path))
				{
					IFileManager::Get().DeleteDirectory(*Path, false, true);
				}
				else
				{
					IFileManager::Get().Delete(*Path, false, true, true);
				}
			}
		}
	}

	bool Quarantine(
		const FString& Root,
		uint64 TransactionId,
		bool bGameUser,
		bool bMattekarUser,
		bool bJournal,
		FString& OutSuffix,
		FString& OutError)
	{
		const FString Names[] = {
			FMattekarSettingsApplyJournal::GameUserName(),
			FMattekarSettingsApplyJournal::MattekarUserName(),
			FMattekarSettingsApplyJournal::JournalName()};
		const bool Selected[] = {bGameUser, bMattekarUser, bJournal};
		const FString BaseSuffix = TransactionId == 0
			? TEXT("corrupt") : FString::Printf(TEXT("%llu"), TransactionId);
		OutSuffix = BaseSuffix;
		for (uint64 Discriminator = 0;; ++Discriminator)
		{
			if (Discriminator > 0)
			{
				OutSuffix = FString::Printf(
					TEXT("%s.%llu"), *BaseSuffix, Discriminator);
			}
			bool bCollision = false;
			for (const FString& Name : Names)
			{
				bCollision |= Storage::PathExists(
					Storage::RootPath(Root, Name + TEXT(".quarantine.") + OutSuffix));
			}
			if (!bCollision) { break; }
			if (Discriminator == MAX_uint64)
			{
				return Storage::TransactionFail(OutError, TEXT("settings quarantine suffix exhausted"));
			}
		}
		TArray<HANDLE> MoveHandles;
		bool Moved[UE_ARRAY_COUNT(Names)] = {};
		auto CloseMoveHandles = [&MoveHandles]()
		{
			for (const HANDLE Handle : MoveHandles) { ::CloseHandle(Handle); }
			MoveHandles.Reset();
		};
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Names); ++Index)
		{
			if (!Selected[Index]) { continue; }
			const FString Source = Storage::RootPath(Root, Names[Index]);
			if (!Storage::PathExists(Source)) { continue; }
			HANDLE Handle = ::CreateFileW(
				*Source, DELETE,
				FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
				nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
			if (Handle == INVALID_HANDLE_VALUE)
			{
				CloseMoveHandles();
				return Storage::TransactionFail(OutError, FString::Printf(
					TEXT("settings quarantine preflight failed (%lu): %s"),
					static_cast<uint32>(::GetLastError()), *Source));
			}
			MoveHandles.Add(Handle);
		}
		bool bMoved = false;
		for (int32 Index = 0; Index < UE_ARRAY_COUNT(Names); ++Index)
		{
			if (!Selected[Index]) { continue; }
			const FString Source = Storage::RootPath(Root, Names[Index]);
			if (!Storage::PathExists(Source)) { continue; }
			const FString Destination = Storage::RootPath(
				Root, Names[Index] + TEXT(".quarantine.") + OutSuffix);
			if (!Storage::MoveNoReplace(Source, Destination, OutError))
			{
				const FString MoveError = OutError;
				CloseMoveHandles();
				FString RollbackError;
				if (!Storage::RestoreQuarantine(
						Root, OutSuffix, Moved[0], Moved[1], Moved[2], RollbackError))
				{
					OutError = FString::Printf(
						TEXT("%s; earlier quarantine moves could not be restored: %s"),
						*MoveError, *RollbackError);
				}
				else
				{
					OutError = MoveError;
				}
				return false;
			}
			Moved[Index] = true;
			bMoved = true;
		}
		CloseMoveHandles();
		if (bMoved) { CleanupQuarantine(Root, OutSuffix); }
		return true;
	}

	bool RepairWithPair(
		const FString& Root,
		const FPairBytes& Pair,
		uint64 TransactionId,
		uint64 Generation,
		EMattekarSettingsRecoveryOutcome Outcome,
		bool bQuarantineOnlyJournal,
		FMattekarSettingsRecoveryResult& OutResult,
		EMattekarSettingsApplyFailure& OutFailure,
		FString& OutError)
	{
		if (!Pair.GameUser.IsSet() || !Pair.MattekarUser.IsSet() ||
			!ValidateCandidatePair(
				Pair.GameUser.GetValue(), Pair.MattekarUser.GetValue(), OutError))
		{
			OutFailure = EMattekarSettingsApplyFailure::CorruptState;
			return false;
		}
		FString Suffix;
		if (!Quarantine(
				Root, TransactionId,
				!bQuarantineOnlyJournal, !bQuarantineOnlyJournal, true,
				Suffix, OutError))
		{
			OutFailure = EMattekarSettingsApplyFailure::Unavailable;
			return false;
		}
		FMattekarSettingsApplyRecord Record;
		if (!CommitLocked(
				Root, Pair.GameUser.GetValue(), Pair.MattekarUser.GetValue(),
				Generation, TransactionId, EMattekarSettingsApplyFailpoint::None,
				Record, OutFailure, OutError))
		{
			const FString CommitError = OutError;
			FString RollbackError;
			if (!Storage::RestoreQuarantine(
					Root, Suffix,
					!bQuarantineOnlyJournal, !bQuarantineOnlyJournal, true,
					RollbackError))
			{
				OutError = FString::Printf(
					TEXT("%s; quarantined settings rollback also failed: %s"),
					*CommitError, *RollbackError);
			}
			else
			{
				OutError = FString::Printf(
					TEXT("%s; quarantined settings were restored"), *CommitError);
			}
			return false;
		}
		OutResult.Outcome = Outcome;
		OutResult.Record = Record;
		OutResult.bReportedCorruption = true;
		return true;
	}

	bool CompleteUnjournaledPair(
		const FString& Root,
		const FPairBytes& Active,
		const FPairBytes& Defaults,
		FMattekarSettingsRecoveryResult& OutResult,
		EMattekarSettingsApplyFailure& OutFailure,
		FString& OutError)
	{
		FPairBytes Completed = Active;
		if (!Completed.GameUser.IsSet())
		{
			Completed.GameUser = Defaults.GameUser;
		}
		if (!Completed.MattekarUser.IsSet())
		{
			Completed.MattekarUser = Defaults.MattekarUser;
		}
		if (!Completed.GameUser.IsSet() || !Completed.MattekarUser.IsSet())
		{
			OutFailure = EMattekarSettingsApplyFailure::CorruptState;
			return false;
		}
		if (!ValidateCandidatePair(
				Completed.GameUser.GetValue(), Completed.MattekarUser.GetValue(), OutError))
		{
			// Presence alone does not make a legacy survivor usable: a stock config write
			// interrupted at zero bytes is an invalid half, not a profile to preserve.
			// Keep the earlier repair behavior for that case so it cannot poison every
			// subsequent startup.
			OutError.Reset();
			return RepairWithPair(
				Root, Defaults, 0, 1,
				EMattekarSettingsRecoveryOutcome::IncompleteUnjournaledPairDefaults,
				false, OutResult, OutFailure, OutError);
		}

		// A pre-v5 install legitimately has GameUserSettings.ini without MattekarUser.ini.
		// Complete the absent peer first, then publish the resulting pair as generation one.
		// A crash before the journal exists leaves a complete no-journal pair; a crash after
		// it exists follows the ordinary candidate/baseline recovery matrix. The surviving
		// player file is never quarantined or replaced by a default.
		if (!Active.GameUser.IsSet() &&
			!Storage::AtomicWrite(
				Storage::RootPath(Root, FMattekarSettingsApplyJournal::GameUserName()),
				Completed.GameUser.GetValue(), OutError))
		{
			return false;
		}
		if (!Active.MattekarUser.IsSet() &&
			!Storage::AtomicWrite(
				Storage::RootPath(Root, FMattekarSettingsApplyJournal::MattekarUserName()),
				Completed.MattekarUser.GetValue(), OutError))
		{
			return false;
		}

		FMattekarSettingsApplyRecord Record;
		if (!CommitLocked(
				Root, Completed.GameUser.GetValue(), Completed.MattekarUser.GetValue(),
				1, 0, EMattekarSettingsApplyFailpoint::None,
				Record, OutFailure, OutError))
		{
			return false;
		}
		OutResult.Outcome = EMattekarSettingsRecoveryOutcome::CompletedUnjournaledPair;
		OutResult.Record = Record;
		OutResult.bReportedCorruption = false;
		return true;
	}
}

bool FMattekarSettingsApplyTransaction::Recover(
	const FString& RootDirectory,
	const TArray<uint8>& DefaultGameUserBytes,
	const TArray<uint8>& DefaultMattekarUserBytes,
	FMattekarSettingsRecoveryResult& OutResult,
	FString& OutError,
	EMattekarSettingsApplyFailure* OutFailure
#if !UE_BUILD_SHIPPING
	, EMattekarSettingsApplyFailpoint Failpoint
#endif
	)
{
#if UE_BUILD_SHIPPING
	const EMattekarSettingsApplyFailpoint Failpoint = EMattekarSettingsApplyFailpoint::None;
#endif
	OutResult = {};
	OutError.Reset();
	if (OutFailure != nullptr) { *OutFailure = EMattekarSettingsApplyFailure::Unavailable; }
	if (!ValidateCandidatePair(
		DefaultGameUserBytes, DefaultMattekarUserBytes, OutError))
	{
		if (OutFailure != nullptr) { *OutFailure = EMattekarSettingsApplyFailure::InvalidInput; }
		return false;
	}
	if (RootDirectory.IsEmpty() || FPaths::IsRelative(RootDirectory))
	{
		if (OutFailure != nullptr) { *OutFailure = EMattekarSettingsApplyFailure::InvalidInput; }
		return Storage::TransactionFail(OutError, TEXT("settings root must be an absolute path"));
	}
	const FString Root = Storage::NormalizeRoot(RootDirectory);
	FWriterLock Lock;
	bool bLockContended = false;
	bool bRootStructuralConflict = false;
	if (!Lock.Acquire(Root, bLockContended, bRootStructuralConflict, OutError))
	{
		if (OutFailure != nullptr)
		{
			*OutFailure = bLockContended
				? EMattekarSettingsApplyFailure::LockContention
				: bRootStructuralConflict
					? EMattekarSettingsApplyFailure::CorruptState
					: EMattekarSettingsApplyFailure::Unavailable;
		}
		return false;
	}
	EMattekarSettingsApplyFailure OperationFailure =
		EMattekarSettingsApplyFailure::Unavailable;
	auto Finish = [&OutResult, OutFailure](
		bool bSuccess,
		EMattekarSettingsApplyFailure Failure = EMattekarSettingsApplyFailure::Unavailable)
	{
		OutResult.bSucceeded = bSuccess;
		if (OutFailure != nullptr)
		{
			*OutFailure = bSuccess
				? EMattekarSettingsApplyFailure::None
				: Failure;
		}
		return bSuccess;
	};
	auto FinishOperation = [&Finish, &OperationFailure](bool bSuccess)
	{
		return Finish(bSuccess, OperationFailure);
	};
	FPairBytes Defaults;
	Defaults.GameUser = DefaultGameUserBytes;
	Defaults.MattekarUser = DefaultMattekarUserBytes;

	FMattekarSettingsApplyRecord Record;
	bool bJournalExists = false;
	bool bJournalCorrupt = false;
	FString JournalError;
	const bool bJournalValid = Storage::ReadRecord(
		Root, Record, bJournalExists, JournalError, &bJournalCorrupt);
	if (!bJournalValid && !bJournalCorrupt)
	{
		OutError = JournalError;
		return false;
	}
	if (bJournalValid && !bJournalExists)
	{
		FOrphanedPair Orphaned;
		if (!FindOrphanedPair(Root, Orphaned, OutError)) { return Finish(false); }
		if (Orphaned.TransactionId != 0)
		{
			if (Orphaned.Bytes.IsSet())
			{
				return FinishOperation(RepairWithPair(
					Root, Orphaned.Bytes.GetValue(), Orphaned.TransactionId, 1,
					Orphaned.bCandidate
						? EMattekarSettingsRecoveryOutcome::OrphanedTransactionRepublishedCandidate
						: EMattekarSettingsRecoveryOutcome::OrphanedTransactionRestoredBackup,
					Orphaned.bCandidate, OutResult, OperationFailure, OutError));
			}
			return FinishOperation(RepairWithPair(
				Root, Defaults, Orphaned.TransactionId, 1,
				EMattekarSettingsRecoveryOutcome::OrphanedTransactionDefaults,
				false, OutResult, OperationFailure, OutError));
		}
		FPairBytes Active;
		const EActivePairState ActiveState = ReadActiveState(Root, Active, OutError);
		if (ActiveState == EActivePairState::Unavailable) { return Finish(false); }
		if (ActiveState == EActivePairState::Incomplete)
		{
			return FinishOperation(CompleteUnjournaledPair(
				Root, Active, Defaults, OutResult, OperationFailure, OutError));
		}
		if (ActiveState == EActivePairState::Invalid)
		{
			return FinishOperation(RepairWithPair(
				Root, Defaults, 0, 1,
				EMattekarSettingsRecoveryOutcome::IncompleteUnjournaledPairDefaults,
				false, OutResult, OperationFailure, OutError));
		}
		OutResult.Outcome = EMattekarSettingsRecoveryOutcome::NoJournal;
		return Finish(true);
	}

	if (!bJournalValid)
	{
		FOrphanedPair Orphaned;
		if (!FindOrphanedPair(Root, Orphaned, OutError)) { return Finish(false); }
		if (Orphaned.TransactionId != 0)
		{
			if (Orphaned.Bytes.IsSet())
			{
				return FinishOperation(RepairWithPair(
					Root, Orphaned.Bytes.GetValue(), Orphaned.TransactionId, 1,
					Orphaned.bCandidate
						? EMattekarSettingsRecoveryOutcome::InvalidJournalRepublishedOrphanedCandidate
						: EMattekarSettingsRecoveryOutcome::InvalidJournalRestoredOrphanedBackup,
					Orphaned.bCandidate, OutResult, OperationFailure, OutError));
			}
			return FinishOperation(RepairWithPair(
				Root, Defaults, Orphaned.TransactionId, 1,
				EMattekarSettingsRecoveryOutcome::InvalidJournalDefaults,
				false, OutResult, OperationFailure, OutError));
		}
		FPairBytes Active;
		const EActivePairState ActiveState = ReadActiveState(Root, Active, OutError);
		if (ActiveState == EActivePairState::Unavailable) { return Finish(false); }
		if (ActiveState == EActivePairState::Complete)
		{
			return FinishOperation(RepairWithPair(
				Root, Active, 0, 1,
				EMattekarSettingsRecoveryOutcome::InvalidJournalActivePreserved,
				true, OutResult, OperationFailure, OutError));
		}
		return FinishOperation(RepairWithPair(
			Root, Defaults, 0, 1,
			EMattekarSettingsRecoveryOutcome::InvalidJournalDefaults,
			false, OutResult, OperationFailure, OutError));
	}

	const EMatchResult CandidateMatch = ActiveMatches(Root, Record.Candidate);
	const EMatchResult BaselineMatch = ActiveMatches(Root, Record.Baseline);
	const EMatchResult BackupMatch = PairMatches(Root, Record.Backup);
	if (CandidateMatch == EMatchResult::Unavailable ||
		BaselineMatch == EMatchResult::Unavailable ||
		BackupMatch == EMatchResult::Unavailable)
	{
		return Finish(Storage::TransactionFail(
			OutError, TEXT("settings state is temporarily unreadable during recovery")));
	}
	const bool bCandidateMatches = CandidateMatch == EMatchResult::Match;
	const bool bBaselineMatches = BaselineMatch == EMatchResult::Match;
	const bool bBackupMatches = BackupMatch == EMatchResult::Match;
	if (Record.Phase != EMattekarSettingsApplyPhase::Committed)
	{
		if (bCandidateMatches)
		{
			Record.Phase = EMattekarSettingsApplyPhase::Committed;
			Record.CommittedPair = EMattekarSettingsCommittedPair::Candidate;
			if (!Storage::PublishRecord(Root, Record, OutError)) { return Finish(false); }
			CleanupOldTransactions(Root, Record.TransactionId);
			OutResult.Outcome = EMattekarSettingsRecoveryOutcome::CompletedCandidate;
			OutResult.Record = Record;
			return Finish(true);
		}
		if (bBackupMatches)
		{
			if (!InstallActive(
				Root, Record.Backup, Failpoint, OperationFailure, OutError))
			{
				return Finish(false, OperationFailure);
			}
			Record.Phase = EMattekarSettingsApplyPhase::Committed;
			Record.CommittedPair = EMattekarSettingsCommittedPair::Baseline;
			if (!Storage::PublishRecord(Root, Record, OutError)) { return Finish(false); }
			CleanupOldTransactions(Root, Record.TransactionId);
			OutResult.Outcome = EMattekarSettingsRecoveryOutcome::RestoredBaseline;
			OutResult.Record = Record;
			return Finish(true);
		}
		if (Record.SettingsCommitGeneration == MAX_uint64)
		{
			return Finish(Storage::TransactionFail(
				OutError, TEXT("settings commit generation exhausted during recovery")),
				EMattekarSettingsApplyFailure::CorruptState);
		}
		return FinishOperation(RepairWithPair(
			Root, Defaults, Record.TransactionId,
			Record.SettingsCommitGeneration + 1,
			EMattekarSettingsRecoveryOutcome::IncompletePairDefaults,
			false, OutResult, OperationFailure, OutError));
	}

	const bool bExpectedMatches =
		Record.CommittedPair == EMattekarSettingsCommittedPair::Candidate
		? bCandidateMatches : bBaselineMatches;
	if (bExpectedMatches)
	{
		CleanupOldTransactions(Root, Record.TransactionId);
		OutResult.Outcome = EMattekarSettingsRecoveryOutcome::ValidatedCommitted;
		OutResult.Record = Record;
		return Finish(true);
	}
	if (bBaselineMatches)
	{
		Record.CommittedPair = EMattekarSettingsCommittedPair::Baseline;
		if (!Storage::PublishRecord(Root, Record, OutError)) { return Finish(false); }
		CleanupOldTransactions(Root, Record.TransactionId);
		OutResult.Outcome =
			EMattekarSettingsRecoveryOutcome::CommittedBaselineReclassified;
		OutResult.Record = Record;
		OutResult.bReportedCorruption = true;
		return Finish(true);
	}
	FPairBytes Active;
	const EActivePairState ActiveState = ReadActiveState(Root, Active, OutError);
	if (ActiveState == EActivePairState::Unavailable)
	{
		return Finish(false);
	}
	if (ActiveState == EActivePairState::Complete)
	{
		if (Record.SettingsCommitGeneration == MAX_uint64)
		{
			return Finish(Storage::TransactionFail(
				OutError, TEXT("settings commit generation exhausted during recovery")),
				EMattekarSettingsApplyFailure::CorruptState);
		}
		return FinishOperation(RepairWithPair(
			Root, Active, Record.TransactionId,
			Record.SettingsCommitGeneration + 1,
			EMattekarSettingsRecoveryOutcome::CommittedActivePreserved,
			true, OutResult, OperationFailure, OutError));
	}
	if (bBackupMatches)
	{
		if (!InstallActive(
			Root, Record.Backup, Failpoint, OperationFailure, OutError))
		{
			return Finish(false, OperationFailure);
		}
		Record.CommittedPair = EMattekarSettingsCommittedPair::Baseline;
		if (!Storage::PublishRecord(Root, Record, OutError)) { return Finish(false); }
		CleanupOldTransactions(Root, Record.TransactionId);
		OutResult.Outcome =
			EMattekarSettingsRecoveryOutcome::CommittedCorruptionRestoredBaseline;
		OutResult.Record = Record;
		OutResult.bReportedCorruption = true;
		return Finish(true);
	}
	if (Record.SettingsCommitGeneration == MAX_uint64)
	{
		return Finish(Storage::TransactionFail(
			OutError, TEXT("settings commit generation exhausted during recovery")),
			EMattekarSettingsApplyFailure::CorruptState);
	}
	return FinishOperation(RepairWithPair(
		Root, Defaults, Record.TransactionId,
		Record.SettingsCommitGeneration + 1,
		EMattekarSettingsRecoveryOutcome::CommittedCorruptionDefaults,
		false, OutResult, OperationFailure, OutError));
}
