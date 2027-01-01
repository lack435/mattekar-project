#pragma once

#include "CoreMinimal.h"
#include "AcGamepad.h"
#include "AcSeasonTypes.h"
#include "MattekarModernBehaviours.h"
#include "UObject/Object.h"
#include "MattekarPlayerSettings.generated.h"

class FConfigFile;
class UMattekarGameUserSettings;
enum class EAcInputPreset : uint8;
enum class EAcUiStyle : uint8;
enum class EAcUiGround : uint8;
enum class EMattekarSettingsRecoveryOutcome : uint8;

UENUM(BlueprintType)
enum class EAcWeatherQuality : uint8
{
	Off,
	Low,
	High,
	Ultra
};

/** Machine-local density policy for ADR 0030 biome dressing. Values are serialized. */
UENUM(BlueprintType)
enum class EAcBiomeDressingQuality : uint8
{
	Off,
	Low,
	Medium,
	High,
	Ultra
};

/** #1961: which tuned night is in effect. Moody is the tuned darker night (the cvar defaults);
 *  Bright keeps the world readable at night. Values are serialized. */
UENUM(BlueprintType)
enum class EAcNightMode : uint8
{
	Moody,
	Bright
};

/** #7753: which tuned dungeon lighting is in effect. Moody is the tuned darker dungeon (the cvar
 *  defaults); Bright keeps dungeons readable without changing the outdoors. Values are serialized. */
UENUM(BlueprintType)
enum class EAcDungeonMode : uint8
{
	Moody,
	Bright
};

/** Machine-local water presentation quality. Values are serialized. */
UENUM(BlueprintType)
enum class EAcWaterQuality : uint8
{
	Low,
	Medium,
	High,
	Ultra
};

/** Machine-local character detail (#4534): how many triangles remastered creatures, players and NPCs may draw
 *  together, how soon they step down a level, and how far their measured LOD floors relax. Values are serialized. */
UENUM(BlueprintType)
enum class EAcCharacterDetail : uint8
{
	Low,
	Medium,
	High,
	Ultra
};

/** #8437: what Mattekar does when another window has focus. Values are serialized; default is Full. */
UENUM(BlueprintType)
enum class EAcUnfocusedMode : uint8
{
	Full = 0,
	Reduced = 1,
	StatusOnly = 2
};

UENUM(BlueprintType)
enum class EAcAudioFidelity : uint8
{
	Modern,
	Faithful
};

/**
 * Which temporal upscaler reconstructs the frame (ADR 0042). Auto resolves to the best one
 * this machine supports: DLSS, then XeSS on an Intel GPU (with the XeSS test switch on), then
 * FSR, then the engine's TSR. An explicit vendor choice the machine cannot honour falls back the
 * same way. Values are serialized; never reorder them (XeSS, #7892, was added last).
 */
UENUM(BlueprintType)
enum class EAcUpscaler : uint8
{
	Auto = 0,
	DLSS = 1,
	FSR = 2,
	TSR = 3,
	XeSS = 4
};

/** NVIDIA Reflex low-latency mode (ADR 0042). A no-op where Reflex is unsupported. */
UENUM(BlueprintType)
enum class EAcLowLatencyMode : uint8
{
	Off = 0,
	On = 1,
	Boost = 2
};

/**
 * DLSS Frame Generation level (ADR 0042 stage 3): how many frames are presented per rendered
 * frame while DLSS reconstructs. Persisted separately from the FSR level so switching
 * upscalers and back keeps each vendor's choice. A level the GPU cannot generate resolves to
 * the highest it can. Values are serialized; never reorder them.
 */
UENUM(BlueprintType)
enum class EAcDlssFrameGeneration : uint8
{
	Off = 0,
	X2 = 1,
	X3 = 2,
	X4 = 3
};

/** FSR frame interpolation (ADR 0042 stage 3): one generated frame per rendered frame. */
UENUM(BlueprintType)
enum class EAcFsrFrameGeneration : uint8
{
	Off = 0,
	On = 1
};

/**
 * Intel XeSS frame generation (XeFG, #7892): frames presented per rendered frame while XeSS
 * reconstructs. A level the GPU cannot generate resolves to the highest it can. Values are
 * serialized; never reorder them.
 */
UENUM(BlueprintType)
enum class EAcXessFrameGeneration : uint8
{
	Off = 0,
	X2 = 1,
	X3 = 2,
	X4 = 3
};

/**
 * #2209 (ADR 0046 P4, WT-1): where the world tooltip (the name of what is under the pointer) shows.
 * Bottom Right is its HUD zone above the menu bar; At Cursor follows the pointer; Off is retail's
 * ShowTooltips off. Values are serialized; never reorder them.
 */
UENUM(BlueprintType)
enum class EAcWorldTooltipAnchor : uint8
{
	BottomRight = 0,
	AtCursor = 1,
	Off = 2
};

/**
 * #7751: where the target frame's Examine Details put each spell's description. At the End (the default) lists the
 * spells by name near the top and their descriptions together after everything else, as retail's examine panel does;
 * Under Each Spell puts each description under its spell's row; Off shows none. Values are serialized; never reorder
 * them.
 */
UENUM(BlueprintType)
enum class EAcExamineSpellDescriptions : uint8
{
	AtEnd = 0,
	UnderEachSpell = 1,
	Off = 2
};

/** #9967: the terrain highlights' tints (AcTerrainHighlights::GetTint). Values are serialized; never reorder them. */
UENUM(BlueprintType)
enum class EAcTerrainHighlightColor : uint8
{
	Red = 0,
	Orange = 1,
	Yellow = 2,
	SkyBlue = 3,
	Blue = 4,
	Magenta = 5
};

/** Original View chat log sizes, in the order of the retail preference. */
UENUM(BlueprintType)
enum class EAcChatFontSize : uint8
{
	Tiny = 0,
	Small = 1,
	Medium = 2,
	Large = 3,
	ExtraLarge = 4
};

/**
 * #2341 S2: which floating combat numbers show. Outgoing is what the player does to others, Incoming
 * what others do to the player (hidden in first person whatever this says). Values are serialized;
 * never reorder them.
 */
UENUM(BlueprintType)
enum class EAcFloatingCombatText : uint8
{
	Both = 0,
	OutgoingOnly = 1,
	IncomingOnly = 2,
	Off = 3
};

/**
 * #2340: when a wanted nameplate shows. Line of Sight and Hurt (the default, the user's 2) needs both a
 * clear sight line from the camera and known health under full; the others relax one or both. The
 * selected target's plate ignores it. Values are serialized; never reorder them.
 */
UENUM(BlueprintType)
enum class EAcNameplateVisibility : uint8
{
	LineOfSightAndHurt = 0,
	LineOfSight = 1,
	WhenHurt = 2,
	Always = 3
};

/**
 * #2345 (Settings > Interface > Experimental): estimated effects on nameplates. My Casts estimates what the player's
 * own spells put on a creature (from the Magic line and the DAT duration); All Observed adds guesses from the spell
 * effects seen on creatures (S2; on players only harmful ones). Values are serialized; never reorder them.
 */
UENUM(BlueprintType)
enum class EAcNameplateEstimatedEffects : uint8
{
	Off = 0,
	MyCasts = 1,
	AllObserved = 2
};

/** Stable serialized presentation intent. Values are additive; never reorder them. */
UENUM(BlueprintType)
enum class EMattekarRendition : uint8
{
	Classic = 0,
	Restored = 1,
	Remastered = 2
};

/** Derived profile label and named-profile batch action. Custom is never serialized. */
UENUM(BlueprintType)
enum class EMattekarPresentationProfile : uint8
{
	Classic = 0,
	Restored = 1,
	Remastered = 2,
	Custom = 3
};

/** Closed schema-v5 origin marker. This is written only to the generated user layer. */
UENUM()
enum class EMattekarProfileOriginV1 : uint8
{
	FreshV5 = 0,
	MigratedPreV5 = 1
};

/** Every rendition child of a genuinely fresh profile, and Reset to Defaults, starts here
 * (Remastered, ADR 0027 section 3). Existing profiles keep
 * their committed children. Families without Remastered content fall downward when resolved. */
inline constexpr EMattekarRendition MattekarFreshProfileRendition = EMattekarRendition::Remastered;

/** The eight durable rendition-family requests that derive Presentation Profile. */
USTRUCT(BlueprintType)
struct ACBRIDGE_API FMattekarRenditionSelection
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Presentation")
	EMattekarRendition WorldArt = MattekarFreshProfileRendition;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Presentation")
	EMattekarRendition Characters = MattekarFreshProfileRendition;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Presentation")
	EMattekarRendition Animation = MattekarFreshProfileRendition;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Presentation")
	EMattekarRendition Effects = MattekarFreshProfileRendition;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Presentation")
	EMattekarRendition InterfaceArt = MattekarFreshProfileRendition;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Presentation")
	EMattekarRendition AudioSources = MattekarFreshProfileRendition;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Presentation")
	EMattekarRendition Environment = MattekarFreshProfileRendition;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Presentation")
	EMattekarRendition Water = MattekarFreshProfileRendition;

	static FMattekarRenditionSelection Uniform(EMattekarRendition Rendition);
	EMattekarPresentationProfile DeriveProfile() const;
	bool operator==(const FMattekarRenditionSelection& Other) const;
};

/** Mattekar-owned machine-local settings. Never stores client-authoritative values. */
UCLASS(Config = MattekarUser)
class ACBRIDGE_API UMattekarPlayerSettings final : public UObject
{
	GENERATED_BODY()

public:
	static constexpr int32 CurrentSchemaVersion = 7;

	/** Non-null validated values. Before the subsystem loads, class defaults are returned. */
	static UMattekarPlayerSettings* Get();
	/** Load the custom branch, migrate legacy owners once, and validate all values. */
	static bool LoadAndMigrate(FString& OutError, FString& OutWarning);
	/** What the Settings window tells the player after startup had to reconcile the settings files (#10121). */
	static FString GetRecoveryNotice(EMattekarSettingsRecoveryOutcome Outcome);
	/** Generated per-user MattekarUser.ini path, or empty if the branch cannot load. */
	static const FString& GetUserConfigFilename();
	/** Flush shared sections while restoring the last persisted schema-v5 profile fields. */
	static bool FlushUserConfig(FString& OutError);
	/** Serialize and atomically publish both settings owners as one durable pair. */
	static bool CommitCurrentPair(
		UMattekarGameUserSettings& EngineSettings,
		FString& OutError);
	static bool IsMigrationCompleted();
#if WITH_DEV_AUTOMATION_TESTS
	/** Re-read MattekarUser.ini after a test published it directly: re-probes the file and reloads
	 *  it into GConfig, so the next LoadAndMigrate classifies what is on disk (#4537). */
	static bool ReloadUserLayerForProof();
	/** Re-resolve the singleton's season setting and its provenance from the loaded user layer (#8025), after a test
	 *  restored the file and the config properties without running LoadAndMigrate. */
	static bool ReadSeasonChoiceForProof();
	/** Read and validate the complete schema-v5 durable user layer for proof code. */
	static bool ReadUserLayerForProof(
		const FString& Filename,
		FMattekarRenditionSelection& OutRenditions,
		EMattekarProfileOriginV1& OutOrigin);
#endif

	bool SaveValidated(FString& OutError);
	void ValidateValues();
	void ResetPlayerFacingDefaults();
	FMattekarRenditionSelection GetRenditionSelection() const;
	void SetRenditionSelection(const FMattekarRenditionSelection& Value);
	EMattekarPresentationProfile GetDerivedPresentationProfile() const;
	/** Batch-write one named profile. Returns false for Custom without changing a child. */
	bool ApplyNamedPresentationProfile(EMattekarPresentationProfile Profile);

	EAcWeatherQuality GetWeatherQuality() const { return WeatherQuality; }
	bool GetSurfaceDetailEnabled() const { return bSurfaceDetailEnabled; }
	/** ADR 0062 section 11: the saved season setting; UAcSeasonDomain decides whether a season is in effect. */
	const FAcSeasonSetting& GetSeasonSetting() const { return SeasonSetting; }
	/** Unknown season tokens read from disk, each kept until the player changes the part it presents as. */
	const FAcSeasonPreservedTokens& GetPreservedSeasonTokens() const { return PreservedSeasonTokens; }
	/**
	 * The profile holds a season token, or the setting differs from what its legacy checkbox says. A legacy-only
	 * profile whose setting still matches the checkbox saves no token, so an older build's checkbox keeps deciding.
	 * Derived from state, so a failed Apply's rollback returns it to false by itself.
	 */
	bool HasExplicitSeasonChoice() const
	{
		return bSeasonTokenOnDisk || SeasonSetting != LegacySeasonSetting || !PreservedSeasonTokens.IsEmpty();
	}
	bool GetAutoExposureEnabled() const { return bAutoExposureEnabled; }
	bool GetDepthOfFieldEnabled() const { return bDepthOfFieldEnabled; }
	float GetBrightnessEV() const { return BrightnessEV; }
	EAcNightMode GetNightMode() const { return NightMode; }
	EAcDungeonMode GetDungeonMode() const { return DungeonMode; }
	EAcUnfocusedMode GetUnfocusedMode() const { return UnfocusedMode; }
	bool GetLetScreenTurnOff() const { return bLetScreenTurnOff; }
	bool IsBrightnessCalibrated() const { return bBrightnessCalibrated; }
	bool IsKeybindPresetChosen() const { return bKeybindPresetChosen; }
	/** #3699: the preset an account with no saved bindings starts from (an unknown value is Modern). */
	EAcInputPreset GetDefaultKeybindPreset() const;
	bool IsUiStyleChosen() const { return bUiStyleChosen; }
	bool IsUiStyleHintShown() const { return bUiStyleHintShown; }
	bool IsSeasonsNoticeSeen() const { return bSeasonsNoticeSeen; }
	/** #9506: the player has closed the gamepad controls picture before on this computer. */
	bool IsGamepadControlsSeen() const { return bGamepadControlsSeen; }
	/** What a first start leaves for the next ones, should its own check never report. */
	static constexpr int32 FirstStartHardwareChecksLeft = 2;
	/** #10112: how many of the next starts may still check the hardware: see HardwareChecksLeft. */
	int32 GetHardwareChecksLeft() const { return FMath::Clamp(HardwareChecksLeft, 0, FirstStartHardwareChecksLeft); }
	/** #7636: the interface theme (an unknown value is Mattekar). */
	EAcUiStyle GetUiStyle() const;
	/** #8689: the ACUI theme's Background Color (an unknown value is Oxblood). */
	EAcUiGround GetAcuiGround() const;
	EAcBiomeDressingQuality GetBiomeDressingQuality() const { return BiomeDressingQuality; }
	EAcWaterQuality GetWaterQuality() const { return WaterQuality; }
	EAcCharacterDetail GetCharacterDetail() const { return CharacterDetail; }
	EAcUpscaler GetUpscaler() const { return Upscaler; }
	EAcLowLatencyMode GetLowLatencyMode() const { return LowLatencyMode; }
	EAcDlssFrameGeneration GetDlssFrameGeneration() const { return DlssFrameGeneration; }
	EAcFsrFrameGeneration GetFsrFrameGeneration() const { return FsrFrameGeneration; }
	EAcXessFrameGeneration GetXessFrameGeneration() const { return XessFrameGeneration; }
	bool GetReduceLightningFlashes() const { return bReduceLightningFlashes; }
	float GetUiScale() const { return UiScale; }
	float GetRynthWindowSize() const { return RynthWindowSize; }
	bool GetHudLayoutLocked() const { return bHudLayoutLocked; }
	EAcWorldTooltipAnchor GetWorldTooltipAnchor() const { return WorldTooltipAnchor; }
	EAcChatFontSize GetOriginalViewChatFontSize() const { return OriginalViewChatFontSize; }
	bool GetItemTooltipComparison() const { return bItemTooltipComparison; }
	bool GetExaminePreview() const { return bExaminePreview; }
	bool GetColorItemsByCantrip() const { return bColorItemsByCantrip; }
	bool GetRecklessnessOnMissile() const { return bRecklessnessOnMissile; }
	EAcExamineSpellDescriptions GetExamineSpellDescriptions() const { return ExamineSpellDescriptions; }
	bool GetDungeonMapRevealAll() const { return bDungeonMapRevealAll; }
	bool GetRotateCompassWithCharacter() const { return bRotateCompassWithCharacter; }
	bool GetEnableFindTarget() const { return bEnableFindTarget; }
	bool GetCompassImpassableTerrain() const { return bCompassImpassableTerrain; }
	bool GetCompassContourLines() const { return bCompassContourLines; }
	bool GetWindowDocking() const { return bWindowDocking; }
	bool GetOpenInventoryWhenLooting() const { return bOpenInventoryWhenLooting; }
	bool GetAllowModsProtectedItems() const { return bAllowModsProtectedItems; }
	EAcFloatingCombatText GetFloatingCombatText() const { return FloatingCombatText; }
	bool GetFloatingCombatTextMisses() const { return bFloatingCombatTextMisses; }
	bool GetFloatingCombatTextHideSelfEvades() const { return bFloatingCombatTextHideSelfEvades; }
	bool GetFloatingCombatTextHideNoDamageTaken() const { return bFloatingCombatTextHideNoDamageTaken; }
	bool GetFloatingCombatTextHideSelfResists() const { return bFloatingCombatTextHideSelfResists; }
	bool GetFloatingCombatTextHideTargetEvades() const { return bFloatingCombatTextHideTargetEvades; }
	bool GetFloatingCombatTextHideNoDamageDealt() const { return bFloatingCombatTextHideNoDamageDealt; }
	bool GetFloatingCombatTextHideTargetResists() const { return bFloatingCombatTextHideTargetResists; }
	bool GetNameplateHostiles() const { return bNameplateHostiles; }
	bool GetNameplatePlayers() const { return bNameplatePlayers; }
	bool GetNameplateNpcs() const { return bNameplateNpcs; }
	EAcNameplateVisibility GetNameplateVisibility() const { return NameplateVisibility; }
	float GetNameplateDistance() const { return NameplateDistance; }
	EAcNameplateEstimatedEffects GetNameplateEstimatedEffects() const { return NameplateEstimatedEffects; }
	float GetNameplateEffectIconSize() const { return NameplateEffectIconSize; }
	bool GetLowHealthWarning() const { return bLowHealthWarning; }
	float GetLowHealthWarningThreshold() const { return LowHealthWarningThreshold; }
	float GetTextScale() const { return TextScale; }
	int32 GetCursorSizePercent() const { return CursorSizePercent; }
	bool GetHighContrastUi() const { return bHighContrastUi; }
	bool GetHighlightUnclimbableSlopes() const { return bHighlightUnclimbableSlopes; }
	bool GetHighlightImpassableWater() const { return bHighlightImpassableWater; }
	float GetTerrainHighlightDistance() const { return TerrainHighlightDistance; }
	/** Horizontal radius of both terrain highlights, in metres. */
	static constexpr float MinTerrainHighlightDistance = 20.0f;
	static constexpr float MaxTerrainHighlightDistance = 150.0f;
	static constexpr float DefaultTerrainHighlightDistance = 60.0f;
	static constexpr float TerrainHighlightDistanceStep = 5.0f;
	EAcTerrainHighlightColor GetSlopeHighlightColor() const { return SlopeHighlightColor; }
	EAcTerrainHighlightColor GetWaterHighlightColor() const { return WaterHighlightColor; }
	float GetTerrainHighlightOpacity() const { return TerrainHighlightOpacity; }
	static constexpr EAcTerrainHighlightColor DefaultSlopeHighlightColor = EAcTerrainHighlightColor::Red;
	static constexpr EAcTerrainHighlightColor DefaultWaterHighlightColor = EAcTerrainHighlightColor::Magenta;
	static constexpr EAcTerrainHighlightColor LastTerrainHighlightColor = EAcTerrainHighlightColor::Magenta;
	/** Both terrain highlights' opacity, in percent of the normal one (#9967). */
	static constexpr float MinTerrainHighlightOpacity = 40.0f;
	static constexpr float MaxTerrainHighlightOpacity = 130.0f;
	static constexpr float DefaultTerrainHighlightOpacity = 100.0f;
	static constexpr float TerrainHighlightOpacityStep = 10.0f;
	float GetMattekarEffectsVolume() const { return MattekarEffectsVolume; }
	float GetWorldVolume() const { return WorldVolume; }
	float GetAmbienceVolume() const { return AmbienceVolume; }
	float GetWeatherVolume() const { return WeatherVolume; }
	float GetInterfaceVolume() const { return InterfaceVolume; }
	float GetMusicVolume() const { return MusicVolume; }
	EAcAudioFidelity GetAudioFidelity() const { return AudioFidelity; }
	bool GetHeadphones3D() const { return bHeadphones3D; }
	bool GetMonoDownmix() const { return bMonoDownmix; }
	bool GetReducedDynamics() const { return bReducedDynamics; }
	bool GetNormalizeEffects() const { return bNormalizeEffects; }
	float GetLookHorizontalSensitivity() const { return LookHorizontalSensitivity; }
	float GetLookVerticalSensitivity() const { return LookVerticalSensitivity; }
	bool GetInvertVerticalLook() const { return bInvertVerticalLook; }
	float GetDefaultCameraDistance() const { return DefaultCameraDistance; }
	FAcGamepadSettings GetGamepad() const
	{
		return {GamepadLookSensitivity, bGamepadInvertVerticalLook, GamepadStickDeadZone, GamepadVibrationStrength,
			bGamepadLockOnInCombat, bGamepadLightPushWalks, bGamepadShowUse};
	}
	EMattekarRendition GetWorldArtRendition() const { return WorldArtRendition; }
	EMattekarRendition GetCharactersRendition() const { return CharactersRendition; }
	EMattekarRendition GetAnimationRendition() const { return AnimationRendition; }
	EMattekarRendition GetEffectsRendition() const { return EffectsRendition; }
	EMattekarRendition GetInterfaceArtRendition() const { return InterfaceArtRendition; }
	EMattekarRendition GetAudioSourcesRendition() const { return AudioSourcesRendition; }
	EMattekarRendition GetEnvironmentRendition() const { return EnvironmentRendition; }
	EMattekarRendition GetWaterRendition() const { return WaterRendition; }
	bool GetReduceEnvironmentalMotion() const { return bReduceEnvironmentalMotion; }
	EMattekarProfileOriginV1 GetProfileOrigin() const { return ProfileOriginV1; }
	/** ADR 0060: each behaviour's stored box; one with no entry is ticked (MattekarModernBehaviours::IsTicked). */
	const FMattekarModernSettings& GetModernSettings() const { return ModernSettings; }

	void SetWeatherQuality(EAcWeatherQuality Value) { WeatherQuality = Value; }
	void SetSurfaceDetailEnabled(bool bValue) { bSurfaceDetailEnabled = bValue; }
	/** Set the season setting; each of Preserved survives only while the part it presents as is unchanged. */
	void SetSeasonSetting(const FAcSeasonSetting& Value, const FAcSeasonPreservedTokens& Preserved = {});
	void SetAutoExposureEnabled(bool bValue) { bAutoExposureEnabled = bValue; }
	void SetDepthOfFieldEnabled(bool bValue) { bDepthOfFieldEnabled = bValue; }
	void SetBrightnessEV(float Value) { BrightnessEV = Value; }
	void SetNightMode(EAcNightMode Value) { NightMode = Value; }
	void SetDungeonMode(EAcDungeonMode Value) { DungeonMode = Value; }
	void SetUnfocusedMode(EAcUnfocusedMode Value) { UnfocusedMode = Value; }
	void SetLetScreenTurnOff(bool bValue) { bLetScreenTurnOff = bValue; }
	void SetBrightnessCalibrated(bool bValue) { bBrightnessCalibrated = bValue; }
	void SetKeybindPresetChosen(bool bValue) { bKeybindPresetChosen = bValue; }
	void SetDefaultKeybindPreset(EAcInputPreset Value);
	void SetUiStyleChosen(bool bValue) { bUiStyleChosen = bValue; }
	void SetUiStyleHintShown(bool bValue) { bUiStyleHintShown = bValue; }
	void SetSeasonsNoticeSeen(bool bValue) { bSeasonsNoticeSeen = bValue; }
	void SetGamepadControlsSeen(bool bValue) { bGamepadControlsSeen = bValue; }
	void SetHardwareChecksLeft(int32 Value) { HardwareChecksLeft = Value; }
	void SetUiStyle(EAcUiStyle Value);
	void SetAcuiGround(EAcUiGround Value);
	void SetBiomeDressingQuality(EAcBiomeDressingQuality Value) { BiomeDressingQuality = Value; }
	void SetWaterQuality(EAcWaterQuality Value) { WaterQuality = Value; }
	void SetCharacterDetail(EAcCharacterDetail Value) { CharacterDetail = Value; }
	void SetUpscaler(EAcUpscaler Value) { Upscaler = Value; }
	void SetLowLatencyMode(EAcLowLatencyMode Value) { LowLatencyMode = Value; }
	void SetDlssFrameGeneration(EAcDlssFrameGeneration Value) { DlssFrameGeneration = Value; }
	void SetFsrFrameGeneration(EAcFsrFrameGeneration Value) { FsrFrameGeneration = Value; }
	void SetXessFrameGeneration(EAcXessFrameGeneration Value) { XessFrameGeneration = Value; }
	void SetReduceLightningFlashes(bool bValue) { bReduceLightningFlashes = bValue; }
	void SetUiScale(float Value) { UiScale = Value; }
	void SetRynthWindowSize(float Value) { RynthWindowSize = Value; }
	void SetHudLayoutLocked(bool bValue) { bHudLayoutLocked = bValue; }
	void SetWorldTooltipAnchor(EAcWorldTooltipAnchor Value) { WorldTooltipAnchor = Value; }
	void SetOriginalViewChatFontSize(EAcChatFontSize Value) { OriginalViewChatFontSize = Value; }
	void SetItemTooltipComparison(bool bValue) { bItemTooltipComparison = bValue; }
	void SetExaminePreview(bool bValue) { bExaminePreview = bValue; }
	void SetColorItemsByCantrip(bool bValue) { bColorItemsByCantrip = bValue; }
	void SetRecklessnessOnMissile(bool bValue) { bRecklessnessOnMissile = bValue; }
	void SetExamineSpellDescriptions(EAcExamineSpellDescriptions Value) { ExamineSpellDescriptions = Value; }
	void SetDungeonMapRevealAll(bool bValue) { bDungeonMapRevealAll = bValue; }
	void SetRotateCompassWithCharacter(bool bValue) { bRotateCompassWithCharacter = bValue; }
	void SetEnableFindTarget(bool bValue) { bEnableFindTarget = bValue; }
	void SetCompassImpassableTerrain(bool bValue) { bCompassImpassableTerrain = bValue; }
	void SetCompassContourLines(bool bValue) { bCompassContourLines = bValue; }
	void SetWindowDocking(bool bValue) { bWindowDocking = bValue; }
	void SetOpenInventoryWhenLooting(bool bValue) { bOpenInventoryWhenLooting = bValue; }
	void SetAllowModsProtectedItems(bool bValue) { bAllowModsProtectedItems = bValue; }
	void SetFloatingCombatText(EAcFloatingCombatText Value) { FloatingCombatText = Value; }
	void SetFloatingCombatTextMisses(bool bValue) { bFloatingCombatTextMisses = bValue; }
	void SetFloatingCombatTextHideSelfEvades(bool bValue) { bFloatingCombatTextHideSelfEvades = bValue; }
	void SetFloatingCombatTextHideNoDamageTaken(bool bValue) { bFloatingCombatTextHideNoDamageTaken = bValue; }
	void SetFloatingCombatTextHideSelfResists(bool bValue) { bFloatingCombatTextHideSelfResists = bValue; }
	void SetFloatingCombatTextHideTargetEvades(bool bValue) { bFloatingCombatTextHideTargetEvades = bValue; }
	void SetFloatingCombatTextHideNoDamageDealt(bool bValue) { bFloatingCombatTextHideNoDamageDealt = bValue; }
	void SetFloatingCombatTextHideTargetResists(bool bValue) { bFloatingCombatTextHideTargetResists = bValue; }
	void SetNameplateHostiles(bool bValue) { bNameplateHostiles = bValue; }
	void SetNameplatePlayers(bool bValue) { bNameplatePlayers = bValue; }
	void SetNameplateNpcs(bool bValue) { bNameplateNpcs = bValue; }
	void SetNameplateVisibility(EAcNameplateVisibility Value) { NameplateVisibility = Value; }
	void SetNameplateDistance(float Value) { NameplateDistance = Value; }
	void SetNameplateEstimatedEffects(EAcNameplateEstimatedEffects Value) { NameplateEstimatedEffects = Value; }
	void SetNameplateEffectIconSize(float Value) { NameplateEffectIconSize = Value; }
	void SetLowHealthWarning(bool bValue) { bLowHealthWarning = bValue; }
	void SetLowHealthWarningThreshold(float Value) { LowHealthWarningThreshold = Value; }
	void SetTextScale(float Value) { TextScale = Value; }
	void SetCursorSizePercent(int32 Value) { CursorSizePercent = Value; }
	void SetHighContrastUi(bool bValue) { bHighContrastUi = bValue; }
	void SetHighlightUnclimbableSlopes(bool bValue) { bHighlightUnclimbableSlopes = bValue; }
	void SetHighlightImpassableWater(bool bValue) { bHighlightImpassableWater = bValue; }
	void SetTerrainHighlightDistance(float Value);
	/** A value that is no colour (a hand-edited profile) becomes the default. */
	void SetSlopeHighlightColor(EAcTerrainHighlightColor Value);
	void SetWaterHighlightColor(EAcTerrainHighlightColor Value);
	void SetTerrainHighlightOpacity(float Value);
	void SetMattekarEffectsVolume(float Value) { MattekarEffectsVolume = Value; }
	void SetWorldVolume(float Value) { WorldVolume = Value; }
	void SetAmbienceVolume(float Value) { AmbienceVolume = Value; }
	void SetWeatherVolume(float Value) { WeatherVolume = Value; }
	void SetInterfaceVolume(float Value) { InterfaceVolume = Value; }
	void SetMusicVolume(float Value) { MusicVolume = Value; }
	void SetAudioFidelity(EAcAudioFidelity Value) { AudioFidelity = Value; }
	void SetHeadphones3D(bool bValue) { bHeadphones3D = bValue; }
	void SetMonoDownmix(bool bValue) { bMonoDownmix = bValue; }
	void SetReducedDynamics(bool bValue) { bReducedDynamics = bValue; }
	void SetNormalizeEffects(bool bValue) { bNormalizeEffects = bValue; }
	void SetLookHorizontalSensitivity(float Value) { LookHorizontalSensitivity = Value; }
	void SetLookVerticalSensitivity(float Value) { LookVerticalSensitivity = Value; }
	void SetInvertVerticalLook(bool bValue) { bInvertVerticalLook = bValue; }
	void SetDefaultCameraDistance(float Value) { DefaultCameraDistance = Value; }
	void SetGamepad(const FAcGamepadSettings& Value)
	{
		GamepadLookSensitivity = Value.LookSensitivity;
		bGamepadInvertVerticalLook = Value.bInvertVerticalLook;
		GamepadStickDeadZone = Value.StickDeadZone;
		GamepadVibrationStrength = Value.VibrationStrength;
		bGamepadLockOnInCombat = Value.bLockOnInCombat;
		bGamepadLightPushWalks = Value.bLightPushWalks;
		bGamepadShowUse = Value.bShowUse;
	}
	void SetWorldArtRendition(EMattekarRendition Value) { WorldArtRendition = Value; }
	void SetCharactersRendition(EMattekarRendition Value) { CharactersRendition = Value; }
	void SetAnimationRendition(EMattekarRendition Value) { AnimationRendition = Value; }
	void SetEffectsRendition(EMattekarRendition Value) { EffectsRendition = Value; }
	void SetInterfaceArtRendition(EMattekarRendition Value) { InterfaceArtRendition = Value; }
	void SetAudioSourcesRendition(EMattekarRendition Value) { AudioSourcesRendition = Value; }
	void SetEnvironmentRendition(EMattekarRendition Value) { EnvironmentRendition = Value; }
	void SetWaterRendition(EMattekarRendition Value) { WaterRendition = Value; }
	void SetReduceEnvironmentalMotion(bool bValue) { bReduceEnvironmentalMotion = bValue; }
	/** Apply broadcasts MattekarModernBehaviours::OnSettingsChanged once the change has saved. */
	void SetModernSettings(const FMattekarModernSettings& Value);

private:
	UPROPERTY(Config)
	int32 SettingsSchemaVersion = CurrentSchemaVersion;

	UPROPERTY(Config)
	EAcWeatherQuality WeatherQuality = EAcWeatherQuality::High;

	UPROPERTY(Config)
	bool bSurfaceDetailEnabled = true;

	// ADR 0062 Winter (#7911). Additive to schema v7. Since #8025 it is the legacy checkbox: read only when no season
	// token exists, and written as a mirror (true only for a chosen Winter).
	UPROPERTY(Config)
	bool bWinterEnabled = false;

	// #8025, ADR 0062 section 11: the resolved season setting and any unknown tokens, kept by MattekarSeasonChoice
	// outside UPROPERTY serialization (the SeasonSchedule, SeasonPace and SeasonChoice keys).
	FAcSeasonSetting SeasonSetting;
	FAcSeasonPreservedTokens PreservedSeasonTokens;
	// Resolve SeasonSetting, PreservedSeasonTokens and their provenance from a user layer, leaving bWinterEnabled as read.
	void ReadSeasonChoice(const FConfigFile& UserLayer);
	// The loaded (or last published) profile has a season token; else LegacySeasonSetting is what its checkbox said.
	bool bSeasonTokenOnDisk = false;
	FAcSeasonSetting LegacySeasonSetting;

	// Additive to schema v7: older profiles use the default until the player changes it.
	UPROPERTY(Config)
	bool bAutoExposureEnabled = true;

	// The follow camera's depth of field (AcDepthOfField). Additive to schema v7 like the one above.
	UPROPERTY(Config)
	bool bDepthOfFieldEnabled = true;

	// #1961, additive to schema v7 like the one above. Brightness is a scene exposure offset in
	// stops (AcSceneExposure), 0 = neutral; night mode picks which tuned night is in effect.
	UPROPERTY(Config)
	float BrightnessEV = 0.0f;

	UPROPERTY(Config)
	EAcNightMode NightMode = EAcNightMode::Moody;

	// #7753, additive to schema v7 like NightMode: picks which tuned dungeon lighting is in effect.
	UPROPERTY(Config)
	EAcDungeonMode DungeonMode = EAcDungeonMode::Moody;
	// #8437, additive to schema v7: behavior while another window has focus (Full / Reduced / StatusOnly).
	UPROPERTY(Config)
	EAcUnfocusedMode UnfocusedMode = EAcUnfocusedMode::Full;

	// #9170, additive: the PC stays awake but the screen follows Windows' power settings, off by default, so a profile
	// written before the key keeps the screen on.
	UPROPERTY(Config)
	bool bLetScreenTurnOff = false;
	// #1961 part 2, additive to schema v7: set once the player answers the first-run brightness
	// calibration at character select (Continue or Skip). Not a player-facing value, so it is not
	// in FMattekarLocalSettingsValues and ResetPlayerFacingDefaults keeps it.
	UPROPERTY(Config)
	bool bBrightnessCalibrated = false;
	// #3699, additive to schema v7 like the calibration flag: set once the player answers the first-run keybind
	// prompt at character select, which also sets the machine-wide preset below. Neither is a player-facing value,
	// and ResetPlayerFacingDefaults keeps both (the account's bindings are not in this object).
	UPROPERTY(Config)
	bool bKeybindPresetChosen = false;
	/** EAcInputPreset's value (0 Modern, 1 Classic): the bindings an account with none saved starts from. */
	UPROPERTY(Config)
	uint8 DefaultKeybindPreset = 0;
	// #7636, additive to schema v7 like the keybind flag: set once the player answers the first-run theme picker at
	// character select. Not a player-facing value; ResetPlayerFacingDefaults keeps it.
	UPROPERTY(Config)
	bool bUiStyleChosen = false;
	/** #7636: set once the world has shown its one-time line pointing at Settings > Interface > Choose Theme. */
	UPROPERTY(Config)
	bool bUiStyleHintShown = false;
	/** #8196: set once the player has answered character select's one-time "Seasons are here!" notice. Not player-facing. */
	UPROPERTY(Config)
	bool bSeasonsNoticeSeen = false;
	/** #9506: set once the player has closed the gamepad controls picture. Not player-facing. */
	UPROPERTY(Config)
	bool bGamepadControlsSeen = false;
	/**
	 * #10112: how many of the next starts may still check the hardware. Each check takes one off before it runs, so one
	 * that brings the game down cannot do so at every start. A result leaves none, or one more after the lowest tier: a
	 * laptop can hold its graphics card at a quarter of its speed for minutes. Any graphics change by the player and Detect
	 * Recommended Settings leave none. Not player-facing.
	 */
	UPROPERTY(Config)
	int32 HardwareChecksLeft = 0;
	/** #7636: EAcUiStyle's value (0 Mattekar, 2 Classic, 3 ACUI), the interface theme; an unknown value, and 1 (the
	 * retired Colorful), is Mattekar. */
	UPROPERTY(Config)
	uint8 UiStyle = 0;
	/** #8689: EAcUiGround's value, the ACUI theme's Background Color (default 3 = Oxblood; unknown is Oxblood). */
	UPROPERTY(Config)
	uint8 AcuiGround = 3;

	UPROPERTY(Config)
	EAcBiomeDressingQuality BiomeDressingQuality = EAcBiomeDressingQuality::High;

	UPROPERTY(Config)
	EAcWaterQuality WaterQuality = EAcWaterQuality::High;

	// #4534, additive to schema v7 and a durable key like the two above (always written). A profile written
	// before it takes the tier of its committed Overall Quality (High when Custom) on load, not the default.
	UPROPERTY(Config)
	EAcCharacterDetail CharacterDetail = EAcCharacterDetail::High;

	// ADR 0042 stage 2. Both are additive to schema v7: a profile written before them loads
	// the class defaults, and the default layer elides them until the player changes them.
	UPROPERTY(Config)
	EAcUpscaler Upscaler = EAcUpscaler::Auto;

	UPROPERTY(Config)
	EAcLowLatencyMode LowLatencyMode = EAcLowLatencyMode::On;

	// ADR 0042 stage 3, additive to schema v7 like the two above. One level per vendor: the
	// Frame Generation row edits the one for the upscaler that will run, and the other keeps
	// its value for when the player switches back. Off by default: generated frames add
	// latency and are an opt-in.
	UPROPERTY(Config)
	EAcDlssFrameGeneration DlssFrameGeneration = EAcDlssFrameGeneration::Off;

	UPROPERTY(Config)
	EAcFsrFrameGeneration FsrFrameGeneration = EAcFsrFrameGeneration::Off;

	// #7892, additive to schema v7 like the two above: XeSS's own level, Off by default.
	UPROPERTY(Config)
	EAcXessFrameGeneration XessFrameGeneration = EAcXessFrameGeneration::Off;

	UPROPERTY(Config)
	bool bReduceLightningFlashes = false;

	UPROPERTY(Config)
	float UiScale = 1.0f;

	// #10611, additive: RynthCore plugin window size multiplier (0.50 to 3.00, default 1.00 = UI Scale 100%).
	UPROPERTY(Config)
	float RynthWindowSize = 1.0f;

	/**
	 * interface.hud_layout_locked, retired by ADR 0046 P5-1 (#2304, the user's Q3(a)): still read and written
	 * so a profile round-trips unchanged, but ignored (the HUD unlocks only in Edit HUD mode).
	 */
	UPROPERTY(Config)
	bool bHudLayoutLocked = true;

	// #2209, additive to schema v7: a profile written before it shows the tooltip at Bottom Right.
	UPROPERTY(Config)
	EAcWorldTooltipAnchor WorldTooltipAnchor = EAcWorldTooltipAnchor::BottomRight;

	UPROPERTY(Config)
	EAcChatFontSize OriginalViewChatFontSize = EAcChatFontSize::Small;

	// Additive (the user's call of 2026-11-16: too much for a new player): an item tooltip's "Compared with" section,
	// off by default, so a profile written before the key shows none.
	UPROPERTY(Config)
	bool bItemTooltipComparison = false;

	// #8701, additive: Interface > Experimental's Examine Preview, the target's Examine details showing the object in
	// 3D as retail's examine panel does; off by default while its lighting is worked on (#8728).
	UPROPERTY(Config)
	bool bExaminePreview = false;

	// #8221, additive: Interface > Experimental's Color Items by Cantrip, off by default, so a profile written before
	// the key marks nothing.
	UPROPERTY(Config)
	bool bColorItemsByCantrip = false;

	// #8553, additive: Interface > Experimental's Show Recklessness on Missile, off by default (retail draws the
	// attack bar's Recklessness band in melee only).
	UPROPERTY(Config)
	bool bRecklessnessOnMissile = false;

	// #7751, additive: a profile written before the key puts Examine's spell descriptions at the end.
	UPROPERTY(Config)
	EAcExamineSpellDescriptions ExamineSpellDescriptions = EAcExamineSpellDescriptions::AtEnd;

	// ADR 0058, additive: dungeon maps show every cell instead of only what the character explored,
	// off by default, so a profile written before the key reveals as you explore.
	UPROPERTY(Config)
	bool bDungeonMapRevealAll = false;

	// #8743, additive: the Compass turns with the character (heading-up), on by default, so a profile written before
	// the key keeps today's radar.
	UPROPERTY(Config)
	bool bRotateCompassWithCharacter = true;

	// #8743, additive: Find Target watches for listed names (find_target.md); off by default, so nothing changes
	// for a player until they turn it on.
	UPROPERTY(Config)
	bool bEnableFindTarget = false;

	// #8743, additive: the ACUI Compass's land map tints ground too steep to climb and open sea, and draws height
	// contours (compass.md); both on by default, as gvbz's, so a profile written before the keys shows them.
	UPROPERTY(Config)
	bool bCompassImpassableTerrain = true;
	UPROPERTY(Config)
	bool bCompassContourLines = true;

	// Additive: contextual windows (loot, Vendor, Crafting, ...) dock to the Inventory when dragged to it, off by
	// default (docking confused players), so a profile written before the key moves windows freely.
	UPROPERTY(Config)
	bool bWindowDocking = false;

	// #8672, additive: opening a corpse or chest opens the Inventory beside the loot window (Remastered), on by
	// default, so a profile written before the key keeps that.
	UPROPERTY(Config)
	bool bOpenInventoryWhenLooting = true;

	// #10610, additive: UI mods are refused from dropping or giving Protected items by default; the player opts in.
	UPROPERTY(Config)
	bool bAllowModsProtectedItems = false;

	// #2341 S2, additive: a profile written before these keys shows both directions and misses.
	UPROPERTY(Config)
	EAcFloatingCombatText FloatingCombatText = EAcFloatingCombatText::Both;

	UPROPERTY(Config)
	bool bFloatingCombatTextMisses = true;

	// #2409, additive: a profile written before these keys hides none of your evades, hits on you for nothing
	// or your resists (all off, today's look; the player opts in).
	UPROPERTY(Config)
	bool bFloatingCombatTextHideSelfEvades = false;

	UPROPERTY(Config)
	bool bFloatingCombatTextHideNoDamageTaken = false;

	UPROPERTY(Config)
	bool bFloatingCombatTextHideSelfResists = false;

	// #7374, additive: the same three filters over your target (its evades, your hits on it for nothing, its
	// resists); a profile written before these keys hides none of them.
	UPROPERTY(Config)
	bool bFloatingCombatTextHideTargetEvades = false;

	UPROPERTY(Config)
	bool bFloatingCombatTextHideNoDamageDealt = false;

	UPROPERTY(Config)
	bool bFloatingCombatTextHideTargetResists = false;

	// #2340, additive: a profile written before these keys shows hostiles' plates only, in line of sight
	// and hurt, out to 40 m.
	UPROPERTY(Config)
	bool bNameplateHostiles = true;

	UPROPERTY(Config)
	bool bNameplatePlayers = false;

	UPROPERTY(Config)
	bool bNameplateNpcs = false;

	UPROPERTY(Config)
	EAcNameplateVisibility NameplateVisibility = EAcNameplateVisibility::LineOfSightAndHurt;

	/** Meters, FMattekarLocalSettingsValues::MinNameplateDistance to MaxNameplateDistance. */
	UPROPERTY(Config)
	float NameplateDistance = 40.0f;

	// #2345, additive: a profile written before the key shows no estimated effects.
	UPROPERTY(Config)
	EAcNameplateEstimatedEffects NameplateEstimatedEffects = EAcNameplateEstimatedEffects::Off;

	// #7818, additive: a profile written before the key draws the icons at 100%. Percent,
	// FMattekarLocalSettingsValues::MinNameplateEffectIconSize to MaxNameplateEffectIconSize.
	UPROPERTY(Config)
	float NameplateEffectIconSize = 100.0f;

	// #2400, additive: a profile written before these keys warns under half health.
	UPROPERTY(Config)
	bool bLowHealthWarning = true;

	/** Percent of max health, FMattekarLocalSettingsValues::MinLowHealthWarningThreshold to Max. */
	UPROPERTY(Config)
	float LowHealthWarningThreshold = 50.0f;

	UPROPERTY(Config)
	float TextScale = 1.0f;

	UPROPERTY(Config)
	int32 CursorSizePercent = 100;

	UPROPERTY(Config)
	bool bHighContrastUi = false;

	/** #8413: tint terrain too steep to climb (UAcTerrainHighlightDomain). */
	UPROPERTY(Config)
	bool bHighlightUnclimbableSlopes = false;

	/** #8413: tint water too deep to cross. */
	UPROPERTY(Config)
	bool bHighlightImpassableWater = false;

	UPROPERTY(Config)
	float TerrainHighlightDistance = DefaultTerrainHighlightDistance;

	/** #9967: the highlights' colours, and their opacity in percent of the normal one. */
	UPROPERTY(Config)
	EAcTerrainHighlightColor SlopeHighlightColor = DefaultSlopeHighlightColor;

	UPROPERTY(Config)
	EAcTerrainHighlightColor WaterHighlightColor = DefaultWaterHighlightColor;

	UPROPERTY(Config)
	float TerrainHighlightOpacity = DefaultTerrainHighlightOpacity;

	UPROPERTY(Config)
	float MattekarEffectsVolume = 1.0f;

	UPROPERTY(Config)
	float WorldVolume = 1.0f;

	UPROPERTY(Config)
	float AmbienceVolume = 0.25f;

	UPROPERTY(Config)
	float WeatherVolume = 1.0f;

	UPROPERTY(Config)
	float InterfaceVolume = 1.0f;

	UPROPERTY(Config)
	float MusicVolume = 1.0f;

	UPROPERTY(Config)
	EAcAudioFidelity AudioFidelity = EAcAudioFidelity::Modern;

	// #1570: Modern-only HRTF (binaural) spatialization for headphone listeners. Off by default: on
	// speakers the head filtering colours the sound. Additive to schema v7; a profile written before
	// it loads the default.
	UPROPERTY(Config)
	bool bHeadphones3D = false;

	UPROPERTY(Config)
	bool bMonoDownmix = false;

	UPROPERTY(Config)
	bool bReducedDynamics = false;

	// Turn the loudest retail waves down toward the corpus level in Remastered (never Original
	// View). On by default. Additive to schema v7; a profile written before it loads the default.
	UPROPERTY(Config)
	bool bNormalizeEffects = true;

	UPROPERTY(Config)
	float LookHorizontalSensitivity = 1.0f;

	UPROPERTY(Config)
	float LookVerticalSensitivity = 1.0f;

	UPROPERTY(Config)
	bool bInvertVerticalLook = false;

	/** #8415: the follow camera's default distance in metres, FMattekarLocalSettingsValues' range. */
	UPROPERTY(Config)
	float DefaultCameraDistance = 6.0f;

	/** #9506: FAcGamepadSettings, whose ranges and defaults these keep. */
	UPROPERTY(Config)
	float GamepadLookSensitivity = 1.0f;

	UPROPERTY(Config)
	bool bGamepadInvertVerticalLook = false;

	UPROPERTY(Config)
	float GamepadStickDeadZone = FAcGamepadSettings::DefaultStickDeadZone;

	UPROPERTY(Config)
	float GamepadVibrationStrength = FAcGamepadSettings::DefaultVibrationStrength;

	UPROPERTY(Config)
	bool bGamepadLockOnInCombat = false;

	UPROPERTY(Config)
	bool bGamepadLightPushWalks = false;

	UPROPERTY(Config)
	bool bGamepadShowUse = true;

	UPROPERTY(Config)
	EMattekarRendition WorldArtRendition = MattekarFreshProfileRendition;

	UPROPERTY(Config)
	EMattekarRendition CharactersRendition = MattekarFreshProfileRendition;

	UPROPERTY(Config)
	EMattekarRendition AnimationRendition = MattekarFreshProfileRendition;

	UPROPERTY(Config)
	EMattekarRendition EffectsRendition = MattekarFreshProfileRendition;

	UPROPERTY(Config)
	EMattekarRendition InterfaceArtRendition = MattekarFreshProfileRendition;

	UPROPERTY(Config)
	EMattekarRendition AudioSourcesRendition = MattekarFreshProfileRendition;

	UPROPERTY(Config)
	EMattekarRendition EnvironmentRendition = MattekarFreshProfileRendition;

	UPROPERTY(Config)
	EMattekarRendition WaterRendition = MattekarFreshProfileRendition;

	UPROPERTY(Config)
	bool bReduceEnvironmentalMotion = false;

	UPROPERTY(Config)
	EMattekarProfileOriginV1 ProfileOriginV1 = EMattekarProfileOriginV1::FreshV5;

	// ADR 0060, not a UPROPERTY: the owner reads and writes them as `Modern.<Key>` keys in this section
	// (MattekarModernBehaviours::ReadFromConfig / WriteToConfig), one per registered behaviour.
	FMattekarModernSettings ModernSettings;
};
