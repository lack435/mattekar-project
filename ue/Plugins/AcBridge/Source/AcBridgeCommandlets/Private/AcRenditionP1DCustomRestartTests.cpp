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
	const FMattekarRenditionSelection CustomRestartEditorSelection = {
		EMattekarRendition::Classic,
		EMattekarRendition::Restored,
		EMattekarRendition::Remastered,
		EMattekarRendition::Classic,
		EMattekarRendition::Restored,
		EMattekarRendition::Remastered,
		EMattekarRendition::Classic,
		EMattekarRendition::Remastered,
	};

	struct FCustomRestartEditorState
	{
		UMattekarRenditionSubsystem::FPrepareDeadlineHoldForTesting DeadlineHold;
		TWeakObjectPtr<UMattekarSettingsSubsystem> Settings;
		TWeakObjectPtr<UMattekarRenditionSubsystem> Rendition;
		FMattekarRenditionSelection Baseline;
		AcRenditionP1DEditorStatus::FLatentWait PIEStartWait;
		AcRenditionP1DEditorStatus::FLatentWait InitialSettleWait;
		AcRenditionP1DEditorStatus::FLatentWait CustomCommitWait;
		AcRenditionP1DEditorStatus::FLatentWait RestoreCommitWait;
		AcRenditionP1DEditorStatus::FLatentWait PIEEndWait;
		int32 ConsistentFamilies = 0;
		int32 DerivedKeyCount = 0;
		bool bRuntimeExact = false;
		bool bReloadedExact = false;
		bool bDerivedCustom = false;
		bool bReloadedCustom = false;
		bool bCustomRejected = false;
		bool bBaselineCaptured = false;
		bool bRestoreRequested = false;
		bool bRestored = false;
	};


	FString CustomRestartEditorSelectionCode(
		const FMattekarRenditionSelection& Selection)
	{
		return FString::Printf(TEXT("%d%d%d%d%d%d%d%d"),
			static_cast<int32>(Selection.WorldArt),
			static_cast<int32>(Selection.Characters),
			static_cast<int32>(Selection.Animation),
			static_cast<int32>(Selection.Effects),
			static_cast<int32>(Selection.InterfaceArt),
			static_cast<int32>(Selection.AudioSources),
			static_cast<int32>(Selection.Environment),
			static_cast<int32>(Selection.Water));
	}

	bool SetCustomRestartEditorDraftSelection(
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

	bool HasCustomRestartEditorSelectionStatus(
		const FMattekarRenditionStatusSnapshot& Snapshot,
		const FMattekarRenditionSelection& Selection,
		int32& OutConsistentFamilies)
	{
		OutConsistentFamilies = 0;
		if (Snapshot.Families.Num() != 8 ||
			!AcRenditionP1DEditorStatus::IsRequestedGenerationCommitted(Snapshot))
		{
			return false;
		}
		const EMattekarRendition Expected[] = {
			Selection.WorldArt, Selection.Characters, Selection.Animation,
			Selection.Effects, Selection.InterfaceArt, Selection.AudioSources,
			Selection.Environment, Selection.Water,
		};
		for (const FMattekarRenditionFamilyStatus& Family : Snapshot.Families)
		{
			const int32 Index = static_cast<int32>(Family.Family);
			if (Index < 0 || Index >= 8 ||
				Family.Requested !=
					static_cast<EMattekarRenditionChoiceV1>(Expected[Index]))
			{
				return false;
			}
		}
		OutConsistentFamilies = AcRenditionP1DEditorStatus::CountConsistentFamilies(Snapshot);
		return OutConsistentFamilies == 8;
	}

	int32 CountCustomRestartEditorDerivedKeys(const FString& Filename)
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
	FMattekarRenditionP1DCustomRestartEditorTest,
	"Mattekar.Rendition.P1D.Editor.CustomRestart",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarRenditionP1DCustomRestartEditorTest::RunTest(const FString&)
{
	const TSharedRef<FCustomRestartEditorState> State =
		MakeShared<FCustomRestartEditorState>();

	AddCommand(new FEditorLoadMap(TEXT("/Game/Maps/Startup")));
	AddCommand(new FStartPIECommand(false));
	AddCommand(new FFunctionLatentCommand([this, State]()
	{
		if (GEditor == nullptr || GEditor->PlayWorld == nullptr)
		{
			if (State->PIEStartWait.HasExpired())
			{
				AddError(TEXT("timed out waiting for PIE to start"));
				return true;
			}
			return false;
		}
		UGameInstance* GameInstance = GEditor->PlayWorld->GetGameInstance();
		UMattekarSettingsSubsystem* Settings = GameInstance != nullptr
			? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
		UMattekarRenditionSubsystem* Rendition = GameInstance != nullptr
			? GameInstance->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
		if (Settings == nullptr || Rendition == nullptr)
		{
			AddError(TEXT("real PIE GameInstance does not own both settings subsystems"));
			return true;
		}
		State->Settings = Settings;
		State->Rendition = Rendition;
		if (!State->bBaselineCaptured)
		{
			State->Baseline = UMattekarPlayerSettings::Get()->GetRenditionSelection();
			State->bBaselineCaptured = true;
		}
		const FMattekarRenditionStatusSnapshot Initial =
			Rendition->GetStatusSnapshot();
		if (Initial.State == EMattekarRenditionTransitionState::Preparing ||
			Initial.State == EMattekarRenditionTransitionState::ReadyToCommit)
		{
			if (State->InitialSettleWait.HasExpired())
			{
				AddError(TEXT("initial rendition transition did not settle: ") +
					AcRenditionP1DEditorStatus::DescribeTransition(Initial));
				return true;
			}
			return false;
		}
		State->bCustomRejected = !Settings->SetDraftPresentationProfile(
			EMattekarPresentationProfile::Custom);
		TestTrue(TEXT("Custom is not selectable"), State->bCustomRejected);
		TestTrue(TEXT("all eight mixed draft children are accepted"),
			SetCustomRestartEditorDraftSelection(
				*Settings, CustomRestartEditorSelection));
		TestTrue(TEXT("mixed draft commits through the real settings owner"),
			Settings->ApplyDraft());
		return true;
	}));
	AddCommand(new FFunctionLatentCommand([this, State]()
	{
		UMattekarRenditionSubsystem* Rendition = State->Rendition.Get();
		if (Rendition == nullptr)
		{
			AddError(TEXT("rendition subsystem disappeared during mixed Apply"));
			return true;
		}
		int32 ConsistentFamilies = 0;
		const FMattekarRenditionStatusSnapshot Mixed = Rendition->GetStatusSnapshot();
		if (!HasCustomRestartEditorSelectionStatus(
			Mixed, CustomRestartEditorSelection, ConsistentFamilies))
		{
			if (AcRenditionP1DEditorStatus::HasTransitionFailed(Mixed) ||
				State->CustomCommitWait.HasExpired())
			{
				AddError(TEXT("the mixed rendition generation did not commit: ") +
					AcRenditionP1DEditorStatus::DescribeTransition(Mixed));
				return true;
			}
			return false;
		}
		State->ConsistentFamilies = ConsistentFamilies;
		UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
		State->bRuntimeExact =
			CustomRestartEditorSelectionCode(
				PlayerSettings->GetRenditionSelection()) == TEXT("01201202");
		State->bDerivedCustom = PlayerSettings->GetDerivedPresentationProfile() ==
			EMattekarPresentationProfile::Custom;
		FMattekarRenditionSelection ReloadedSelection;
		EMattekarProfileOriginV1 ReloadedOrigin =
			EMattekarProfileOriginV1::FreshV5;
		const bool bReloaded = UMattekarPlayerSettings::ReadUserLayerForProof(
			UMattekarPlayerSettings::GetUserConfigFilename(), ReloadedSelection,
			ReloadedOrigin);
		State->bReloadedExact = bReloaded &&
			CustomRestartEditorSelectionCode(ReloadedSelection) == TEXT("01201202");
		State->bReloadedCustom = bReloaded &&
			ReloadedSelection.DeriveProfile() ==
				EMattekarPresentationProfile::Custom;
		State->DerivedKeyCount = CountCustomRestartEditorDerivedKeys(
			UMattekarPlayerSettings::GetUserConfigFilename());
		TestTrue(TEXT("runtime retains the exact mixed vector"), State->bRuntimeExact);
		TestTrue(TEXT("runtime derives Custom"), State->bDerivedCustom);
		TestTrue(TEXT("durable user layer reloads the exact mixed vector"),
			State->bReloadedExact);
		TestTrue(TEXT("reloaded children derive Custom"), State->bReloadedCustom);
		TestEqual(TEXT("every family of the mixed vector resolved by the family contract"),
			State->ConsistentFamilies, 8);
		TestEqual(TEXT("derived profile and fallback keys are not durable"),
			State->DerivedKeyCount, 0);

		return true;
	}));
	AddCommand(new FFunctionLatentCommand([this, State]()
	{
		if (!State->bRestoreRequested)
		{
			UMattekarSettingsSubsystem* Settings = State->Settings.Get();
			if (!State->bBaselineCaptured || Settings == nullptr ||
				!SetCustomRestartEditorDraftSelection(*Settings, State->Baseline) ||
				!Settings->ApplyDraft())
			{
				AddError(TEXT("failed to restore the pre-test rendition vector"));
				return true;
			}
			State->bRestoreRequested = true;
		}
		UMattekarRenditionSubsystem* Rendition = State->Rendition.Get();
		int32 IgnoredConsistent = 0;
		const FMattekarRenditionStatusSnapshot Restoring = Rendition != nullptr
			? Rendition->GetStatusSnapshot() : FMattekarRenditionStatusSnapshot();
		if (Rendition == nullptr || !HasCustomRestartEditorSelectionStatus(
			Restoring, State->Baseline, IgnoredConsistent))
		{
			if (AcRenditionP1DEditorStatus::HasTransitionFailed(Restoring) ||
				State->RestoreCommitWait.HasExpired())
			{
				AddError(TEXT("the pre-test rendition generation was not restored: ") +
					(Rendition != nullptr
						? AcRenditionP1DEditorStatus::DescribeTransition(Restoring)
						: FString(TEXT("rendition subsystem is gone"))));
				return true;
			}
			return false;
		}
		State->bRestored =
			UMattekarPlayerSettings::Get()->GetRenditionSelection() == State->Baseline;
		TestTrue(TEXT("pre-test rendition vector is restored"), State->bRestored);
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
				TEXT("MATTEKAR_P1D_CUSTOM_EDITOR PASS runtime_vector=01201202 ")
				TEXT("reloaded_vector=01201202 derived_custom=%d reloaded_custom=%d ")
				TEXT("consistent_families=%d derived_keys=%d ")
				TEXT("custom_rejected=%d restored=%d restart_persistent=0"),
				State->bDerivedCustom ? 1 : 0, State->bReloadedCustom ? 1 : 0,
				State->ConsistentFamilies, State->DerivedKeyCount, State->bCustomRejected ? 1 : 0,
				State->bRestored ? 1 : 0);
		}
		return true;
	}));
	return true;
}

#endif
