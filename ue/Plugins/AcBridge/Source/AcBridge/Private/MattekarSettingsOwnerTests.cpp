#include "MattekarGameUserSettings.h"
#include "MattekarPlayerSettings.h"
#include "MattekarPlayerSettingsMigration.h"
#include "MattekarSettingsApplyJournal.h"
#include "MattekarSettingsBootstrap.h"
#include "MattekarSettingsTestReader.h"

#include "Engine/Engine.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarSettingsOwnerCommitTest,
	"Mattekar.Presentation.Settings.Owner.CommitAndBootstrap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsOwnerCommitTest::RunTest(const FString&)
{
	// This is the integration test for the process-lifetime owner, so it deliberately
	// exercises the editor's owned settings root. Assertions are monotonic because other
	// engine saves may share that owner; every failure reports the retained owner state.
	// Scope-exit guards restore the active file around each destructive drift window.
	FString MigrationError;
	FString MigrationWarning;
	TestTrue(TEXT("settings migration completes before owner publication"),
		UMattekarPlayerSettings::LoadAndMigrate(MigrationError, MigrationWarning));
	if (!MigrationError.IsEmpty())
	{
		AddError(MigrationError);
		return false;
	}
	TestTrue(TEXT("owner reports migration complete"),
		UMattekarPlayerSettings::IsMigrationCompleted());

	const FMattekarSettingsBootstrapStatus& Before =
		FMattekarSettingsBootstrap::GetStatus();
	TestTrue(TEXT("early recovery attempted"), Before.bRecoveryAttempted);
	TestTrue(TEXT("pair owner available"), Before.bAvailable);
	TestTrue(TEXT("next generation exists"), Before.NextCommitGeneration.IsSet());
	if (!Before.bAvailable || !Before.NextCommitGeneration.IsSet())
	{
		AddError(Before.Error);
		return false;
	}

	UMattekarGameUserSettings* EngineSettings = GEngine != nullptr
		? Cast<UMattekarGameUserSettings>(GEngine->GetGameUserSettings()) : nullptr;
	TestNotNull(TEXT("Mattekar GameUserSettings owner"), EngineSettings);
	if (EngineSettings == nullptr)
	{
		return false;
	}

	const uint64 BeforeSaveGeneration = Before.NextCommitGeneration.GetValue();
	FString SaveError;
	TestTrue(TEXT("pair save succeeds"), EngineSettings->SaveMattekarPair(SaveError));
	if (!SaveError.IsEmpty())
	{
		AddError(SaveError);
		return false;
	}

	const FMattekarSettingsBootstrapStatus& After =
		FMattekarSettingsBootstrap::GetStatus();
	const bool bPairSaveAdvanced = After.bAvailable &&
		After.NextCommitGeneration.IsSet() &&
		After.NextCommitGeneration.GetValue() > BeforeSaveGeneration;
	TestTrue(TEXT("pair save advances the available owner"), bPairSaveAdvanced);
	if (!bPairSaveAdvanced)
	{
		AddError(FString::Printf(
			TEXT("pair save status: available=%s before=%llu after=%s failure=%d error=%s"),
			After.bAvailable ? TEXT("true") : TEXT("false"),
			BeforeSaveGeneration,
			After.NextCommitGeneration.IsSet()
				? *LexToString(After.NextCommitGeneration.GetValue()) : TEXT("unset"),
			static_cast<int32>(After.Failure),
			*After.Error));
		return false;
	}

	TArray<uint8> JournalBytes;
	const FString JournalPath = FPaths::Combine(
		After.RootDirectory, FMattekarSettingsApplyJournal::JournalName());
	TestTrue(TEXT("committed journal is readable"),
		FFileHelper::LoadFileToArray(JournalBytes, *JournalPath));
	FMattekarSettingsApplyRecord Record;
	FString ParseError;
	TestTrue(TEXT("committed journal is canonical"),
		FMattekarSettingsApplyJournal::ParseRecord(JournalBytes, Record, ParseError));
	if (!ParseError.IsEmpty())
	{
		AddError(ParseError);
		return false;
	}
	TestTrue(TEXT("journal generation is at or after the observed allocation"),
		Record.SettingsCommitGeneration >= BeforeSaveGeneration);
	TestTrue(TEXT("owner next generation follows the committed journal"),
		After.NextCommitGeneration.GetValue() > Record.SettingsCommitGeneration);
	TestEqual(TEXT("journal phase is committed"),
		Record.Phase, EMattekarSettingsApplyPhase::Committed);
	TestEqual(TEXT("journal selects the candidate pair"),
		Record.CommittedPair, EMattekarSettingsCommittedPair::Candidate);

	TArray<uint8> GameBytes;
	TArray<uint8> MattekarBytes;
	const FString ActiveMattekarPath = FPaths::Combine(
		After.RootDirectory, FMattekarSettingsApplyJournal::MattekarUserName());
	TestTrue(TEXT("active GameUserSettings.ini is readable"),
		FFileHelper::LoadFileToArray(
			GameBytes,
			*FPaths::Combine(
				After.RootDirectory,
				FMattekarSettingsApplyJournal::GameUserName())));
	TestTrue(TEXT("active MattekarUser.ini is readable"),
		FFileHelper::LoadFileToArray(
			MattekarBytes, *ActiveMattekarPath));
	TestEqual(TEXT("active GameUserSettings.ini matches committed candidate"),
		FMattekarSettingsApplyJournal::HashBytes(GameBytes),
		Record.Candidate.GameUser.Sha256);
	TestEqual(TEXT("active MattekarUser.ini matches committed candidate"),
		FMattekarSettingsApplyJournal::HashBytes(MattekarBytes),
		Record.Candidate.MattekarUser.Sha256);
	FString MattekarContents;
	TestTrue(TEXT("published MattekarUser.ini is readable as text"),
		FFileHelper::LoadFileToString(MattekarContents, *ActiveMattekarPath));
	TestEqual(TEXT("published MattekarUser.ini preserves standalone v6 provenance"),
		MattekarPlayerSettingsMigration::Classify(
			MattekarPlayerSettingsMigration::ProbeUserLayerContents(
				true, true, MattekarContents, ActiveMattekarPath)),
		EMattekarProfileLoadAction::PreserveV7);

	const FMattekarSettingsBootstrapStatus& BeforeVirtualSave =
		FMattekarSettingsBootstrap::GetStatus();
	TestTrue(TEXT("virtual save has a generation"),
		BeforeVirtualSave.NextCommitGeneration.IsSet());
	if (!BeforeVirtualSave.NextCommitGeneration.IsSet())
	{
		return false;
	}
	const uint64 VirtualSaveGeneration =
		BeforeVirtualSave.NextCommitGeneration.GetValue();
	EngineSettings->SaveSettings();
	FString VirtualSaveError;
	if (EngineSettings->ConsumeMattekarPersistenceError(VirtualSaveError))
	{
		AddError(VirtualSaveError);
		return false;
	}
	const FMattekarSettingsBootstrapStatus& AfterVirtualSave =
		FMattekarSettingsBootstrap::GetStatus();
	const bool bVirtualSaveAdvanced =
		AfterVirtualSave.bAvailable &&
		AfterVirtualSave.NextCommitGeneration.IsSet() &&
		AfterVirtualSave.NextCommitGeneration.GetValue() > VirtualSaveGeneration;
	TestTrue(TEXT("virtual SaveSettings remains on the pair owner"), bVirtualSaveAdvanced);
	if (!bVirtualSaveAdvanced)
	{
		AddError(FString::Printf(
			TEXT("virtual save status: available=%s before=%llu after=%s failure=%d error=%s"),
			AfterVirtualSave.bAvailable ? TEXT("true") : TEXT("false"),
			VirtualSaveGeneration,
			AfterVirtualSave.NextCommitGeneration.IsSet()
				? *LexToString(AfterVirtualSave.NextCommitGeneration.GetValue()) : TEXT("unset"),
			static_cast<int32>(AfterVirtualSave.Failure),
			*AfterVirtualSave.Error));
		return false;
	}
	JournalBytes.Reset();
	TestTrue(TEXT("virtual save journal is readable"),
		FFileHelper::LoadFileToArray(JournalBytes, *JournalPath));
	ParseError.Reset();
	TestTrue(TEXT("virtual save journal is canonical"),
		FMattekarSettingsApplyJournal::ParseRecord(JournalBytes, Record, ParseError));
	TestTrue(TEXT("virtual save journal is monotonic from the observed allocation"),
		Record.SettingsCommitGeneration >= VirtualSaveGeneration);
	TestTrue(TEXT("virtual owner next generation follows its journal"),
		AfterVirtualSave.NextCommitGeneration.GetValue() >
			Record.SettingsCommitGeneration);

	const FMattekarSettingsBootstrapStatus& BeforeDriftSave =
		FMattekarSettingsBootstrap::GetStatus();
	TestTrue(TEXT("drift recovery save has a generation"),
		BeforeDriftSave.NextCommitGeneration.IsSet());
	if (!BeforeDriftSave.NextCommitGeneration.IsSet())
	{
		return false;
	}
	const uint64 DriftSaveGeneration =
		BeforeDriftSave.NextCommitGeneration.GetValue();
	const FString ActiveGamePath = FPaths::Combine(
		After.RootDirectory, FMattekarSettingsApplyJournal::GameUserName());
	const TArray<uint8> GameBeforeDrift = GameBytes;
	bool bDriftMutationCommitted = false;
	ON_SCOPE_EXIT
	{
		if (!bDriftMutationCommitted)
		{
			FFileHelper::SaveArrayToFile(GameBeforeDrift, *ActiveGamePath);
		}
	};
	const ANSICHAR DriftMarker[] =
		"\n[Mattekar.OutOfBandProof]\nTouched=True\n";
	GameBytes.Append(
		reinterpret_cast<const uint8*>(DriftMarker), UE_ARRAY_COUNT(DriftMarker) - 1);
	TestTrue(TEXT("out-of-band GameUserSettings drift is staged"),
		FFileHelper::SaveArrayToFile(
			GameBytes, *ActiveGamePath));
	EngineSettings->SaveSettings();
	const FMattekarSettingsBootstrapStatus& AfterDriftSave =
		FMattekarSettingsBootstrap::GetStatus();
	const bool bDriftRecovered =
		AfterDriftSave.bAvailable &&
		AfterDriftSave.NextCommitGeneration.IsSet() &&
		AfterDriftSave.NextCommitGeneration.GetValue() > DriftSaveGeneration;
	TestTrue(TEXT("out-of-band drift is recovered without poisoning the owner"),
		bDriftRecovered);
	if (!bDriftRecovered)
	{
		AddError(FString::Printf(
			TEXT("drift recovery status: available=%s before=%llu after=%s failure=%d error=%s"),
			AfterDriftSave.bAvailable ? TEXT("true") : TEXT("false"),
			DriftSaveGeneration,
			AfterDriftSave.NextCommitGeneration.IsSet()
				? *LexToString(AfterDriftSave.NextCommitGeneration.GetValue())
				: TEXT("unset"),
			static_cast<int32>(AfterDriftSave.Failure),
			*AfterDriftSave.Error));
		return false;
	}
	bDriftMutationCommitted = true;
	TestFalse(TEXT("recovered virtual save reports no persistence error"),
		EngineSettings->ConsumeMattekarPersistenceError(VirtualSaveError));
	if (!VirtualSaveError.IsEmpty())
	{
		AddError(VirtualSaveError);
	}

	const FMattekarSettingsBootstrapStatus& BeforeDeleteSave =
		FMattekarSettingsBootstrap::GetStatus();
	TestTrue(TEXT("deleted-file recovery save has a generation"),
		BeforeDeleteSave.NextCommitGeneration.IsSet());
	if (!BeforeDeleteSave.NextCommitGeneration.IsSet())
	{
		return false;
	}
	const uint64 DeleteSaveGeneration =
		BeforeDeleteSave.NextCommitGeneration.GetValue();
	TArray<uint8> GameBeforeDelete;
	const bool bDeleteSnapshotReadable =
		FFileHelper::LoadFileToArray(GameBeforeDelete, *ActiveGamePath);
	TestTrue(TEXT("active GameUserSettings is snapshotted before deletion"),
		bDeleteSnapshotReadable);
	if (!bDeleteSnapshotReadable)
	{
		return false;
	}
	bool bDeleteMutationCommitted = false;
	ON_SCOPE_EXIT
	{
		if (!bDeleteMutationCommitted)
		{
			FFileHelper::SaveArrayToFile(GameBeforeDelete, *ActiveGamePath);
		}
	};
	TestTrue(TEXT("out-of-band GameUserSettings deletion is staged"),
		IFileManager::Get().Delete(
			*ActiveGamePath,
			false, true, true));
	EngineSettings->SaveSettings();
	const FMattekarSettingsBootstrapStatus& AfterDeleteSave =
		FMattekarSettingsBootstrap::GetStatus();
	const bool bDeleteRecovered =
		AfterDeleteSave.bAvailable &&
		AfterDeleteSave.NextCommitGeneration.IsSet() &&
		AfterDeleteSave.NextCommitGeneration.GetValue() > DeleteSaveGeneration;
	TestTrue(TEXT("deleted active file is recovered without poisoning the owner"),
		bDeleteRecovered);
	if (!bDeleteRecovered)
	{
		AddError(FString::Printf(
			TEXT("deleted-file recovery status: available=%s before=%llu after=%s failure=%d error=%s"),
			AfterDeleteSave.bAvailable ? TEXT("true") : TEXT("false"),
			DeleteSaveGeneration,
			AfterDeleteSave.NextCommitGeneration.IsSet()
				? *LexToString(AfterDeleteSave.NextCommitGeneration.GetValue()) : TEXT("unset"),
			static_cast<int32>(AfterDeleteSave.Failure),
			*AfterDeleteSave.Error));
		return false;
	}
	bDeleteMutationCommitted = true;
	VirtualSaveError.Reset();
	TestFalse(TEXT("deleted-file recovery reports no persistence error"),
		EngineSettings->ConsumeMattekarPersistenceError(VirtualSaveError));
	if (!VirtualSaveError.IsEmpty())
	{
		AddError(VirtualSaveError);
	}
	return true;
}

// #8707: an engine flush of either settings branch (the editor's exit flush, a GConfig->Flush of
// GameUserSettings) wrote the pair behind its journal, and the next launch reported settings corruption.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarSettingsOwnerEngineFlushTest,
	"Mattekar.Presentation.Settings.Owner.EngineFlushLeavesPair",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarSettingsOwnerEngineFlushTest::RunTest(const FString&)
{
	FMattekarSettingsTestReader::Announce(*this);
	FString MigrationError;
	FString MigrationWarning;
	if (!TestTrue(TEXT("settings migration completes"),
		UMattekarPlayerSettings::LoadAndMigrate(MigrationError, MigrationWarning)))
	{
		AddError(MigrationError);
		return false;
	}
	UMattekarGameUserSettings* EngineSettings = GEngine != nullptr
		? Cast<UMattekarGameUserSettings>(GEngine->GetGameUserSettings()) : nullptr;
	if (!TestNotNull(TEXT("Mattekar GameUserSettings owner"), EngineSettings))
	{
		return false;
	}
	// The engine's own load (a forced reload replaces the branch) must keep it out of flushes too.
	EngineSettings->LoadSettings(true);
	const FString& Root = FMattekarSettingsBootstrap::GetStatus().RootDirectory;
	const FString Section = FString::Printf(TEXT("Mattekar.EngineFlushProof.%s"),
		*FGuid::NewGuid().ToString(EGuidFormats::Digits));
	const TPair<FString, FString> Pair[] = {
		{GGameUserSettingsIni, FMattekarSettingsApplyJournal::GameUserName()},
		{UMattekarPlayerSettings::GetUserConfigFilename(), FMattekarSettingsApplyJournal::MattekarUserName()},
	};
	// A checkout whose editor never saved its settings has no pair (#9198). Commit one: the test isolation
	// removes it when the test ends. A pair that exists is only read.
	const auto IsSaved = [&Root](const TPair<FString, FString>& Entry)
	{
		return FPaths::FileExists(FPaths::Combine(Root, Entry.Value));
	};
	FString SaveError;
	if ((!IsSaved(Pair[0]) || !IsSaved(Pair[1])) &&
		!TestTrue(TEXT("a settings pair is saved for the test"), EngineSettings->SaveMattekarPair(SaveError)))
	{
		AddError(SaveError);
		return false;
	}
	for (const TPair<FString, FString>& Entry : Pair)
	{
		FConfigFile* File = GConfig->Find(Entry.Key);
		const FString ActivePath = FPaths::Combine(Root, Entry.Value);
		TArray<uint8> Committed;
		if (!TestNotNull(TEXT("the settings branch is loaded"), File) ||
			!TestTrue(TEXT("the active file is readable"), FFileHelper::LoadFileToArray(Committed, *ActivePath)))
		{
			return false;
		}
		const bool bWasDirty = File->Dirty;
		ON_SCOPE_EXIT
		{
			File->Remove(Section);
			File->Dirty = bWasDirty;
		};
		GConfig->SetString(*Section, TEXT("Touched"), TEXT("True"), Entry.Key);
		GConfig->Flush(false, Entry.Key);
		TArray<uint8> Flushed;
		FFileHelper::LoadFileToArray(Flushed, *ActivePath);
		if (!TestTrue(FString::Printf(TEXT("an engine flush leaves %s as committed"), *Entry.Value),
			Flushed == Committed))
		{
			// Put the committed bytes back, so a regression does not leave the developer's pair drifted.
			FFileHelper::SaveArrayToFile(Committed, *ActivePath);
		}
	}
	return true;
}

#endif
