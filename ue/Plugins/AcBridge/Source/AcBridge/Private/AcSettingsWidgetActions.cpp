#include "AcSettingsWidget.h"

#include "AcBridgeSubsystem.h"
#include "AcEditHudDomain.h"
#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "Engine/World.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiSlider.h"
#include "Kit/AcUiStepper.h"
#include "MattekarFeedbackSubsystem.h"
#include "MattekarSettingsSubsystem.h"
#include "AcBridgeLog.h"
#include "Engine/GameInstance.h"

/**
 * A drag lands on the row's own step, as its -/+ buttons do. The rows' MouseUsesStep is not enough: it moves in steps
 * from the current value, so a value saved off the step (by a drag before it) would never reach one without this.
 */
static float SnapToSliderStep(const UAcUiSlider* Slider, float Value)
{
	const float Step = Slider ? Slider->GetStepSize() : 0.0f;
	if (Step <= 0.0f)
	{
		return Value;
	}
	return FMath::Clamp(FMath::RoundToFloat(Value / Step) * Step, Slider->GetMinValue(), Slider->GetMaxValue());
}

// The Frame Rate Limit slider (#9358): Match display at its start, the numbers, then Unlimited one button step past
// the highest number.
float UAcSettingsWidget::FrameRateLimitToSlider(float Limit)
{
	return Limit == MattekarFrameRate::MatchDisplay ? 0.0f : Limit <= 0.0f ? FrameRateSliderUnlimited : Limit;
}

float UAcSettingsWidget::SliderToFrameRateLimit(float Position)
{
	if (Position <= 0.0f)
	{
		return MattekarFrameRate::MatchDisplay;
	}
	return Position > 0.5f * (MattekarFrameRate::Max + FrameRateSliderUnlimited)
		? 0.0f : MattekarFrameRate::Normalize(Position);
}

FText UAcSettingsWidget::GetDraftFrameRateLimitText() const
{
	if (!SettingsSubsystem || !SettingsSubsystem->GetSettingsModel())
	{
		return FText::GetEmpty();
	}
	const float Limit = SettingsSubsystem->GetSettingsModel()->GetDraftEngine().FrameRateLimit;
	FNumberFormattingOptions WholeNumber;
	WholeNumber.MaximumFractionalDigits = 0;
	if (Limit == MattekarFrameRate::MatchDisplay)
	{
		return FText::Format(NSLOCTEXT("MattekarSettings", "FrameRateMatchDisplay", "Match display ({0})"),
			FText::AsNumber(SettingsSubsystem->GetMatchDisplayFrameRate(), &WholeNumber));
	}
	return Limit <= 0.0f
		? NSLOCTEXT("MattekarSettings", "FrameRateUnlimited", "Unlimited")
		: FText::Format(NSLOCTEXT("MattekarSettings", "FrameRateValue", "{0} FPS"), FText::AsNumber(Limit, &WholeNumber));
}

void UAcSettingsWidget::StepFrameRateLimit(float Delta)
{
	if (SettingsSubsystem)
	{
		SettingsSubsystem->SetDraftFrameRateLimit(SliderToFrameRateLimit(
			FrameRateLimitToSlider(SettingsSubsystem->GetSettingsModel()->GetDraftEngine().FrameRateLimit) + Delta));
	}
}

void UAcSettingsWidget::HandleResume() { if (SettingsSubsystem) { SettingsSubsystem->CloseSystemMenu(); } }
void UAcSettingsWidget::HandleEditHud()
{
	// ADR 0046 P5-1 (#2304 Q1(a)): Edit HUD is non-modal over the world, so the menu closes first (Edit HUD
	// is not entered while it is open).
	UAcBridgeSubsystem* Bridge = GetWorld() != nullptr ? GetWorld()->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcEditHudDomain* EditHud = Bridge != nullptr ? Bridge->GetDomain<UAcEditHudDomain>() : nullptr;
	if (SettingsSubsystem)
	{
		SettingsSubsystem->CloseSystemMenu();
	}
	if (EditHud)
	{
		EditHud->Begin();
	}
}
void UAcSettingsWidget::HandleOpenFeedback()
{
	// #7423: the menu closes first, so the screenshot the window takes shows the game, not the menu.
	UWorld* World = GetWorld();
	UGameInstance* GameInstance = GetGameInstance();
	UMattekarFeedbackSubsystem* Feedback = GameInstance ? GameInstance->GetSubsystem<UMattekarFeedbackSubsystem>() : nullptr;
	if (SettingsSubsystem)
	{
		SettingsSubsystem->CloseSystemMenu();
	}
	FText WhyNot;
	if (World && Feedback && !Feedback->OpenWindow(*World, EAcFeedbackKind::Feedback, FString(), WhyNot))
	{
		UE_LOG(LogAcUi, Log, TEXT("Feedback: the window did not open: %s"), *WhyNot.ToString());
	}
}
void UAcSettingsWidget::HandleOpenSettings() { if (SettingsSubsystem) { SettingsSubsystem->OpenSettings(NAME_None, NAME_None, false); } }
void UAcSettingsWidget::HandleReturnToCharacterSelect() { if (SettingsSubsystem) { SettingsSubsystem->RequestReturnToCharacterSelect(); } }
void UAcSettingsWidget::HandleQuitDesktop() { if (SettingsSubsystem) { SettingsSubsystem->RequestQuitDesktop(); } }
void UAcSettingsWidget::HandleRetryQuitDesktop() { if (SettingsSubsystem) { SettingsSubsystem->RetryQuitDesktop(); } }
void UAcSettingsWidget::HandleResumeAfterQuitFailure() { if (SettingsSubsystem) { SettingsSubsystem->ResumeAfterQuitFailure(); } }
void UAcSettingsWidget::HandleExitAnyway() { if (SettingsSubsystem) { SettingsSubsystem->ExitAnyway(); } }
void UAcSettingsWidget::HandleCategoryPresentation() { SetCategory(TEXT("Presentation")); }
void UAcSettingsWidget::HandleCategoryInterface() { SetCategory(TEXT("Interface")); }
void UAcSettingsWidget::HandleCategoryGraphics() { SetCategory(TEXT("Graphics")); }
void UAcSettingsWidget::HandleCategoryControls() { SetCategory(TEXT("Controls")); }
void UAcSettingsWidget::HandleCategoryGamepad() { SetCategory(TEXT("Gamepad")); }
void UAcSettingsWidget::HandleCategoryAccessibility() { SetCategory(TEXT("Accessibility")); }
void UAcSettingsWidget::HandleCategoryAudio() { SetCategory(TEXT("Audio")); }
void UAcSettingsWidget::HandleCategoryGameplay() { SetCategory(TEXT("Gameplay")); }
void UAcSettingsWidget::HandleApply() { if (SettingsSubsystem) { SettingsSubsystem->ApplyDraft(); } }
// During a search too, Cancel drops the changes and leaves; only Escape clears the search first.
void UAcSettingsWidget::HandleCancel() { StepBack(false); }
void UAcSettingsWidget::HandleDefaults() { if (SettingsSubsystem) { SettingsSubsystem->ResetDraftToDefaults(); } }
void UAcSettingsWidget::HandleDetectRecommendedGraphics() { if (SettingsSubsystem) { SettingsSubsystem->DetectRecommendedGraphics(); } }
void UAcSettingsWidget::HandleResetBindingsModern()
{
	if (SettingsSubsystem) { SettingsSubsystem->ResetDraftBindingsToPreset(EAcInputPreset::Modern); }
}
void UAcSettingsWidget::HandleResetBindingsClassic()
{
	if (SettingsSubsystem) { SettingsSubsystem->ResetDraftBindingsToPreset(EAcInputPreset::Classic); }
}

void UAcSettingsWidget::HandleScaleDragBegin() { Presentation.bChangedMarkersSuppressed = true; if (SettingsSubsystem) { SettingsSubsystem->SetPreviewSuspended(true); } }
void UAcSettingsWidget::HandleScaleDragEnd() { Presentation.bChangedMarkersSuppressed = false; if (SettingsSubsystem) { SettingsSubsystem->SetPreviewSuspended(false); } }
void UAcSettingsWidget::HandleUiScaleChanged(float Value) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftUiScale(SnapToSliderStep(UiScaleSlider, Value)); } }
void UAcSettingsWidget::HandleTextScaleChanged(float Value) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftTextScale(SnapToSliderStep(TextScaleSlider, Value)); } }
void UAcSettingsWidget::HandleEffectsVolumeChanged(float Value) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftMattekarEffectsVolume(SnapToSliderStep(EffectsVolumeSlider, Value)); } }
void UAcSettingsWidget::HandleWorldVolumeChanged(float Value) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftWorldVolume(SnapToSliderStep(WorldVolumeSlider, Value)); } }
void UAcSettingsWidget::HandleAmbienceVolumeChanged(float Value) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftAmbienceVolume(SnapToSliderStep(AmbienceVolumeSlider, Value)); } }
void UAcSettingsWidget::HandleWeatherVolumeChanged(float Value) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftWeatherVolume(SnapToSliderStep(WeatherVolumeSlider, Value)); } }
void UAcSettingsWidget::HandleInterfaceVolumeChanged(float Value) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftInterfaceVolume(SnapToSliderStep(InterfaceVolumeSlider, Value)); } }
void UAcSettingsWidget::HandleMusicVolumeChanged(float Value) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftMusicVolume(SnapToSliderStep(MusicVolumeSlider, Value)); } }
void UAcSettingsWidget::HandleFloatingCombatTextMissesChanged(bool bChecked) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftFloatingCombatTextMisses(bChecked); } }
void UAcSettingsWidget::HandleReduceFlashesChanged(bool bChecked) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftReduceLightningFlashes(bChecked); } }
void UAcSettingsWidget::HandleReduceEnvironmentalMotionChanged(bool bChecked) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftReduceEnvironmentalMotion(bChecked); } }
void UAcSettingsWidget::HandleHighContrastChanged(bool bChecked) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftHighContrastUi(bChecked); } }
void UAcSettingsWidget::HandleHeadphones3DChanged(bool bChecked) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftHeadphones3D(bChecked); } }
void UAcSettingsWidget::HandleNormalizeEffectsChanged(bool bChecked) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftNormalizeEffects(bChecked); } }
void UAcSettingsWidget::HandleMonoDownmixChanged(bool bChecked) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftMonoDownmix(bChecked); } }
void UAcSettingsWidget::HandleReducedDynamicsChanged(bool bChecked) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftReducedDynamics(bChecked); } }
void UAcSettingsWidget::HandleHighlightSlopesChanged(bool bChecked) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftHighlightUnclimbableSlopes(bChecked); } }
void UAcSettingsWidget::HandleHighlightWaterChanged(bool bChecked) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftHighlightImpassableWater(bChecked); } }
void UAcSettingsWidget::HandleTerrainHighlightDistanceChanged(float Value)
{
	if (!Shell.bRefreshing && SettingsSubsystem)
	{
		SettingsSubsystem->SetDraftTerrainHighlightDistance(Value);
	}
}

void UAcSettingsWidget::HandleVSyncChanged(bool bChecked) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftVSync(bChecked); } }
void UAcSettingsWidget::HandleSurfaceDetailChanged(bool bChecked) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftSurfaceDetailEnabled(bChecked); } }
void UAcSettingsWidget::HandleAutoExposureChanged(bool bChecked) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftAutoExposureEnabled(bChecked); } }
void UAcSettingsWidget::HandleDepthOfFieldChanged(bool bChecked) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftDepthOfFieldEnabled(bChecked); } }
void UAcSettingsWidget::HandleFrameRateMouseCaptureBegin() { bFrameRateMouseCaptured = true; }
void UAcSettingsWidget::HandleFrameRateMouseCaptureEnd() { bFrameRateMouseCaptured = false; }

void UAcSettingsWidget::HandleFrameRateChanged(float Value)
{
	if (Shell.bRefreshing || !SettingsSubsystem || !SettingsSubsystem->GetSettingsModel())
	{
		return;
	}
	const float Snapped = SnapToSliderStep(FrameRateSlider, Value);
	const float StepSize = FrameRateSlider ? FrameRateSlider->GetStepSize() : 0.0f;
	const TSharedPtr<SWidget> SliderWidget = FrameRateSlider ? FrameRateSlider->GetCachedWidget() : nullptr;
	const bool bMouseDragging = bFrameRateMouseCaptured || (SliderWidget.IsValid() && SliderWidget->HasMouseCapture());
	float Limit = SliderToFrameRateLimit(Snapped);
	// Keyboard and gamepad navigation step the slider by 1 FPS, which otherwise lands in the 0..10 or 240..250 gaps
	// and snaps back (#9379). Cross those two gaps on a single non-drag step while leaving drags and saved values as-is.
	if (!bMouseDragging && StepSize > 0.0f)
	{
		const float CurrentPosition = FrameRateLimitToSlider(
			SettingsSubsystem->GetSettingsModel()->GetDraftEngine().FrameRateLimit);
		if (FMath::IsNearlyEqual(CurrentPosition, MattekarFrameRate::Min, 0.01f) &&
			FMath::IsNearlyEqual(Snapped, CurrentPosition - StepSize, 0.01f))
		{
			Limit = MattekarFrameRate::MatchDisplay;
		}
		else if (FMath::IsNearlyEqual(CurrentPosition, 0.0f, 0.01f) &&
			FMath::IsNearlyEqual(Snapped, CurrentPosition + StepSize, 0.01f))
		{
			Limit = MattekarFrameRate::Min;
		}
		else if (FMath::IsNearlyEqual(CurrentPosition, MattekarFrameRate::Max, 0.01f) &&
			FMath::IsNearlyEqual(Snapped, CurrentPosition + StepSize, 0.01f))
		{
			Limit = 0.0f;
		}
		else if (FMath::IsNearlyEqual(CurrentPosition, FrameRateSliderUnlimited, 0.01f) &&
			FMath::IsNearlyEqual(Snapped, CurrentPosition - StepSize, 0.01f))
		{
			Limit = MattekarFrameRate::Max;
		}
	}
	SettingsSubsystem->SetDraftFrameRateLimit(Limit);
}
void UAcSettingsWidget::HandleBackgroundFrameRateChanged(float Value) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftBackgroundFrameRateLimit(SnapToSliderStep(BackgroundFrameRateSlider, Value)); } }
void UAcSettingsWidget::HandleResolutionScaleChanged(float Value) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftResolutionScale(SnapToSliderStep(ResolutionScaleSlider, Value)); } }
void UAcSettingsWidget::HandleBrightnessChanged(float Value) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftBrightnessEV(SnapToSliderStep(BrightnessSlider, Value)); } }
void UAcSettingsWidget::HandleLookHorizontalChanged(float Value) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftLookHorizontalSensitivity(SnapToSliderStep(LookHorizontalSlider, Value)); } }
void UAcSettingsWidget::HandleLookVerticalChanged(float Value) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftLookVerticalSensitivity(SnapToSliderStep(LookVerticalSlider, Value)); } }
void UAcSettingsWidget::HandleInvertVerticalChanged(bool bChecked) { if (!Shell.bRefreshing && SettingsSubsystem) { SettingsSubsystem->SetDraftInvertVerticalLook(bChecked); } }
void UAcSettingsWidget::HandleGameplayOptionChanged(bool)
{
	if (Shell.bRefreshing || SettingsSubsystem == nullptr ||
		SettingsSubsystem->GetSettingsModel() == nullptr)
	{
		return;
	}
	UAcSettingsModel* Model = SettingsSubsystem->GetSettingsModel();
	for (const TPair<FName, TObjectPtr<UAcUiCheckBox>>& Entry : GameplayCheckBoxes)
	{
		bool bDraft = false;
		if (Entry.Value != nullptr &&
			Model->GetGameplayDraftValue(Entry.Key, bDraft) &&
			Entry.Value->IsChecked() != bDraft)
		{
			if (!SettingsSubsystem->SetDraftGameplayOption(
				Entry.Key, Entry.Value->IsChecked()))
			{
				RefreshFromModel();
			}
			break;
		}
	}
}
void UAcSettingsWidget::HandleReplaceBinding()
{
	if (SettingsSubsystem != nullptr && BindingCapture.PendingConflictChord.IsValid() &&
		SettingsSubsystem->ReplaceDraftBinding(BindingCapture.ActionId, BindingCapture.Device,
			BindingCapture.Slot, BindingCapture.PendingConflictChord))
	{
		const FName ChangedActionId = BindingCapture.ActionId;
		const EAcInputBindingDevice ChangedDevice = BindingCapture.Device;
		const EAcInputBindingSlot ChangedSlot = BindingCapture.Slot;
		CancelBindingCapture(NSLOCTEXT("MattekarSettings", "BindingConflictReplaced",
			"Conflicting binding replaced. Apply to commit."));
		ShowBindingChange();
		FocusBindingButton(ChangedActionId, ChangedDevice, ChangedSlot);
	}
}
void UAcSettingsWidget::HandleCancelBindingConflict()
{
	const bool bGamepad = IsGamepadCapture();
	const FName ActionId = BindingCapture.ActionId;
	const EAcInputBindingSlot BindingSlot = BindingCapture.Slot;
	CancelBindingCapture(NSLOCTEXT("MattekarSettings", "BindingConflictCancelled",
		"Binding conflict cancelled; bindings unchanged."));
	if (bGamepad)
	{
		FocusBindingButton(ActionId, EAcInputBindingDevice::Gamepad, BindingSlot);
	}
}
void UAcSettingsWidget::HandleKeepDisplayChanges() { if (SettingsSubsystem) { SettingsSubsystem->ConfirmDisplayChanges(); } }
void UAcSettingsWidget::HandleRevertDisplayChanges() { if (SettingsSubsystem) { SettingsSubsystem->RevertDisplayChanges(); } }
void UAcSettingsWidget::HandleUiScaleDown() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftUiScale(SettingsSubsystem->GetSettingsModel()->GetDraft().UiScale - 0.05f); } }
void UAcSettingsWidget::HandleUiScaleUp() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftUiScale(SettingsSubsystem->GetSettingsModel()->GetDraft().UiScale + 0.05f); } }
void UAcSettingsWidget::HandleTextScaleDown() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftTextScale(SettingsSubsystem->GetSettingsModel()->GetDraft().TextScale - 0.05f); } }
void UAcSettingsWidget::HandleTextScaleUp() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftTextScale(SettingsSubsystem->GetSettingsModel()->GetDraft().TextScale + 0.05f); } }
void UAcSettingsWidget::HandleTerrainHighlightDistanceDown()
{
	if (SettingsSubsystem)
	{
		const float Distance = SettingsSubsystem->GetSettingsModel()->GetDraft().TerrainHighlightDistance;
		SettingsSubsystem->SetDraftTerrainHighlightDistance(Distance - UMattekarPlayerSettings::TerrainHighlightDistanceStep);
	}
}

void UAcSettingsWidget::HandleTerrainHighlightDistanceUp()
{
	if (SettingsSubsystem)
	{
		const float Distance = SettingsSubsystem->GetSettingsModel()->GetDraft().TerrainHighlightDistance;
		SettingsSubsystem->SetDraftTerrainHighlightDistance(Distance + UMattekarPlayerSettings::TerrainHighlightDistanceStep);
	}
}

void UAcSettingsWidget::HandleEffectsVolumeDown() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftMattekarEffectsVolume(SettingsSubsystem->GetSettingsModel()->GetDraft().MattekarEffectsVolume - 0.01f); } }
void UAcSettingsWidget::HandleEffectsVolumeUp() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftMattekarEffectsVolume(SettingsSubsystem->GetSettingsModel()->GetDraft().MattekarEffectsVolume + 0.01f); } }
void UAcSettingsWidget::HandleWorldVolumeDown() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftWorldVolume(SettingsSubsystem->GetSettingsModel()->GetDraft().WorldVolume - 0.01f); } }
void UAcSettingsWidget::HandleWorldVolumeUp() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftWorldVolume(SettingsSubsystem->GetSettingsModel()->GetDraft().WorldVolume + 0.01f); } }
void UAcSettingsWidget::HandleAmbienceVolumeDown() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftAmbienceVolume(SettingsSubsystem->GetSettingsModel()->GetDraft().AmbienceVolume - 0.01f); } }
void UAcSettingsWidget::HandleAmbienceVolumeUp() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftAmbienceVolume(SettingsSubsystem->GetSettingsModel()->GetDraft().AmbienceVolume + 0.01f); } }
void UAcSettingsWidget::HandleWeatherVolumeDown() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftWeatherVolume(SettingsSubsystem->GetSettingsModel()->GetDraft().WeatherVolume - 0.01f); } }
void UAcSettingsWidget::HandleWeatherVolumeUp() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftWeatherVolume(SettingsSubsystem->GetSettingsModel()->GetDraft().WeatherVolume + 0.01f); } }
void UAcSettingsWidget::HandleInterfaceVolumeDown() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftInterfaceVolume(SettingsSubsystem->GetSettingsModel()->GetDraft().InterfaceVolume - 0.01f); } }
void UAcSettingsWidget::HandleInterfaceVolumeUp() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftInterfaceVolume(SettingsSubsystem->GetSettingsModel()->GetDraft().InterfaceVolume + 0.01f); } }
void UAcSettingsWidget::HandleMusicVolumeDown() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftMusicVolume(SettingsSubsystem->GetSettingsModel()->GetDraft().MusicVolume - 0.01f); } }
void UAcSettingsWidget::HandleMusicVolumeUp() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftMusicVolume(SettingsSubsystem->GetSettingsModel()->GetDraft().MusicVolume + 0.01f); } }
void UAcSettingsWidget::HandleFrameRateDown() { StepFrameRateLimit(-10.0f); }
void UAcSettingsWidget::HandleFrameRateUp() { StepFrameRateLimit(10.0f); }
void UAcSettingsWidget::HandleBackgroundFrameRateDown() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftBackgroundFrameRateLimit(SettingsSubsystem->GetSettingsModel()->GetDraftEngine().BackgroundFrameRateLimit - 10.0f); } }
void UAcSettingsWidget::HandleBackgroundFrameRateUp() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftBackgroundFrameRateLimit(SettingsSubsystem->GetSettingsModel()->GetDraftEngine().BackgroundFrameRateLimit + 10.0f); } }
void UAcSettingsWidget::HandleResolutionScaleDown() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftResolutionScale(SettingsSubsystem->GetSettingsModel()->GetDraftEngine().ResolutionScale - 1.0f); } }
void UAcSettingsWidget::HandleResolutionScaleUp() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftResolutionScale(SettingsSubsystem->GetSettingsModel()->GetDraftEngine().ResolutionScale + 1.0f); } }
void UAcSettingsWidget::HandleBrightnessDown() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftBrightnessEV(SettingsSubsystem->GetSettingsModel()->GetDraft().BrightnessEV - 0.05f); } }
void UAcSettingsWidget::HandleBrightnessUp() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftBrightnessEV(SettingsSubsystem->GetSettingsModel()->GetDraft().BrightnessEV + 0.05f); } }
void UAcSettingsWidget::HandleLookHorizontalDown() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftLookHorizontalSensitivity(SettingsSubsystem->GetSettingsModel()->GetDraft().LookHorizontalSensitivity - 0.01f); } }
void UAcSettingsWidget::HandleLookHorizontalUp() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftLookHorizontalSensitivity(SettingsSubsystem->GetSettingsModel()->GetDraft().LookHorizontalSensitivity + 0.01f); } }
void UAcSettingsWidget::HandleLookVerticalDown() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftLookVerticalSensitivity(SettingsSubsystem->GetSettingsModel()->GetDraft().LookVerticalSensitivity - 0.01f); } }
void UAcSettingsWidget::HandleLookVerticalUp() { if (SettingsSubsystem) { SettingsSubsystem->SetDraftLookVerticalSensitivity(SettingsSubsystem->GetSettingsModel()->GetDraft().LookVerticalSensitivity + 0.01f); } }
void UAcSettingsWidget::HandleChoiceAdjustment(FName SettingId, int32 Delta)
{
	// #2590: Spell Bar Mode is the character's layout, not a machine draft: it applies at once (asking first for Split).
	if (SettingId == AcSettingsWidgetPrivate::SpellBarModeSettingId)
	{
		HandleSpellBarModeStep();
		return;
	}
	if (SettingsSubsystem)
	{
		SettingsSubsystem->AdjustDraftChoice(SettingId, Delta);
	}
}
void UAcSettingsWidget::HandleChoiceStepRequested(UAcUiStepper& Stepper, int32 Direction)
{
	HandleChoiceAdjustment(Stepper.GetPayload().Key, Direction);
}
void UAcSettingsWidget::HandleModelChanged()
{
	if (Shell.bSwitchingPage)
	{
		return;
	}
	// #2509: only the shown page; a kept Gameplay page is checked when it shows again.
	if (Shell.bUsesNativeLayout && Shell.bShowingSettings && (IsSearching() || Shell.ActiveCategory == TEXT("Gameplay")) &&
		IsGameplayPageStale())
	{
		RebuildSettingsRows();
		return;
	}
	RefreshFromModel();
}
