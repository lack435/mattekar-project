// Value-level UMattekarPlayerSettings members: validation/clamping, the player-facing
// defaults and the rendition-selection accessors. Persistence lives in
// MattekarPlayerSettings.cpp and the user-layer codec in MattekarPlayerSettingsMigration.cpp.
#include "MattekarPlayerSettings.h"
#include "MattekarSeasonChoice.h"
#include "AcInputActionCatalog.h"

#include "AcSettingsModel.h"
#include "AcUiTheme.h"

FMattekarRenditionSelection FMattekarRenditionSelection::Uniform(
	EMattekarRendition Rendition)
{
	FMattekarRenditionSelection Result;
	Result.WorldArt = Rendition;
	Result.Characters = Rendition;
	Result.Animation = Rendition;
	Result.Effects = Rendition;
	Result.InterfaceArt = Rendition;
	Result.AudioSources = Rendition;
	Result.Environment = Rendition;
	Result.Water = Rendition;
	return Result;
}

EMattekarPresentationProfile FMattekarRenditionSelection::DeriveProfile() const
{
	const EMattekarRendition Candidate = WorldArt;
	if (Characters != Candidate || Animation != Candidate || Effects != Candidate ||
		InterfaceArt != Candidate || AudioSources != Candidate ||
		Environment != Candidate || Water != Candidate)
	{
		return EMattekarPresentationProfile::Custom;
	}
	switch (Candidate)
	{
	case EMattekarRendition::Classic:
		return EMattekarPresentationProfile::Classic;
	case EMattekarRendition::Restored:
		return EMattekarPresentationProfile::Restored;
	case EMattekarRendition::Remastered:
		return EMattekarPresentationProfile::Remastered;
	default:
		return EMattekarPresentationProfile::Custom;
	}
}

bool FMattekarRenditionSelection::operator==(
	const FMattekarRenditionSelection& Other) const
{
	return WorldArt == Other.WorldArt && Characters == Other.Characters &&
		Animation == Other.Animation && Effects == Other.Effects &&
		InterfaceArt == Other.InterfaceArt && AudioSources == Other.AudioSources &&
		Environment == Other.Environment && Water == Other.Water;
}

void UMattekarPlayerSettings::ValidateValues()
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
	BrightnessEV = FMath::IsFinite(BrightnessEV) ? FMath::Clamp(BrightnessEV,
		FMattekarLocalSettingsValues::MinBrightnessEV, FMattekarLocalSettingsValues::MaxBrightnessEV) : 0.0f;
	if (!StaticEnum<EAcNightMode>()->IsValidEnumValue(static_cast<int64>(NightMode)))
	{
		NightMode = EAcNightMode::Moody;
	}
	if (SeasonSetting.Mode > EAcSeasonMode::Off || SeasonSetting.Pace > EAcSeasonPace::SixHours ||
		SeasonSetting.Chosen > EAcCalendarSeason::Autumn)
	{
		SetSeasonSetting(FAcSeasonSetting{});
	}
	if (!StaticEnum<EAcDungeonMode>()->IsValidEnumValue(static_cast<int64>(DungeonMode)))
	{
		DungeonMode = EAcDungeonMode::Moody;
	}
	if (!StaticEnum<EAcUnfocusedMode>()->IsValidEnumValue(static_cast<int64>(UnfocusedMode)))
	{
		UnfocusedMode = EAcUnfocusedMode::Full;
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
	if (!StaticEnum<EAcWorldTooltipAnchor>()->IsValidEnumValue(static_cast<int64>(WorldTooltipAnchor)))
	{
		WorldTooltipAnchor = EAcWorldTooltipAnchor::BottomRight;
	}
	if (!StaticEnum<EAcExamineSpellDescriptions>()->IsValidEnumValue(static_cast<int64>(ExamineSpellDescriptions)))
	{
		ExamineSpellDescriptions = EAcExamineSpellDescriptions::AtEnd;
	}
	if (OriginalViewChatFontSize > EAcChatFontSize::ExtraLarge)
	{
		OriginalViewChatFontSize = EAcChatFontSize::Small;
	}
	if (!StaticEnum<EAcFloatingCombatText>()->IsValidEnumValue(static_cast<int64>(FloatingCombatText)))
	{
		FloatingCombatText = EAcFloatingCombatText::Both;
	}
	if (!StaticEnum<EAcNameplateVisibility>()->IsValidEnumValue(static_cast<int64>(NameplateVisibility)))
	{
		NameplateVisibility = EAcNameplateVisibility::LineOfSightAndHurt;
	}
	NameplateDistance = FMath::IsFinite(NameplateDistance)
		? FMath::Clamp(NameplateDistance, FMattekarLocalSettingsValues::MinNameplateDistance,
			FMattekarLocalSettingsValues::MaxNameplateDistance)
		: FMattekarLocalSettingsValues::DefaultNameplateDistance;
	if (!StaticEnum<EAcNameplateEstimatedEffects>()->IsValidEnumValue(static_cast<int64>(NameplateEstimatedEffects)))
	{
		NameplateEstimatedEffects = EAcNameplateEstimatedEffects::Off;
	}
	NameplateEffectIconSize = FMath::IsFinite(NameplateEffectIconSize)
		? FMath::Clamp(NameplateEffectIconSize, FMattekarLocalSettingsValues::MinNameplateEffectIconSize,
			FMattekarLocalSettingsValues::MaxNameplateEffectIconSize)
		: FMattekarLocalSettingsValues::DefaultNameplateEffectIconSize;
	LowHealthWarningThreshold = FMath::IsFinite(LowHealthWarningThreshold)
		? FMath::Clamp(LowHealthWarningThreshold, FMattekarLocalSettingsValues::MinLowHealthWarningThreshold,
			FMattekarLocalSettingsValues::MaxLowHealthWarningThreshold)
		: FMattekarLocalSettingsValues::DefaultLowHealthWarningThreshold;
	SetTerrainHighlightDistance(TerrainHighlightDistance);
	SetSlopeHighlightColor(SlopeHighlightColor);
	SetWaterHighlightColor(WaterHighlightColor);
	SetTerrainHighlightOpacity(TerrainHighlightOpacity);
	UiScale = FMath::Clamp(UiScale, FMattekarLocalSettingsValues::MinUiScale,
		FMattekarLocalSettingsValues::MaxUiScale);
	RynthWindowSize = FMath::IsFinite(RynthWindowSize)
		? FMath::Clamp(RynthWindowSize, FMattekarLocalSettingsValues::MinRynthWindowSize,
			FMattekarLocalSettingsValues::MaxRynthWindowSize)
		: FMattekarLocalSettingsValues::DefaultRynthWindowSize;
	TextScale = FMath::Clamp(TextScale, FMattekarLocalSettingsValues::MinTextScale,
		FMattekarLocalSettingsValues::MaxTextScale);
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
		? FMath::Clamp(DefaultCameraDistance, FMattekarLocalSettingsValues::MinDefaultCameraDistance,
			FMattekarLocalSettingsValues::MaxDefaultCameraDistance)
		: FMattekarLocalSettingsValues::DefaultDefaultCameraDistance;
	SetGamepad(GetGamepad().Validated());
	const auto ValidRendition = [](EMattekarRendition& Value)
	{
		if (!StaticEnum<EMattekarRendition>()->IsValidEnumValue(
			static_cast<int64>(Value)))
		{
			Value = EMattekarRendition::Classic;
		}
	};
	ValidRendition(WorldArtRendition);
	ValidRendition(CharactersRendition);
	ValidRendition(AnimationRendition);
	ValidRendition(EffectsRendition);
	ValidRendition(InterfaceArtRendition);
	ValidRendition(AudioSourcesRendition);
	ValidRendition(EnvironmentRendition);
	ValidRendition(WaterRendition);
	if (!StaticEnum<EMattekarProfileOriginV1>()->IsValidEnumValue(
		static_cast<int64>(ProfileOriginV1)))
	{
		ProfileOriginV1 = EMattekarProfileOriginV1::MigratedPreV5;
	}
	if (SettingsSchemaVersion < 0 || SettingsSchemaVersion > CurrentSchemaVersion)
	{
		SettingsSchemaVersion = CurrentSchemaVersion;
	}
}

EAcInputPreset UMattekarPlayerSettings::GetDefaultKeybindPreset() const
{
	return DefaultKeybindPreset == static_cast<uint8>(EAcInputPreset::Classic)
		? EAcInputPreset::Classic : EAcInputPreset::Modern;
}

void UMattekarPlayerSettings::SetDefaultKeybindPreset(EAcInputPreset Value)
{
	DefaultKeybindPreset = static_cast<uint8>(Value);
}

EAcUiStyle UMattekarPlayerSettings::GetUiStyle() const
{
	// 1, the retired Colorful, reads as Mattekar, as any unknown value does.
	if (UiStyle == static_cast<uint8>(EAcUiStyle::Classic))
	{
		return EAcUiStyle::Classic;
	}
	return UiStyle == static_cast<uint8>(EAcUiStyle::Acui) ? EAcUiStyle::Acui : EAcUiStyle::Mattekar;
}

void UMattekarPlayerSettings::SetUiStyle(EAcUiStyle Value)
{
	UiStyle = static_cast<uint8>(Value);
}

EAcUiGround UMattekarPlayerSettings::GetAcuiGround() const
{
	static_assert(static_cast<uint8>(EAcUiGround::Oxblood) == 3, "MattekarPlayerSettings::AcuiGround default assumes Oxblood == 3");
	return AcuiGround < AcUiTheme::GroundCount ? static_cast<EAcUiGround>(AcuiGround) : EAcUiGround::Oxblood;
}

void UMattekarPlayerSettings::SetAcuiGround(EAcUiGround Value)
{
	AcuiGround = static_cast<uint8>(Value);
}

void UMattekarPlayerSettings::SetModernSettings(const FMattekarModernSettings& Value)
{
	ModernSettings = Value;
}

void UMattekarPlayerSettings::SetSeasonSetting(const FAcSeasonSetting& Value, const FAcSeasonPreservedTokens& Preserved)
{
	SeasonSetting = Value;
	PreservedSeasonTokens = MattekarSeasonChoice::KeepPreserved(Value, Preserved);
	bWinterEnabled = Value.Mode == EAcSeasonMode::Choose && Value.Chosen == EAcCalendarSeason::Winter;
}

void UMattekarPlayerSettings::SetTerrainHighlightDistance(float Value)
{
	TerrainHighlightDistance = FMath::IsFinite(Value)
		? FMath::Clamp(Value, MinTerrainHighlightDistance, MaxTerrainHighlightDistance)
		: DefaultTerrainHighlightDistance;
}

void UMattekarPlayerSettings::SetSlopeHighlightColor(EAcTerrainHighlightColor Value)
{
	SlopeHighlightColor = Value <= LastTerrainHighlightColor ? Value : DefaultSlopeHighlightColor;
}

void UMattekarPlayerSettings::SetWaterHighlightColor(EAcTerrainHighlightColor Value)
{
	WaterHighlightColor = Value <= LastTerrainHighlightColor ? Value : DefaultWaterHighlightColor;
}

void UMattekarPlayerSettings::SetTerrainHighlightOpacity(float Value)
{
	TerrainHighlightOpacity = FMath::IsFinite(Value)
		? FMath::Clamp(Value, MinTerrainHighlightOpacity, MaxTerrainHighlightOpacity)
		: DefaultTerrainHighlightOpacity;
}

void UMattekarPlayerSettings::ResetPlayerFacingDefaults()
{
	WeatherQuality = EAcWeatherQuality::High;
	bSurfaceDetailEnabled = true;
	SetSeasonSetting(FAcSeasonSetting{});
	bAutoExposureEnabled = true;
	bDepthOfFieldEnabled = true;
	BrightnessEV = 0.0f;
	NightMode = EAcNightMode::Moody;
	DungeonMode = EAcDungeonMode::Moody;
	UnfocusedMode = EAcUnfocusedMode::Full;
	bLetScreenTurnOff = false;
	BiomeDressingQuality = EAcBiomeDressingQuality::High;
	WaterQuality = EAcWaterQuality::High;
	CharacterDetail = EAcCharacterDetail::High;
	Upscaler = EAcUpscaler::Auto;
	LowLatencyMode = EAcLowLatencyMode::On;
	DlssFrameGeneration = EAcDlssFrameGeneration::Off;
	FsrFrameGeneration = EAcFsrFrameGeneration::Off;
	XessFrameGeneration = EAcXessFrameGeneration::Off;
	bReduceLightningFlashes = false;
	UiScale = 1.0f;
	RynthWindowSize = FMattekarLocalSettingsValues::DefaultRynthWindowSize;
	bHudLayoutLocked = true;
	WorldTooltipAnchor = EAcWorldTooltipAnchor::BottomRight;
	OriginalViewChatFontSize = EAcChatFontSize::Small;
	FloatingCombatText = EAcFloatingCombatText::Both;
	bFloatingCombatTextMisses = true;
	bItemTooltipComparison = false;
	bExaminePreview = false;
	bColorItemsByCantrip = false;
	bRecklessnessOnMissile = false;
	ExamineSpellDescriptions = EAcExamineSpellDescriptions::AtEnd;
	bDungeonMapRevealAll = false;
	bRotateCompassWithCharacter = true;
	bEnableFindTarget = false;
	bCompassImpassableTerrain = true;
	bCompassContourLines = true;
	bWindowDocking = false;
	bOpenInventoryWhenLooting = true;
	bAllowModsProtectedItems = false;
	bFloatingCombatTextHideSelfEvades = false;
	bFloatingCombatTextHideNoDamageTaken = false;
	bFloatingCombatTextHideSelfResists = false;
	bFloatingCombatTextHideTargetEvades = false;
	bFloatingCombatTextHideNoDamageDealt = false;
	bFloatingCombatTextHideTargetResists = false;
	bNameplateHostiles = true;
	bNameplatePlayers = false;
	bNameplateNpcs = false;
	NameplateVisibility = EAcNameplateVisibility::LineOfSightAndHurt;
	NameplateDistance = FMattekarLocalSettingsValues::DefaultNameplateDistance;
	NameplateEstimatedEffects = EAcNameplateEstimatedEffects::Off;
	NameplateEffectIconSize = FMattekarLocalSettingsValues::DefaultNameplateEffectIconSize;
	bLowHealthWarning = true;
	LowHealthWarningThreshold = FMattekarLocalSettingsValues::DefaultLowHealthWarningThreshold;
	TextScale = 1.0f;
	CursorSizePercent = 100;
	bHighContrastUi = false;
	bHighlightUnclimbableSlopes = false;
	bHighlightImpassableWater = false;
	TerrainHighlightDistance = DefaultTerrainHighlightDistance;
	SlopeHighlightColor = DefaultSlopeHighlightColor;
	WaterHighlightColor = DefaultWaterHighlightColor;
	TerrainHighlightOpacity = DefaultTerrainHighlightOpacity;
	UiStyle = 0;
	AcuiGround = static_cast<uint8>(EAcUiGround::Oxblood);
	MattekarEffectsVolume = 1.0f;
	WorldVolume = 1.0f;
	AmbienceVolume = 0.25f;
	WeatherVolume = 1.0f;
	InterfaceVolume = 1.0f;
	MusicVolume = 1.0f;
	AudioFidelity = EAcAudioFidelity::Modern;
	bHeadphones3D = false;
	bMonoDownmix = false;
	bReducedDynamics = false;
	bNormalizeEffects = true;
	LookHorizontalSensitivity = 1.0f;
	LookVerticalSensitivity = 1.0f;
	bInvertVerticalLook = false;
	DefaultCameraDistance = FMattekarLocalSettingsValues::DefaultDefaultCameraDistance;
	SetGamepad({});
	SetRenditionSelection(FMattekarRenditionSelection::Uniform(
		MattekarFreshProfileRendition));
	bReduceEnvironmentalMotion = false;
	ModernSettings.Reset();
	// bBrightnessCalibrated, bKeybindPresetChosen, bUiStyleChosen and DefaultKeybindPreset are kept: Reset to defaults neither re-offers
	// a first-run prompt nor changes the bindings a new account starts from.
	SettingsSchemaVersion = CurrentSchemaVersion;
}

FMattekarRenditionSelection UMattekarPlayerSettings::GetRenditionSelection() const
{
	FMattekarRenditionSelection Result;
	Result.WorldArt = WorldArtRendition;
	Result.Characters = CharactersRendition;
	Result.Animation = AnimationRendition;
	Result.Effects = EffectsRendition;
	Result.InterfaceArt = InterfaceArtRendition;
	Result.AudioSources = AudioSourcesRendition;
	Result.Environment = EnvironmentRendition;
	Result.Water = WaterRendition;
	return Result;
}

void UMattekarPlayerSettings::SetRenditionSelection(
	const FMattekarRenditionSelection& Value)
{
	WorldArtRendition = Value.WorldArt;
	CharactersRendition = Value.Characters;
	AnimationRendition = Value.Animation;
	EffectsRendition = Value.Effects;
	InterfaceArtRendition = Value.InterfaceArt;
	AudioSourcesRendition = Value.AudioSources;
	EnvironmentRendition = Value.Environment;
	WaterRendition = Value.Water;
}

EMattekarPresentationProfile UMattekarPlayerSettings::GetDerivedPresentationProfile() const
{
	return GetRenditionSelection().DeriveProfile();
}

bool UMattekarPlayerSettings::ApplyNamedPresentationProfile(
	EMattekarPresentationProfile Profile)
{
	EMattekarRendition Rendition = EMattekarRendition::Classic;
	switch (Profile)
	{
	case EMattekarPresentationProfile::Classic:
		Rendition = EMattekarRendition::Classic;
		break;
	case EMattekarPresentationProfile::Restored:
		Rendition = EMattekarRendition::Restored;
		break;
	case EMattekarPresentationProfile::Remastered:
		Rendition = EMattekarRendition::Remastered;
		break;
	case EMattekarPresentationProfile::Custom:
	default:
		return false;
	}
	SetRenditionSelection(FMattekarRenditionSelection::Uniform(Rendition));
	return true;
}
