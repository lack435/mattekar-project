#include "MattekarSettingsApplyTransaction.h"
#include "MattekarSettingsApplyStorage.h"
#include "MattekarSettingsApplyTransactionInternal.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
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
	constexpr TCHAR LockName[] = TEXT("MattekarSettingsApplyV1.lock");

	namespace Storage = MattekarSettingsApplyStorage;
	using MattekarSettingsApplyStorage::FOptionalBytes;
	using MattekarSettingsApplyStorage::FPairBytes;
	using MattekarSettingsApplyStorage::ActiveMatches;
	using MattekarSettingsApplyStorage::CommitLocked;
	using MattekarSettingsApplyStorage::CrashAt;
	using MattekarSettingsApplyStorage::EMatchResult;
	using MattekarSettingsApplyStorage::FindTransactionDirectories;
	using MattekarSettingsApplyStorage::FWriterLock;
	using MattekarSettingsApplyStorage::ValidateCandidatePair;

	// The public boundary requires one fully resolved absolute config root. Raw Win32
	// owns file-byte I/O that needs FlushFileBuffers/write-through; IFileManager is
	// limited to directory metadata and cleanup over that same physical root. Native
	// monotonic-id tests prove that each layer observes the other's transaction work.

	FMattekarSettingsPairRef MakePairRef(
		const FString& GamePath,
		const FString& MattekarPath,
		const FPairBytes& Bytes,
		FString& OutError)
	{
		return FMattekarSettingsApplyJournal::MakePairRef(
			GamePath, MattekarPath,
			Bytes.GameUser.IsSet() ? &Bytes.GameUser.GetValue() : nullptr,
			Bytes.MattekarUser.IsSet() ? &Bytes.MattekarUser.GetValue() : nullptr,
			OutError);
	}

	FMattekarSettingsPairRef ActiveRef(const FPairBytes& Bytes, FString& OutError)
	{
		return MakePairRef(
			FMattekarSettingsApplyJournal::GameUserName(),
			FMattekarSettingsApplyJournal::MattekarUserName(), Bytes, OutError);
	}

	EMatchResult FileMatches(
		const FString& Root,
		const FMattekarSettingsFileRef& Ref)
	{
		FOptionalBytes Bytes;
		FString IgnoredError;
		bool bCorrupt = false;
		if (!Storage::ReadOptionalFile(
			Storage::RootPath(Root, Ref.Path),
			FMattekarSettingsApplyJournal::MaximumSettingsFileBytes,
			Bytes, IgnoredError, &bCorrupt))
		{
			return bCorrupt ? EMatchResult::Mismatch : EMatchResult::Unavailable;
		}
		if (!Ref.bExists)
		{
			return !Bytes.IsSet() ? EMatchResult::Match : EMatchResult::Mismatch;
		}
		return Bytes.IsSet() &&
			static_cast<uint64>(Bytes->Num()) == Ref.ByteCount &&
			FMattekarSettingsApplyJournal::HashBytes(Bytes.GetValue()).Equals(
				Ref.Sha256, ESearchCase::CaseSensitive)
			? EMatchResult::Match : EMatchResult::Mismatch;
	}

	bool ParseTransactionDirectory(const FString& Name, uint64& OutId)
	{
		if (Name.Len() != 20) { return false; }
		for (const TCHAR Character : Name)
		{
			if (Character < TEXT('0') || Character > TEXT('9')) { return false; }
		}
		return LexTryParseString(OutId, *Name);
	}

	bool NextTransactionId(
		const FString& Root,
		uint64 Minimum,
		uint64& OutId,
		FString& OutError)
	{
		uint64 Maximum = Minimum;
		TMap<uint64, FString> Directories;
		FindTransactionDirectories(Root, Directories);
		for (const TPair<uint64, FString>& Entry : Directories)
		{
			Maximum = FMath::Max(Maximum, Entry.Key);
		}
		FMattekarSettingsApplyRecord JournalRecord;
		bool bJournalExists = false;
		FString JournalError;
		if (Storage::ReadRecord(Root, JournalRecord, bJournalExists, JournalError) && bJournalExists)
		{
			Maximum = FMath::Max(Maximum, JournalRecord.TransactionId);
		}
		if (Maximum == MAX_uint64)
		{
			return Storage::TransactionFail(OutError, TEXT("settings transaction id exhausted"));
		}
		OutId = Maximum + 1;
		return true;
	}
}

namespace MattekarSettingsApplyStorage
{
	FWriterLock::~FWriterLock()
	{
#if PLATFORM_WINDOWS
		if (Handle != INVALID_HANDLE_VALUE) { ::CloseHandle(Handle); }
#endif
	}

	bool FWriterLock::Acquire(
		const FString& Root,
		bool& bOutContended,
		bool& bOutStructuralConflict,
		FString& OutError)
	{
		bOutContended = false;
		bOutStructuralConflict = false;
		if (!Storage::EnsureDirectory(Root, OutError, &bOutStructuralConflict)) { return false; }
#if PLATFORM_WINDOWS
		const FString Path = Storage::RootPath(Root, LockName);
		constexpr double LockWaitSeconds = 5.0;
		constexpr float LockRetrySeconds = 0.025f;
		const double Deadline = FPlatformTime::Seconds() + LockWaitSeconds;
		for (;;)
		{
			Handle = ::CreateFileW(
				*Path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr,
				OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
			if (Handle != INVALID_HANDLE_VALUE) { return true; }
			const DWORD Error = ::GetLastError();
			if (Error != ERROR_SHARING_VIOLATION && Error != ERROR_LOCK_VIOLATION)
			{
				return Storage::TransactionFail(OutError, FString::Printf(
					TEXT("settings writer lock could not be acquired (%lu)"),
					static_cast<uint32>(Error)));
			}
			if (FPlatformTime::Seconds() >= Deadline)
			{
				bOutContended = true;
				return Storage::TransactionFail(OutError, TEXT(
					"settings writer lock remained contended after bounded wait"));
			}
			FPlatformProcess::SleepNoStats(LockRetrySeconds);
		}
#else
		return Storage::TransactionFail(OutError, TEXT("settings writer lock requires Windows"));
#endif
	}

	bool ValidateCandidatePair(
		const TArray<uint8>& GameUserBytes,
		const TArray<uint8>& MattekarUserBytes,
		FString& OutError)
	{
		if (GameUserBytes.IsEmpty() || MattekarUserBytes.IsEmpty())
		{
			return Storage::TransactionFail(OutError, TEXT("candidate settings files must be nonempty"));
		}
		if (static_cast<uint64>(GameUserBytes.Num()) >
				FMattekarSettingsApplyJournal::MaximumSettingsFileBytes ||
			static_cast<uint64>(MattekarUserBytes.Num()) >
				FMattekarSettingsApplyJournal::MaximumSettingsFileBytes)
		{
			return Storage::TransactionFail(OutError, TEXT("candidate settings file exceeds the v1 bound"));
		}
		return true;
	}

	bool CrashAt(
		EMattekarSettingsApplyFailpoint Actual,
		EMattekarSettingsApplyFailpoint Expected,
		EMattekarSettingsApplyFailure& OutFailure,
		FString& OutError)
	{
		if (Actual != Expected)
		{
			return false;
		}
		OutFailure = EMattekarSettingsApplyFailure::InjectedCrash;
		Storage::TransactionFail(OutError, TEXT("injected settings transaction crash"));
		return true;
	}

	EMatchResult PairMatches(const FString& Root, const FMattekarSettingsPairRef& Pair)
	{
		const EMatchResult Game = FileMatches(Root, Pair.GameUser);
		const EMatchResult Mattekar = FileMatches(Root, Pair.MattekarUser);
		if (Game == EMatchResult::Unavailable || Mattekar == EMatchResult::Unavailable)
		{
			return EMatchResult::Unavailable;
		}
		return Game == EMatchResult::Match && Mattekar == EMatchResult::Match
			? EMatchResult::Match : EMatchResult::Mismatch;
	}

	EMatchResult ActiveMatches(const FString& Root, const FMattekarSettingsPairRef& Pair)
	{
		FMattekarSettingsPairRef Active = Pair;
		Active.GameUser.Path = FMattekarSettingsApplyJournal::GameUserName();
		Active.MattekarUser.Path = FMattekarSettingsApplyJournal::MattekarUserName();
		return PairMatches(Root, Active);
	}

	bool Materialize(
		const FString& Root,
		const FMattekarSettingsFileRef& Ref,
		const FOptionalBytes& Bytes,
		FString& OutError,
		EMattekarSettingsApplyFailure* OutFailure)
	{
		const FString Path = Storage::RootPath(Root, Ref.Path);
		if (!Ref.bExists)
		{
			if (Bytes.IsSet())
			{
				return Storage::TransactionFail(OutError, TEXT("missing file identity has materialized bytes"));
			}
			return Storage::DeleteOptional(Path, OutError);
		}
		if (!Bytes.IsSet() || static_cast<uint64>(Bytes->Num()) != Ref.ByteCount ||
			!FMattekarSettingsApplyJournal::HashBytes(Bytes.GetValue()).Equals(
				Ref.Sha256, ESearchCase::CaseSensitive))
		{
			return Storage::TransactionFail(OutError, TEXT("materialized bytes do not match their file identity"));
		}
		bool bStructuralConflict = false;
		const bool bWritten = Storage::AtomicWrite(
			Path, Bytes.GetValue(), OutError, &bStructuralConflict);
		if (!bWritten && bStructuralConflict && OutFailure != nullptr)
		{
			*OutFailure = EMattekarSettingsApplyFailure::CorruptState;
		}
		return bWritten;
	}

	void FindTransactionDirectories(const FString& Root, TMap<uint64, FString>& Out)
	{
		Out.Reset();
		const FString Work = Storage::RootPath(
			Root, FMattekarSettingsApplyJournal::WorkDirectoryName());
		TArray<FString> Names;
		IFileManager::Get().FindFiles(Names, *FPaths::Combine(Work, TEXT("*")), false, true);
		for (const FString& Name : Names)
		{
			uint64 Id = 0;
			if (ParseTransactionDirectory(Name, Id)) { Out.Add(Id, Name); }
		}
	}

	void CleanupOldTransactions(const FString& Root, uint64 KeepTransactionId)
	{
		TMap<uint64, FString> Directories;
		FindTransactionDirectories(Root, Directories);
		const FString Work = Storage::RootPath(
			Root, FMattekarSettingsApplyJournal::WorkDirectoryName());
		for (const TPair<uint64, FString>& Entry : Directories)
		{
			if (Entry.Key != KeepTransactionId)
			{
				IFileManager::Get().DeleteDirectory(
					*FPaths::Combine(Work, Entry.Value), false, true);
			}
		}
	}

	bool CommitLocked(
		const FString& Root,
		const TArray<uint8>& GameUserBytes,
		const TArray<uint8>& MattekarUserBytes,
		uint64 Generation,
		uint64 MinimumTransactionId,
		EMattekarSettingsApplyFailpoint Failpoint,
		FMattekarSettingsApplyRecord& OutRecord,
		EMattekarSettingsApplyFailure& OutFailure,
		FString& OutError)
	{
		OutFailure = EMattekarSettingsApplyFailure::Unavailable;
		if (Generation == 0)
		{
			OutFailure = EMattekarSettingsApplyFailure::InvalidInput;
			return Storage::TransactionFail(OutError, TEXT("settings commit generations start at one"));
		}
		if (!ValidateCandidatePair(GameUserBytes, MattekarUserBytes, OutError))
		{
			OutFailure = EMattekarSettingsApplyFailure::InvalidInput;
			return false;
		}
		uint64 TransactionId = 0;
		if (!NextTransactionId(Root, MinimumTransactionId, TransactionId, OutError))
		{
			OutFailure = EMattekarSettingsApplyFailure::CorruptState;
			return false;
		}
		FPairBytes BaselineBytes;
		bool bBaselineCorrupt = false;
		if (!Storage::ReadActivePair(Root, BaselineBytes, OutError, &bBaselineCorrupt))
		{
			OutFailure = bBaselineCorrupt
				? EMattekarSettingsApplyFailure::CorruptState
				: EMattekarSettingsApplyFailure::Unavailable;
			return false;
		}
		if (BaselineBytes.GameUser.IsSet() != BaselineBytes.MattekarUser.IsSet())
		{
			OutFailure = EMattekarSettingsApplyFailure::CorruptState;
			return Storage::TransactionFail(OutError, TEXT("active settings baseline is an incomplete pair"));
		}
		FString BackupGamePath;
		FString BackupMattekarPath;
		FString CandidateGamePath;
		FString CandidateMattekarPath;
		FMattekarSettingsApplyJournal::GetTransactionPairPaths(
			TransactionId, TEXT("backup"), BackupGamePath, BackupMattekarPath);
		FMattekarSettingsApplyJournal::GetTransactionPairPaths(
			TransactionId, TEXT("candidate"), CandidateGamePath, CandidateMattekarPath);
		FPairBytes CandidateBytes;
		CandidateBytes.GameUser = GameUserBytes;
		CandidateBytes.MattekarUser = MattekarUserBytes;

		OutRecord = {};
		OutRecord.TransactionId = TransactionId;
		OutRecord.SettingsCommitGeneration = Generation;
		OutRecord.Baseline = ActiveRef(BaselineBytes, OutError);
		if (!OutError.IsEmpty()) { return false; }
		OutRecord.Backup = MakePairRef(
			BackupGamePath, BackupMattekarPath, BaselineBytes, OutError);
		if (!OutError.IsEmpty()) { return false; }
		OutRecord.Candidate = MakePairRef(
			CandidateGamePath, CandidateMattekarPath, CandidateBytes, OutError);
		if (!OutError.IsEmpty()) { return false; }

		if (!Materialize(
				Root, OutRecord.Backup.GameUser, BaselineBytes.GameUser,
				OutError, &OutFailure) ||
			!Materialize(Root, OutRecord.Backup.MattekarUser,
				BaselineBytes.MattekarUser, OutError, &OutFailure) ||
			!Materialize(Root, OutRecord.Candidate.GameUser,
				CandidateBytes.GameUser, OutError, &OutFailure) ||
			!Materialize(Root, OutRecord.Candidate.MattekarUser,
				CandidateBytes.MattekarUser, OutError, &OutFailure) ||
			!Storage::PublishRecord(Root, OutRecord, OutError))
		{
			return false;
		}
		if (CrashAt(Failpoint, EMattekarSettingsApplyFailpoint::AfterPrepared,
			OutFailure, OutError))
		{
			return false;
		}
		if (!Storage::AtomicWrite(
				Storage::RootPath(Root, FMattekarSettingsApplyJournal::GameUserName()),
				GameUserBytes, OutError))
		{
			return false;
		}
		if (CrashAt(Failpoint, EMattekarSettingsApplyFailpoint::AfterFirstReplace,
			OutFailure, OutError))
		{
			return false;
		}
		if (!Storage::AtomicWrite(
				Storage::RootPath(Root, FMattekarSettingsApplyJournal::MattekarUserName()),
				MattekarUserBytes, OutError))
		{
			return false;
		}
		if (CrashAt(Failpoint, EMattekarSettingsApplyFailpoint::AfterSecondReplace,
			OutFailure, OutError))
		{
			return false;
		}
		OutRecord.Phase = EMattekarSettingsApplyPhase::FilesReplaced;
		if (!Storage::PublishRecord(Root, OutRecord, OutError)) { return false; }
		if (CrashAt(Failpoint,
			EMattekarSettingsApplyFailpoint::AfterFilesReplaced, OutFailure, OutError))
		{
			return false;
		}
		const EMatchResult ActiveMatch = ActiveMatches(Root, OutRecord.Candidate);
		if (ActiveMatch != EMatchResult::Match)
		{
			OutFailure = ActiveMatch == EMatchResult::Unavailable
				? EMattekarSettingsApplyFailure::Unavailable
				: EMattekarSettingsApplyFailure::CorruptState;
			return Storage::TransactionFail(OutError, TEXT("active files do not match the candidate pair"));
		}
		OutRecord.Phase = EMattekarSettingsApplyPhase::Committed;
		OutRecord.CommittedPair = EMattekarSettingsCommittedPair::Candidate;
		if (!Storage::PublishRecord(Root, OutRecord, OutError)) { return false; }
		CleanupOldTransactions(Root, TransactionId);
		if (CrashAt(Failpoint,
			EMattekarSettingsApplyFailpoint::AfterCommitted, OutFailure, OutError))
		{
			return false;
		}
		OutFailure = EMattekarSettingsApplyFailure::None;
		return true;
	}
}

TOptional<uint64> FMattekarSettingsApplyTransaction::NextCommitGeneration(
	const FMattekarSettingsRecoveryResult& RecoveryResult)
{
	if (!RecoveryResult.bSucceeded) { return {}; }
	if (!RecoveryResult.Record.IsSet()) { return 1; }
	const uint64 Generation = RecoveryResult.Record->SettingsCommitGeneration;
	return Generation == MAX_uint64 ? TOptional<uint64>() : TOptional<uint64>(Generation + 1);
}

bool FMattekarSettingsApplyTransaction::CommitPair(
	const FString& RootDirectory,
	const TArray<uint8>& GameUserBytes,
	const TArray<uint8>& MattekarUserBytes,
	uint64 SettingsCommitGeneration,
	FMattekarSettingsApplyRecord& OutRecord,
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
	OutRecord = {};
	OutError.Reset();
	if (OutFailure != nullptr) { *OutFailure = EMattekarSettingsApplyFailure::Unavailable; }
	if (!ValidateCandidatePair(GameUserBytes, MattekarUserBytes, OutError))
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

	FMattekarSettingsApplyRecord Previous;
	bool bJournalExists = false;
	if (!Storage::ReadRecord(Root, Previous, bJournalExists, OutError)) { return false; }
	if (bJournalExists)
	{
		const FMattekarSettingsPairRef& Expected =
			Previous.CommittedPair == EMattekarSettingsCommittedPair::Candidate
			? Previous.Candidate : Previous.Baseline;
		const EMatchResult ExpectedMatch = ActiveMatches(Root, Expected);
		if (Previous.Phase != EMattekarSettingsApplyPhase::Committed ||
			ExpectedMatch != EMatchResult::Match)
		{
			if (OutFailure != nullptr)
			{
				*OutFailure = ExpectedMatch == EMatchResult::Unavailable
					? EMattekarSettingsApplyFailure::Unavailable
					: EMattekarSettingsApplyFailure::CorruptState;
			}
			return Storage::TransactionFail(OutError,
				TEXT("startup recovery must resolve the previous journal first"));
		}
		if (SettingsCommitGeneration <= Previous.SettingsCommitGeneration)
		{
			if (Previous.SettingsCommitGeneration == MAX_uint64)
			{
				if (OutFailure != nullptr)
				{
					*OutFailure = EMattekarSettingsApplyFailure::CorruptState;
				}
				return Storage::TransactionFail(
					OutError, TEXT("settings commit generation is exhausted"));
			}
			SettingsCommitGeneration = Previous.SettingsCommitGeneration + 1;
		}
	}
	EMattekarSettingsApplyFailure CommitFailure = EMattekarSettingsApplyFailure::Unavailable;
	const bool bCommitted = CommitLocked(
		Root, GameUserBytes, MattekarUserBytes, SettingsCommitGeneration, 0,
		Failpoint, OutRecord, CommitFailure, OutError);
	if (OutFailure != nullptr)
	{
		*OutFailure = bCommitted ? EMattekarSettingsApplyFailure::None : CommitFailure;
	}
	return bCommitted;
}

bool FMattekarSettingsApplyTransaction::RebaselineAndCommitPair(
	const FString& RootDirectory,
	const TArray<uint8>& GameUserBytes,
	const TArray<uint8>& MattekarUserBytes,
	uint64 SettingsCommitGeneration,
	FMattekarSettingsApplyRecord& OutRecord,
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
	OutRecord = {};
	OutError.Reset();
	if (OutFailure != nullptr)
	{
		*OutFailure = EMattekarSettingsApplyFailure::Unavailable;
	}
	if (!ValidateCandidatePair(GameUserBytes, MattekarUserBytes, OutError))
	{
		if (OutFailure != nullptr)
		{
			*OutFailure = EMattekarSettingsApplyFailure::InvalidInput;
		}
		return false;
	}
	if (RootDirectory.IsEmpty() || FPaths::IsRelative(RootDirectory))
	{
		if (OutFailure != nullptr)
		{
			*OutFailure = EMattekarSettingsApplyFailure::InvalidInput;
		}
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

	FMattekarSettingsApplyRecord Previous;
	bool bJournalExists = false;
	if (!Storage::ReadRecord(Root, Previous, bJournalExists, OutError) ||
		!bJournalExists || Previous.Phase != EMattekarSettingsApplyPhase::Committed)
	{
		if (OutFailure != nullptr)
		{
			*OutFailure = EMattekarSettingsApplyFailure::CorruptState;
		}
		return Storage::TransactionFail(
			OutError, TEXT("only a valid committed journal may be re-baselined"));
	}
	if (SettingsCommitGeneration <= Previous.SettingsCommitGeneration)
	{
		if (Previous.SettingsCommitGeneration == MAX_uint64)
		{
			if (OutFailure != nullptr)
			{
				*OutFailure = EMattekarSettingsApplyFailure::CorruptState;
			}
			return Storage::TransactionFail(
				OutError, TEXT("settings commit generation is exhausted"));
		}
		SettingsCommitGeneration = Previous.SettingsCommitGeneration + 1;
	}

	FPairBytes Active;
	bool bActiveCorrupt = false;
	if (!Storage::ReadActivePair(Root, Active, OutError, &bActiveCorrupt))
	{
		if (OutFailure != nullptr)
		{
			*OutFailure = bActiveCorrupt
				? EMattekarSettingsApplyFailure::CorruptState
				: EMattekarSettingsApplyFailure::Unavailable;
		}
		return false;
	}
	// Engine validation may delete exactly GameUserSettings.ini. Fill only a missing
	// peer from the already-serialized candidate so CommitLocked can retain a complete
	// baseline without replacing the surviving player file.
	if (Active.GameUser.IsSet() != Active.MattekarUser.IsSet())
	{
		const bool bCompleted = !Active.GameUser.IsSet()
			? Storage::AtomicWrite(
				Storage::RootPath(Root, FMattekarSettingsApplyJournal::GameUserName()),
				GameUserBytes, OutError)
			: Storage::AtomicWrite(
				Storage::RootPath(Root, FMattekarSettingsApplyJournal::MattekarUserName()),
				MattekarUserBytes, OutError);
		if (!bCompleted)
		{
			return false;
		}
		EMattekarSettingsApplyFailure CrashFailure =
			EMattekarSettingsApplyFailure::Unavailable;
		if (CrashAt(
				Failpoint,
				EMattekarSettingsApplyFailpoint::AfterRebaselinePeerFill,
				CrashFailure,
				OutError))
		{
			if (OutFailure != nullptr)
			{
				*OutFailure = CrashFailure;
			}
			return false;
		}
	}

	EMattekarSettingsApplyFailure CommitFailure =
		EMattekarSettingsApplyFailure::Unavailable;
	const bool bCommitted = CommitLocked(
		Root, GameUserBytes, MattekarUserBytes, SettingsCommitGeneration,
		Previous.TransactionId, Failpoint,
		OutRecord, CommitFailure, OutError);
	if (OutFailure != nullptr)
	{
		*OutFailure = bCommitted
			? EMattekarSettingsApplyFailure::None : CommitFailure;
	}
	return bCommitted;
}
