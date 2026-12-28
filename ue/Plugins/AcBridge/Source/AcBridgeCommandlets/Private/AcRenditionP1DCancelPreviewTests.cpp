#include "AcRenditionCommandletLog.h"
#include "AcRenditionP1DEditorStatus.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcSettingsModel.h"
#include "Editor.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformFileManager.h"
#include "MattekarPlayerSettings.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarSettingsSubsystem.h"
#include "MattekarSettingsTestReader.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Tests/AutomationEditorCommon.h"

namespace
{

	struct FCancelPreviewEditorFile
	{
		bool bExists = false;
		TArray<uint8> Bytes;
	};

	struct FCancelPreviewEditorState
	{
		UMattekarRenditionSubsystem::FPrepareDeadlineHoldForTesting DeadlineHold;
		TWeakObjectPtr<UMattekarSettingsSubsystem> Settings;
		TWeakObjectPtr<UMattekarRenditionSubsystem> Rendition;
		FMattekarLocalSettingsValues Baseline;
		FCancelPreviewEditorFile UserBefore;
		FCancelPreviewEditorFile GameBefore;
		FString UserConfig;
		FString GameConfig;
		int64 BaselineGeneration = 0;
		AcRenditionP1DEditorStatus::FLatentWait Wait;
		AcRenditionP1DEditorStatus::FLatentWait PIEEndWait;
		bool bBaselineCaptured = false;
		bool bPreviewApplied = false;
		bool bCancelRestored = false;
		bool bPreviewRestored = false;
		bool bGenerationUnchanged = false;
		bool bSettingsPairUnchanged = false;
	};

	bool CaptureEditorFile(const FString& Filename, FCancelPreviewEditorFile& Out)
	{
		Out.bExists = FPlatformFileManager::Get().GetPlatformFile().FileExists(*Filename);
		Out.Bytes.Reset();
		return !Out.bExists || FFileHelper::LoadFileToArray(Out.Bytes, *Filename);
	}

	bool EditorFileMatches(const FString& Filename,
		const FCancelPreviewEditorFile& Expected)
	{
		FCancelPreviewEditorFile Actual;
		return Expected.bExists && CaptureEditorFile(Filename, Actual) &&
			Actual.bExists && Actual.Bytes == Expected.Bytes;
	}

	EMattekarPresentationProfile EditorAlternateProfile(
		const FMattekarRenditionSelection& Selection)
	{
		return Selection.DeriveProfile() == EMattekarPresentationProfile::Classic
			? EMattekarPresentationProfile::Restored
			: EMattekarPresentationProfile::Classic;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionP1DCancelPreviewEditorTest,
	"Mattekar.Rendition.P1D.Editor.CancelPreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionP1DCancelPreviewEditorTest::RunTest(const FString&)
{
	FMattekarSettingsTestReader::Announce(*this);
	const TSharedRef<FCancelPreviewEditorState> State =
		MakeShared<FCancelPreviewEditorState>();
	AddCommand(new FEditorLoadMap(TEXT("/Game/Maps/Startup")));
	AddCommand(new FStartPIECommand(false));
	AddCommand(new FFunctionLatentCommand([this, State]()
	{
		if (GEditor == nullptr || GEditor->PlayWorld == nullptr)
		{
			if (State->Wait.HasExpired())
			{
				AddError(TEXT("timed out waiting for PIE to start"));
				return true;
			}
			return false;
		}
		UGameInstance* GameInstance = GEditor->PlayWorld->GetGameInstance();
		State->Settings = GameInstance != nullptr
			? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
		State->Rendition = GameInstance != nullptr
			? GameInstance->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
		UAcSettingsModel* Model = State->Settings.IsValid()
			? State->Settings->GetSettingsModel() : nullptr;
		if (!State->Settings.IsValid() || !State->Rendition.IsValid() || Model == nullptr)
		{
			AddError(TEXT("real PIE GameInstance does not own composed settings"));
			return true;
		}
		const FMattekarRenditionStatusSnapshot Status =
			State->Rendition->GetStatusSnapshot();
		if (Status.State == EMattekarRenditionTransitionState::Preparing ||
			Status.State == EMattekarRenditionTransitionState::ReadyToCommit ||
			Status.State == EMattekarRenditionTransitionState::WaitingForAbort)
		{
			if (State->Wait.HasExpired())
			{
				AddError(TEXT("initial rendition transition did not settle"));
				return true;
			}
			return false;
		}
		State->UserConfig = UMattekarPlayerSettings::GetUserConfigFilename();
		State->GameConfig = FConfigCacheIni::GetDestIniFilename(
			TEXT("GameUserSettings"), nullptr, *FPaths::GeneratedConfigDir());
		State->Baseline = Model->GetCommitted();
		State->BaselineGeneration = Status.CommittedGeneration;
		State->bBaselineCaptured = CaptureEditorFile(
			State->UserConfig, State->UserBefore) &&
			CaptureEditorFile(State->GameConfig, State->GameBefore);
		if (!State->bBaselineCaptured)
		{
			AddError(TEXT("could not capture the editor settings pair"));
			return true;
		}
		if (!State->Settings->SetDraftPresentationProfile(
			EditorAlternateProfile(State->Baseline.Renditions)))
		{
			AddError(TEXT("rendition draft was rejected"));
			return true;
		}
		State->Settings->SetDraftReduceEnvironmentalMotion(
			!State->Baseline.bReduceEnvironmentalMotion);
		UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
		State->bPreviewApplied = Model->IsDirty() &&
			Model->GetDraft().Renditions != State->Baseline.Renditions &&
			Model->GetDraft().bReduceEnvironmentalMotion !=
				State->Baseline.bReduceEnvironmentalMotion &&
			PlayerSettings->GetRenditionSelection() == State->Baseline.Renditions &&
			PlayerSettings->GetReduceEnvironmentalMotion() !=
				State->Baseline.bReduceEnvironmentalMotion;
		if (!State->bPreviewApplied ||
			State->Rendition->GetStatusSnapshot().CommittedGeneration !=
				State->BaselineGeneration ||
			!EditorFileMatches(State->UserConfig, State->UserBefore) ||
			!EditorFileMatches(State->GameConfig, State->GameBefore))
		{
			AddError(TEXT("draft preview published or did not apply"));
		}
		State->Settings->CancelDraft();
		return true;
	}));
	AddCommand(new FFunctionLatentCommand([this, State]()
	{
		UMattekarSettingsSubsystem* Settings = State->Settings.Get();
		UMattekarRenditionSubsystem* Rendition = State->Rendition.Get();
		UAcSettingsModel* Model = Settings != nullptr
			? Settings->GetSettingsModel() : nullptr;
		if (!State->bBaselineCaptured || Settings == nullptr || Rendition == nullptr ||
			Model == nullptr)
		{
			AddError(TEXT("settings owners disappeared before Cancel verification"));
			return true;
		}
		UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
		State->bCancelRestored = !Model->IsDirty() &&
			Model->GetDraft().Equals(State->Baseline) &&
			Model->GetCommitted().Equals(State->Baseline) &&
			PlayerSettings->GetRenditionSelection() == State->Baseline.Renditions;
		State->bPreviewRestored = PlayerSettings->GetReduceEnvironmentalMotion() ==
			State->Baseline.bReduceEnvironmentalMotion;
		State->bGenerationUnchanged = Rendition->GetStatusSnapshot().CommittedGeneration ==
			State->BaselineGeneration;
		State->bSettingsPairUnchanged =
			EditorFileMatches(State->UserConfig, State->UserBefore) &&
			EditorFileMatches(State->GameConfig, State->GameBefore);
		TestTrue(TEXT("Cancel restores the exact draft"), State->bCancelRestored);
		TestTrue(TEXT("Cancel restores environmental-motion preview"),
			State->bPreviewRestored);
		TestTrue(TEXT("Cancel publishes no rendition generation"),
			State->bGenerationUnchanged);
		TestTrue(TEXT("Cancel leaves the settings pair byte-identical"),
			State->bSettingsPairUnchanged);
		return true;
	}));
	AddCommand(new FEndPlayMapCommand());
	AddCommand(new FFunctionLatentCommand([this, State]()
	{
		if (GEditor != nullptr && GEditor->PlayWorld != nullptr)
		{
			if (State->PIEEndWait.HasExpired())
			{
				AddError(TEXT("timed out waiting for PIE to end"));
				return true;
			}
			return false;
		}
		if (!HasAnyErrors())
		{
			UE_LOG(LogAcRenditionCommandlet, Display,
				TEXT("MATTEKAR_P1D_CANCEL_PREVIEW_EDITOR PASS cancel_restores=%d ")
				TEXT("preview_applied=%d preview_restores=%d generation_unchanged=%d ")
				TEXT("settings_pair_unchanged=%d"),
				State->bCancelRestored ? 1 : 0, State->bPreviewApplied ? 1 : 0,
				State->bPreviewRestored ? 1 : 0,
				State->bGenerationUnchanged ? 1 : 0,
				State->bSettingsPairUnchanged ? 1 : 0);
		}
		return true;
	}));
	return true;
}

#endif
