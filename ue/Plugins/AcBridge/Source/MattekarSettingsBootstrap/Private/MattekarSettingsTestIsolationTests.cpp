#include "MattekarSettingsTestIsolation.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

// A committed journal record whose candidate pair is CandidateText.
static FMattekarSettingsApplyRecord MakeCommittedRecord(uint64 TransactionId, uint64 Generation, const char* CandidateText)
{
	const TArray<uint8> Before(reinterpret_cast<const uint8*>("before"), 6);
	const TArray<uint8> After(reinterpret_cast<const uint8*>(CandidateText), static_cast<int32>(FCStringAnsi::Strlen(CandidateText)));
	FString BackupGame;
	FString BackupUser;
	FString CandidateGame;
	FString CandidateUser;
	FMattekarSettingsApplyJournal::GetTransactionPairPaths(TransactionId, TEXT("backup"), BackupGame, BackupUser);
	FMattekarSettingsApplyJournal::GetTransactionPairPaths(TransactionId, TEXT("candidate"), CandidateGame, CandidateUser);
	FString Error;
	FMattekarSettingsApplyRecord Record;
	Record.TransactionId = TransactionId;
	Record.SettingsCommitGeneration = Generation;
	Record.Phase = EMattekarSettingsApplyPhase::Committed;
	Record.CommittedPair = EMattekarSettingsCommittedPair::Candidate;
	Record.Baseline = FMattekarSettingsApplyJournal::MakePairRef(FMattekarSettingsApplyJournal::GameUserName(),
		FMattekarSettingsApplyJournal::MattekarUserName(), &Before, &Before, Error);
	Record.Backup = FMattekarSettingsApplyJournal::MakePairRef(BackupGame, BackupUser, &Before, &Before, Error);
	Record.Candidate = FMattekarSettingsApplyJournal::MakePairRef(CandidateGame, CandidateUser, &After, &After, Error);
	return Record;
}

// #7470: what a settings test commits into the developer's saved settings is put back when it ends.
// Exercised on a scratch root, the way a test leaves it: the pair rewritten or removed, a quarantined
// copy and a new transaction folder added, an older one removed. A journal other than the caller's
// own commit is another writer's, which is kept -- even one reusing the caller's transaction id.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarSettingsRootSnapshotRestoreTest,
	"Mattekar.Settings.TestIsolation.PutsTheSavedFilesBack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsRootSnapshotRestoreTest::RunTest(const FString&)
{
	IFileManager& FileManager = IFileManager::Get();
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectIntermediateDir(),
		TEXT("MattekarSettingsTestIsolation"), FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	ON_SCOPE_EXIT { FileManager.DeleteDirectory(*Root, false, true); };
	const auto PathOf = [&Root](const TCHAR* Relative) { return FPaths::Combine(Root, Relative); };
	const auto Write = [&PathOf](const TCHAR* Relative, const TCHAR* Text)
	{
		return FFileHelper::SaveStringToFile(FString(Text), *PathOf(Relative));
	};
	const auto Read = [&PathOf](const TCHAR* Relative)
	{
		FString Text;
		return FFileHelper::LoadFileToString(Text, *PathOf(Relative)) ? Text : FString(TEXT("<missing>"));
	};
	const TCHAR* OldTransaction = TEXT("MattekarSettingsApplyV1/00000000000000000001/GameUserSettings.ini");
	if (!TestTrue(TEXT("write the saved files"),
		Write(TEXT("GameUserSettings.ini"), TEXT("FrameRateLimit=0")) &&
		Write(TEXT("MattekarUser.ini"), TEXT("[Player]")) &&
		Write(TEXT("MattekarSettingsApplyV1.json"), TEXT("{\"generation\": 1}")) &&
		Write(OldTransaction, TEXT("retained"))))
	{
		return false;
	}

	FMattekarSettingsRootSnapshot Snapshot;
	FString Error;
	const bool bCaptured = Snapshot.Capture(Root, Error);
	if (!TestTrue(FString::Printf(TEXT("capture (%s)"), *Error), bCaptured))
	{
		return false;
	}
	TestFalse(TEXT("an untouched root has not changed"), Snapshot.HasChanged(Root));

	Write(TEXT("GameUserSettings.ini"), TEXT("FrameRateLimit=10.000000"));
	FileManager.Delete(*PathOf(TEXT("MattekarUser.ini")));
	Write(TEXT("MattekarUser.ini.quarantine.2"), TEXT("[Quarantined]"));
	Write(TEXT("MattekarSettingsApplyV1/00000000000000000002/MattekarUser.ini"), TEXT("new"));
	FileManager.Delete(*PathOf(OldTransaction));
	Write(TEXT("Engine.ini"), TEXT("not a settings file"));
	TestTrue(TEXT("a commit shows as a change"), Snapshot.HasChanged(Root));

	const FMattekarSettingsApplyRecord OwnCommit = MakeCommittedRecord(2, 3, "own");
	const auto PublishJournal = [&](const FMattekarSettingsApplyRecord& Record)
	{
		TArray<uint8> Bytes;
		FString EncodeError;
		return FMattekarSettingsApplyJournal::EncodeRecord(Record, Bytes, EncodeError) &&
			FFileHelper::SaveArrayToFile(Bytes, *PathOf(TEXT("MattekarSettingsApplyV1.json")));
	};
	// Another writer's commit, on the transaction id the caller's own commit used: nothing is touched.
	if (!TestTrue(TEXT("publish another writer's journal"), PublishJournal(MakeCommittedRecord(2, 9, "other"))))
	{
		return false;
	}
	TestFalse(TEXT("another writer's commit is not undone by a caller that committed nothing"),
		Snapshot.Restore(Root, nullptr, Error));
	TestFalse(TEXT("nor by one whose own commit reused its id"), Snapshot.Restore(Root, &OwnCommit, Error));
	TestEqual(TEXT("its pair stays"), Read(TEXT("GameUserSettings.ini")), FString(TEXT("FrameRateLimit=10.000000")));

	// The caller's own commit is the latest: put back.
	if (!TestTrue(TEXT("publish the caller's journal"), PublishJournal(OwnCommit)))
	{
		return false;
	}
	const bool bRestored = Snapshot.Restore(Root, &OwnCommit, Error);
	if (!TestTrue(FString::Printf(TEXT("restore (%s)"), *Error), bRestored))
	{
		return false;
	}
	TestEqual(TEXT("GameUserSettings.ini is put back"), Read(TEXT("GameUserSettings.ini")),
		FString(TEXT("FrameRateLimit=0")));
	TestEqual(TEXT("the journal is put back with the pair"), Read(TEXT("MattekarSettingsApplyV1.json")),
		FString(TEXT("{\"generation\": 1}")));
	TestEqual(TEXT("a removed MattekarUser.ini comes back"), Read(TEXT("MattekarUser.ini")), FString(TEXT("[Player]")));
	TestEqual(TEXT("the retained transaction comes back"), Read(OldTransaction), FString(TEXT("retained")));
	TestFalse(TEXT("the test's quarantined copy is removed"),
		FileManager.FileExists(*PathOf(TEXT("MattekarUser.ini.quarantine.2"))));
	TestFalse(TEXT("the test's transaction folder is removed"),
		FileManager.DirectoryExists(*PathOf(TEXT("MattekarSettingsApplyV1/00000000000000000002"))));
	TestEqual(TEXT("other config files are left alone"), Read(TEXT("Engine.ini")), FString(TEXT("not a settings file")));
	TestFalse(TEXT("after the restore nothing differs from the capture"), Snapshot.HasChanged(Root));
	return true;
}

#endif
