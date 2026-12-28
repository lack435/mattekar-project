#include "MattekarSettingsSubsystem.h"
#include "MattekarSettingsSubsystemInternal.h"
#include "AcBridgeLog.h"
#include "AcBridgeInput.h"
#include "AcBridgeSubsystem.h"
#include "AcBrightnessCalibration.h"
#include "AcCharacterLodDomain.h"
#include "AcCharacterSceneDomain.h"
#include "AcKeybindPresetPrompt.h"
#include "AcLightingController.h"
#include "AcMegaLightsPolicy.h"
#include "AcRetailKeymap.h"
#include "AcScreenSleep.h"
#include "Misc/Paths.h"
#include "AcBiomeDressingDomain.h"
#include "AcSeasonDomain.h"
#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "AcSurfaceResponseDomain.h"
#include "AcTeleportGate.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "AcUpscalerPolicy.h"
#include "AcWaterDomain.h"
#include "Containers/StaticArray.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/UserInterfaceSettings.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "MattekarCursorSubsystem.h"
#include "MattekarGameUserSettings.h"
#include "MattekarHardwareBenchmark.h"
#include "MattekarQuietGpuCheck.h"
#include "MattekarPlayerSettings.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarSettingsRenditionCause.h"
#include "Misc/CoreDelegates.h"
#include "DynamicRHI.h"
#include "RenderingThread.h"

static bool SaveHardwareChecksLeft(int32 Left)
{
	UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
	const int32 Before = PlayerSettings->GetHardwareChecksLeft();
	if (Before == Left)
	{
		return true;
	}
	PlayerSettings->SetHardwareChecksLeft(Left);
	FString Error;
	if (!PlayerSettings->SaveValidated(Error))
	{
		UE_LOG(LogAcUi, Warning, TEXT("The hardware checks left could not be saved: %s"), *Error);
		// Else the next save of anything would take off a check that never ran.
		PlayerSettings->SetHardwareChecksLeft(Before);
		return false;
	}
	return true;
}

UMattekarGameUserSettings* UMattekarSettingsSubsystem::GetEngineSettings() const
{
	return GEngine != nullptr
		? Cast<UMattekarGameUserSettings>(GEngine->GetGameUserSettings()) : nullptr;
}

void UMattekarSettingsSubsystem::InitializeEngineModel()
{
	if (bEngineModelInitialized || SettingsModel == nullptr)
	{
		return;
	}
	UMattekarGameUserSettings* EngineSettings = GetEngineSettings();
	if (EngineSettings == nullptr)
	{
		return;
	}
	EngineSettings->AdoptPairScalabilityInEditor();
	EngineSettings->ValidateSettings();
	// The editor's settings are the developer's, and automation creates fresh profiles on
	// purpose; only a player's first runs are benchmarked automatically.
	const bool bFreshProfile = EngineSettings->ConsumeFreshProfile();
	FString RepairError;
	const bool bRepairsCommitted =
		EngineSettings->CommitMattekarValidationRepairs(RepairError);
	SettingsModel->SetEngineCommitted(
		FMattekarEngineSettingsValues::FromSettings(*EngineSettings));
	const int32 ChecksLeft = UMattekarPlayerSettings::Get()->GetHardwareChecksLeft();
	if (!GIsEditor && (bFreshProfile || ChecksLeft > 0))
	{
		const bool bCounted = SaveHardwareChecksLeft(bFreshProfile ? UMattekarPlayerSettings::FirstStartHardwareChecksLeft : ChecksLeft - 1);
		// One of the two must be on disk, or a check that brings the game down would come back at every start.
		if (bCounted || (bFreshProfile && bRepairsCommitted))
		{
			StartupGpuCheck = MakeShared<FMattekarQuietGpuCheck>();
			StartupGpuCheck->Sample();
		}
	}
	bEngineModelInitialized = true;
	RefreshAvailableResolutions();
	if (!bRepairsCommitted)
	{
		SettingsModel->SetStatus(FText::Format(
			NSLOCTEXT("MattekarSettings", "VideoSettingsRepairUnavailable",
				"Video settings were repaired in memory but could not be saved: {0}"),
			FText::FromString(RepairError)));
	}
	else if (EngineSettings->DidRecoverSafeMode())
	{
		SettingsModel->SetStatus(NSLOCTEXT("MattekarSettings", "VideoSettingsSafeModeRepair",
			"Malformed video settings were repaired to a usable safe mode."));
	}
}

void UMattekarSettingsSubsystem::RefreshAvailableResolutions()
{
	AvailableResolutions.Reset();
	auto AddUniqueResolution = [this](FIntPoint Value)
	{
		if (Value.X >= 640 && Value.Y >= 480)
		{
			AvailableResolutions.AddUnique(Value);
		}
	};
	if (GDynamicRHI != nullptr)
	{
		FScreenResolutionArray Modes;
		if (RHIGetAvailableResolutions(Modes, true))
		{
			for (const FScreenResolutionRHI& Mode : Modes)
			{
				AddUniqueResolution(FIntPoint(
					static_cast<int32>(Mode.Width), static_cast<int32>(Mode.Height)));
			}
		}
	}
	if (UMattekarGameUserSettings* Settings = GetEngineSettings())
	{
		AddUniqueResolution(Settings->GetScreenResolution());
		AddUniqueResolution(Settings->GetDesktopResolution());
	}
	for (const FIntPoint Fallback : {
		FIntPoint(1280, 720), FIntPoint(1600, 900), FIntPoint(1920, 1080),
		FIntPoint(2560, 1440), FIntPoint(3840, 2160)})
	{
		AddUniqueResolution(Fallback);
	}
	AvailableResolutions.Sort([](const FIntPoint& Left, const FIntPoint& Right)
	{
		const int64 LeftArea = static_cast<int64>(Left.X) * Left.Y;
		const int64 RightArea = static_cast<int64>(Right.X) * Right.Y;
		return LeftArea == RightArea ? Left.X < Right.X : LeftArea < RightArea;
	});
}

bool UMattekarSettingsSubsystem::ApplyDraft()
{
	bPreviewSuspended = false;
	// Every explicit draft action supersedes a queued Detect: its result would otherwise
	// land after, and silently undo, what the player just chose.
	DetectBenchmarkFrame = 0;
	if (SettingsModel == nullptr || bDisplayConfirmationPending)
	{
		return false;
	}
	InitializeEngineModel();
	UMattekarGameUserSettings* EngineSettings = GetEngineSettings();
	if (EngineSettings == nullptr || !bEngineModelInitialized)
	{
		SettingsModel->SetStatus(NSLOCTEXT("MattekarSettings",
			"EngineVideoUnavailable", "Engine video settings are unavailable."));
		return false;
	}
	FMattekarLocalSettingsValues DesiredLocal = SettingsModel->GetDraft();
	FMattekarEngineSettingsValues DesiredEngine = SettingsModel->GetDraftEngine();
	DesiredLocal.Validate();
	DesiredEngine.Validate();
	if (!DesiredEngine.DisplayEquals(SettingsModel->GetCommittedEngine()))
	{
		FMattekarEngineSettingsValues NonDisplayEngine = DesiredEngine;
		NonDisplayEngine.CopyDisplay(SettingsModel->GetCommittedEngine());
		if (!CommitDraftValues(DesiredLocal, NonDisplayEngine))
		{
			return false;
		}
		SettingsModel->EditDraftEngine() = DesiredEngine;
		SettingsModel->RefreshDirty();
		const int32 StatusSerialBeforeGameplay = SettingsModel->GetStatusSerial();
		BeginGameplayApplyPlanIfNeeded();
		const bool bGameplayStatusChanged =
			SettingsModel->GetStatusSerial() != StatusSerialBeforeGameplay;
		const FText GameplayStatus = SettingsModel->GetStatusText();
		const bool bDisplayPreviewStarted = BeginDisplayConfirmation(DesiredEngine);
		if (bDisplayPreviewStarted && bGameplayStatusChanged)
		{
			SettingsModel->SetStatus(GameplayStatus);
		}
		return bDisplayPreviewStarted;
	}
	const bool bCommitted = CommitDraftValues(DesiredLocal, DesiredEngine);
	if (bCommitted)
	{
		BeginGameplayApplyPlanIfNeeded();
	}
	return bCommitted;
}

static bool IsRenditionRetainedAfterFailure(const UGameInstance* GameInstance)
{
	const UMattekarRenditionSubsystem* Rendition =
		GameInstance ? GameInstance->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
	return Rendition && Rendition->GetStatusSnapshotRef().State ==
		EMattekarRenditionTransitionState::RetainedPreviousGeneration;
}

bool UMattekarSettingsSubsystem::CommitDraftValues(
	const FMattekarLocalSettingsValues& DesiredLocal,
	const FMattekarEngineSettingsValues& DesiredEngine)
{
	UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
	UMattekarGameUserSettings* EngineSettings = GetEngineSettings();
	if (SettingsModel == nullptr || EngineSettings == nullptr)
	{
		return false;
	}
	const FMattekarLocalSettingsValues PreviousLocal = SettingsModel->GetCommitted();
	const FMattekarEngineSettingsValues PreviousEngine =
		SettingsModel->GetCommittedEngine();
	TOptional<FAcInputBindingProfiles> DesiredBindings;
	if (SettingsModel->HasPendingBindingChanges())
	{
		DesiredBindings.Emplace(SettingsModel->GetDraftBindingProfiles());
		FString BindingError;
		if (!InputBindingStore.StageForSave(DesiredBindings.GetValue(), BindingError))
		{
			SettingsModel->SetStatus(FText::Format(
				NSLOCTEXT("MattekarSettings", "ApplyFailed", "Apply failed: {0}"),
				FText::FromString(BindingError)));
			return false;
		}
	}
	// Engine values FIRST, then the Mattekar values and the runtime policy: the policy reads
	// the engine's VSync intent (ADR 0042 stage 3 holds r.VSync off under DLSS-FG where the
	// driver cannot present with it, and hands it back afterwards), so it must see the
	// values being applied, not the previous ones. The engine's own r.VSync write lands at
	// SetByGameSetting and is dropped while the policy holds the cvar, so this order never
	// lets VSync back on underneath frame generation. The same order holds on rollback.
	DesiredEngine.ApplyNonResolution(*EngineSettings);
	ApplyValuesAndRuntime(DesiredLocal);
	const int32 ChecksLeft = PlayerSettings->GetHardwareChecksLeft();
	if (!PreviousEngine.Equals(DesiredEngine) || !PreviousLocal.GraphicsEquals(DesiredLocal))
	{
		PlayerSettings->SetHardwareChecksLeft(0);
		StartupGpuCheck.Reset();
	}
	FString SaveError;
	if (!PlayerSettings->SaveValidated(SaveError))
	{
		PlayerSettings->SetHardwareChecksLeft(ChecksLeft);
		FString RestoreBindingError;
		if (DesiredBindings.IsSet())
		{
			InputBindingStore.StageForSave(
				SettingsModel->GetCommittedBindingProfiles(), RestoreBindingError);
		}
		SettingsModel->GetCommittedEngine().ApplyNonResolution(*EngineSettings);
		ApplyValuesAndRuntime(SettingsModel->GetCommitted());
		SettingsModel->SetStatus(FText::Format(
			NSLOCTEXT("MattekarSettings", "ApplyFailed", "Apply failed: {0}"),
			FText::FromString(SaveError)));
		return false;
	}
	SettingsModel->SetCommitted(DesiredLocal);
	SettingsModel->SetEngineCommitted(DesiredEngine);
	if (DesiredBindings.IsSet())
	{
		SettingsModel->SetBindingProfilesCommitted(MoveTemp(DesiredBindings.GetValue()));
	}
	ApplyRuntimeValues();
	// ADR 0060: only a saved change notifies; a failed save above rolled the switches back silently.
	if (!MattekarModernBehaviours::SettingsEqual(PreviousLocal.ModernSettings, DesiredLocal.ModernSettings))
	{
		MattekarModernBehaviours::OnSettingsChanged().Broadcast();
	}
	EMattekarRenditionCause RenditionCause = AcClassifyRenditionCause(
		PreviousLocal, DesiredLocal, PreviousEngine, DesiredEngine);
	// An apply with an unchanged selection retries a transition that failed and retained the
	// previous presentation (a startup prepare that missed its deadline, #3971); otherwise
	// the saved selection could only recover by switching a family away and back.
	if (RenditionCause == EMattekarRenditionCause::None &&
		IsRenditionRetainedAfterFailure(GetGameInstance()))
	{
		RenditionCause = EMattekarRenditionCause::Rendition;
	}
	FString RenditionError;
	if (RenditionCause != EMattekarRenditionCause::None)
	{
		if (UGameInstance* GameInstance = GetGameInstance())
		{
			if (UMattekarRenditionSubsystem* Rendition =
				GameInstance->GetSubsystem<UMattekarRenditionSubsystem>())
			{
				const FMattekarRenditionRequestVector Request =
					MattekarSettingsPrivate::ToResolverRequest(DesiredLocal.Renditions);
				Rendition->SetBiomeDressingDemand(
					DesiredLocal.BiomeDressingQuality != EAcBiomeDressingQuality::Off);
#if WITH_DEV_AUTOMATION_TESTS
				if (BeforeRenditionRequestForProof)
				{
					FBeforeRenditionRequestForProof Observer =
						MoveTemp(BeforeRenditionRequestForProof);
					BeforeRenditionRequestForProof = {};
					Observer(Request, RenditionCause);
				}
#endif
				if (!Rendition->RequestTransition(
					Request, RenditionCause, RenditionError))
				{
					// The desired Environment demand is staged immediately before the request
					// so it participates in planning. A rejected request must restore
					// the prior demand/status alongside the retained presentation generation.
					Rendition->SetBiomeDressingDemand(
						PreviousLocal.BiomeDressingQuality != EAcBiomeDressingQuality::Off);
					if (RenditionError.IsEmpty())
					{
						RenditionError = TEXT("rendition transition was not accepted");
					}
				}
			}
			else
			{
				RenditionError = TEXT("rendition subsystem is unavailable");
			}
		}
		else
		{
			RenditionError = TEXT("game instance is unavailable");
		}
	}
	if (!RenditionError.IsEmpty())
	{
		SettingsModel->SetStatus(FText::Format(NSLOCTEXT("MattekarSettings",
			"SettingsSavedRenditionRetained",
			"Settings saved; the prior presentation remains active: {0}"),
			FText::FromString(RenditionError)));
		return true;
	}
	SettingsModel->SetStatus(NSLOCTEXT("MattekarSettings",
		"SettingsSaved", "Settings saved."), true);
	return true;
}

bool UMattekarSettingsSubsystem::BeginDisplayConfirmation(
	const FMattekarEngineSettingsValues& DesiredEngine)
{
	DisplayPreviewPromptStatusSerial = 0;
	UMattekarGameUserSettings* EngineSettings = GetEngineSettings();
	if (SettingsModel == nullptr || EngineSettings == nullptr ||
		!EngineSettings->BeginMattekarDisplayPreview())
	{
		if (SettingsModel != nullptr)
		{
			SettingsModel->SetStatus(NSLOCTEXT("MattekarSettings", "DisplayPreviewFailed",
				"Other settings were saved; display preview could not start. The display change remains pending."));
		}
		return false;
	}
	DesiredEngine.ApplyResolution(*EngineSettings);
	bDisplayConfirmationPending = true;
	DisplayConfirmationDeadlineSeconds = FPlatformTime::Seconds() + 15.0;
	SettingsModel->SetStatus(NSLOCTEXT("MattekarSettings", "DisplayPreviewStarted",
		"Keep these display settings? Reverting in 15 seconds."));
	DisplayPreviewPromptStatusSerial = SettingsModel->GetStatusSerial();
	return true;
}

bool UMattekarSettingsSubsystem::ConfirmDisplayChanges()
{
	if (!bDisplayConfirmationPending || SettingsModel == nullptr)
	{
		return false;
	}
	UMattekarGameUserSettings* EngineSettings = GetEngineSettings();
	if (EngineSettings == nullptr)
	{
		RollbackDisplayTransaction(NSLOCTEXT("MattekarSettings", "DisplayBecameUnavailable",
			"Display settings became unavailable and were reverted."));
		return false;
	}
	FMattekarEngineSettingsValues DesiredEngine = SettingsModel->GetDraftEngine();
	DesiredEngine.Validate();
	if (!EngineSettings->KeepMattekarDisplayPreview())
	{
		RollbackDisplayTransaction(NSLOCTEXT("MattekarSettings", "DisplayNoLongerPending",
			"Display confirmation was no longer pending; display settings were restored."));
		return false;
	}
	UMattekarPlayerSettings::Get()->SetHardwareChecksLeft(0);
	StartupGpuCheck.Reset();
	FString SaveError;
	if (!EngineSettings->SaveMattekarPair(SaveError))
	{
		RollbackDisplayTransaction(FText::Format(
			NSLOCTEXT("MattekarSettings", "DisplaySaveFailed",
				"Display settings could not be saved and were reverted: {0}"),
			FText::FromString(SaveError)));
		return false;
	}
	bDisplayConfirmationPending = false;
	DisplayConfirmationDeadlineSeconds = 0.0;
	DisplayPreviewPromptStatusSerial = 0;
	SettingsModel->SetEngineCommitted(DesiredEngine);
	SettingsModel->SetStatus(NSLOCTEXT("MattekarSettings",
		"DisplaySettingsKept", "Display settings kept."));
	return true;
}

bool UMattekarSettingsSubsystem::RevertDisplayChanges()
{
	if (!bDisplayConfirmationPending)
	{
		return false;
	}
	RollbackDisplayTransaction(NSLOCTEXT("MattekarSettings",
		"DisplayChangesReverted", "Display changes reverted."));
	return true;
}

void UMattekarSettingsSubsystem::RollbackDisplayTransaction(const FText& Status)
{
	const bool bMayReplaceStatus = SettingsModel != nullptr &&
		(SettingsModel->IsGameplayApplyPending() ||
			SettingsModel->GetStatusSerial() == DisplayPreviewPromptStatusSerial);
	UMattekarGameUserSettings* EngineSettings = GetEngineSettings();
	if (EngineSettings != nullptr && EngineSettings->IsMattekarDisplayPreviewPending())
	{
		EngineSettings->RevertMattekarDisplayPreview();
		EngineSettings->ApplyResolutionSettings(false);
	}
	else if (EngineSettings != nullptr && SettingsModel != nullptr)
	{
		SettingsModel->GetCommittedEngine().ApplyResolution(*EngineSettings);
		EngineSettings->ApplyResolutionSettings(false);
		// KeepMattekarDisplayPreview already confirmed the rejected mode before the
		// persistence failure. Re-confirm the restored committed mode so a later save
		// cannot publish stale last-confirmed resolution fields.
		EngineSettings->ConfirmVideoMode();
	}
	// Clear before anything broadcasts. RefreshDirty and SetStatus both fire
	// OnSettingsChanged, and the presentation collapses the body, actions, and status
	// line while a confirmation is pending -- so broadcasting first and clearing after
	// left the page showing the Keep/Revert prompt with nothing behind it until some
	// unrelated change happened to refresh it. The engine-side revert above reads
	// IsMattekarDisplayPreviewPending(), a separate flag, so it is unaffected.
	bDisplayConfirmationPending = false;
	DisplayConfirmationDeadlineSeconds = 0.0;
	DisplayPreviewPromptStatusSerial = 0;
	if (SettingsModel != nullptr)
	{
		// Engine values before the policy pass, so the policy releases or holds r.VSync
		// against the restored VSync intent (see CommitDraftValues).
		if (EngineSettings != nullptr)
		{
			SettingsModel->GetCommittedEngine().ApplyNonResolution(*EngineSettings);
		}
		ApplyValuesAndRuntime(SettingsModel->GetCommitted());
		SettingsModel->EditDraftEngine() = SettingsModel->GetCommittedEngine();
		SettingsModel->RefreshDirty();
		if (bMayReplaceStatus)
		{
			SettingsModel->SetStatus(Status);
		}
	}
}

int32 UMattekarSettingsSubsystem::GetDisplayConfirmationSecondsRemaining() const
{
	return bDisplayConfirmationPending
		? FMath::Max(0, FMath::CeilToInt(
			DisplayConfirmationDeadlineSeconds - FPlatformTime::Seconds())) : 0;
}

void UMattekarSettingsSubsystem::CancelDraft()
{
	bPreviewSuspended = false;
	DetectBenchmarkFrame = 0;
	if (SettingsModel == nullptr)
	{
		return;
	}
	if (bDisplayConfirmationPending)
	{
		RollbackDisplayTransaction(NSLOCTEXT("MattekarSettings",
			"DisplayChangesReverted", "Display changes reverted."));
		return;
	}
	if (SettingsModel->IsGameplayApplyPending())
	{
		SettingsModel->SetStatus(NSLOCTEXT("MattekarSettings", "WaitForGameplayOption",
			"Wait for the current character gameplay option to finish."));
		return;
	}
	// #2502: re-apply the committed values only over a preview. A plain open and close (or one whose
	// changes were applied) leaves the runtime on them already, and the re-apply costs 2-3 ms.
	if (bDraftPreviewApplied)
	{
		ApplyValuesAndRuntime(SettingsModel->GetCommitted());
	}
	SettingsModel->RestoreDraft();
}

void UMattekarSettingsSubsystem::ResetDraftToDefaults()
{
	bPreviewSuspended = false;
	DetectBenchmarkFrame = 0;
	if (SettingsModel == nullptr)
	{
		return;
	}
	if (SettingsModel->IsGameplayApplyPending())
	{
		SettingsModel->SetStatus(NSLOCTEXT("MattekarSettings", "WaitForGameplayOption",
			"Wait for the current character gameplay option to finish."));
		return;
	}
	SettingsModel->SetDefaultsDraft();
	ApplyPreviewValues();
}

// The Mattekar tier as the menu applies it -- engine groups, weather, biome dressing, water and
// the tier's upscaler resolution -- for measurement loops that launch with -ExecCmds. The
// engine's "scalability N" sets only the engine groups and the TSR fractions. Saves like Apply.
static FAutoConsoleCommandWithWorldAndArgs GOverallQualityCommand(
	TEXT("ac.OverallQuality"),
	TEXT("ac.OverallQuality <0-3> -- apply and save an Overall Quality tier (Low, Medium, High, Ultra)."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World)
		{
			UGameInstance* GameInstance = World != nullptr ? World->GetGameInstance() : nullptr;
			UMattekarSettingsSubsystem* Settings = GameInstance != nullptr
				? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
			if (Args.Num() != 1 || !Args[0].IsNumeric() || Settings == nullptr ||
				Settings->GetSettingsModel() == nullptr)
			{
				UE_LOG(LogAcUi, Warning, TEXT("ac.OverallQuality: usage <0-3>, in a game world"));
				return;
			}
			// ApplyDraft saves the whole draft; never commit someone's unsaved menu edits
			// (or start a display confirmation) on the back of a tier change.
			if (Settings->GetSettingsModel()->IsDirty() || Settings->IsDisplayConfirmationPending())
			{
				UE_LOG(LogAcUi, Warning,
					TEXT("ac.OverallQuality: settings have unsaved changes; apply or cancel them first"));
				return;
			}
			const int32 Tier = FMath::Clamp(FCString::Atoi(*Args[0]), 0, 3);
			// The tier's resolution depends on whether a vendor upscaler will run.
			Settings->GetUpscalerAvailability();
			Settings->GetSettingsModel()->SetDraftOverallPreset(Tier);
			const bool bApplied = Settings->ApplyDraft();
			UE_LOG(LogAcUi, Display, TEXT("ac.OverallQuality %d: %s, resolution scale %.0f"),
				Tier, bApplied ? TEXT("applied") : TEXT("NOT applied"),
				Settings->GetSettingsModel()->GetCommittedEngine().ResolutionScale);
		}));

#if !UE_BUILD_SHIPPING
// The eight rendition children in EMattekarRenditionFamily order, as ac.Look prints and parses them.
static TStaticArray<EMattekarRendition*, 8> LookFamilyFields(FMattekarRenditionSelection& Selection)
{
	TStaticArray<EMattekarRendition*, 8> Fields;
	Fields[0] = &Selection.WorldArt;
	Fields[1] = &Selection.Characters;
	Fields[2] = &Selection.Animation;
	Fields[3] = &Selection.Effects;
	Fields[4] = &Selection.InterfaceArt;
	Fields[5] = &Selection.AudioSources;
	Fields[6] = &Selection.Environment;
	Fields[7] = &Selection.Water;
	return Fields;
}

// "Classic", "Restored" or "Remastered" (any case) for a uniform look, or eight comma-separated
// 0-2 digits for an exact per-family selection (how the shot director restores a Custom mix).
static bool ParseLook(const FString& Value, FMattekarRenditionSelection& OutSelection)
{
	const UEnum* Renditions = StaticEnum<EMattekarRendition>();
	for (const EMattekarRendition Rendition :
		{EMattekarRendition::Classic, EMattekarRendition::Restored, EMattekarRendition::Remastered})
	{
		if (Value.Equals(Renditions->GetNameStringByValue(static_cast<int64>(Rendition)),
			ESearchCase::IgnoreCase))
		{
			OutSelection = FMattekarRenditionSelection::Uniform(Rendition);
			return true;
		}
	}
	TArray<FString> Parts;
	Value.ParseIntoArray(Parts, TEXT(","), false);
	TStaticArray<EMattekarRendition*, 8> Fields = LookFamilyFields(OutSelection);
	if (Parts.Num() != Fields.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		const FString Part = Parts[Index].TrimStartAndEnd();
		if (Part.Len() != 1 || Part[0] < TEXT('0') || Part[0] > TEXT('2'))
		{
			return false;
		}
		*Fields[Index] = static_cast<EMattekarRendition>(Part[0] - TEXT('0'));
	}
	return true;
}

// transition is active while the switch prepares, idle once it committed, and failed (with the
// coordinator's reason running to the end of the line) when it settled on the prior presentation.
static FString DescribeLook(const FMattekarRenditionSelection& Committed,
	const UMattekarRenditionSubsystem& Rendition)
{
	FMattekarRenditionSelection Selection = Committed;
	FString Families;
	for (const EMattekarRendition* Field : LookFamilyFields(Selection))
	{
		Families += Families.IsEmpty() ? TEXT("") : TEXT(",");
		Families.AppendInt(static_cast<int32>(*Field));
	}
	const FMattekarRenditionStatusSnapshot& Status = Rendition.GetStatusSnapshotRef();
	FString Transition = TEXT("idle");
	if (Rendition.IsTransitionActive())
	{
		Transition = TEXT("active");
	}
	else if (Status.State != EMattekarRenditionTransitionState::Idle &&
		Status.State != EMattekarRenditionTransitionState::Committed)
	{
		Transition = FString::Printf(TEXT("failed state=%s reason=%s"),
			*StaticEnum<EMattekarRenditionTransitionState>()->GetNameStringByValue(
				static_cast<int64>(Status.State)),
			Status.FailureReason.IsEmpty() ? TEXT("none") : *Status.FailureReason);
	}
	// families is the saved selection; a family a failed prepare stepped down is named here, so
	// an idle status cannot hide a commit below the selection (#3971).
	FString Fallbacks;
	for (const FMattekarRenditionFamilyStatus& Family : Status.Families)
	{
		if (Family.FallbackReason == TEXT("CandidatePrepareFailedDownwardFallback"))
		{
			Fallbacks += FString::Printf(TEXT("%s%s:%d"), Fallbacks.IsEmpty() ? TEXT("") : TEXT(","),
				*StaticEnum<EMattekarRenditionFamily>()->GetNameStringByValue(
					static_cast<int64>(Family.Family)),
				static_cast<int32>(Family.Effective));
		}
	}
	return FString::Printf(TEXT("AC_LOOK look=%s families=%s%s transition=%s"),
		*StaticEnum<EMattekarPresentationProfile>()->GetNameStringByValue(
			static_cast<int64>(Selection.DeriveProfile())),
		*Families, Fallbacks.IsEmpty() ? TEXT("") : *(TEXT(" fallback=") + Fallbacks),
		*Transition);
}

// Refusals log at Error so the editor's ExecConsole tool reports the call as failed.
static void RunLook(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	UMattekarSettingsSubsystem* Settings =
		GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
	UAcSettingsModel* Model = Settings ? Settings->GetSettingsModel() : nullptr;
	const UMattekarRenditionSubsystem* Rendition =
		GameInstance ? GameInstance->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
	if (!Model || !Rendition)
	{
		Output.Log(ELogVerbosity::Error, TEXT("AC_LOOK refused: no settings in this world (start PIE)"));
		return;
	}
	if (Arguments.Num() > 0)
	{
		FMattekarRenditionSelection Selection;
		if (Arguments.Num() != 1 || !ParseLook(Arguments[0], Selection))
		{
			Output.Log(ELogVerbosity::Error,
				TEXT("AC_LOOK refused: usage ac.Look [Classic|Restored|Remastered|<eight 0-2 digits, comma-separated>]"));
			return;
		}
		// ApplyDraft saves the whole draft; never commit someone's unsaved menu edits with it.
		if (Model->IsDirty() || Settings->IsDisplayConfirmationPending())
		{
			Output.Log(ELogVerbosity::Error,
				TEXT("AC_LOOK refused: settings have unsaved changes; apply or cancel them first"));
			return;
		}
		Model->EditDraft().Renditions = Selection;
		Model->RefreshDirty();
		const bool bApplied = Settings->ApplyDraft();
		// A refused transition still saves, with a non-transient "prior presentation remains" status.
		if (!bApplied || !Model->IsStatusTransient())
		{
			const FString Reason = Model->GetStatusText().ToString();
			if (!bApplied)
			{
				Model->RestoreDraft();
			}
			Output.Logf(ELogVerbosity::Error, TEXT("AC_LOOK refused: %s"), *Reason);
			return;
		}
	}
	Output.Log(DescribeLook(Model->GetCommitted().Renditions, *Rendition));
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GLookCommand(
	TEXT("ac.Look"),
	TEXT("Print or apply the presentation look (development builds; saves like Apply): ac.Look prints ")
	TEXT("AC_LOOK look=.. families=.. transition=idle|active|failed ..; ac.Look Classic|Restored|Remastered, or eight ")
	TEXT("comma-separated 0-2 digits in family order, applies one."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunLook));
#endif

bool UMattekarSettingsSubsystem::DetectRecommendedGraphics()
{
	bPreviewSuspended = false;
	if (SettingsModel == nullptr || bDisplayConfirmationPending)
	{
		return false;
	}
	if (SettingsModel->IsGameplayApplyPending())
	{
		SettingsModel->SetStatus(NSLOCTEXT("MattekarSettings", "WaitForGameplayOption",
			"Wait for the current character gameplay option to finish."));
		return false;
	}
	InitializeEngineModel();
	if (GetEngineSettings() == nullptr || !bEngineModelInitialized)
	{
		SettingsModel->SetStatus(NSLOCTEXT("MattekarSettings",
			"EngineVideoUnavailable", "Engine video settings are unavailable."));
		return false;
	}
	if (DetectBenchmarkFrame == 0)
	{
		DetectBenchmarkFrame = FMath::Max<uint64>(GFrameCounter, 1);
		SettingsModel->SetStatus(NSLOCTEXT("MattekarSettings", "BenchmarkMeasuring",
			"Measuring this PC. The game pauses for a few seconds..."));
	}
	return true;
}

void UMattekarSettingsSubsystem::RunDetectBenchmark()
{
	DetectBenchmarkFrame = 0;
	UMattekarGameUserSettings* EngineSettings = GetEngineSettings();
	// The page closed or a transaction started in the frames since the request: the
	// recommendation would land in a draft nobody is reviewing.
	if (SettingsModel == nullptr || EngineSettings == nullptr || !IsSettingsPageOpen() ||
		bDisplayConfirmationPending || SettingsModel->IsGameplayApplyPending())
	{
		return;
	}
	// The tier's resolution scale and the benchmark's threshold row both depend on whether
	// a vendor upscaler will run, so they need the definitive availability.
	GetUpscalerAvailability();
	const MattekarHardwareBenchmark::FResult Result = MattekarHardwareBenchmark::Run(
		SettingsModel->GetDraftEngine().Resolution,
		SettingsModel->DraftUsesVendorUpscaler());
	if (!Result.bValid)
	{
		SettingsModel->SetStatus(NSLOCTEXT("MattekarSettings", "BenchmarkUnavailable",
			"The hardware check could not measure this PC; settings are unchanged."));
		return;
	}
	SaveHardwareChecksLeft(0);
	StartupGpuCheck.Reset();
	SettingsModel->SetDraftOverallPreset(Result.RecommendedTier);
	SettingsModel->SetStatus(FText::Format(NSLOCTEXT("MattekarSettings",
		"BenchmarkRecommended", "Recommended for this PC: {0}. Apply to keep it."),
		AcSettingsWidgetPrivate::QualityText(Result.RecommendedTier)));
}

void UMattekarSettingsSubsystem::TickStartupBenchmark()
{
	const FMattekarQuietGpuCheck::EState State = StartupGpuCheck->Poll();
	// A result under the player's eyes, or under an open Settings page, waits for a moment when neither can show it.
	if (State == FMattekarQuietGpuCheck::EState::Running ||
		(State == FMattekarQuietGpuCheck::EState::Done && (!IsDraftSettled() || !IsWorldUnseen())))
	{
		return;
	}
	float GpuPerfIndex = StartupGpuCheck->GetGpuPerfIndex();
#if !UE_BUILD_SHIPPING
	// The engine benchmark's own way to pretend another card.
	if (const IConsoleVariable* Pretended = IConsoleManager::Get().FindConsoleVariable(TEXT("sg.Test.GPUPerfIndexOverride"));
		Pretended && Pretended->GetFloat() > 0.0f)
	{
		GpuPerfIndex = Pretended->GetFloat();
	}
#endif
	StartupGpuCheck.Reset();
	if (State != FMattekarQuietGpuCheck::EState::Done)
	{
		return;
	}
	GetUpscalerAvailability();
	// The draft equals the committed values here (it is settled), so it answers for both.
	const MattekarHardwareBenchmark::FResult Result = MattekarHardwareBenchmark::Judge(
		GpuPerfIndex, SettingsModel->GetCommittedEngine().Resolution, SettingsModel->DraftUsesVendorUpscaler());
	if (Result.bValid)
	{
		ApplyStartupBenchmark(Result.RecommendedTier);
	}
}

bool UMattekarSettingsSubsystem::IsWorldUnseen() const
{
	const UWorld* World = GetWorld();
	const UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (!Bridge)
	{
		return true;
	}
	const UAcTeleportGate* Gate = Bridge->GetTeleportGate();
	const UAcCharacterSceneDomain* Scene = Bridge->GetDomain<UAcCharacterSceneDomain>();
	return (Gate && Gate->HidesWorld()) || (!Bridge->WasLastFrameInWorld() && !(Scene && Scene->IsStageInView()));
}

void UMattekarSettingsSubsystem::ApplyStartupBenchmark(int32 RecommendedTier)
{
	const int32 ChecksLeft = MattekarHardwareBenchmark::ChecksLeftAfter(UMattekarPlayerSettings::Get()->GetHardwareChecksLeft(), RecommendedTier);
	const FText StartupStatus = SettingsModel->GetStatusText();
	SettingsModel->SetDraftOverallPreset(RecommendedTier);
	if (SettingsModel->IsDirty())
	{
		if (!ApplyDraft())
		{
			// ApplyDraft reported why (RestoreDraft keeps that unseen status); do not leave
			// an unsaved recommendation in the draft.
			SettingsModel->RestoreDraft();
			return;
		}
		UE_LOG(LogAcUi, Display, TEXT("Hardware benchmark: graphics set to tier %d"), RecommendedTier);
		// The player did not press Apply, so its "Settings saved." is not for them; a warning of its own stays.
		if (SettingsModel->IsStatusTransient())
		{
			SettingsModel->SetStatus(StartupStatus);
		}
	}
	SaveHardwareChecksLeft(ChecksLeft);
}

bool UMattekarSettingsSubsystem::IsDraftSettled() const
{
	return SettingsModel && !SettingsModel->IsDirty() && !bDisplayConfirmationPending
		&& !SettingsModel->IsGameplayApplyPending() && !IsSystemMenuOpen();
}

bool UMattekarSettingsSubsystem::AnswerBrightnessCalibration(bool bContinue, float BrightnessEV)
{
	if (!IsDraftSettled())
	{
		return false;
	}
	UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
	const bool bWasCalibrated = PlayerSettings->IsBrightnessCalibrated();
	if (!AcBrightnessCalibration::StageAnswer(*SettingsModel, *PlayerSettings, bContinue, BrightnessEV))
	{
		return false;
	}
	if (!ApplyDraft())
	{
		// Nothing was saved: leave the flag as it was so the calibration is offered again.
		PlayerSettings->SetBrightnessCalibrated(bWasCalibrated);
		SettingsModel->RestoreDraft();
		return false;
	}
	return true;
}

bool UMattekarSettingsSubsystem::AnswerKeybindPreset(AcKeybindPresetPrompt::EAnswer Answer)
{
	return AnswerKeybindPreset(Answer, FAcInputBindingSet());
}

bool UMattekarSettingsSubsystem::AnswerKeybindPreset(AcKeybindPresetPrompt::EAnswer Answer,
	const FAcInputBindingSet& Imported)
{
	if (!IsDraftSettled())
	{
		return false;
	}
	UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
	const bool bWasChosen = PlayerSettings->IsKeybindPresetChosen();
	const EAcInputPreset PreviousPreset = PlayerSettings->GetDefaultKeybindPreset();
	if (!AcKeybindPresetPrompt::StageAnswer(*SettingsModel, *PlayerSettings, Answer, Imported))
	{
		return false;
	}
	if (!ApplyDraft())
	{
		// Nothing was saved: leave the flag and the preset as they were so the prompt is offered again.
		PlayerSettings->SetKeybindPresetChosen(bWasChosen);
		PlayerSettings->SetDefaultKeybindPreset(PreviousPreset);
		SettingsModel->RestoreDraft();
		return false;
	}
	return true;
}

bool UMattekarSettingsSubsystem::AnswerUiStyle(bool bContinue, EAcUiStyle Style)
{
	if (!IsDraftSettled())
	{
		return false;
	}
	UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
	const bool bWasChosen = PlayerSettings->IsUiStyleChosen();
	PlayerSettings->SetUiStyleChosen(true);
	if (bContinue)
	{
		SettingsModel->EditDraft().UiStyle = Style;
		SettingsModel->RefreshDirty();
	}
	if (!ApplyDraft())
	{
		// Nothing was saved: leave the flag as it was so the picker is offered again.
		PlayerSettings->SetUiStyleChosen(bWasChosen);
		SettingsModel->RestoreDraft();
		return false;
	}
	return true;
}

// #8427: a preset's keys go into the built-in profile named for them, so Classic keys never sit under the Modern name. A
// profile the player saved keeps its name and takes the keys.
static void SelectBuiltInProfileFor(UAcSettingsModel& Model, EAcInputPreset Preset)
{
	if (Model.GetDraftBindingProfiles().IsActiveBuiltIn())
	{
		Model.SelectDraftBindingPreset(Preset);
	}
}

void UMattekarSettingsSubsystem::ResetDraftBindingsToPreset(EAcInputPreset Preset)
{
	if (SettingsModel == nullptr)
	{
		return;
	}
	SelectBuiltInProfileFor(*SettingsModel, Preset);
	SettingsModel->EditDraftBindings([Preset](FAcInputBindingSet& Bindings) { Bindings.ResetToPreset(Preset); });
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::ResetDraftGamepad()
{
	if (SettingsModel == nullptr)
	{
		return;
	}
	SettingsModel->EditDraftBindings([](FAcInputBindingSet& Bindings)
	{
		FAcInputBindingSet Defaults;
		Defaults.ResetToDefaults();
		for (FAcInputBindingEntry& Entry : Bindings.Entries)
		{
			if (Entry.Device == EAcInputBindingDevice::Gamepad)
			{
				const FAcInputChord* const Default = Defaults.Find(Entry.ActionId, Entry.Device, Entry.Slot);
				Entry.Chord = Default ? *Default : FAcInputChord();
			}
		}
	});
	SetDraftGamepad(FAcGamepadSettings());
}

bool UMattekarSettingsSubsystem::ImportKeymapIntoDraft(const FString& Path)
{
	if (SettingsModel == nullptr)
	{
		return false;
	}
	const FString FileName = FPaths::GetCleanFilename(Path);
	AcRetailKeymap::FKeymap Keymap;
	FString Error;
	if (!AcRetailKeymap::LoadFile(Path, Keymap, Error))
	{
		SettingsModel->SetStatus(FText::Format(NSLOCTEXT("MattekarSettings", "KeymapImportFailed",
			"{0} was not imported: {1}."), FText::FromString(FileName), FText::FromString(Error)));
		return false;
	}
	AcRetailKeymap::FImportResult Result;
	// An imported retail keymap is Classic's keys with the player's changes.
	SelectBuiltInProfileFor(*SettingsModel, EAcInputPreset::Classic);
	SettingsModel->EditDraftBindings([&Keymap, &Result](FAcInputBindingSet& Bindings)
	{
		AcRetailKeymap::Import(Keymap, Bindings, Result);
	});
	for (const AcRetailKeymap::FSkipped& Skipped : Result.Skipped)
	{
		UE_LOG(LogAcUi, Log, TEXT("Keymap import %s: skipped %s (reason %d)"), *FileName, *Skipped.Detail,
			static_cast<int32>(Skipped.Reason));
	}
	SettingsModel->RefreshDirty();
	SettingsModel->SetStatus(AcRetailKeymap::DescribeResult(Result, FileName));
	return true;
}

void UMattekarSettingsSubsystem::SetPreviewSuspended(bool bSuspended)
{
	if (bPreviewSuspended == bSuspended)
	{
		return;
	}
	bPreviewSuspended = bSuspended;
	if (!bPreviewSuspended)
	{
		ApplyPreviewValues();
	}
}

void UMattekarSettingsSubsystem::ApplyPreviewValues()
{
	if (SettingsModel == nullptr || bPreviewSuspended)
	{
		return;
	}
	const FMattekarLocalSettingsValues& Draft = SettingsModel->GetDraft();
	FMattekarLocalSettingsValues Preview = Draft;
	const FMattekarLocalSettingsValues& Committed = SettingsModel->GetCommitted();
	Preview.Renditions = Committed.Renditions;
	// ADR 0060: a modern switch takes effect on Apply.
	Preview.ModernSettings = Committed.ModernSettings;
	Preview.WeatherQuality = Committed.WeatherQuality;
	Preview.bSurfaceDetailEnabled = Committed.bSurfaceDetailEnabled;
	// ADR 0062: a season change takes effect on Apply, never per click.
	Preview.Season = Committed.Season;
	Preview.PreservedSeasonTokens = Committed.PreservedSeasonTokens;
	Preview.BiomeDressingQuality = Committed.BiomeDressingQuality;
	Preview.WaterQuality = Committed.WaterQuality;
	Preview.CharacterDetail = Committed.CharacterDetail;
	// Switching reconstructors resets temporal history and a frame generator re-creates its
	// resources; like the quality tiers, the upscaler, latency and frame-generation choices
	// wait for Apply rather than previewing per click.
	Preview.Upscaler = Committed.Upscaler;
	Preview.LowLatencyMode = Committed.LowLatencyMode;
	Preview.DlssFrameGeneration = Committed.DlssFrameGeneration;
	Preview.FsrFrameGeneration = Committed.FsrFrameGeneration;
	Preview.XessFrameGeneration = Committed.XessFrameGeneration;
	Preview.bHudLayoutLocked = Committed.bHudLayoutLocked;
	Preview.WorldTooltipAnchor = Committed.WorldTooltipAnchor;
	Preview.bItemTooltipComparison = Committed.bItemTooltipComparison;
	Preview.bExaminePreview = Committed.bExaminePreview;
	Preview.bColorItemsByCantrip = Committed.bColorItemsByCantrip;
	Preview.bRecklessnessOnMissile = Committed.bRecklessnessOnMissile;
	Preview.ExamineSpellDescriptions = Committed.ExamineSpellDescriptions;
	Preview.bDungeonMapRevealAll = Committed.bDungeonMapRevealAll;
	Preview.bRotateCompassWithCharacter = Committed.bRotateCompassWithCharacter;
	Preview.bEnableFindTarget = Committed.bEnableFindTarget;
	Preview.bCompassImpassableTerrain = Committed.bCompassImpassableTerrain;
	Preview.bCompassContourLines = Committed.bCompassContourLines;
	Preview.bLetScreenTurnOff = Committed.bLetScreenTurnOff;
	Preview.bWindowDocking = Committed.bWindowDocking;
	Preview.bOpenInventoryWhenLooting = Committed.bOpenInventoryWhenLooting;
	Preview.FloatingCombatText = Committed.FloatingCombatText;
	Preview.bFloatingCombatTextMisses = Committed.bFloatingCombatTextMisses;
	Preview.bFloatingCombatTextHideSelfEvades = Committed.bFloatingCombatTextHideSelfEvades;
	Preview.bFloatingCombatTextHideNoDamageTaken = Committed.bFloatingCombatTextHideNoDamageTaken;
	Preview.bFloatingCombatTextHideSelfResists = Committed.bFloatingCombatTextHideSelfResists;
	Preview.bFloatingCombatTextHideTargetEvades = Committed.bFloatingCombatTextHideTargetEvades;
	Preview.bFloatingCombatTextHideNoDamageDealt = Committed.bFloatingCombatTextHideNoDamageDealt;
	Preview.bFloatingCombatTextHideTargetResists = Committed.bFloatingCombatTextHideTargetResists;
	Preview.bNameplateHostiles = Committed.bNameplateHostiles;
	Preview.bNameplatePlayers = Committed.bNameplatePlayers;
	Preview.bNameplateNpcs = Committed.bNameplateNpcs;
	Preview.NameplateVisibility = Committed.NameplateVisibility;
	Preview.NameplateDistance = Committed.NameplateDistance;
	Preview.NameplateEstimatedEffects = Committed.NameplateEstimatedEffects;
	Preview.NameplateEffectIconSize = Committed.NameplateEffectIconSize;
	Preview.bLowHealthWarning = Committed.bLowHealthWarning;
	Preview.LowHealthWarningThreshold = Committed.LowHealthWarningThreshold;
	// #8415: the default camera distance takes effect on Apply (a camera still at its default moves then).
	Preview.DefaultCameraDistance = Committed.DefaultCameraDistance;
	TGuardValue<bool> ApplyingPreview(bApplyingPreview, true);
	ApplyValuesAndRuntime(Preview);
	// A preview changed back to the committed values leaves the runtime on them: nothing for Cancel to restore.
	bDraftPreviewApplied = !Preview.Equals(Committed);
}

void UMattekarSettingsSubsystem::ApplyValuesAndRuntime(
	const FMattekarLocalSettingsValues& Values)
{
	// Every apply but a preview's (which sets it again after this) puts committed or committing values on.
	bDraftPreviewApplied = false;
	UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
	// An apply ends any tooling override of contrast or Text Scale, and repaints from what was
	// actually on screen.
	AcUiPresentation::ApplyPlayerSettings([&Values, PlayerSettings]() { Values.ApplyTo(*PlayerSettings); });
	ApplyRuntimeValues();
}

void UMattekarSettingsSubsystem::ApplyBridgeRuntimeValues(UAcBridgeSubsystem& Bridge, const FAcSeasonSetting& CommittedSeason)
{
	const UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
	if (UAcWaterDomain* Water = Bridge.GetDomain<UAcWaterDomain>())
	{
		Water->SetWaterQuality(PlayerSettings->GetWaterQuality());
	}
	if (UAcSurfaceResponseDomain* Surface = Bridge.GetDomain<UAcSurfaceResponseDomain>())
	{
		Surface->SetSurfaceDetailEnabled(PlayerSettings->GetSurfaceDetailEnabled());
	}
	if (UAcCharacterLodDomain* CharacterLod = Bridge.GetDomain<UAcCharacterLodDomain>())
	{
		CharacterLod->SetCharacterDetail(PlayerSettings->GetCharacterDetail());
	}
	if (UAcSeasonDomain* Season = Bridge.GetDomain<UAcSeasonDomain>())
	{
		Season->SetSeasonSetting(CommittedSeason);
	}
}

void UMattekarSettingsSubsystem::ApplyRuntimeValues()
{
	UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
	// Biome demand is transaction-owned. Applying committed values for preview cancel,
	// bootstrap, or world rebinding must not publish a new rendition status without a
	// matching RequestTransition; CommitDraftValues stages demand immediately before
	// that request and restores the prior demand when the request is rejected.
	// UI Scale must move the game's UMG, so it goes through the UMG DPI lever, not the
	// Slate application scale. Every Mattekar surface is AddToViewport, so it sits under
	// SGameLayerManager's SDPIScaler, and that manager divides FSlateApplication's
	// application scale straight back out of the game UI (FinalUIScale = GameUIScale /
	// CachedGeometry.Scale) to avoid double-counting platform DPI -- so SetApplicationScale
	// cannot grow the UI and in fact left it slightly smaller at 150% (issue #429).
	// UUserInterfaceSettings::ApplicationScale is folded into GameUIScale via
	// GetDPIScaleBasedOnSize (Scale * ApplicationScale) and is not divided out, so it scales
	// the whole game UI monotonically. The layer manager re-reads it every layout and
	// self-invalidates, so no explicit refresh is needed here.
	GetMutableDefault<UUserInterfaceSettings>()->ApplicationScale =
		PlayerSettings->GetUiScale();
	if (UMattekarCursorSubsystem* Cursor = GetGameInstance() != nullptr
		? GetGameInstance()->GetSubsystem<UMattekarCursorSubsystem>() : nullptr)
	{
		Cursor->SetAccessibilityScalePercent(
			PlayerSettings->GetCursorSizePercent());
	}
	if (UWorld* World = GetWorld())
	{
		if (UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>())
		{
			// The committed choice, never the draft being saved: Apply pushes the draft before the save and rolls it
			// back if the save fails, and a season must not start easing toward a choice that was never saved.
			ApplyBridgeRuntimeValues(*Bridge,
				SettingsModel ? SettingsModel->GetCommitted().Season : PlayerSettings->GetSeasonSetting());
		}
	}
	FAcScreenSleep::ApplyToProcess(PlayerSettings->GetLetScreenTurnOff());
	ReapplyGraphicsPolicies();
	if (!EnsureAudioRouting())
	{
		ApplyAudioMixValues();
	}
	UAcBridgeInput* Input = nullptr;
	if (UWorld* World = GetWorld())
	{
		if (UAcBridgeSubsystem* Bridge = World->GetSubsystem<UAcBridgeSubsystem>())
		{
			Input = Bridge->GetInputSource();
		}
	}
	ApplyInputRuntimeValues(Input);
}

void UMattekarSettingsSubsystem::ReapplyGraphicsPolicies()
{
	ApplyUpscalerPolicy();
	// Dungeon MegaLights and the runtime ray tracing it needs follow the applied shadow quality
	// (#3816). The engine values are applied before this runs, so this is the quality in effect.
	if (const UMattekarGameUserSettings* EngineSettings = GetEngineSettings(); EngineSettings && GIsRHIInitialized)
	{
		const int32 ShadowQuality = EngineSettings->GetShadowQuality();
		AcMegaLightsPolicy::Apply(AcMegaLightsPolicy::ShouldUse(ShadowQuality, AcMegaLightsPolicy::Query()));
		AcMegaLightsPolicy::ApplyDungeonLocalShadows(AcMegaLightsPolicy::ShouldUseHardDungeonLocalShadows(
			ShadowQuality, UAcLightingController::IsPlayerInDungeon(), AcMegaLightsPolicy::IsActive()));
	}
}

void UMattekarSettingsSubsystem::ApplyUpscalerPolicy()
{
	// ADR 0042 stage 2. The availability query costs a few reflection calls and answers the
	// same thing for the life of the process (plugins and GPU do not change), so it runs
	// once; the model learns the facts it needs to resolve Auto and pick tier fractions.
	// Stage 3, found live in a -game client: the game instance (and this subsystem's first
	// apply) initialises BEFORE the vendor plugins finish theirs -- NGX and Streamline set up
	// in PostEngineInit, and the DLSS library warns when asked earlier. A query taken then
	// reports DLSS, Reflex and DLSS-FG absent, which resolved Auto to FSR for the few seconds
	// until the real answer switched it to DLSS (#1642). So until the engine loop has finished
	// initialising the policy neither queries nor applies: the DefaultEngine.ini start-up pins
	// keep both vendor upscalers and FSR interpolation off, so the session runs TSR until the
	// one definitive pass from OnFEngineLoopInitComplete. (PIE never waits: the editor process
	// is long past init when a play session starts.)
	if (!bUpscalerAvailabilityQueried)
	{
		if (!GIsRunning)
		{
			if (!EngineInitHandle.IsValid())
			{
				EngineInitHandle = FCoreDelegates::OnFEngineLoopInitComplete.AddUObject(
					this, &UMattekarSettingsSubsystem::HandleEngineLoopInitComplete);
			}
			return;
		}
		UpscalerAvailability = AcUpscalerPolicy::Query();
		bUpscalerAvailabilityQueried = true;
		if (SettingsModel != nullptr)
		{
			SettingsModel->SetUpscalerSupport(UpscalerAvailability.bDlssSupported, UpscalerAvailability.bFsrSupported,
				UpscalerAvailability.bXessSupported, UpscalerAvailability.bXessPreferredByAuto);
		}
	}
	const UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
	AcUpscalerPolicy::FRequest Request;
	Request.Upscaler = PlayerSettings->GetUpscaler();
	Request.LowLatency = PlayerSettings->GetLowLatencyMode();
	Request.DlssFrameGeneration = PlayerSettings->GetDlssFrameGeneration();
	Request.FsrFrameGeneration = PlayerSettings->GetFsrFrameGeneration();
	Request.XessFrameGeneration = PlayerSettings->GetXessFrameGeneration();
	Request.ScreenPercentage = MattekarResolutionScale::Default;
	if (const UMattekarGameUserSettings* EngineSettings = GetEngineSettings())
	{
		float Normalized = 0.0f;
		float Min = MattekarResolutionScale::Min;
		float Max = MattekarResolutionScale::Max;
		EngineSettings->GetResolutionScaleInformationEx(
			Normalized, Request.ScreenPercentage, Min, Max);
		Request.ScreenPercentage =
			MattekarResolutionScale::Normalize(Request.ScreenPercentage, Min, Max);
		// The engine setting is the player's VSync intent; the policy holds the cvar off while
		// DLSS-FG cannot present with it and hands it back afterwards. The stored setting is
		// never modified, so the row comes back on its own once frame generation stops.
		Request.bVSync = EngineSettings->IsVSyncEnabled();
	}
	EffectivePolicy = AcUpscalerPolicy::Apply(Request, UpscalerAvailability);
}

void UMattekarSettingsSubsystem::HandleEngineLoopInitComplete()
{
	if (EngineInitHandle.IsValid())
	{
		FCoreDelegates::OnFEngineLoopInitComplete.Remove(EngineInitHandle);
		EngineInitHandle.Reset();
	}
	// GIsRunning is true now, so this pass takes the query the session keeps.
	ApplyUpscalerPolicy();
	if (StartupGpuCheck)
	{
		// The last moment nobody sees. A card that has not answered yet is a slow one, and the first frame would wait
		// behind a second sample.
		StartupGpuCheck->Poll();
		FlushRenderingCommands();
		if (StartupGpuCheck->Poll() == FMattekarQuietGpuCheck::EState::Done && MattekarHardwareBenchmark::NeedsSecondSample(
			StartupGpuCheck->GetGpuPerfIndex(), SettingsModel->GetCommittedEngine().Resolution, SettingsModel->DraftUsesVendorUpscaler()))
		{
			StartupGpuCheck->Sample();
			StartupGpuCheck->Poll();
		}
	}
}

AcUpscalerPolicy::FResolved UMattekarSettingsSubsystem::ResolveDraft(
	const FMattekarLocalSettingsValues& Local, const FMattekarEngineSettingsValues& Engine)
{
	AcUpscalerPolicy::FRequest Request;
	Request.Upscaler = Local.Upscaler;
	Request.LowLatency = Local.LowLatencyMode;
	Request.DlssFrameGeneration = Local.DlssFrameGeneration;
	Request.FsrFrameGeneration = Local.FsrFrameGeneration;
	Request.XessFrameGeneration = Local.XessFrameGeneration;
	Request.ScreenPercentage = Engine.ResolutionScale;
	Request.bVSync = Engine.bVSync;
	return AcUpscalerPolicy::ResolveRequest(Request, GetUpscalerAvailability());
}

const AcUpscalerPolicy::FAvailability& UMattekarSettingsSubsystem::GetUpscalerAvailability()
{
	if (!bUpscalerAvailabilityQueried)
	{
		ApplyUpscalerPolicy();
	}
	return UpscalerAvailability;
}

EAcUpscaler UMattekarSettingsSubsystem::ResolveUpscaler(EAcUpscaler Requested)
{
	return AcUpscalerPolicy::Resolve(Requested, GetUpscalerAvailability());
}

void UMattekarSettingsSubsystem::ApplyInputRuntimeValues(UAcBridgeInput* Input)
{
	// A preview never changes the bindings, and checking the committed set against the input's took 32 ms in the
	// editor: once per mouse move, a slider's drag stacked those up until the editor locked up. An input source
	// first seen during a preview has had no bindings yet, and nothing else would give it them.
	const bool bBindingsCurrent = bApplyingPreview && AppliedInputSource.Get() == Input;
	AppliedInputSource = Input;
	if (Input == nullptr)
	{
		return;
	}
	UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
	Input->SetLookSettings(
		PlayerSettings->GetLookHorizontalSensitivity(),
		PlayerSettings->GetLookVerticalSensitivity(),
		PlayerSettings->GetInvertVerticalLook());
	Input->SetGamepadSettings(PlayerSettings->GetGamepad());
	Input->SetDefaultFollowDistanceCm(PlayerSettings->GetDefaultCameraDistance() * 100.0f);
	if (SettingsModel != nullptr && !bBindingsCurrent)
	{
		Input->ApplyCommittedBindings(SettingsModel->GetCommittedBindings());
	}
}

void UMattekarSettingsSubsystem::ReconcileWorldBindings()
{
	UWorld* CurrentWorld = GetWorld();
	if (ObservedWorld.Get() != CurrentWorld)
	{
		if (SettingsWidget != nullptr)
		{
			CloseSystemMenu();
		}
		ObservedWorld = CurrentWorld;
	}
	else if (SettingsWidget != nullptr && !IsShellBoundToCurrentWorld())
	{
		CloseSystemMenu();
	}
	EnsureAudioRouting();
	UAcBridgeInput* CurrentInput = nullptr;
	if (CurrentWorld != nullptr)
	{
		if (UAcBridgeSubsystem* Bridge =
			CurrentWorld->GetSubsystem<UAcBridgeSubsystem>())
		{
			CurrentInput = Bridge->GetInputSource();
		}
	}
	if (AppliedInputSource.Get() != CurrentInput)
	{
		ApplyInputRuntimeValues(CurrentInput);
	}
	ReconcileShellInputOwnership(CurrentWorld);
}
