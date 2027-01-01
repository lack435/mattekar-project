#include "MattekarSettingsSubsystem.h"
#include "MattekarSettingsSubsystemInternal.h"
#include "AcBridgeInput.h"
#include "AcBridgeLog.h"
#include "AcInputActionCatalog.h"
#include "AcBridgeSubsystem.h"
#include "AcBiomeDressingDomain.h"
#include "AcPlayerOptionCatalog.h"
#include "AcSeasonDomain.h"
#include "AcSeasonSchedule.h"
#include "AcSettingsDomain.h"
#include "AcSettingsModel.h"
#include "AcTargetHud.h"
#include "AcUiTheme.h"
#include "AcUiWindowManager.h"
#include "AcWaterDomain.h"
#include "Engine/World.h"
#include "MattekarGameUserSettings.h"
#include "MattekarPlayerSettings.h"

namespace
{
	EMattekarRendition* FindRendition(
		FMattekarRenditionSelection& Selection, FName SettingId)
	{
		if (SettingId == TEXT("presentation.world_art")) { return &Selection.WorldArt; }
		if (SettingId == TEXT("presentation.characters")) { return &Selection.Characters; }
		if (SettingId == TEXT("presentation.animation")) { return &Selection.Animation; }
		if (SettingId == TEXT("presentation.effects")) { return &Selection.Effects; }
		if (SettingId == TEXT("presentation.interface_art")) { return &Selection.InterfaceArt; }
		if (SettingId == TEXT("presentation.audio_sources")) { return &Selection.AudioSources; }
		if (SettingId == TEXT("presentation.environment")) { return &Selection.Environment; }
		if (SettingId == TEXT("presentation.water")) { return &Selection.Water; }
		return nullptr;
	}
}

void UMattekarSettingsSubsystem::SetDraftUiScale(float Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().UiScale = Value;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftRynthWindowSize(float Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending || !FMath::IsFinite(Value)) { return; }
	constexpr float Step = FMattekarLocalSettingsValues::RynthWindowSizeStep;
	SettingsModel->EditDraft().RynthWindowSize = FMath::Clamp(FMath::RoundToFloat(Value / Step) * Step,
		FMattekarLocalSettingsValues::MinRynthWindowSize, FMattekarLocalSettingsValues::MaxRynthWindowSize);
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftSurfaceDetailEnabled(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bSurfaceDetailEnabled = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftSeason(const FAcSeasonSetting& Value)
{
	if (!SettingsModel || bDisplayConfirmationPending)
	{
		return;
	}
	// An unknown saved token goes only with the part of the setting it stood for: a new mode drops an unknown schedule,
	// a new pace an unknown pace, and a new mode or season an unknown choice.
	FMattekarLocalSettingsValues& Draft = SettingsModel->EditDraft();
	FAcSeasonPreservedTokens& Preserved = Draft.PreservedSeasonTokens;
	if (Value.Mode != Draft.Season.Mode)
	{
		Preserved.Schedule.Reset();
		Preserved.Choice.Reset();
	}
	if (Value.Chosen != Draft.Season.Chosen)
	{
		Preserved.Choice.Reset();
	}
	if (Value.Pace != Draft.Season.Pace)
	{
		Preserved.Pace.Reset();
	}
	Draft.Season = Value;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftAutoExposureEnabled(bool bValue)
{
	if (!SettingsModel || bDisplayConfirmationPending)
	{
		return;
	}
	SettingsModel->EditDraft().bAutoExposureEnabled = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftDepthOfFieldEnabled(bool bValue)
{
	if (!SettingsModel || bDisplayConfirmationPending)
	{
		return;
	}
	SettingsModel->EditDraft().bDepthOfFieldEnabled = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftBrightnessEV(float Value)
{
	if (!SettingsModel || bDisplayConfirmationPending)
	{
		return;
	}
	SettingsModel->EditDraft().BrightnessEV = FMath::IsFinite(Value) ? FMath::Clamp(Value,
		FMattekarLocalSettingsValues::MinBrightnessEV, FMattekarLocalSettingsValues::MaxBrightnessEV) : 0.0f;
	SettingsModel->RefreshDirty();
	// Calibration needs to see it: the scene exposure reads the previewed value every frame.
	ApplyPreviewValues();
}

bool UMattekarSettingsSubsystem::SetDraftPresentationProfile(
	EMattekarPresentationProfile Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending)
	{
		return false;
	}
	return SettingsModel->SetDraftPresentationProfile(Value);
}

bool UMattekarSettingsSubsystem::SetDraftRendition(
	FName SettingId, EMattekarRendition Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending ||
		!StaticEnum<EMattekarRendition>()->IsValidEnumValue(
			static_cast<int64>(Value)))
	{
		return false;
	}
	EMattekarRendition* Field = FindRendition(
		SettingsModel->EditDraft().Renditions, SettingId);
	if (Field == nullptr)
	{
		return false;
	}
	*Field = Value;
	SettingsModel->RefreshDirty();
	return true;
}

void UMattekarSettingsSubsystem::SetDraftReduceEnvironmentalMotion(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bReduceEnvironmentalMotion = bValue;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftHudLayoutLocked(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bHudLayoutLocked = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftFloatingCombatTextMisses(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bFloatingCombatTextMisses = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftModernBehaviour(FName Id, bool bTicked)
{
	// ADR 0060: takes effect on Apply.
	if (SettingsModel == nullptr || bDisplayConfirmationPending || !MattekarModernBehaviours::Find(Id)) { return; }
	SettingsModel->EditDraft().ModernSettings.Add(Id, bTicked);
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftItemTooltipComparison(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bItemTooltipComparison = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftExaminePreview(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bExaminePreview = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftColorItemsByCantrip(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bColorItemsByCantrip = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftRecklessnessOnMissile(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bRecklessnessOnMissile = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftDungeonMapRevealAll(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bDungeonMapRevealAll = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftRotateCompassWithCharacter(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bRotateCompassWithCharacter = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftEnableFindTarget(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bEnableFindTarget = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftCompassImpassableTerrain(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bCompassImpassableTerrain = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftCompassContourLines(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bCompassContourLines = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftLetScreenTurnOff(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bLetScreenTurnOff = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftWindowDocking(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bWindowDocking = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftOpenInventoryWhenLooting(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bOpenInventoryWhenLooting = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftAllowModsProtectedItems(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bAllowModsProtectedItems = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::AdoptDungeonMapRevealAll(bool bValue)
{
	if (SettingsModel)
	{
		SettingsModel->AdoptDungeonMapRevealAll(bValue);
	}
}

void UMattekarSettingsSubsystem::SetDraftFloatingCombatTextHideSelfEvades(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bFloatingCombatTextHideSelfEvades = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftFloatingCombatTextHideNoDamageTaken(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bFloatingCombatTextHideNoDamageTaken = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftFloatingCombatTextHideSelfResists(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bFloatingCombatTextHideSelfResists = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftFloatingCombatTextHideTargetEvades(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bFloatingCombatTextHideTargetEvades = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftFloatingCombatTextHideNoDamageDealt(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bFloatingCombatTextHideNoDamageDealt = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftFloatingCombatTextHideTargetResists(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bFloatingCombatTextHideTargetResists = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftNameplateHostiles(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bNameplateHostiles = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftNameplatePlayers(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bNameplatePlayers = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftNameplateNpcs(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bNameplateNpcs = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftNameplateDistance(float Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	// Whole 5 m steps, so a drag and the -/+ buttons land on the same values.
	const float Stepped = FMath::RoundToFloat(Value / 5.0f) * 5.0f;
	SettingsModel->EditDraft().NameplateDistance = FMath::Clamp(Stepped,
		FMattekarLocalSettingsValues::MinNameplateDistance, FMattekarLocalSettingsValues::MaxNameplateDistance);
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftNameplateEffectIconSize(float Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending || !FMath::IsFinite(Value)) { return; }
	// #7818: whole 5% steps, so a drag and the -/+ buttons land on the same values.
	constexpr float Step = FMattekarLocalSettingsValues::NameplateEffectIconSizeStep;
	SettingsModel->EditDraft().NameplateEffectIconSize = FMath::Clamp(FMath::RoundToFloat(Value / Step) * Step,
		FMattekarLocalSettingsValues::MinNameplateEffectIconSize,
		FMattekarLocalSettingsValues::MaxNameplateEffectIconSize);
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftLowHealthWarning(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bLowHealthWarning = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftLowHealthWarningThreshold(float Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	// Whole 5% steps, so a drag and the -/+ buttons land on the same values.
	const float Stepped = FMath::RoundToFloat(Value / 5.0f) * 5.0f;
	SettingsModel->EditDraft().LowHealthWarningThreshold = FMath::Clamp(Stepped,
		FMattekarLocalSettingsValues::MinLowHealthWarningThreshold,
		FMattekarLocalSettingsValues::MaxLowHealthWarningThreshold);
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftReduceLightningFlashes(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bReduceLightningFlashes = bValue;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftTextScale(float Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().TextScale = Value;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftCursorSizePercent(int32 Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().CursorSizePercent = Value;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftHighContrastUi(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bHighContrastUi = bValue;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftHighlightUnclimbableSlopes(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bHighlightUnclimbableSlopes = bValue;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftHighlightImpassableWater(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bHighlightImpassableWater = bValue;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftTerrainHighlightDistance(float Value)
{
	if (!SettingsModel || bDisplayConfirmationPending || !FMath::IsFinite(Value))
	{
		return;
	}
	constexpr float Step = UMattekarPlayerSettings::TerrainHighlightDistanceStep;
	const float Stepped = FMath::RoundToFloat(Value / Step) * Step;
	SettingsModel->EditDraft().TerrainHighlightDistance = FMath::Clamp(Stepped,
		UMattekarPlayerSettings::MinTerrainHighlightDistance, UMattekarPlayerSettings::MaxTerrainHighlightDistance);
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftTerrainHighlightOpacity(float Value)
{
	if (!SettingsModel || bDisplayConfirmationPending || !FMath::IsFinite(Value))
	{
		return;
	}
	constexpr float Step = UMattekarPlayerSettings::TerrainHighlightOpacityStep;
	SettingsModel->EditDraft().TerrainHighlightOpacity = FMath::Clamp(FMath::RoundToFloat(Value / Step) * Step,
		UMattekarPlayerSettings::MinTerrainHighlightOpacity, UMattekarPlayerSettings::MaxTerrainHighlightOpacity);
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftUiStyle(EAcUiStyle Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().UiStyle = Value;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftMattekarEffectsVolume(float Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().MattekarEffectsVolume = Value;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftWorldVolume(float Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().WorldVolume = Value;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftAmbienceVolume(float Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().AmbienceVolume = Value;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftWeatherVolume(float Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().WeatherVolume = Value;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftInterfaceVolume(float Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().InterfaceVolume = Value;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftMusicVolume(float Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().MusicVolume = Value;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftAudioFidelity(EAcAudioFidelity Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().AudioFidelity = Value;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftHeadphones3D(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bHeadphones3D = bValue;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftNormalizeEffects(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bNormalizeEffects = bValue;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftMonoDownmix(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bMonoDownmix = bValue;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftReducedDynamics(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bReducedDynamics = bValue;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftVSync(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraftEngine().bVSync = bValue;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftDisplayMode(int32 Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraftEngine().SetDisplayMode(Value);
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftResolution(FIntPoint Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	if (SettingsModel->EditDraftEngine().SetResolution(Value))
	{
		SettingsModel->RefreshDirty();
	}
}

void UMattekarSettingsSubsystem::SetDraftFrameRateLimit(float Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraftEngine().FrameRateLimit = MattekarFrameRate::NormalizeForeground(Value);
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftBackgroundFrameRateLimit(float Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraftEngine().BackgroundFrameRateLimit = MattekarFrameRate::Normalize(Value);
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftResolutionScale(float Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraftEngine().ResolutionScale = Value;
	SettingsModel->RefreshDirty();
}

void UMattekarSettingsSubsystem::SetDraftLookHorizontalSensitivity(float Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().LookHorizontalSensitivity = Value;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftLookVerticalSensitivity(float Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().LookVerticalSensitivity = Value;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftInvertVerticalLook(bool bValue)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().bInvertVerticalLook = bValue;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftGamepad(const FAcGamepadSettings& Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending) { return; }
	SettingsModel->EditDraft().Gamepad = Value.Validated();
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

void UMattekarSettingsSubsystem::SetDraftDefaultCameraDistance(float Metres)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending || !FMath::IsFinite(Metres)) { return; }
	// #8415: whole 0.2 m steps, so a drag, the -/+ buttons and the camera's own distance land on the same values.
	constexpr float Step = FMattekarLocalSettingsValues::DefaultCameraDistanceStep;
	SettingsModel->EditDraft().DefaultCameraDistance = FMath::Clamp(FMath::RoundToFloat(Metres / Step) * Step,
		FMattekarLocalSettingsValues::MinDefaultCameraDistance, FMattekarLocalSettingsValues::MaxDefaultCameraDistance);
	SettingsModel->RefreshDirty();
}

bool UMattekarSettingsSubsystem::GetCurrentCameraDistance(float& OutMetres) const
{
	const UAcBridgeInput* Input = AppliedInputSource.Get();
	float ArmCm = 0.0f;
	if (!Input || !Input->GetRemasteredFollowDistanceCm(ArmCm))
	{
		return false;
	}
	OutMetres = ArmCm / 100.0f;
	return true;
}

void UMattekarSettingsSubsystem::SetDraftOriginalViewChatFontSize(EAcChatFontSize Value)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending || Value > EAcChatFontSize::ExtraLarge) { return; }
	SettingsModel->EditDraft().OriginalViewChatFontSize = Value;
	SettingsModel->RefreshDirty();
	ApplyPreviewValues();
}

bool UMattekarSettingsSubsystem::SetDraftGameplayOption(
	FName SettingId, bool bValue)
{
	return SettingsModel != nullptr && !bDisplayConfirmationPending &&
		SettingsModel->SetGameplayDraftValue(SettingId, bValue);
}

void UMattekarSettingsSubsystem::BeginGameplayApplyPlanIfNeeded()
{
	UWorld* World = GetWorld();
	UAcBridgeSubsystem* Bridge = World != nullptr
		? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	if (Bridge != nullptr)
	{
		if (UAcSettingsDomain* Domain = Bridge->GetDomain<UAcSettingsDomain>())
		{
			Domain->BeginApplyPlan();
		}
	}
}

bool UMattekarSettingsSubsystem::TrySetDraftBinding(FName ActionId,
	EAcInputBindingDevice Device, EAcInputBindingSlot Slot,
	const FAcInputChord& Chord, FName& OutConflictAction,
	EAcInputBindingDevice& OutConflictDevice, EAcInputBindingSlot& OutConflictSlot)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending ||
		!InputBindingStore.GetScope().bWritable)
	{
		return false;
	}
	bool bAssigned = false;
	SettingsModel->EditDraftBindings([&](FAcInputBindingSet& Bindings)
	{
		bAssigned = Bindings.TryAssign(ActionId, Device, Slot, Chord,
			OutConflictAction, OutConflictDevice, OutConflictSlot);
	});
	if (!bAssigned)
	{
		return false;
	}
	SettingsModel->RefreshDirty();
	return true;
}

bool UMattekarSettingsSubsystem::ReplaceDraftBinding(FName ActionId,
	EAcInputBindingDevice Device, EAcInputBindingSlot Slot, const FAcInputChord& Chord)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending ||
		!InputBindingStore.GetScope().bWritable)
	{
		return false;
	}
	bool bAssigned = false;
	SettingsModel->EditDraftBindings([&](FAcInputBindingSet& Bindings)
	{
		bAssigned = Bindings.ReplaceConflictAndAssign(ActionId, Device, Slot, Chord);
	});
	if (!bAssigned)
	{
		return false;
	}
	SettingsModel->RefreshDirty();
	return true;
}

FString UMattekarSettingsSubsystem::DescribeResolvedBindings() const
{
	return SettingsModel != nullptr
		? InputBindingStore.DescribeResolvedBindings(SettingsModel->GetCommittedBindings())
		: TEXT("settings model unavailable");
}

bool UMattekarSettingsSubsystem::AdjustDraftFrameGeneration(int32 Delta)
{
	// The row edits the level of the upscaler the draft resolves to and offers only the levels
	// this machine has: a 40-series GPU cycles Off / 2x, a GPU that generates three frames
	// cycles up to 4x, FSR cycles Off / On. Under TSR, or where the vendor's generator cannot
	// run, the row is disabled and a click changes nothing. Each vendor's level persists on
	// its own, so switching upscalers and back restores the earlier choice.
	FMattekarLocalSettingsValues& Draft = SettingsModel->EditDraft();
	const AcUpscalerPolicy::FAvailability& Availability = GetUpscalerAvailability();
	const EAcUpscaler Upscaler = AcUpscalerPolicy::Resolve(Draft.Upscaler, Availability);
	if (Upscaler == EAcUpscaler::DLSS)
	{
		const int32 Highest = static_cast<int32>(
			AcUpscalerPolicy::HighestDlssFrameGeneration(Availability));
		if (Highest == 0)
		{
			return false;
		}
		const int32 Current = FMath::Min(Highest, static_cast<int32>(Draft.DlssFrameGeneration));
		Draft.DlssFrameGeneration =
			static_cast<EAcDlssFrameGeneration>(FMath::Clamp(Current + Delta, 0, Highest));
		return true;
	}
	if (Upscaler == EAcUpscaler::FSR && Availability.bFsrFrameGenerationSupported)
	{
		const int32 Current = static_cast<int32>(Draft.FsrFrameGeneration);
		Draft.FsrFrameGeneration =
			static_cast<EAcFsrFrameGeneration>(FMath::Clamp(Current + Delta, 0, 1));
		return true;
	}
	if (Upscaler == EAcUpscaler::XeSS)
	{
		const int32 Highest = static_cast<int32>(
			AcUpscalerPolicy::HighestXessFrameGeneration(Availability));
		if (Highest == 0)
		{
			return false;
		}
		const int32 Current = FMath::Min(Highest, static_cast<int32>(Draft.XessFrameGeneration));
		Draft.XessFrameGeneration =
			static_cast<EAcXessFrameGeneration>(FMath::Clamp(Current + Delta, 0, Highest));
		return true;
	}
	return false;
}

void UMattekarSettingsSubsystem::AdjustDraftChoice(FName SettingId, int32 Delta)
{
	if (SettingsModel == nullptr || bDisplayConfirmationPending || Delta == 0)
	{
		return;
	}
	FMattekarEngineSettingsValues& Engine = SettingsModel->EditDraftEngine();
	if (SettingId == TEXT("presentation.profile"))
	{
		const EMattekarPresentationProfile Profile =
			SettingsModel->GetDraftPresentationProfile();
		if (Profile == EMattekarPresentationProfile::Custom)
		{
			SetDraftPresentationProfile(EMattekarPresentationProfile::Restored);
			return;
		}
		const int32 Current = static_cast<int32>(Profile);
		SetDraftPresentationProfile(static_cast<EMattekarPresentationProfile>(
			FMath::Clamp(Current + Delta, 0, 2)));
		return;
	}
	if (EMattekarRendition* Field = FindRendition(
		SettingsModel->EditDraft().Renditions, SettingId))
	{
		SetDraftRendition(SettingId, static_cast<EMattekarRendition>(
			FMath::Clamp(static_cast<int32>(*Field) + Delta, 0, 2)));
		return;
	}
	if (SettingId == TEXT("DisplayMode"))
	{
		Engine.SetDisplayMode(Engine.DisplayMode + Delta);
	}
	else if (SettingId == TEXT("Resolution"))
	{
		if (Engine.IsBorderless())
		{
			return;
		}
		if (AvailableResolutions.IsEmpty()) { RefreshAvailableResolutions(); }
		int32 Index = AvailableResolutions.IndexOfByKey(Engine.Resolution);
		if (Index == INDEX_NONE)
		{
			AvailableResolutions.Add(Engine.Resolution);
			AvailableResolutions.Sort([](const FIntPoint& Left, const FIntPoint& Right)
			{
				return static_cast<int64>(Left.X) * Left.Y <
					static_cast<int64>(Right.X) * Right.Y;
			});
			Index = AvailableResolutions.IndexOfByKey(Engine.Resolution);
		}
		Index = FMath::Clamp(Index + Delta, 0, AvailableResolutions.Num() - 1);
		Engine.SetResolution(AvailableResolutions[Index]);
	}
	else if (SettingId == TEXT("OverallQuality"))
	{
		const int32 Current = SettingsModel->GetDraftOverallPreset();
		SettingsModel->SetDraftOverallPreset(
			FMath::Clamp((Current < 0 ? 2 : Current) + Delta, 0, 3));
		return;
	}
	else if (SettingId == TEXT("WeatherQuality"))
	{
		const int32 Current = static_cast<int32>(SettingsModel->GetDraft().WeatherQuality);
		SettingsModel->EditDraft().WeatherQuality = static_cast<EAcWeatherQuality>(
			FMath::Clamp(Current + Delta, 0, 3));
	}
	else if (SettingId == TEXT("NightMode"))
	{
		const int32 Current = static_cast<int32>(SettingsModel->GetDraft().NightMode);
		SettingsModel->EditDraft().NightMode = static_cast<EAcNightMode>(FMath::Clamp(Current + Delta, 0, 1));
		// A preset over cvars is cheap to switch, so the night previews like Brightness.
		SettingsModel->RefreshDirty();
		ApplyPreviewValues();
		return;
	}
	else if (SettingId == TEXT("Season"))
	{
		if (AcSeason::IsAvailable())
		{
			SetDraftSeason(AcSeasonSchedule::StepSettingRow(SettingsModel->GetDraft().Season, Delta));
		}
		return;
	}
	else if (SettingId == TEXT("SeasonPace"))
	{
		// ADR 0062 section 11: Automatic's pace, With the real seasons through Every 6 hours, its ends held.
		if (AcSeason::IsAvailable())
		{
			FAcSeasonSetting Season = SettingsModel->GetDraft().Season;
			Season.Pace = static_cast<EAcSeasonPace>(FMath::Clamp(static_cast<int32>(Season.Pace) + Delta, 0,
				static_cast<int32>(EAcSeasonPace::SixHours)));
			SetDraftSeason(Season);
		}
		return;
	}
	else if (SettingId == TEXT("DungeonMode"))
	{
		const int32 Current = static_cast<int32>(SettingsModel->GetDraft().DungeonMode);
		SettingsModel->EditDraft().DungeonMode = static_cast<EAcDungeonMode>(FMath::Clamp(Current + Delta, 0, 1));
		// A preset over cvars is cheap to switch, so dungeons preview like Night and Brightness.
		SettingsModel->RefreshDirty();
		ApplyPreviewValues();
		return;
	}
	else if (SettingId == TEXT("UnfocusedMode"))
	{
		const int32 Current = static_cast<int32>(SettingsModel->GetDraft().UnfocusedMode);
		SettingsModel->EditDraft().UnfocusedMode = static_cast<EAcUnfocusedMode>(FMath::Clamp(Current + Delta, 0, 2));
	}
	else if (SettingId == TEXT("BiomeDressingQuality"))
	{
		const int32 Current = static_cast<int32>(
			SettingsModel->GetDraft().BiomeDressingQuality);
		SettingsModel->EditDraft().BiomeDressingQuality =
			static_cast<EAcBiomeDressingQuality>(FMath::Clamp(Current + Delta, 0, 4));
	}
	else if (SettingId == TEXT("CharacterDetail"))
	{
		const int32 Current = static_cast<int32>(SettingsModel->GetDraft().CharacterDetail);
		SettingsModel->EditDraft().CharacterDetail =
			static_cast<EAcCharacterDetail>(FMath::Clamp(Current + Delta, 0, 3));
	}
	else if (SettingId == TEXT("Upscaler"))
	{
		// Auto, DLSS, FSR, XeSS, TSR. Every value is selectable everywhere: an unavailable vendor
		// resolves to the next one at apply, and the row's value text says which.
		const TArray<EAcUpscaler>& Order = AcUpscalerPolicy::UpscalerStepOrder();
		const int32 Current = FMath::Max(0, Order.IndexOfByKey(SettingsModel->GetDraft().Upscaler));
		SettingsModel->EditDraft().Upscaler = Order[FMath::Clamp(Current + Delta, 0, Order.Num() - 1)];
	}
	else if (SettingId == TEXT("LowLatency"))
	{
		// While DLSS-FG runs Streamline keeps Reflex on, and XeFG keeps XeLL on, so Off is not
		// offered: the row cycles On / Boost, starting from On when the stored value is Off (the
		// row shows it forced).
		const AcUpscalerPolicy::FResolved Resolved = ResolveDraft(
			SettingsModel->GetDraft(), SettingsModel->GetDraftEngine());
		const int32 Floor = Resolved.bLowLatencyForcedOn ||
			Resolved.DlssFrameGeneration != EAcDlssFrameGeneration::Off ? 1 : 0;
		const int32 Current = FMath::Max(Floor,
			static_cast<int32>(SettingsModel->GetDraft().LowLatencyMode));
		SettingsModel->EditDraft().LowLatencyMode =
			static_cast<EAcLowLatencyMode>(FMath::Clamp(Current + Delta, Floor, 2));
	}
	else if (SettingId == TEXT("FrameGeneration"))
	{
		if (!AdjustDraftFrameGeneration(Delta))
		{
			return;
		}
	}
	else if (SettingId == TEXT("AudioFidelity"))
	{
		const int32 Current = static_cast<int32>(SettingsModel->GetDraft().AudioFidelity);
		SetDraftAudioFidelity(static_cast<EAcAudioFidelity>(
			FMath::Clamp(Current + Delta, 0, 1)));
		return;
	}
	else if (SettingId == TEXT("WorldTooltipAnchor"))
	{
		// #2209: Bottom Right, At Cursor, Off. Like the HUD lock, it waits for Apply.
		const int32 Current = static_cast<int32>(SettingsModel->GetDraft().WorldTooltipAnchor);
		SettingsModel->EditDraft().WorldTooltipAnchor =
			static_cast<EAcWorldTooltipAnchor>(FMath::Clamp(Current + Delta, 0, 2));
	}
	else if (SettingId == TEXT("AcuiGround"))
	{
		// #8689: the ACUI theme's Background Color, previewed at once like the theme itself; Apply keeps it.
		const int32 Current = static_cast<int32>(SettingsModel->GetDraft().AcuiGround);
		SettingsModel->EditDraft().AcuiGround =
			static_cast<EAcUiGround>(FMath::Clamp(Current + Delta, 0, AcUiTheme::GroundCount - 1));
		SettingsModel->RefreshDirty();
		ApplyPreviewValues();
		return;
	}
	else if (SettingId == TEXT("SlopeHighlightColor") || SettingId == TEXT("WaterHighlightColor"))
	{
		// #9967: previewed at once on the ground, like the highlights themselves.
		FMattekarLocalSettingsValues& Draft = SettingsModel->EditDraft();
		EAcTerrainHighlightColor& Color = SettingId == TEXT("SlopeHighlightColor")
			? Draft.SlopeHighlightColor : Draft.WaterHighlightColor;
		Color = static_cast<EAcTerrainHighlightColor>(FMath::Clamp(static_cast<int32>(Color) + Delta, 0,
			static_cast<int32>(UMattekarPlayerSettings::LastTerrainHighlightColor)));
		SettingsModel->RefreshDirty();
		ApplyPreviewValues();
		return;
	}
	else if (SettingId == TEXT("ExamineSpellDescriptions"))
	{
		// #7751: At the End, Under Each Spell, Off. It waits for Apply too.
		const int32 Current = static_cast<int32>(SettingsModel->GetDraft().ExamineSpellDescriptions);
		SettingsModel->EditDraft().ExamineSpellDescriptions =
			static_cast<EAcExamineSpellDescriptions>(FMath::Clamp(Current + Delta, 0, 2));
	}
	else if (SettingId == TEXT("FloatingCombatText"))
	{
		// #2341 S2: Both, Outgoing Only, Incoming Only, Off. It waits for Apply too.
		const int32 Current = static_cast<int32>(SettingsModel->GetDraft().FloatingCombatText);
		SettingsModel->EditDraft().FloatingCombatText =
			static_cast<EAcFloatingCombatText>(FMath::Clamp(Current + Delta, 0, 3));
	}
	else if (SettingId == TEXT("OriginalViewChatFontSize"))
	{
		const int32 Current = static_cast<int32>(SettingsModel->GetDraft().OriginalViewChatFontSize);
		SettingsModel->EditDraft().OriginalViewChatFontSize = static_cast<EAcChatFontSize>(
			FMath::Clamp(Current + Delta, 0, static_cast<int32>(EAcChatFontSize::ExtraLarge)));
	}
	else if (SettingId == TEXT("NameplateVisibility"))
	{
		// #2340: Line of Sight and Hurt, Line of Sight, When Hurt, Always. It waits for Apply too.
		const int32 Current = static_cast<int32>(SettingsModel->GetDraft().NameplateVisibility);
		SettingsModel->EditDraft().NameplateVisibility =
			static_cast<EAcNameplateVisibility>(FMath::Clamp(Current + Delta, 0, 3));
	}
	else if (SettingId == TEXT("NameplateEstimatedEffects"))
	{
		// #2345: Off, My Casts, All Observed (S2).
		const int32 Current = static_cast<int32>(SettingsModel->GetDraft().NameplateEstimatedEffects);
		SettingsModel->EditDraft().NameplateEstimatedEffects = static_cast<EAcNameplateEstimatedEffects>(
			FMath::Clamp(Current + Delta, 0, static_cast<int32>(EAcNameplateEstimatedEffects::AllObserved)));
	}
	else if (SettingId == TEXT("CursorSize"))
	{
		const int32 Buckets[] = {100, 125, 150, 200};
		int32 Index = 0;
		for (int32 Candidate = 0; Candidate < UE_ARRAY_COUNT(Buckets); ++Candidate)
		{
			if (Buckets[Candidate] == SettingsModel->GetDraft().CursorSizePercent)
			{
				Index = Candidate;
				break;
			}
		}
		SetDraftCursorSizePercent(Buckets[FMath::Clamp(
			Index + Delta, 0, UE_ARRAY_COUNT(Buckets) - 1)]);
		return;
	}
	else
	{
		int32* Quality = nullptr;
		if (SettingId == TEXT("ViewDistanceQuality")) { Quality = &Engine.ViewDistanceQuality; }
		else if (SettingId == TEXT("AntiAliasingQuality")) { Quality = &Engine.AntiAliasingQuality; }
		else if (SettingId == TEXT("ShadowQuality")) { Quality = &Engine.ShadowQuality; }
		else if (SettingId == TEXT("GlobalIlluminationQuality")) { Quality = &Engine.GlobalIlluminationQuality; }
		else if (SettingId == TEXT("ReflectionQuality")) { Quality = &Engine.ReflectionQuality; }
		else if (SettingId == TEXT("PostProcessQuality")) { Quality = &Engine.PostProcessQuality; }
		else if (SettingId == TEXT("TextureQuality")) { Quality = &Engine.TextureQuality; }
		else if (SettingId == TEXT("EffectsQuality")) { Quality = &Engine.EffectsQuality; }
		else if (SettingId == TEXT("FoliageQuality")) { Quality = &Engine.FoliageQuality; }
		else if (SettingId == TEXT("ShadingQuality")) { Quality = &Engine.ShadingQuality; }
		else if (SettingId == TEXT("LandscapeQuality")) { Quality = &Engine.LandscapeQuality; }
		if (Quality == nullptr)
		{
			return;
		}
		*Quality = FMath::Clamp(*Quality + Delta, 0, 3);
	}
	SettingsModel->RefreshDirty();
}

bool UMattekarSettingsSubsystem::ResetHudLayout()
{
	// ADR 0046 section 5: the reset is the in-world character's (its profile goes back to the
	// game default); out of world there is no character to reset.
	UAcUiWindowManager* WindowManager = UAcUiWindowManager::Get(GetWorld());
	FString Message;
	const bool bReset = WindowManager != nullptr &&
		WindowManager->RunLayoutProfileAction(EAcLayoutProfileAction::ResetToGameDefault, 0u, Message);
	if (SettingsModel != nullptr)
	{
		const bool bOutOfWorld = WindowManager == nullptr || Message.StartsWith(TEXT("Enter the world"));
		SettingsModel->SetStatus(bReset
			? NSLOCTEXT("MattekarSettings", "HudLayoutReset",
				"HUD layout reset to the game default for this character.")
			: bOutOfWorld
				? NSLOCTEXT("MattekarSettings", "HudLayoutResetOutOfWorld",
					"Enter the world to reset this character's layout.")
				: NSLOCTEXT("MattekarSettings", "HudLayoutResetFailed",
					"HUD layout could not be reset."));
	}
	return bReset;
}
