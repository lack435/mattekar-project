#include "AcSettingsModel.h"

#include "AcPlayerOptionCatalog.h"
#include "AcUiTheme.h"
#include "AcUpscalerPolicy.h"
#include "MattekarGameUserSettings.h"

#include "GameFramework/GameUserSettings.h"

FMattekarLocalSettingsValues FMattekarLocalSettingsValues::FromSettings(
	const UMattekarPlayerSettings& Settings)
{
	FMattekarLocalSettingsValues Values;
	Values.WeatherQuality = Settings.GetWeatherQuality();
	Values.bSurfaceDetailEnabled = Settings.GetSurfaceDetailEnabled();
	Values.Season = Settings.GetSeasonSetting();
	Values.PreservedSeasonTokens = Settings.GetPreservedSeasonTokens();
	Values.bAutoExposureEnabled = Settings.GetAutoExposureEnabled();
	Values.bDepthOfFieldEnabled = Settings.GetDepthOfFieldEnabled();
	Values.BrightnessEV = Settings.GetBrightnessEV();
	Values.NightMode = Settings.GetNightMode();
	Values.DungeonMode = Settings.GetDungeonMode();
	Values.UnfocusedMode = Settings.GetUnfocusedMode();
	Values.bLetScreenTurnOff = Settings.GetLetScreenTurnOff();
	Values.BiomeDressingQuality = Settings.GetBiomeDressingQuality();
	Values.WaterQuality = Settings.GetWaterQuality();
	Values.CharacterDetail = Settings.GetCharacterDetail();
	Values.Upscaler = Settings.GetUpscaler();
	Values.LowLatencyMode = Settings.GetLowLatencyMode();
	Values.DlssFrameGeneration = Settings.GetDlssFrameGeneration();
	Values.FsrFrameGeneration = Settings.GetFsrFrameGeneration();
	Values.XessFrameGeneration = Settings.GetXessFrameGeneration();
	Values.Renditions = Settings.GetRenditionSelection();
	Values.bReduceEnvironmentalMotion = Settings.GetReduceEnvironmentalMotion();
	Values.bReduceLightningFlashes = Settings.GetReduceLightningFlashes();
	Values.UiScale = Settings.GetUiScale();
	Values.RynthWindowSize = Settings.GetRynthWindowSize();
	Values.bHudLayoutLocked = Settings.GetHudLayoutLocked();
	Values.WorldTooltipAnchor = Settings.GetWorldTooltipAnchor();
	Values.OriginalViewChatFontSize = Settings.GetOriginalViewChatFontSize();
	Values.FloatingCombatText = Settings.GetFloatingCombatText();
	Values.bFloatingCombatTextMisses = Settings.GetFloatingCombatTextMisses();
	Values.bItemTooltipComparison = Settings.GetItemTooltipComparison();
	Values.bExaminePreview = Settings.GetExaminePreview();
	Values.bColorItemsByCantrip = Settings.GetColorItemsByCantrip();
	Values.bRecklessnessOnMissile = Settings.GetRecklessnessOnMissile();
	Values.ExamineSpellDescriptions = Settings.GetExamineSpellDescriptions();
	Values.bDungeonMapRevealAll = Settings.GetDungeonMapRevealAll();
	Values.bRotateCompassWithCharacter = Settings.GetRotateCompassWithCharacter();
	Values.bEnableFindTarget = Settings.GetEnableFindTarget();
	Values.bCompassImpassableTerrain = Settings.GetCompassImpassableTerrain();
	Values.bCompassContourLines = Settings.GetCompassContourLines();
	Values.bWindowDocking = Settings.GetWindowDocking();
	Values.bOpenInventoryWhenLooting = Settings.GetOpenInventoryWhenLooting();
	Values.bAllowModsProtectedItems = Settings.GetAllowModsProtectedItems();
	Values.bFloatingCombatTextHideSelfEvades = Settings.GetFloatingCombatTextHideSelfEvades();
	Values.bFloatingCombatTextHideNoDamageTaken = Settings.GetFloatingCombatTextHideNoDamageTaken();
	Values.bFloatingCombatTextHideSelfResists = Settings.GetFloatingCombatTextHideSelfResists();
	Values.bFloatingCombatTextHideTargetEvades = Settings.GetFloatingCombatTextHideTargetEvades();
	Values.bFloatingCombatTextHideNoDamageDealt = Settings.GetFloatingCombatTextHideNoDamageDealt();
	Values.bFloatingCombatTextHideTargetResists = Settings.GetFloatingCombatTextHideTargetResists();
	Values.bNameplateHostiles = Settings.GetNameplateHostiles();
	Values.bNameplatePlayers = Settings.GetNameplatePlayers();
	Values.bNameplateNpcs = Settings.GetNameplateNpcs();
	Values.NameplateVisibility = Settings.GetNameplateVisibility();
	Values.NameplateDistance = Settings.GetNameplateDistance();
	Values.NameplateEstimatedEffects = Settings.GetNameplateEstimatedEffects();
	Values.NameplateEffectIconSize = Settings.GetNameplateEffectIconSize();
	Values.bLowHealthWarning = Settings.GetLowHealthWarning();
	Values.LowHealthWarningThreshold = Settings.GetLowHealthWarningThreshold();
	Values.TextScale = Settings.GetTextScale();
	Values.CursorSizePercent = Settings.GetCursorSizePercent();
	Values.bHighContrastUi = Settings.GetHighContrastUi();
	Values.bHighlightUnclimbableSlopes = Settings.GetHighlightUnclimbableSlopes();
	Values.bHighlightImpassableWater = Settings.GetHighlightImpassableWater();
	Values.TerrainHighlightDistance = Settings.GetTerrainHighlightDistance();
	Values.SlopeHighlightColor = Settings.GetSlopeHighlightColor();
	Values.WaterHighlightColor = Settings.GetWaterHighlightColor();
	Values.TerrainHighlightOpacity = Settings.GetTerrainHighlightOpacity();
	Values.UiStyle = Settings.GetUiStyle();
	Values.AcuiGround = Settings.GetAcuiGround();
	Values.MattekarEffectsVolume = Settings.GetMattekarEffectsVolume();
	Values.WorldVolume = Settings.GetWorldVolume();
	Values.AmbienceVolume = Settings.GetAmbienceVolume();
	Values.WeatherVolume = Settings.GetWeatherVolume();
	Values.InterfaceVolume = Settings.GetInterfaceVolume();
	Values.MusicVolume = Settings.GetMusicVolume();
	Values.AudioFidelity = Settings.GetAudioFidelity();
	Values.bHeadphones3D = Settings.GetHeadphones3D();
	Values.bMonoDownmix = Settings.GetMonoDownmix();
	Values.bReducedDynamics = Settings.GetReducedDynamics();
	Values.bNormalizeEffects = Settings.GetNormalizeEffects();
	Values.LookHorizontalSensitivity = Settings.GetLookHorizontalSensitivity();
	Values.LookVerticalSensitivity = Settings.GetLookVerticalSensitivity();
	Values.bInvertVerticalLook = Settings.GetInvertVerticalLook();
	Values.DefaultCameraDistance = Settings.GetDefaultCameraDistance();
	Values.Gamepad = Settings.GetGamepad();
	for (const FMattekarModernBehaviour& Behaviour : MattekarModernBehaviours::Registered())
	{
		Values.ModernSettings.Add(Behaviour.Id,
			MattekarModernBehaviours::IsTicked(Settings.GetModernSettings(), Behaviour.Id));
	}
	return Values;
}

void FMattekarLocalSettingsValues::ApplyTo(UMattekarPlayerSettings& Settings) const
{
	Settings.SetWeatherQuality(WeatherQuality);
	Settings.SetSurfaceDetailEnabled(bSurfaceDetailEnabled);
	Settings.SetSeasonSetting(Season, PreservedSeasonTokens);
	Settings.SetAutoExposureEnabled(bAutoExposureEnabled);
	Settings.SetDepthOfFieldEnabled(bDepthOfFieldEnabled);
	Settings.SetBrightnessEV(BrightnessEV);
	Settings.SetNightMode(NightMode);
	Settings.SetDungeonMode(DungeonMode);
	Settings.SetUnfocusedMode(UnfocusedMode);
	Settings.SetLetScreenTurnOff(bLetScreenTurnOff);
	Settings.SetBiomeDressingQuality(BiomeDressingQuality);
	Settings.SetWaterQuality(WaterQuality);
	Settings.SetCharacterDetail(CharacterDetail);
	Settings.SetUpscaler(Upscaler);
	Settings.SetLowLatencyMode(LowLatencyMode);
	Settings.SetDlssFrameGeneration(DlssFrameGeneration);
	Settings.SetFsrFrameGeneration(FsrFrameGeneration);
	Settings.SetXessFrameGeneration(XessFrameGeneration);
	Settings.SetRenditionSelection(Renditions);
	Settings.SetReduceEnvironmentalMotion(bReduceEnvironmentalMotion);
	Settings.SetReduceLightningFlashes(bReduceLightningFlashes);
	Settings.SetUiScale(UiScale);
	Settings.SetRynthWindowSize(RynthWindowSize);
	Settings.SetHudLayoutLocked(bHudLayoutLocked);
	Settings.SetWorldTooltipAnchor(WorldTooltipAnchor);
	Settings.SetOriginalViewChatFontSize(OriginalViewChatFontSize);
	Settings.SetFloatingCombatText(FloatingCombatText);
	Settings.SetFloatingCombatTextMisses(bFloatingCombatTextMisses);
	Settings.SetItemTooltipComparison(bItemTooltipComparison);
	Settings.SetExaminePreview(bExaminePreview);
	Settings.SetColorItemsByCantrip(bColorItemsByCantrip);
	Settings.SetRecklessnessOnMissile(bRecklessnessOnMissile);
	Settings.SetExamineSpellDescriptions(ExamineSpellDescriptions);
	Settings.SetDungeonMapRevealAll(bDungeonMapRevealAll);
	Settings.SetRotateCompassWithCharacter(bRotateCompassWithCharacter);
	Settings.SetEnableFindTarget(bEnableFindTarget);
	Settings.SetCompassImpassableTerrain(bCompassImpassableTerrain);
	Settings.SetCompassContourLines(bCompassContourLines);
	Settings.SetWindowDocking(bWindowDocking);
	Settings.SetOpenInventoryWhenLooting(bOpenInventoryWhenLooting);
	Settings.SetAllowModsProtectedItems(bAllowModsProtectedItems);
	Settings.SetFloatingCombatTextHideSelfEvades(bFloatingCombatTextHideSelfEvades);
	Settings.SetFloatingCombatTextHideNoDamageTaken(bFloatingCombatTextHideNoDamageTaken);
	Settings.SetFloatingCombatTextHideSelfResists(bFloatingCombatTextHideSelfResists);
	Settings.SetFloatingCombatTextHideTargetEvades(bFloatingCombatTextHideTargetEvades);
	Settings.SetFloatingCombatTextHideNoDamageDealt(bFloatingCombatTextHideNoDamageDealt);
	Settings.SetFloatingCombatTextHideTargetResists(bFloatingCombatTextHideTargetResists);
	Settings.SetNameplateHostiles(bNameplateHostiles);
	Settings.SetNameplatePlayers(bNameplatePlayers);
	Settings.SetNameplateNpcs(bNameplateNpcs);
	Settings.SetNameplateVisibility(NameplateVisibility);
	Settings.SetNameplateDistance(NameplateDistance);
	Settings.SetNameplateEstimatedEffects(NameplateEstimatedEffects);
	Settings.SetNameplateEffectIconSize(NameplateEffectIconSize);
	Settings.SetLowHealthWarning(bLowHealthWarning);
	Settings.SetLowHealthWarningThreshold(LowHealthWarningThreshold);
	Settings.SetTextScale(TextScale);
	Settings.SetCursorSizePercent(CursorSizePercent);
	Settings.SetHighContrastUi(bHighContrastUi);
	Settings.SetHighlightUnclimbableSlopes(bHighlightUnclimbableSlopes);
	Settings.SetHighlightImpassableWater(bHighlightImpassableWater);
	Settings.SetTerrainHighlightDistance(TerrainHighlightDistance);
	Settings.SetSlopeHighlightColor(SlopeHighlightColor);
	Settings.SetWaterHighlightColor(WaterHighlightColor);
	Settings.SetTerrainHighlightOpacity(TerrainHighlightOpacity);
	Settings.SetUiStyle(UiStyle);
	Settings.SetAcuiGround(AcuiGround);
	Settings.SetMattekarEffectsVolume(MattekarEffectsVolume);
	Settings.SetWorldVolume(WorldVolume);
	Settings.SetAmbienceVolume(AmbienceVolume);
	Settings.SetWeatherVolume(WeatherVolume);
	Settings.SetInterfaceVolume(InterfaceVolume);
	Settings.SetMusicVolume(MusicVolume);
	Settings.SetAudioFidelity(AudioFidelity);
	Settings.SetHeadphones3D(bHeadphones3D);
	Settings.SetMonoDownmix(bMonoDownmix);
	Settings.SetReducedDynamics(bReducedDynamics);
	Settings.SetNormalizeEffects(bNormalizeEffects);
	Settings.SetLookHorizontalSensitivity(LookHorizontalSensitivity);
	Settings.SetLookVerticalSensitivity(LookVerticalSensitivity);
	Settings.SetInvertVerticalLook(bInvertVerticalLook);
	Settings.SetDefaultCameraDistance(DefaultCameraDistance);
	Settings.SetGamepad(Gamepad);
	Settings.SetModernSettings(ModernSettings);
}

void FMattekarLocalSettingsValues::Validate()
{
	if (!StaticEnum<EAcWeatherQuality>()->IsValidEnumValue(
		static_cast<int64>(WeatherQuality)))
	{
		WeatherQuality = EAcWeatherQuality::High;
	}
	if (!StaticEnum<EAcBiomeDressingQuality>()->IsValidEnumValue(
		static_cast<int64>(BiomeDressingQuality)))
	{
		BiomeDressingQuality = EAcBiomeDressingQuality::High;
	}
	if (!StaticEnum<EAcWaterQuality>()->IsValidEnumValue(
		static_cast<int64>(WaterQuality)))
	{
		WaterQuality = EAcWaterQuality::High;
	}
	if (!StaticEnum<EAcCharacterDetail>()->IsValidEnumValue(
		static_cast<int64>(CharacterDetail)))
	{
		CharacterDetail = EAcCharacterDetail::High;
	}
	if (!StaticEnum<EAcUpscaler>()->IsValidEnumValue(static_cast<int64>(Upscaler)))
	{
		Upscaler = EAcUpscaler::Auto;
	}
	if (!StaticEnum<EAcLowLatencyMode>()->IsValidEnumValue(
		static_cast<int64>(LowLatencyMode)))
	{
		LowLatencyMode = EAcLowLatencyMode::On;
	}
	if (!StaticEnum<EAcDlssFrameGeneration>()->IsValidEnumValue(
		static_cast<int64>(DlssFrameGeneration)))
	{
		DlssFrameGeneration = EAcDlssFrameGeneration::Off;
	}
	if (!StaticEnum<EAcFsrFrameGeneration>()->IsValidEnumValue(
		static_cast<int64>(FsrFrameGeneration)))
	{
		FsrFrameGeneration = EAcFsrFrameGeneration::Off;
	}
	if (!StaticEnum<EAcXessFrameGeneration>()->IsValidEnumValue(
		static_cast<int64>(XessFrameGeneration)))
	{
		XessFrameGeneration = EAcXessFrameGeneration::Off;
	}
	const auto ValidateRendition = [](EMattekarRendition& Value)
	{
		if (!StaticEnum<EMattekarRendition>()->IsValidEnumValue(
			static_cast<int64>(Value)))
		{
			Value = EMattekarRendition::Restored;
		}
	};
	ValidateRendition(Renditions.WorldArt);
	ValidateRendition(Renditions.Characters);
	ValidateRendition(Renditions.Animation);
	ValidateRendition(Renditions.Effects);
	ValidateRendition(Renditions.InterfaceArt);
	ValidateRendition(Renditions.AudioSources);
	ValidateRendition(Renditions.Environment);
	ValidateRendition(Renditions.Water);
	UiScale = FMath::Clamp(UiScale, MinUiScale, MaxUiScale);
	RynthWindowSize = FMath::IsFinite(RynthWindowSize)
		? FMath::Clamp(RynthWindowSize, MinRynthWindowSize, MaxRynthWindowSize)
		: DefaultRynthWindowSize;
	TextScale = FMath::Clamp(TextScale, 0.75f, 1.50f);
	BrightnessEV = FMath::IsFinite(BrightnessEV) ? FMath::Clamp(BrightnessEV, MinBrightnessEV, MaxBrightnessEV) : 0.0f;
	if (!StaticEnum<EAcNightMode>()->IsValidEnumValue(static_cast<int64>(NightMode)))
	{
		NightMode = EAcNightMode::Moody;
	}
	if (!StaticEnum<EAcDungeonMode>()->IsValidEnumValue(static_cast<int64>(DungeonMode)))
	{
		DungeonMode = EAcDungeonMode::Moody;
	}
	if (!StaticEnum<EAcUnfocusedMode>()->IsValidEnumValue(static_cast<int64>(UnfocusedMode)))
	{
		UnfocusedMode = EAcUnfocusedMode::Full;
	}
	// 1 (the retired Colorful) and any unknown value read as Mattekar.
	if (UiStyle != EAcUiStyle::Classic && UiStyle != EAcUiStyle::Acui)
	{
		UiStyle = EAcUiStyle::Mattekar;
	}
	static_assert(static_cast<uint8>(EAcUiGround::Oxblood) == 3, "FMattekarLocalSettingsValues::AcuiGround default assumes Oxblood == 3");
	if (static_cast<int32>(AcuiGround) >= AcUiTheme::GroundCount)
	{
		AcuiGround = EAcUiGround::Oxblood;
	}
	if (!StaticEnum<EAcWorldTooltipAnchor>()->IsValidEnumValue(static_cast<int64>(WorldTooltipAnchor)))
	{
		WorldTooltipAnchor = EAcWorldTooltipAnchor::BottomRight;
	}
	if (!StaticEnum<EAcExamineSpellDescriptions>()->IsValidEnumValue(static_cast<int64>(ExamineSpellDescriptions)))
	{
		ExamineSpellDescriptions = EAcExamineSpellDescriptions::AtEnd;
	}
	if (!StaticEnum<EAcFloatingCombatText>()->IsValidEnumValue(static_cast<int64>(FloatingCombatText)))
	{
		FloatingCombatText = EAcFloatingCombatText::Both;
	}
	if (OriginalViewChatFontSize > EAcChatFontSize::ExtraLarge)
	{
		OriginalViewChatFontSize = EAcChatFontSize::Small;
	}
	if (!StaticEnum<EAcNameplateVisibility>()->IsValidEnumValue(static_cast<int64>(NameplateVisibility)))
	{
		NameplateVisibility = EAcNameplateVisibility::LineOfSightAndHurt;
	}
	NameplateDistance = FMath::IsFinite(NameplateDistance)
		? FMath::Clamp(NameplateDistance, MinNameplateDistance, MaxNameplateDistance) : DefaultNameplateDistance;
	if (!StaticEnum<EAcNameplateEstimatedEffects>()->IsValidEnumValue(static_cast<int64>(NameplateEstimatedEffects)))
	{
		NameplateEstimatedEffects = EAcNameplateEstimatedEffects::Off;
	}
	NameplateEffectIconSize = FMath::IsFinite(NameplateEffectIconSize)
		? FMath::Clamp(NameplateEffectIconSize, MinNameplateEffectIconSize, MaxNameplateEffectIconSize)
		: DefaultNameplateEffectIconSize;
	LowHealthWarningThreshold = FMath::IsFinite(LowHealthWarningThreshold)
		? FMath::Clamp(LowHealthWarningThreshold, MinLowHealthWarningThreshold, MaxLowHealthWarningThreshold)
		: DefaultLowHealthWarningThreshold;
	TerrainHighlightDistance = FMath::IsFinite(TerrainHighlightDistance)
		? FMath::Clamp(TerrainHighlightDistance, UMattekarPlayerSettings::MinTerrainHighlightDistance,
			UMattekarPlayerSettings::MaxTerrainHighlightDistance)
		: UMattekarPlayerSettings::DefaultTerrainHighlightDistance;
	SlopeHighlightColor = SlopeHighlightColor <= UMattekarPlayerSettings::LastTerrainHighlightColor
		? SlopeHighlightColor : UMattekarPlayerSettings::DefaultSlopeHighlightColor;
	WaterHighlightColor = WaterHighlightColor <= UMattekarPlayerSettings::LastTerrainHighlightColor
		? WaterHighlightColor : UMattekarPlayerSettings::DefaultWaterHighlightColor;
	TerrainHighlightOpacity = FMath::IsFinite(TerrainHighlightOpacity)
		? FMath::Clamp(TerrainHighlightOpacity, UMattekarPlayerSettings::MinTerrainHighlightOpacity,
			UMattekarPlayerSettings::MaxTerrainHighlightOpacity)
		: UMattekarPlayerSettings::DefaultTerrainHighlightOpacity;
	const int32 CursorBuckets[] = {100, 125, 150, 200};
	int32 NearestCursorSize = CursorBuckets[0];
	for (int32 Bucket : CursorBuckets)
	{
		if (FMath::Abs(Bucket - CursorSizePercent) <
			FMath::Abs(NearestCursorSize - CursorSizePercent))
		{
			NearestCursorSize = Bucket;
		}
	}
	CursorSizePercent = NearestCursorSize;
	const auto ValidVolume = [](float Value)
	{
		return FMath::IsFinite(Value) ? FMath::Clamp(Value, 0.0f, 1.0f) : 1.0f;
	};
	MattekarEffectsVolume = ValidVolume(MattekarEffectsVolume);
	WorldVolume = ValidVolume(WorldVolume);
	AmbienceVolume = ValidVolume(AmbienceVolume);
	WeatherVolume = ValidVolume(WeatherVolume);
	InterfaceVolume = ValidVolume(InterfaceVolume);
	MusicVolume = ValidVolume(MusicVolume);
	if (!StaticEnum<EAcAudioFidelity>()->IsValidEnumValue(
		static_cast<int64>(AudioFidelity)))
	{
		AudioFidelity = EAcAudioFidelity::Modern;
	}
	LookHorizontalSensitivity = FMath::IsFinite(LookHorizontalSensitivity)
		? FMath::Clamp(LookHorizontalSensitivity, 0.10f, 3.00f) : 1.0f;
	LookVerticalSensitivity = FMath::IsFinite(LookVerticalSensitivity)
		? FMath::Clamp(LookVerticalSensitivity, 0.10f, 3.00f) : 1.0f;
	DefaultCameraDistance = FMath::IsFinite(DefaultCameraDistance)
		? FMath::Clamp(DefaultCameraDistance, MinDefaultCameraDistance, MaxDefaultCameraDistance)
		: DefaultDefaultCameraDistance;
	Gamepad = Gamepad.Validated();
}

bool FMattekarLocalSettingsValues::Equals(
	const FMattekarLocalSettingsValues& Other) const
{
	return WeatherQuality == Other.WeatherQuality &&
		bSurfaceDetailEnabled == Other.bSurfaceDetailEnabled &&
		Season == Other.Season && PreservedSeasonTokens == Other.PreservedSeasonTokens &&
		bAutoExposureEnabled == Other.bAutoExposureEnabled &&
		bDepthOfFieldEnabled == Other.bDepthOfFieldEnabled &&
		FMath::IsNearlyEqual(BrightnessEV, Other.BrightnessEV) &&
		NightMode == Other.NightMode &&
		DungeonMode == Other.DungeonMode &&
		UnfocusedMode == Other.UnfocusedMode &&
		bLetScreenTurnOff == Other.bLetScreenTurnOff &&
		BiomeDressingQuality == Other.BiomeDressingQuality &&
		WaterQuality == Other.WaterQuality &&
		CharacterDetail == Other.CharacterDetail &&
		Upscaler == Other.Upscaler &&
		LowLatencyMode == Other.LowLatencyMode &&
		DlssFrameGeneration == Other.DlssFrameGeneration &&
		FsrFrameGeneration == Other.FsrFrameGeneration &&
		XessFrameGeneration == Other.XessFrameGeneration &&
		Renditions == Other.Renditions &&
		bReduceEnvironmentalMotion == Other.bReduceEnvironmentalMotion &&
		bReduceLightningFlashes == Other.bReduceLightningFlashes &&
		FMath::IsNearlyEqual(UiScale, Other.UiScale) &&
		FMath::IsNearlyEqual(RynthWindowSize, Other.RynthWindowSize) &&
		bHudLayoutLocked == Other.bHudLayoutLocked &&
		WorldTooltipAnchor == Other.WorldTooltipAnchor &&
		OriginalViewChatFontSize == Other.OriginalViewChatFontSize &&
		FloatingCombatText == Other.FloatingCombatText &&
		bFloatingCombatTextMisses == Other.bFloatingCombatTextMisses &&
		bItemTooltipComparison == Other.bItemTooltipComparison &&
		bExaminePreview == Other.bExaminePreview &&
		bColorItemsByCantrip == Other.bColorItemsByCantrip &&
		bRecklessnessOnMissile == Other.bRecklessnessOnMissile &&
		ExamineSpellDescriptions == Other.ExamineSpellDescriptions &&
		bDungeonMapRevealAll == Other.bDungeonMapRevealAll &&
		bRotateCompassWithCharacter == Other.bRotateCompassWithCharacter &&
		bEnableFindTarget == Other.bEnableFindTarget &&
		bCompassImpassableTerrain == Other.bCompassImpassableTerrain &&
		bCompassContourLines == Other.bCompassContourLines &&
		bWindowDocking == Other.bWindowDocking &&
		bOpenInventoryWhenLooting == Other.bOpenInventoryWhenLooting &&
		bAllowModsProtectedItems == Other.bAllowModsProtectedItems &&
		bFloatingCombatTextHideSelfEvades == Other.bFloatingCombatTextHideSelfEvades &&
		bFloatingCombatTextHideNoDamageTaken == Other.bFloatingCombatTextHideNoDamageTaken &&
		bFloatingCombatTextHideSelfResists == Other.bFloatingCombatTextHideSelfResists &&
		bFloatingCombatTextHideTargetEvades == Other.bFloatingCombatTextHideTargetEvades &&
		bFloatingCombatTextHideNoDamageDealt == Other.bFloatingCombatTextHideNoDamageDealt &&
		bFloatingCombatTextHideTargetResists == Other.bFloatingCombatTextHideTargetResists &&
		bNameplateHostiles == Other.bNameplateHostiles &&
		bNameplatePlayers == Other.bNameplatePlayers &&
		bNameplateNpcs == Other.bNameplateNpcs &&
		NameplateVisibility == Other.NameplateVisibility &&
		FMath::IsNearlyEqual(NameplateDistance, Other.NameplateDistance) &&
		NameplateEstimatedEffects == Other.NameplateEstimatedEffects &&
		FMath::IsNearlyEqual(NameplateEffectIconSize, Other.NameplateEffectIconSize) &&
		bLowHealthWarning == Other.bLowHealthWarning &&
		FMath::IsNearlyEqual(LowHealthWarningThreshold, Other.LowHealthWarningThreshold) &&
		FMath::IsNearlyEqual(TextScale, Other.TextScale) &&
		CursorSizePercent == Other.CursorSizePercent &&
		bHighContrastUi == Other.bHighContrastUi &&
		bHighlightUnclimbableSlopes == Other.bHighlightUnclimbableSlopes &&
		bHighlightImpassableWater == Other.bHighlightImpassableWater &&
		FMath::IsNearlyEqual(TerrainHighlightDistance, Other.TerrainHighlightDistance) &&
		SlopeHighlightColor == Other.SlopeHighlightColor &&
		WaterHighlightColor == Other.WaterHighlightColor &&
		FMath::IsNearlyEqual(TerrainHighlightOpacity, Other.TerrainHighlightOpacity) &&
		UiStyle == Other.UiStyle &&
		AcuiGround == Other.AcuiGround &&
		FMath::IsNearlyEqual(MattekarEffectsVolume, Other.MattekarEffectsVolume) &&
		FMath::IsNearlyEqual(WorldVolume, Other.WorldVolume) &&
		FMath::IsNearlyEqual(AmbienceVolume, Other.AmbienceVolume) &&
		FMath::IsNearlyEqual(WeatherVolume, Other.WeatherVolume) &&
		FMath::IsNearlyEqual(InterfaceVolume, Other.InterfaceVolume) &&
		FMath::IsNearlyEqual(MusicVolume, Other.MusicVolume) &&
		AudioFidelity == Other.AudioFidelity &&
		bHeadphones3D == Other.bHeadphones3D &&
		bMonoDownmix == Other.bMonoDownmix &&
		bReducedDynamics == Other.bReducedDynamics &&
		bNormalizeEffects == Other.bNormalizeEffects &&
		FMath::IsNearlyEqual(LookHorizontalSensitivity, Other.LookHorizontalSensitivity) &&
		FMath::IsNearlyEqual(LookVerticalSensitivity, Other.LookVerticalSensitivity) &&
		bInvertVerticalLook == Other.bInvertVerticalLook &&
		FMath::IsNearlyEqual(DefaultCameraDistance, Other.DefaultCameraDistance) &&
		Gamepad.Equals(Other.Gamepad) &&
		MattekarModernBehaviours::SettingsEqual(ModernSettings, Other.ModernSettings);
}

FMattekarEngineSettingsValues FMattekarEngineSettingsValues::FromSettings(
	const UGameUserSettings& Settings)
{
	FMattekarEngineSettingsValues Values;
	Values.ReadDisplay(Settings);
	Values.bVSync = Settings.IsVSyncEnabled();
	Values.FrameRateLimit = Settings.GetFrameRateLimit();
	if (const UMattekarGameUserSettings* MattekarSettings = Cast<UMattekarGameUserSettings>(&Settings))
	{
		Values.FrameRateLimit = MattekarSettings->GetForegroundFrameRateLimit();
		Values.BackgroundFrameRateLimit = MattekarSettings->GetBackgroundFrameRateLimit();
	}
	float Normalized = 0.0f;
	float Min = MattekarResolutionScale::Min;
	float Max = MattekarResolutionScale::Max;
	Settings.GetResolutionScaleInformationEx(
		Normalized, Values.ResolutionScale, Min, Max);
	Values.ResolutionScale = MattekarResolutionScale::Normalize(
		Values.ResolutionScale, Min, Max);
	Values.ViewDistanceQuality = Settings.GetViewDistanceQuality();
	Values.AntiAliasingQuality = Settings.GetAntiAliasingQuality();
	Values.ShadowQuality = Settings.GetShadowQuality();
	Values.GlobalIlluminationQuality = Settings.GetGlobalIlluminationQuality();
	Values.ReflectionQuality = Settings.GetReflectionQuality();
	Values.PostProcessQuality = Settings.GetPostProcessingQuality();
	Values.TextureQuality = Settings.GetTextureQuality();
	Values.EffectsQuality = Settings.GetVisualEffectQuality();
	Values.FoliageQuality = Settings.GetFoliageQuality();
	Values.ShadingQuality = Settings.GetShadingQuality();
	Values.LandscapeQuality = Settings.GetLandscapeQuality();
	Values.Validate();
	return Values;
}

void FMattekarEngineSettingsValues::ReadDisplay(const UGameUserSettings& Settings)
{
	const EWindowMode::Type Mode = Settings.GetFullscreenMode();
	const FIntPoint Current = Settings.GetScreenResolution();
	DesktopResolution = Settings.GetDesktopResolution();
	if (const UMattekarGameUserSettings* MattekarSettings = Cast<UMattekarGameUserSettings>(&Settings))
	{
		FullscreenResolution = MattekarSettings->GetLastResolution(EWindowMode::Fullscreen);
		WindowedResolution = MattekarSettings->GetLastResolution(EWindowMode::Windowed);
		DesktopResolution = MattekarSettings->GetGameDesktopResolution();
	}
	if (Mode != EWindowMode::WindowedFullscreen && MattekarDisplaySize::IsUsable(Current))
	{
		(Mode == EWindowMode::Fullscreen ? FullscreenResolution : WindowedResolution) = Current;
	}
	SetDisplayMode(static_cast<int32>(Mode));
}

void FMattekarEngineSettingsValues::CopyDisplay(const FMattekarEngineSettingsValues& Other)
{
	Resolution = Other.Resolution;
	DisplayMode = Other.DisplayMode;
	FullscreenResolution = Other.FullscreenResolution;
	WindowedResolution = Other.WindowedResolution;
	DesktopResolution = Other.DesktopResolution;
}

void FMattekarEngineSettingsValues::SetDisplayMode(int32 Value)
{
	DisplayMode = FMath::Clamp(Value, 0, 2);
	const EWindowMode::Type Mode = static_cast<EWindowMode::Type>(DisplayMode);
	Resolution = MattekarDisplaySize::ForMode(Mode,
		Mode == EWindowMode::Fullscreen ? FullscreenResolution : WindowedResolution, DesktopResolution);
}

bool FMattekarEngineSettingsValues::SetResolution(FIntPoint Value)
{
	if (IsBorderless() || !MattekarDisplaySize::IsUsable(Value))
	{
		return false;
	}
	Resolution = Value;
	(DisplayMode == static_cast<int32>(EWindowMode::Fullscreen) ? FullscreenResolution : WindowedResolution) = Value;
	return true;
}

void FMattekarEngineSettingsValues::ApplyNonResolution(
	UGameUserSettings& Settings) const
{
	Settings.SetVSyncEnabled(bVSync);
	Settings.SetFrameRateLimit(FMath::Max(FrameRateLimit, 0.0f));
	if (UMattekarGameUserSettings* MattekarSettings = Cast<UMattekarGameUserSettings>(&Settings))
	{
		MattekarSettings->SetForegroundFrameRateLimit(FrameRateLimit);
		MattekarSettings->SetBackgroundFrameRateLimit(BackgroundFrameRateLimit);
	}
	Settings.SetResolutionScaleValueEx(ResolutionScale);
	Settings.SetViewDistanceQuality(ViewDistanceQuality);
	Settings.SetAntiAliasingQuality(AntiAliasingQuality);
	Settings.SetShadowQuality(ShadowQuality);
	Settings.SetGlobalIlluminationQuality(GlobalIlluminationQuality);
	Settings.SetReflectionQuality(ReflectionQuality);
	Settings.SetPostProcessingQuality(PostProcessQuality);
	Settings.SetTextureQuality(TextureQuality);
	Settings.SetVisualEffectQuality(EffectsQuality);
	Settings.SetFoliageQuality(FoliageQuality);
	Settings.SetShadingQuality(ShadingQuality);
	Settings.SetLandscapeQuality(LandscapeQuality);
	Settings.ApplyNonResolutionSettings();
}

void FMattekarEngineSettingsValues::ApplyResolution(
	UGameUserSettings& Settings) const
{
	Settings.SetFullscreenMode(static_cast<EWindowMode::Type>(DisplayMode));
	Settings.SetScreenResolution(Resolution);
	Settings.ApplyResolutionSettings(false);
}

void FMattekarEngineSettingsValues::Validate()
{
	Resolution.X = FMath::Clamp(Resolution.X, MattekarDisplaySize::MinWidth, 16384);
	Resolution.Y = FMath::Clamp(Resolution.Y, MattekarDisplaySize::MinHeight, 16384);
	DisplayMode = FMath::Clamp(DisplayMode, 0, 2);
	FrameRateLimit = MattekarFrameRate::NormalizeForeground(FrameRateLimit);
	BackgroundFrameRateLimit = MattekarFrameRate::Normalize(BackgroundFrameRateLimit);
	ResolutionScale = MattekarResolutionScale::Normalize(ResolutionScale);
	ViewDistanceQuality = FMath::Clamp(ViewDistanceQuality, 0, 3);
	AntiAliasingQuality = FMath::Clamp(AntiAliasingQuality, 0, 3);
	ShadowQuality = FMath::Clamp(ShadowQuality, 0, 3);
	GlobalIlluminationQuality = FMath::Clamp(GlobalIlluminationQuality, 0, 3);
	ReflectionQuality = FMath::Clamp(ReflectionQuality, 0, 3);
	PostProcessQuality = FMath::Clamp(PostProcessQuality, 0, 3);
	TextureQuality = FMath::Clamp(TextureQuality, 0, 3);
	EffectsQuality = FMath::Clamp(EffectsQuality, 0, 3);
	FoliageQuality = FMath::Clamp(FoliageQuality, 0, 3);
	ShadingQuality = FMath::Clamp(ShadingQuality, 0, 3);
	LandscapeQuality = FMath::Clamp(LandscapeQuality, 0, 3);
}

bool FMattekarLocalSettingsValues::GraphicsEquals(const FMattekarLocalSettingsValues& Other) const
{
	return WeatherQuality == Other.WeatherQuality && bSurfaceDetailEnabled == Other.bSurfaceDetailEnabled &&
		BiomeDressingQuality == Other.BiomeDressingQuality && WaterQuality == Other.WaterQuality &&
		CharacterDetail == Other.CharacterDetail && Upscaler == Other.Upscaler &&
		LowLatencyMode == Other.LowLatencyMode && DlssFrameGeneration == Other.DlssFrameGeneration &&
		FsrFrameGeneration == Other.FsrFrameGeneration && XessFrameGeneration == Other.XessFrameGeneration &&
		bAutoExposureEnabled == Other.bAutoExposureEnabled && bDepthOfFieldEnabled == Other.bDepthOfFieldEnabled &&
		NightMode == Other.NightMode && DungeonMode == Other.DungeonMode &&
		UnfocusedMode == Other.UnfocusedMode && bLetScreenTurnOff == Other.bLetScreenTurnOff;
}

bool FMattekarEngineSettingsValues::Equals(
	const FMattekarEngineSettingsValues& Other) const
{
	return DisplayEquals(Other) && bVSync == Other.bVSync &&
		FMath::IsNearlyEqual(FrameRateLimit, Other.FrameRateLimit) &&
		FMath::IsNearlyEqual(BackgroundFrameRateLimit, Other.BackgroundFrameRateLimit) &&
		FMath::IsNearlyEqual(ResolutionScale, Other.ResolutionScale) &&
		ViewDistanceQuality == Other.ViewDistanceQuality &&
		AntiAliasingQuality == Other.AntiAliasingQuality &&
		ShadowQuality == Other.ShadowQuality &&
		GlobalIlluminationQuality == Other.GlobalIlluminationQuality &&
		ReflectionQuality == Other.ReflectionQuality &&
		PostProcessQuality == Other.PostProcessQuality &&
		TextureQuality == Other.TextureQuality &&
		EffectsQuality == Other.EffectsQuality &&
		FoliageQuality == Other.FoliageQuality &&
		ShadingQuality == Other.ShadingQuality &&
		LandscapeQuality == Other.LandscapeQuality;
}

bool FMattekarEngineSettingsValues::DisplayEquals(
	const FMattekarEngineSettingsValues& Other) const
{
	return DisplayMode == Other.DisplayMode && (IsBorderless() || Resolution == Other.Resolution);
}

int32 FMattekarEngineSettingsValues::UniformQualityLevel() const
{
	// Shading has no row (#4714: nothing in Mattekar uses its tiers), so it never makes the groups Custom; it
	// follows Overall Quality through SetQualityLevel.
	const int32 Candidate = ViewDistanceQuality;
	return AntiAliasingQuality == Candidate && ShadowQuality == Candidate &&
		GlobalIlluminationQuality == Candidate && ReflectionQuality == Candidate &&
		PostProcessQuality == Candidate && TextureQuality == Candidate &&
		EffectsQuality == Candidate && FoliageQuality == Candidate &&
		LandscapeQuality == Candidate
		? Candidate : -1;
}

void FMattekarEngineSettingsValues::SetQualityLevel(int32 Value)
{
	const int32 Safe = FMath::Clamp(Value, 0, 3);
	ViewDistanceQuality = Safe;
	AntiAliasingQuality = Safe;
	ShadowQuality = Safe;
	GlobalIlluminationQuality = Safe;
	ReflectionQuality = Safe;
	PostProcessQuality = Safe;
	TextureQuality = Safe;
	EffectsQuality = Safe;
	FoliageQuality = Safe;
	ShadingQuality = Safe;
	LandscapeQuality = Safe;
}

void UAcSettingsModel::SetCommitted(const FMattekarLocalSettingsValues& Values)
{
	Committed = Values;
	Committed.Validate();
	Draft = Committed;
	bDirty = !DraftEngine.Equals(CommittedEngine) || bBindingDraftDirty || GetChangedGameplayOptions().Num() > 0;
	OnSettingsChanged.Broadcast();
}

void UAcSettingsModel::SetEngineCommitted(
	const FMattekarEngineSettingsValues& Values)
{
	CommittedEngine = Values;
	CommittedEngine.Validate();
	DraftEngine = CommittedEngine;
	bDirty = !Draft.Equals(Committed) || bBindingDraftDirty || GetChangedGameplayOptions().Num() > 0;
	OnSettingsChanged.Broadcast();
}

void UAcSettingsModel::AdoptEngineDisplay(const FMattekarEngineSettingsValues& Values)
{
	if (!DraftEngine.DisplayEquals(CommittedEngine) ||
		(Values.DisplayEquals(CommittedEngine) && Values.Resolution == CommittedEngine.Resolution &&
			Values.DesktopResolution == CommittedEngine.DesktopResolution))
	{
		return;
	}
	CommittedEngine.CopyDisplay(Values);
	DraftEngine.CopyDisplay(Values);
	RefreshDirty();
}

void UAcSettingsModel::SetBindingsCommitted(const FAcInputBindingSet& Values)
{
	FAcInputBindingProfiles Profiles(EAcInputPreset::Modern);
	Profiles.EditActive() = Values;
	SetBindingProfilesCommitted(MoveTemp(Profiles));
}

void UAcSettingsModel::SetBindingProfilesCommitted(FAcInputBindingProfiles Values)
{
	Values.ValidateAndRepair();
	CommittedBindingProfiles = MoveTemp(Values);
	DraftBindingProfiles = CommittedBindingProfiles;
	++BindingsRevision;
	bBindingDraftDirty = false;
	bDirty = !Draft.Equals(Committed) || !DraftEngine.Equals(CommittedEngine) ||
		GetChangedGameplayOptions().Num() > 0;
	OnSettingsChanged.Broadcast();
}

void UAcSettingsModel::EditDraftBindings(TFunctionRef<void(FAcInputBindingSet&)> Edit)
{
	Edit(DraftBindingProfiles.EditActive());
	UpdateBindingDraftRevision();
}

void UAcSettingsModel::SelectDraftBindingProfile(int32 Index)
{
	if (DraftBindingProfiles.Select(Index))
	{
		UpdateBindingDraftRevision();
		RefreshDirty();
	}
}

void UAcSettingsModel::SelectDraftBindingPreset(EAcInputPreset Preset)
{
	if (DraftBindingProfiles.SelectPreset(Preset))
	{
		UpdateBindingDraftRevision();
		RefreshDirty();
	}
}

bool UAcSettingsModel::SaveDraftBindingProfile(FString Name)
{
	FText Error;
	if (!DraftBindingProfiles.SaveAs(MoveTemp(Name), CommittedBindingProfiles, Error))
	{
		SetStatus(Error);
		return false;
	}
	UpdateBindingDraftRevision();
	SetStatus(FText::GetEmpty());
	RefreshDirty();
	return true;
}

void UAcSettingsModel::UpdateBindingDraftRevision()
{
	++BindingsRevision;
	// Binding equality is only needed after binding edits, never on a graphics or audio slider drag.
	bBindingDraftDirty = !DraftBindingProfiles.Equals(CommittedBindingProfiles);
}

int32 UAcSettingsModel::GetDraftOverallPreset() const
{
	const int32 Quality = DraftEngine.UniformQualityLevel();
	if (Quality < 0)
	{
		return -1;
	}
	const EAcWeatherQuality ExpectedWeather = Quality == 0
		? EAcWeatherQuality::Low
		: Quality == 3 ? EAcWeatherQuality::Ultra : EAcWeatherQuality::High;
	const EAcBiomeDressingQuality ExpectedBiome =
		static_cast<EAcBiomeDressingQuality>(Quality + 1);
	const EAcWaterQuality ExpectedWater = static_cast<EAcWaterQuality>(Quality);
	const EAcCharacterDetail ExpectedCharacterDetail = static_cast<EAcCharacterDetail>(Quality);
	return Draft.WeatherQuality == ExpectedWeather &&
		Draft.BiomeDressingQuality == ExpectedBiome &&
		Draft.WaterQuality == ExpectedWater &&
		Draft.CharacterDetail == ExpectedCharacterDetail ? Quality : -1;
}

void UAcSettingsModel::SetDraftOverallPreset(int32 Value)
{
	const int32 Safe = FMath::Clamp(Value, 0, 3);
	DraftEngine.SetQualityLevel(Safe);
	Draft.WeatherQuality = Safe == 0 ? EAcWeatherQuality::Low
		: Safe == 3 ? EAcWeatherQuality::Ultra : EAcWeatherQuality::High;
	Draft.BiomeDressingQuality = static_cast<EAcBiomeDressingQuality>(Safe + 1);
	Draft.WaterQuality = static_cast<EAcWaterQuality>(Safe);
	Draft.CharacterDetail = static_cast<EAcCharacterDetail>(Safe);
	// ADR 0042: the tier picks the upscaler quality mode through the internal resolution.
	DraftEngine.ResolutionScale = MattekarResolutionScale::Normalize(
		AcUpscalerPolicy::TierResolutionPercent(Safe, DraftUsesVendorUpscaler()));
	RefreshDirty();
}

bool UAcSettingsModel::DraftUsesVendorUpscaler() const
{
	AcUpscalerPolicy::FAvailability Availability;
	Availability.bDlssSupported = bDlssSupportedOnThisMachine;
	Availability.bFsrSupported = bFsrSupportedOnThisMachine;
	Availability.bXessSupported = bXessSupportedOnThisMachine;
	Availability.bXessPreferredByAuto = bXessPreferredByAutoOnThisMachine;
	return AcUpscalerPolicy::Resolve(Draft.Upscaler, Availability) != EAcUpscaler::TSR;
}

bool UAcSettingsModel::SetDraftPresentationProfile(
	EMattekarPresentationProfile Value)
{
	if (Value == EMattekarPresentationProfile::Custom ||
		!StaticEnum<EMattekarPresentationProfile>()->IsValidEnumValue(
			static_cast<int64>(Value)))
	{
		return false;
	}
	Draft.Renditions = FMattekarRenditionSelection::Uniform(
		static_cast<EMattekarRendition>(Value));
	RefreshDirty();
	return true;
}

void UAcSettingsModel::RefreshDirty()
{
	Draft.Validate();
	bDirty = !Draft.Equals(Committed) || !DraftEngine.Equals(CommittedEngine) ||
		bBindingDraftDirty ||
		GetChangedGameplayOptions().Num() > 0;
	OnSettingsChanged.Broadcast();
}

void UAcSettingsModel::AdoptDungeonMapRevealAll(bool bValue)
{
	if (Draft.bDungeonMapRevealAll == Committed.bDungeonMapRevealAll)
	{
		Draft.bDungeonMapRevealAll = bValue;
	}
	Committed.bDungeonMapRevealAll = bValue;
	RefreshDirty();
}

void UAcSettingsModel::RestoreDraft()
{
	Draft = Committed;
	DraftEngine = CommittedEngine;
	DraftBindingProfiles = CommittedBindingProfiles;
	bBindingDraftDirty = false;
	++BindingsRevision;
	if (!bGameplayApplyPending)
	{
		GameplayDraft = GameplayCommitted;
	}
	bDirty = GetChangedGameplayOptions().Num() > 0;
	// Preserve a confirmation the player has not seen yet. An asynchronous apply can
	// finish while the settings surface is closed; the next open runs RestoreDraft before
	// the line can display, and unconditionally clearing here meant the result was lost
	// (issue 435). A status that has already been shown is stale and still cleared.
	if (!HasUnpresentedStatus())
	{
		AssignStatus(FText::GetEmpty(), false);
	}
	OnSettingsChanged.Broadcast();
}

void UAcSettingsModel::SetDefaultsDraft()
{
	UMattekarPlayerSettings* Defaults = NewObject<UMattekarPlayerSettings>(this);
	Defaults->ResetPlayerFacingDefaults();
	Draft = FMattekarLocalSettingsValues::FromSettings(*Defaults);
	DraftEngine = CommittedEngine;
	DraftEngine.bVSync = false;
	DraftEngine.FrameRateLimit = MattekarFrameRate::MatchDisplay;
	DraftEngine.BackgroundFrameRateLimit = 0.0f;
	DraftEngine.SetQualityLevel(2);
	// Defaults are the High tier, including its upscaler quality mode (ADR 0042).
	DraftEngine.ResolutionScale = MattekarResolutionScale::Normalize(
		AcUpscalerPolicy::TierResolutionPercent(2, DraftUsesVendorUpscaler()));
	// #3699: the bindings this machine's accounts start from (the first-run prompt's preset).
	const EAcInputPreset Preset = GetDefault<UMattekarPlayerSettings>()->GetDefaultKeybindPreset();
	EditDraftBindings([Preset](FAcInputBindingSet& Bindings) { Bindings.ResetToPreset(Preset); });
	if (!bGameplayApplyPending)
	{
		GameplayDraft = GameplayDefaults;
	}
	RefreshDirty();
}

void UAcSettingsModel::AssignStatus(const FText& Value, bool bTransient)
{
	StatusText = Value;
	bStatusTransient = bTransient && !Value.IsEmpty();
	++StatusSerial;
}

void UAcSettingsModel::SetStatus(const FText& Value, bool bTransient)
{
	AssignStatus(Value, bTransient);
	OnSettingsChanged.Broadcast();
}

void UAcSettingsModel::SetDeepLink(FName CategoryId, FName SettingId)
{
	SelectedCategory = CategoryId.IsNone() ? FName(TEXT("Interface")) : CategoryId;
	SelectedSetting = SettingId;
	OnSettingsChanged.Broadcast();
}

void UAcSettingsModel::SetGameplayApplyPending(bool bValue)
{
	if (bGameplayApplyPending != bValue)
	{
		bGameplayApplyPending = bValue;
		OnSettingsChanged.Broadcast();
	}
}

void UAcSettingsModel::SetGameplaySnapshot(
	uint32 BridgeEpoch, uint32 PlayerEpoch, uint32 PlayerIid,
	uint64 Generation, uint64 SupportedBits, uint64 NativeValueBits,
	uint64 NativeDefaultBits)
{
	const bool bIdentityChanged = GameplayBridgeEpoch != BridgeEpoch ||
		GameplayPlayerEpoch != PlayerEpoch || GameplayPlayerIid != PlayerIid;
	TMap<FName, bool> NextCommitted;
	TMap<FName, bool> NextDefaults;
	for (const FAcPlayerOptionDefinition& Definition :
		AcPlayerOptionCatalog::Entries())
	{
		const uint64 Bit = uint64{1} << Definition.NativeOptionId;
		if ((SupportedBits & Bit) == 0u)
		{
			continue;
		}
		NextCommitted.Add(Definition.Id,
			AcPlayerOptionCatalog::ToPlayerValue(
				Definition, (NativeValueBits & Bit) != 0u));
		NextDefaults.Add(Definition.Id,
			AcPlayerOptionCatalog::ToPlayerValue(
				Definition, (NativeDefaultBits & Bit) != 0u));
	}
	TMap<FName, bool> NextDraft = GameplayDraft;
	for (const TPair<FName, bool>& Entry : NextCommitted)
	{
		const bool* PreviousCommitted = GameplayCommitted.Find(Entry.Key);
		const bool* PreviousDraft = GameplayDraft.Find(Entry.Key);
		const bool bHadLocalEdit = !bIdentityChanged && PreviousCommitted != nullptr &&
			PreviousDraft != nullptr && *PreviousCommitted != *PreviousDraft;
		if (!bHadLocalEdit)
		{
			NextDraft.Add(Entry.Key, Entry.Value);
		}
	}
	for (auto It = NextDraft.CreateIterator(); It; ++It)
	{
		if (!NextCommitted.Contains(It.Key()))
		{
			It.RemoveCurrent();
		}
	}
	GameplayCommitted = MoveTemp(NextCommitted);
	GameplayDefaults = MoveTemp(NextDefaults);
	GameplayDraft = MoveTemp(NextDraft);
	GameplayBridgeEpoch = BridgeEpoch;
	GameplayPlayerEpoch = PlayerEpoch;
	GameplayPlayerIid = PlayerIid;
	GameplayGeneration = Generation;
	bGameplayAvailable = GameplayCommitted.Num() > 0;
	RefreshDirty();
}

bool UAcSettingsModel::GetGameplayDraftValue(
	FName Id, bool& OutValue) const
{
	if (const bool* Found = GameplayDraft.Find(Id))
	{
		OutValue = *Found;
		return true;
	}
	return false;
}

bool UAcSettingsModel::GetGameplayCommittedValue(
	FName Id, bool& OutValue) const
{
	if (const bool* Found = GameplayCommitted.Find(Id))
	{
		OutValue = *Found;
		return true;
	}
	return false;
}

bool UAcSettingsModel::GetGameplayDefaultValue(
	FName Id, bool& OutValue) const
{
	if (const bool* Found = GameplayDefaults.Find(Id))
	{
		OutValue = *Found;
		return true;
	}
	return false;
}

bool UAcSettingsModel::SetGameplayDraftValue(FName Id, bool bValue)
{
	if (bGameplayApplyPending || !GameplayCommitted.Contains(Id))
	{
		return false;
	}
	GameplayDraft.Add(Id, bValue);
	RefreshDirty();
	return true;
}

TArray<FName> UAcSettingsModel::GetChangedGameplayOptions() const
{
	TArray<FName> Result;
	for (const FAcPlayerOptionDefinition& Definition :
		AcPlayerOptionCatalog::Entries())
	{
		if (Definition.Section == EAcPlayerOptionSection::CombatPanel ||
			Definition.Section == EAcPlayerOptionSection::OriginalViewCharacter)
		{
			continue;
		}
		const bool* CommittedValue = GameplayCommitted.Find(Definition.Id);
		const bool* DraftValue = GameplayDraft.Find(Definition.Id);
		if (CommittedValue != nullptr && DraftValue != nullptr &&
			*CommittedValue != *DraftValue)
		{
			Result.Add(Definition.Id);
		}
	}
	return Result;
}

void UAcSettingsModel::CommitGameplayOption(FName Id, bool bValue)
{
	if (GameplayCommitted.Contains(Id))
	{
		GameplayCommitted.Add(Id, bValue);
		GameplayDraft.Add(Id, bValue);
		RefreshDirty();
	}
}

void UAcSettingsModel::ClearGameplaySnapshot()
{
	GameplayCommitted.Reset();
	GameplayDraft.Reset();
	GameplayDefaults.Reset();
	GameplayBridgeEpoch = 0u;
	GameplayPlayerEpoch = 0u;
	GameplayPlayerIid = 0u;
	GameplayGeneration = 0u;
	bGameplayAvailable = false;
	bGameplayApplyPending = false;
	RefreshDirty();
}
