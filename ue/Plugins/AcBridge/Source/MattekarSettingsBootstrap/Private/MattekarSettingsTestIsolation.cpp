#include "MattekarSettingsTestIsolation.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "MattekarSettingsApplyJournal.h"
#include "MattekarSettingsApplyStorage.h"
#include "MattekarSettingsApplyTransactionInternal.h"
#include "MattekarSettingsBootstrap.h"
#include "MattekarSettingsTestReader.h"

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogMattekarSettingsTestIsolation, Log, All);

namespace Storage = MattekarSettingsApplyStorage;

static bool IsSettingsFileName(const FString& Name)
{
	// The lock is the writer's mutex, not saved state: it stays as it is.
	if (Name.Equals(TEXT("MattekarSettingsApplyV1.lock"), ESearchCase::IgnoreCase))
	{
		return false;
	}
	// Each prefix also takes the file's quarantined and temporary copies (Name.quarantine.N,
	// Name.<pid>.<guid>.tmp); the work-folder name also prefixes the journal.
	return Name.StartsWith(FMattekarSettingsApplyJournal::GameUserName()) ||
		Name.StartsWith(FMattekarSettingsApplyJournal::MattekarUserName()) ||
		Name.StartsWith(FMattekarSettingsApplyJournal::WorkDirectoryName());
}

static FString RelativeTo(const FString& Root, const TCHAR* Path)
{
	FString Relative(Path);
	FPaths::NormalizeFilename(Relative);
	const FString Prefix = Root + TEXT("/");
	if (Relative.StartsWith(Prefix))
	{
		Relative.RightChopInline(Prefix.Len());
	}
	return Relative;
}

// Reads the bytes rather than trusting size and time: a commit can rewrite the journal at the same
// size within one file-time tick.
static bool ReadSettingsFiles(
	const FString& Root,
	TMap<FString, TArray<uint8>>& OutFiles,
	TSet<FString>& OutDirectories,
	FString& OutError)
{
	OutFiles.Reset();
	OutDirectories.Reset();
	TArray<FString> FilePaths;
	IFileManager& FileManager = IFileManager::Get();
	const auto Record = [&Root, &FilePaths, &OutDirectories](const TCHAR* Path, bool bIsDirectory)
	{
		if (bIsDirectory)
		{
			OutDirectories.Add(RelativeTo(Root, Path));
		}
		else
		{
			FilePaths.Add(RelativeTo(Root, Path));
		}
		return true;
	};
	FileManager.IterateDirectory(*Root,
		[&Record](const TCHAR* Path, bool bIsDirectory)
		{
			return IsSettingsFileName(FPaths::GetCleanFilename(Path)) ? Record(Path, bIsDirectory) : true;
		});
	const FString WorkFolder = Storage::RootPath(Root, FMattekarSettingsApplyJournal::WorkDirectoryName());
	if (FileManager.DirectoryExists(*WorkFolder))
	{
		FileManager.IterateDirectoryRecursively(*WorkFolder, Record);
	}
	for (const FString& Relative : FilePaths)
	{
		TArray<uint8>& Bytes = OutFiles.Add(Relative);
		if (!FFileHelper::LoadFileToArray(Bytes, *Storage::RootPath(Root, Relative)))
		{
			OutError = FString::Printf(TEXT("could not read %s"), *Relative);
			return false;
		}
	}
	return true;
}

static bool AcquireWriterLock(const FString& Root, Storage::FWriterLock& Lock, FString& OutError)
{
	bool bContended = false;
	bool bStructuralConflict = false;
	return Lock.Acquire(Root, bContended, bStructuralConflict, OutError);
}

bool FMattekarSettingsRootSnapshot::Capture(const FString& RootDirectory, FString& OutError)
{
	OutError.Reset();
	bCaptured = false;
	const FString Root = Storage::NormalizeRoot(RootDirectory);
	Storage::FWriterLock Lock;
	if (!AcquireWriterLock(Root, Lock, OutError) || !ReadSettingsFiles(Root, Files, Directories, OutError))
	{
		return false;
	}
	bCaptured = true;
	return true;
}

bool FMattekarSettingsRootSnapshot::HasChanged(const FString& RootDirectory) const
{
	TMap<FString, TArray<uint8>> CurrentFiles;
	TSet<FString> CurrentDirectories;
	FString Error;
	if (!ReadSettingsFiles(Storage::NormalizeRoot(RootDirectory), CurrentFiles, CurrentDirectories, Error) ||
		CurrentFiles.Num() != Files.Num() || CurrentDirectories.Num() != Directories.Num() ||
		!CurrentDirectories.Includes(Directories))
	{
		return true;
	}
	for (const TPair<FString, TArray<uint8>>& Current : CurrentFiles)
	{
		const TArray<uint8>* Held = Files.Find(Current.Key);
		if (!Held || *Held != Current.Value)
		{
			return true;
		}
	}
	return false;
}

bool FMattekarSettingsRootSnapshot::Restore(
	const FString& RootDirectory,
	const FMattekarSettingsApplyRecord* OwnCommit,
	FString& OutError)
{
	OutError.Reset();
	if (!bCaptured)
	{
		OutError = TEXT("nothing was captured");
		return false;
	}
	const FString Root = Storage::NormalizeRoot(RootDirectory);
	Storage::FWriterLock Lock;
	TMap<FString, TArray<uint8>> CurrentFiles;
	TSet<FString> CurrentDirectories;
	if (!AcquireWriterLock(Root, Lock, OutError) ||
		!ReadSettingsFiles(Root, CurrentFiles, CurrentDirectories, OutError))
	{
		return false;
	}
	// Every commit publishes a new journal. Unless it is exactly the record of the caller's own
	// commit, it is another editor's save (perhaps reusing a transaction id a restore freed), and it
	// stays with the files it describes.
	const FString JournalName = FMattekarSettingsApplyJournal::JournalName();
	const TArray<uint8>* CapturedJournal = Files.Find(JournalName);
	const TArray<uint8>* CurrentJournal = CurrentFiles.Find(JournalName);
	const bool bJournalUnchanged = CapturedJournal && CurrentJournal
		? *CapturedJournal == *CurrentJournal : CapturedJournal == CurrentJournal;
	if (!bJournalUnchanged)
	{
		FMattekarSettingsApplyRecord Record;
		bool bJournalExists = false;
		FString JournalError;
		if (!OwnCommit || !Storage::ReadRecord(Root, Record, bJournalExists, JournalError) ||
			!bJournalExists || !(Record == *OwnCommit))
		{
			OutError = TEXT("another writer committed the settings since the snapshot");
			return false;
		}
	}
	IFileManager& FileManager = IFileManager::Get();
	for (const TPair<FString, TArray<uint8>>& Current : CurrentFiles)
	{
		if (!Files.Contains(Current.Key) &&
			!FileManager.Delete(*Storage::RootPath(Root, Current.Key), false, true, true))
		{
			OutError = FString::Printf(TEXT("could not remove %s"), *Current.Key);
			return false;
		}
	}
	// Deepest first, so a removed folder is empty by the time it is deleted.
	TArray<FString> AddedDirectories = CurrentDirectories.Difference(Directories).Array();
	AddedDirectories.Sort([](const FString& Left, const FString& Right) { return Left.Len() > Right.Len(); });
	for (const FString& Directory : AddedDirectories)
	{
		FileManager.DeleteDirectory(*Storage::RootPath(Root, Directory), false, true);
	}
	for (const FString& Directory : Directories)
	{
		FileManager.MakeDirectory(*Storage::RootPath(Root, Directory), true);
	}
	for (const TPair<FString, TArray<uint8>>& Held : Files)
	{
		const TArray<uint8>* Current = CurrentFiles.Find(Held.Key);
		if ((!Current || *Current != Held.Value) &&
			!Storage::AtomicWrite(Storage::RootPath(Root, Held.Key), Held.Value, OutError))
		{
			return false;
		}
	}
	return true;
}

static FMattekarSettingsRootSnapshot TestSnapshot;
static FDelegateHandle TestStartHandle;
static FDelegateHandle TestEndHandle;

static uint64 CommitAttemptsAtTestStart = 0;
static TOptional<FMattekarSettingsApplyRecord> LastCommitAtTestStart;
static FString SnapshotError;

static void SnapshotBeforeTest(FAutomationTestBase*)
{
	const FMattekarSettingsBootstrapStatus& Status = FMattekarSettingsBootstrap::GetStatus();
	CommitAttemptsAtTestStart = Status.CommitAttempts;
	LastCommitAtTestStart = Status.LastCommittedPair;
	SnapshotError.Reset();
	if (!Status.RootDirectory.IsEmpty() && !TestSnapshot.Capture(Status.RootDirectory, SnapshotError))
	{
		UE_LOG(LogMattekarSettingsTestIsolation, Warning,
			TEXT("Could not snapshot the saved settings before a test: %s"), *SnapshotError);
	}
}

static void ReportUnrestored(FAutomationTestBase* Test, const FString& Message)
{
	UE_LOG(LogMattekarSettingsTestIsolation, Error, TEXT("%s"), *Message);
	if (Test)
	{
		Test->AddError(Message);
	}
}

static void RestoreAfterTest(FAutomationTestBase* Test)
{
	const FMattekarSettingsBootstrapStatus& Status = FMattekarSettingsBootstrap::GetStatus();
	const FString& Root = Status.RootDirectory;
	// Only a test that wrote the pair through this process has its change put back: a change with no
	// commit here is another editor's save, and stays.
	if (Root.IsEmpty() || Status.CommitAttempts == CommitAttemptsAtTestStart)
	{
		return;
	}
	const FString TestName = Test ? Test->GetTestFullName() : FString();
	if (!SnapshotError.IsEmpty())
	{
		ReportUnrestored(Test, FString::Printf(TEXT("%s committed the saved settings, which could not be "
			"snapshotted first, so its change stays: %s"), *TestName, *SnapshotError));
		return;
	}
	if (!TestSnapshot.IsCaptured() || !TestSnapshot.HasChanged(Root))
	{
		return;
	}
	// The test's own commit is one this process completed during the test: a record from before it
	// may describe a transaction a restore has since undone.
	const bool bCommittedDuringTest = Status.LastCommittedPair.IsSet() &&
		Status.LastCommittedPair != LastCommitAtTestStart;
	FString Error;
	if (!TestSnapshot.Restore(Root, bCommittedDuringTest ? &Status.LastCommittedPair.GetValue() : nullptr, Error))
	{
		ReportUnrestored(Test, FString::Printf(
			TEXT("%s changed the saved settings and they could not be put back: %s"), *TestName, *Error));
		return;
	}
	UE_LOG(LogMattekarSettingsTestIsolation, Log, TEXT("Put back the saved settings %s changed"), *TestName);
}

void FMattekarSettingsTestReader::Announce(const FAutomationTestBase& Test)
{
	UE_LOG(LogMattekarSettingsTestIsolation, Log, TEXT("The saved settings are compared by %s"), *Test.GetTestFullName());
}

void FMattekarSettingsTestIsolation::Install()
{
	FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
	TestStartHandle = Framework.OnTestStartEvent.AddStatic(&SnapshotBeforeTest);
	TestEndHandle = Framework.OnTestEndEvent.AddStatic(&RestoreAfterTest);
}

void FMattekarSettingsTestIsolation::Uninstall()
{
	FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
	Framework.OnTestStartEvent.Remove(TestStartHandle);
	Framework.OnTestEndEvent.Remove(TestEndHandle);
}

#endif
