#include "AcRenditionCommandletLog.h"
#include "AcRenditionP1DEditorStatus.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcSettingsModel.h"
#include "AcBiomeDressingDomain.h"
#include "AcBridgeSubsystem.h"
#include "Editor.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "MattekarPlayerSettings.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarSettingsApplyJournal.h"
#include "MattekarSettingsBootstrap.h"
#include "MattekarSettingsSubsystem.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Tests/AutomationEditorCommon.h"

namespace
{
	const EMattekarRenditionCause CoalescedApplyExpectedCause =
		EMattekarRenditionCause::Rendition |
		EMattekarRenditionCause::Quality |
		EMattekarRenditionCause::Accessibility;

	struct FCoalescedApplyEditorState
	{
		UMattekarRenditionSubsystem::FPrepareDeadlineHoldForTesting DeadlineHold;
		TWeakObjectPtr<UMattekarSettingsSubsystem> Settings;
		TWeakObjectPtr<UMattekarRenditionSubsystem> Rendition;
		TWeakObjectPtr<UAcBiomeDressingDomain> Biome;
		FMattekarLocalSettingsValues BaselineLocal;
		FMattekarEngineSettingsValues BaselineEngine;
		FMattekarRenditionStatusSnapshot BaselineStatus;
		FMattekarRenditionRequestVector ExpectedRequest;
		FString UserConfig;
		FString GameConfig;
		uint64 ExpectedSettingsGeneration = 0;
		int64 FirstRequestedGeneration = 0;
		int32 RequestCount = 0;
		AcRenditionP1DEditorStatus::FLatentWait Wait;
		AcRenditionP1DEditorStatus::FLatentWait SettleWait;
		AcRenditionP1DEditorStatus::FLatentWait PIEEndWait;
		bool bSettingsPairAtomic = false;
		bool bPostSaveTransition = false;
		bool bCauseCoalesced = false;
		bool bQualityOrthogonal = false;
		bool bBiomeQualityStagedAtBoundary = false;
		bool bBiomeQualityCommitted = false;
		bool bAccessibilityOrthogonal = false;
		bool bApplied = false;
		bool bRestoreStarted = false;
		bool bRestored = false;
	};

	bool CoalescedApplyTransitionActive(
		const FMattekarRenditionStatusSnapshot& Status)
	{
		return Status.State == EMattekarRenditionTransitionState::Preparing ||
			Status.State == EMattekarRenditionTransitionState::ReadyToCommit ||
			Status.State == EMattekarRenditionTransitionState::WaitingForAbort;
	}

	EMattekarRendition CoalescedApplyEditorAlternateEnvironment(
		const FMattekarRenditionSelection& Selection)
	{
		return Selection.Environment == EMattekarRendition::Classic
			? EMattekarRendition::Restored
			: EMattekarRendition::Classic;
	}

	FMattekarRenditionRequestVector CoalescedApplyEditorRequest(
		const FMattekarRenditionSelection& Selection)
	{
		FMattekarRenditionRequestVector Request;
		Request.Set(EMattekarRenditionFamily::WorldArt,
			static_cast<EMattekarRenditionChoiceV1>(Selection.WorldArt));
		Request.Set(EMattekarRenditionFamily::Characters,
			static_cast<EMattekarRenditionChoiceV1>(Selection.Characters));
		Request.Set(EMattekarRenditionFamily::Animation,
			static_cast<EMattekarRenditionChoiceV1>(Selection.Animation));
		Request.Set(EMattekarRenditionFamily::Effects,
			static_cast<EMattekarRenditionChoiceV1>(Selection.Effects));
		Request.Set(EMattekarRenditionFamily::InterfaceArt,
			static_cast<EMattekarRenditionChoiceV1>(Selection.InterfaceArt));
		Request.Set(EMattekarRenditionFamily::AudioSources,
			static_cast<EMattekarRenditionChoiceV1>(Selection.AudioSources));
		Request.Set(EMattekarRenditionFamily::Environment,
			static_cast<EMattekarRenditionChoiceV1>(Selection.Environment));
		Request.Set(EMattekarRenditionFamily::Water,
			static_cast<EMattekarRenditionChoiceV1>(Selection.Water));
		return Request;
	}

	bool CoalescedApplyActivePairMatches(
		const FMattekarSettingsApplyRecord& Record,
		const FString& GameConfig,
		const FString& UserConfig)
	{
		TArray<uint8> GameBytes;
		TArray<uint8> UserBytes;
		FString CandidateGame;
		FString CandidateUser;
		FMattekarSettingsApplyJournal::GetTransactionPairPaths(
			Record.TransactionId, TEXT("candidate"), CandidateGame, CandidateUser);
		return Record.Phase == EMattekarSettingsApplyPhase::Committed &&
			Record.CommittedPair == EMattekarSettingsCommittedPair::Candidate &&
			Record.Candidate.GameUser.Path.Equals(
				CandidateGame, ESearchCase::CaseSensitive) &&
			Record.Candidate.MattekarUser.Path.Equals(
				CandidateUser, ESearchCase::CaseSensitive) &&
			FFileHelper::LoadFileToArray(GameBytes, *GameConfig) &&
			FFileHelper::LoadFileToArray(UserBytes, *UserConfig) &&
			Record.Candidate.GameUser.bExists &&
			Record.Candidate.MattekarUser.bExists &&
			Record.Candidate.GameUser.ByteCount == static_cast<uint64>(GameBytes.Num()) &&
			Record.Candidate.MattekarUser.ByteCount == static_cast<uint64>(UserBytes.Num()) &&
			Record.Candidate.GameUser.Sha256 ==
				FMattekarSettingsApplyJournal::HashBytes(GameBytes) &&
			Record.Candidate.MattekarUser.Sha256 ==
				FMattekarSettingsApplyJournal::HashBytes(UserBytes);
	}

	bool CoalescedApplyStatusRequests(
		const FMattekarRenditionStatusSnapshot& Status,
		const FMattekarRenditionRequestVector& Request)
	{
		if (Status.Families.Num() != 8)
		{
			return false;
		}
		for (const FMattekarRenditionFamilyStatus& Family : Status.Families)
		{
			if (Family.Requested != Request.Get(Family.Family))
			{
				return false;
			}
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionP1DCoalescedApplyEditorTest,
	"Mattekar.Rendition.P1D.Editor.CoalescedApply",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionP1DCoalescedApplyEditorTest::RunTest(const FString&)
{
	const TSharedRef<FCoalescedApplyEditorState> State =
		MakeShared<FCoalescedApplyEditorState>();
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
		if (UAcBridgeSubsystem* Bridge = GEditor->PlayWorld->GetSubsystem<UAcBridgeSubsystem>())
		{
			State->Biome = Bridge->GetDomain<UAcBiomeDressingDomain>();
		}
		UAcSettingsModel* Model = State->Settings.IsValid()
			? State->Settings->GetSettingsModel() : nullptr;
		if (!State->Settings.IsValid() || !State->Rendition.IsValid() ||
			!State->Biome.IsValid() || Model == nullptr)
		{
			AddError(TEXT("real PIE GameInstance does not own composed settings"));
			return true;
		}
		State->BaselineStatus = State->Rendition->GetStatusSnapshot();
		if (CoalescedApplyTransitionActive(State->BaselineStatus))
		{
			if (State->Wait.HasExpired())
			{
				AddError(TEXT("initial rendition transition did not settle"));
				return true;
			}
			return false;
		}
		State->BaselineLocal = Model->GetCommitted();
		State->BaselineEngine = Model->GetCommittedEngine();
		const FMattekarSettingsBootstrapStatus& Bootstrap =
			FMattekarSettingsBootstrap::GetStatus();
		if (!Bootstrap.NextCommitGeneration.IsSet())
		{
			AddError(TEXT("settings generation is unavailable"));
			return true;
		}
		State->ExpectedSettingsGeneration = Bootstrap.NextCommitGeneration.GetValue();
		FString ConfigError;
		FString ConfigRoot;
		if (!FMattekarSettingsBootstrap::ResolveGeneratedConfigRoot(
			ConfigRoot, ConfigError))
		{
			AddError(ConfigError);
			return true;
		}
		State->GameConfig = FPaths::Combine(ConfigRoot, TEXT("GameUserSettings.ini"));
		State->UserConfig = UMattekarPlayerSettings::GetUserConfigFilename();
		if (!State->Settings->SetDraftRendition(
			TEXT("presentation.environment"),
			CoalescedApplyEditorAlternateEnvironment(State->BaselineLocal.Renditions)))
		{
			AddError(TEXT("environment rendition draft was rejected"));
			return true;
		}
		const FMattekarRenditionSelection DesiredRenditions =
			Model->GetDraft().Renditions;
		const int32 QualityDelta =
			Model->GetDraftEngine().TextureQuality == 3 ? -1 : 1;
		State->Settings->AdjustDraftChoice(TEXT("TextureQuality"), QualityDelta);
		const int32 BiomeQualityDelta =
			State->BaselineLocal.BiomeDressingQuality == EAcBiomeDressingQuality::Ultra ? -1 : 1;
		State->Settings->AdjustDraftChoice(TEXT("BiomeDressingQuality"), BiomeQualityDelta);
		State->bQualityOrthogonal = Model->GetDraft().Renditions == DesiredRenditions;
		State->Settings->SetDraftReduceEnvironmentalMotion(
			!State->BaselineLocal.bReduceEnvironmentalMotion);
		State->bAccessibilityOrthogonal =
			Model->GetDraft().Renditions == DesiredRenditions;
		const FMattekarLocalSettingsValues DesiredLocal = Model->GetDraft();
		const FMattekarEngineSettingsValues DesiredEngine = Model->GetDraftEngine();
		State->ExpectedRequest = CoalescedApplyEditorRequest(DesiredRenditions);
		State->Settings->SetBeforeRenditionRequestForProof(
			[State, Model, DesiredLocal, DesiredEngine](
				const FMattekarRenditionRequestVector& Request,
				EMattekarRenditionCause Cause)
			{
				++State->RequestCount;
				const FMattekarSettingsBootstrapStatus& Current =
					FMattekarSettingsBootstrap::GetStatus();
				State->bSettingsPairAtomic = Current.LastCommittedPair.IsSet() &&
					Current.LastCommittedPair->SettingsCommitGeneration ==
						State->ExpectedSettingsGeneration &&
					Current.NextCommitGeneration.IsSet() &&
					Current.NextCommitGeneration.GetValue() ==
						State->ExpectedSettingsGeneration + 1 &&
					CoalescedApplyActivePairMatches(
						Current.LastCommittedPair.GetValue(),
						State->GameConfig, State->UserConfig);
				const FMattekarRenditionStatusSnapshot Boundary =
					State->Rendition->GetStatusSnapshot();
				State->bPostSaveTransition = State->bSettingsPairAtomic &&
					Boundary.TransactionToken == State->BaselineStatus.TransactionToken &&
					Boundary.RequestedGeneration ==
						State->BaselineStatus.RequestedGeneration &&
					Model->GetCommitted().Equals(DesiredLocal) &&
					Model->GetCommittedEngine().Equals(DesiredEngine);
				State->bCauseCoalesced =
					Cause == CoalescedApplyExpectedCause && Request == State->ExpectedRequest;
				State->bBiomeQualityStagedAtBoundary = State->Biome.IsValid() &&
					State->Biome->GetBiomeDressingQuality() ==
						State->BaselineLocal.BiomeDressingQuality;
			});
		State->bApplied = State->Settings->ApplyDraft();
		State->Settings->SetBeforeRenditionRequestForProof({});
		const FMattekarRenditionStatusSnapshot Applied =
			State->Rendition->GetStatusSnapshot();
		State->FirstRequestedGeneration = Applied.RequestedGeneration;
		State->bPostSaveTransition = State->bPostSaveTransition &&
			State->RequestCount == 1 &&
			Applied.TransactionToken == State->BaselineStatus.TransactionToken + 1 &&
			Applied.RequestedGeneration ==
				State->BaselineStatus.RequestedGeneration + 1;
		State->bCauseCoalesced = State->bCauseCoalesced &&
			Applied.Cause == CoalescedApplyExpectedCause &&
			CoalescedApplyStatusRequests(Applied, State->ExpectedRequest);
		TestTrue(TEXT("Apply succeeds"), State->bApplied);
		TestTrue(TEXT("settings pair publishes as one committed generation"),
			State->bSettingsPairAtomic);
		TestTrue(TEXT("transition starts only after durable publication"),
			State->bPostSaveTransition);
		TestTrue(TEXT("one transition receives the coalesced cause"),
			State->bCauseCoalesced);
		TestTrue(TEXT("quality is orthogonal to the rendition vector"),
			State->bQualityOrthogonal);
		TestTrue(TEXT("biome quality remains staged until the rendition commit"),
			State->bBiomeQualityStagedAtBoundary);
		TestTrue(TEXT("accessibility is orthogonal to the rendition vector"),
			State->bAccessibilityOrthogonal);
		return true;
	}));
	AddCommand(new FFunctionLatentCommand([this, State]()
	{
		UMattekarSettingsSubsystem* Settings = State->Settings.Get();
		UMattekarRenditionSubsystem* Rendition = State->Rendition.Get();
		UAcSettingsModel* Model = Settings != nullptr
			? Settings->GetSettingsModel() : nullptr;
		if (Settings == nullptr || Rendition == nullptr || Model == nullptr)
		{
			AddError(TEXT("settings owners disappeared before restore"));
			return true;
		}
		const FMattekarRenditionStatusSnapshot Settling = Rendition->GetStatusSnapshot();
		if (CoalescedApplyTransitionActive(Settling))
		{
			if (State->SettleWait.HasExpired())
			{
				AddError(TEXT("coalesced transition did not settle: ") +
					AcRenditionP1DEditorStatus::DescribeTransition(Settling));
			}
			else
			{
				return false;
			}
		}
		if (!State->bRestoreStarted)
		{
			State->bBiomeQualityCommitted = State->Biome.IsValid() &&
				State->Biome->GetBiomeDressingQuality() ==
					Model->GetCommitted().BiomeDressingQuality;
			TestTrue(TEXT("successful rendition commit publishes staged biome quality"),
				State->bBiomeQualityCommitted);
			Model->EditDraft() = State->BaselineLocal;
			Model->EditDraftEngine() = State->BaselineEngine;
			Model->RefreshDirty();
			State->bRestoreStarted = true;
			if (!Settings->ApplyDraft())
			{
				AddError(TEXT("baseline settings restore failed"));
				return true;
			}
			return false;
		}
		State->bRestored = Model->GetCommitted().Equals(State->BaselineLocal) &&
			Model->GetCommittedEngine().Equals(State->BaselineEngine);
		TestTrue(TEXT("editor settings baseline restored"), State->bRestored);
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
				TEXT("MATTEKAR_P1D_COALESCED_APPLY_EDITOR PASS settings_pair_atomic=%d ")
				TEXT("post_save_transition=%d cause_coalesced=%d quality_orthogonal=%d ")
				TEXT("accessibility_orthogonal=%d request_count=%d settings_generation=%llu ")
				TEXT("rendition_generation=%lld baseline_restored=%d"),
				State->bSettingsPairAtomic ? 1 : 0,
				State->bPostSaveTransition ? 1 : 0,
				State->bCauseCoalesced ? 1 : 0,
				State->bQualityOrthogonal ? 1 : 0,
				State->bAccessibilityOrthogonal ? 1 : 0,
				State->RequestCount, State->ExpectedSettingsGeneration,
				State->FirstRequestedGeneration, State->bRestored ? 1 : 0);
		}
		return true;
	}));
	return true;
}

#endif
