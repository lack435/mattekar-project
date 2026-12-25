#include "AcRenditionCommandletLog.h"
#include "AcRenditionP1DEditorStatus.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Editor.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "MattekarPlayerSettings.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarSettingsSubsystem.h"
#include "Misc/FileHelper.h"
#include "Tests/AutomationEditorCommon.h"

namespace
{
	constexpr EMattekarPresentationProfile NamedProfiles[] = {
		EMattekarPresentationProfile::Classic,
		EMattekarPresentationProfile::Restored,
		EMattekarPresentationProfile::Remastered,
	};

	struct FNamedBatchesEditorState
	{
		UMattekarRenditionSubsystem::FPrepareDeadlineHoldForTesting DeadlineHold;
		TWeakObjectPtr<UMattekarSettingsSubsystem> Settings;
		TWeakObjectPtr<UMattekarRenditionSubsystem> Rendition;
		FMattekarRenditionSelection Baseline;
		TArray<EMattekarPresentationProfile> Profiles;
		int64 GenerationBefore = 0;
		AcRenditionP1DEditorStatus::FLatentWait Wait;
		AcRenditionP1DEditorStatus::FLatentWait PIEEndWait;
		int32 RuntimeMatches = 0;
		int32 ReloadedMatches = 0;
		int32 DerivedMatches = 0;
		int32 ConsistentFamilies = 0;
		int32 DerivedKeyCount = 0;
		bool bBaselineCaptured = false;
		bool bRestored = false;
	};

	int32 CountNamedBatchesMatchingChildren(
		const FMattekarRenditionSelection& Actual,
		const FMattekarRenditionSelection& Expected)
	{
		return (Actual.WorldArt == Expected.WorldArt ? 1 : 0) +
			(Actual.Characters == Expected.Characters ? 1 : 0) +
			(Actual.Animation == Expected.Animation ? 1 : 0) +
			(Actual.Effects == Expected.Effects ? 1 : 0) +
			(Actual.InterfaceArt == Expected.InterfaceArt ? 1 : 0) +
			(Actual.AudioSources == Expected.AudioSources ? 1 : 0) +
			(Actual.Environment == Expected.Environment ? 1 : 0) +
			(Actual.Water == Expected.Water ? 1 : 0);
	}

	bool SetNamedBatchesDraftSelection(
		UMattekarSettingsSubsystem& Settings,
		const FMattekarRenditionSelection& Selection)
	{
		return Settings.SetDraftRendition(
			TEXT("presentation.world_art"), Selection.WorldArt) &&
			Settings.SetDraftRendition(
				TEXT("presentation.characters"), Selection.Characters) &&
			Settings.SetDraftRendition(
				TEXT("presentation.animation"), Selection.Animation) &&
			Settings.SetDraftRendition(
				TEXT("presentation.effects"), Selection.Effects) &&
			Settings.SetDraftRendition(
				TEXT("presentation.interface_art"), Selection.InterfaceArt) &&
			Settings.SetDraftRendition(
				TEXT("presentation.audio_sources"), Selection.AudioSources) &&
			Settings.SetDraftRendition(
				TEXT("presentation.environment"), Selection.Environment) &&
			Settings.SetDraftRendition(
				TEXT("presentation.water"), Selection.Water);
	}

	bool HasNamedBatchesExpectedStatus(
		const FMattekarRenditionStatusSnapshot& Snapshot,
		EMattekarPresentationProfile Profile,
		int32& OutConsistentFamilies)
	{
		OutConsistentFamilies = 0;
		if (Snapshot.Families.Num() != 8 ||
			!AcRenditionP1DEditorStatus::IsRequestedGenerationCommitted(Snapshot))
		{
			return false;
		}
		const EMattekarRenditionChoiceV1 Expected =
			static_cast<EMattekarRenditionChoiceV1>(Profile);
		for (const FMattekarRenditionFamilyStatus& Family : Snapshot.Families)
		{
			if (Family.Requested != Expected)
			{
				return false;
			}
		}
		OutConsistentFamilies = AcRenditionP1DEditorStatus::CountConsistentFamilies(Snapshot);
		return OutConsistentFamilies == 8;
	}

	int32 CountNamedBatchesDerivedKeys(const FString& Filename)
	{
		FString RawConfig;
		if (!FFileHelper::LoadFileToString(RawConfig, *Filename))
		{
			return 3;
		}
		return (RawConfig.Contains(TEXT("PresentationProfile=")) ? 1 : 0) +
			(RawConfig.Contains(TEXT("FallbackReason=")) ? 1 : 0) +
			(RawConfig.Contains(TEXT("EffectiveRendition=")) ? 1 : 0);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMattekarRenditionP1DNamedBatchesEditorTest,
	"Mattekar.Rendition.P1D.Editor.NamedBatches",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionP1DNamedBatchesEditorTest::RunTest(const FString&)
{
	const TSharedRef<FNamedBatchesEditorState> State =
		MakeShared<FNamedBatchesEditorState>();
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
		if (!State->Settings.IsValid() || !State->Rendition.IsValid())
		{
			AddError(TEXT("real PIE GameInstance does not own both settings subsystems"));
			return true;
		}
		const FMattekarRenditionStatusSnapshot Initial =
			State->Rendition->GetStatusSnapshot();
		if (Initial.State == EMattekarRenditionTransitionState::Preparing ||
			Initial.State == EMattekarRenditionTransitionState::ReadyToCommit)
		{
			if (State->Wait.HasExpired())
			{
				AddError(TEXT("initial rendition transition did not settle: ") +
					AcRenditionP1DEditorStatus::DescribeTransition(Initial));
				return true;
			}
			return false;
		}
		State->Baseline = UMattekarPlayerSettings::Get()->GetRenditionSelection();
		State->bBaselineCaptured = true;
		const EMattekarPresentationProfile BaselineProfile =
			State->Baseline.DeriveProfile();
		if (BaselineProfile == EMattekarPresentationProfile::Custom)
		{
			State->Profiles.Append(NamedProfiles, UE_ARRAY_COUNT(NamedProfiles));
		}
		else
		{
			const int32 BaselineIndex = static_cast<int32>(BaselineProfile);
			State->Profiles.Add(static_cast<EMattekarPresentationProfile>(
				(BaselineIndex + 1) % 3));
			State->Profiles.Add(BaselineProfile);
			State->Profiles.Add(static_cast<EMattekarPresentationProfile>(
				(BaselineIndex + 2) % 3));
		}
		State->Wait.Reset();
		return true;
	}));

	for (int32 ProfileIndex = 0; ProfileIndex < UE_ARRAY_COUNT(NamedProfiles);
		++ProfileIndex)
	{
		AddCommand(new FFunctionLatentCommand([this, State, ProfileIndex]()
		{
			if (!State->Profiles.IsValidIndex(ProfileIndex))
			{
				AddError(TEXT("named batch profile order was not initialized"));
				return true;
			}
			const EMattekarPresentationProfile Profile = State->Profiles[ProfileIndex];
			UMattekarSettingsSubsystem* Settings = State->Settings.Get();
			UMattekarRenditionSubsystem* Rendition = State->Rendition.Get();
			if (Settings == nullptr || Rendition == nullptr)
			{
				AddError(TEXT("settings owners disappeared before named batch Apply"));
				return true;
			}
			State->GenerationBefore =
				Rendition->GetStatusSnapshot().CommittedGeneration;
			if (!Settings->SetDraftPresentationProfile(Profile) ||
				!Settings->ApplyDraft())
			{
				AddError(TEXT("named presentation batch Apply failed"));
			}
			State->Wait.Reset();
			return true;
		}));
		AddCommand(new FFunctionLatentCommand([this, State, ProfileIndex]()
		{
			if (!State->Profiles.IsValidIndex(ProfileIndex))
			{
				AddError(TEXT("named batch profile order disappeared"));
				return true;
			}
			const EMattekarPresentationProfile Profile = State->Profiles[ProfileIndex];
			UMattekarRenditionSubsystem* Rendition = State->Rendition.Get();
			if (Rendition == nullptr)
			{
				AddError(TEXT("rendition owner disappeared after named batch Apply"));
				return true;
			}
			const FMattekarRenditionStatusSnapshot Status =
				Rendition->GetStatusSnapshot();
			int32 BatchConsistentFamilies = 0;
			if (Status.CommittedGeneration <= State->GenerationBefore ||
				!HasNamedBatchesExpectedStatus(Status, Profile, BatchConsistentFamilies))
			{
				const bool bFailed = AcRenditionP1DEditorStatus::HasTransitionFailed(Status);
				if (bFailed || State->Wait.HasExpired())
				{
					AddError(FString::Printf(
						TEXT("%s named batch commit profile=%d ")
						TEXT("generation_before=%lld %s ")
						TEXT("families=%d consistent=%d [%s]"),
						bFailed ? TEXT("rendition gave up on the") : TEXT("timed out waiting for the"),
						static_cast<int32>(Profile), State->GenerationBefore,
						*AcRenditionP1DEditorStatus::DescribeTransition(Status),
						Status.Families.Num(), BatchConsistentFamilies,
						*AcRenditionP1DEditorStatus::DescribeFamilies(Status)));
					return true;
				}
				return false;
			}
			const FMattekarRenditionSelection Expected =
				FMattekarRenditionSelection::Uniform(
					static_cast<EMattekarRendition>(Profile));
			UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
			State->RuntimeMatches += CountNamedBatchesMatchingChildren(
				PlayerSettings->GetRenditionSelection(), Expected);
			State->DerivedMatches +=
				PlayerSettings->GetDerivedPresentationProfile() == Profile ? 1 : 0;
			FMattekarRenditionSelection Reloaded;
			EMattekarProfileOriginV1 ReloadedOrigin = EMattekarProfileOriginV1::FreshV5;
			const bool bReloaded = UMattekarPlayerSettings::ReadUserLayerForProof(
				UMattekarPlayerSettings::GetUserConfigFilename(), Reloaded,
				ReloadedOrigin);
			State->ReloadedMatches += bReloaded && Reloaded == Expected &&
				Reloaded.DeriveProfile() == Profile ? 8 : 0;
			State->ConsistentFamilies += BatchConsistentFamilies;
			State->DerivedKeyCount += CountNamedBatchesDerivedKeys(
				UMattekarPlayerSettings::GetUserConfigFilename());
			State->Wait.Reset();
			return true;
		}));
	}

	AddCommand(new FFunctionLatentCommand([this, State]()
	{
		UMattekarSettingsSubsystem* Settings = State->Settings.Get();
		UMattekarRenditionSubsystem* Rendition = State->Rendition.Get();
		if (!State->bBaselineCaptured || Settings == nullptr || Rendition == nullptr ||
			!SetNamedBatchesDraftSelection(*Settings, State->Baseline))
		{
			AddError(TEXT("failed to prepare the pre-test rendition vector"));
			return true;
		}
		if (!Settings->ApplyDraft())
		{
			AddError(TEXT("failed to restore the pre-test rendition vector"));
		}
		State->Wait.Reset();
		return true;
	}));
	AddCommand(new FFunctionLatentCommand([this, State]()
	{
		UMattekarRenditionSubsystem* Rendition = State->Rendition.Get();
		const FMattekarRenditionStatusSnapshot Status = Rendition != nullptr
			? Rendition->GetStatusSnapshot() : FMattekarRenditionStatusSnapshot();
		const bool bTransitionSettled =
			Status.State != EMattekarRenditionTransitionState::Preparing &&
			Status.State != EMattekarRenditionTransitionState::ReadyToCommit &&
			Status.State != EMattekarRenditionTransitionState::WaitingForAbort;
		const bool bSelectionRestored =
			UMattekarPlayerSettings::Get()->GetRenditionSelection() == State->Baseline;
		if (Rendition == nullptr || !bTransitionSettled || !bSelectionRestored)
		{
			if (State->Wait.HasExpired())
			{
				AddError(FString::Printf(
					TEXT("timed out restoring the pre-test rendition vector: rendition=%d ")
					TEXT("settled=%d selection_restored=%d %s"),
					Rendition != nullptr ? 1 : 0, bTransitionSettled ? 1 : 0,
					bSelectionRestored ? 1 : 0,
					*AcRenditionP1DEditorStatus::DescribeTransition(Status)));
				return true;
			}
			return false;
		}
		State->bRestored = bSelectionRestored;
		TestEqual(TEXT("all named batches reached runtime"), State->RuntimeMatches, 24);
		TestEqual(TEXT("all named batches reloaded from the user layer"),
			State->ReloadedMatches, 24);
		TestEqual(TEXT("all named profiles were derived"), State->DerivedMatches, 3);
		TestEqual(TEXT("every family of every named batch resolved by the family contract"),
			State->ConsistentFamilies, 24);
		TestEqual(TEXT("only requested children are durable"), State->DerivedKeyCount, 0);
		TestTrue(TEXT("editor proof restored its baseline"), State->bRestored);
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
				TEXT("MATTEKAR_P1D_NAMED_BATCHES_EDITOR PASS profiles=3 ")
				TEXT("runtime_matches=%d reloaded_matches=%d derived_matches=%d ")
				TEXT("consistent_families=%d derived_keys=%d restored=%d"),
				State->RuntimeMatches, State->ReloadedMatches, State->DerivedMatches,
				State->ConsistentFamilies, State->DerivedKeyCount, State->bRestored ? 1 : 0);
		}
		return true;
	}));
	return true;
}

#endif
