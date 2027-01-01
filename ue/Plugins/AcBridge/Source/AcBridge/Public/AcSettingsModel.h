#pragma once

#include "CoreMinimal.h"
#include "AcGamepad.h"
#include "AcInputBindingProfiles.h"
#include "MattekarGameUserSettings.h"
#include "MattekarPlayerSettings.h"
#include "UObject/Object.h"
#include "AcSettingsModel.generated.h"

class UGameUserSettings;

USTRUCT(BlueprintType)
struct ACBRIDGE_API FMattekarLocalSettingsValues
{
	GENERATED_BODY()

	/** The UI Scale range: Validate's clamp, the Settings slider, and the layout check use it. */
	static constexpr float MinUiScale = 0.75f;
	static constexpr float MaxUiScale = 1.50f;
	/** #10611: RynthCore plugin window size multiplier, independent of UI Scale (50% to 300% in 5% steps). */
	static constexpr float MinRynthWindowSize = 0.50f;
	static constexpr float MaxRynthWindowSize = 3.00f;
	static constexpr float DefaultRynthWindowSize = 1.00f;
	static constexpr float RynthWindowSizeStep = 0.05f;
	/** The Text Scale range: Validate's clamp and the UI tooling's session override use it. */
	static constexpr float MinTextScale = 0.75f;
	static constexpr float MaxTextScale = 1.50f;
	/**
	 * #2340: the nameplate distance slider, meters. The client keeps creatures loaded to about 96 m
	 * outdoors (ACE sends four landcells), so the top is 100 m.
	 */
	static constexpr float MinNameplateDistance = 10.0f;
	static constexpr float MaxNameplateDistance = 100.0f;
	static constexpr float DefaultNameplateDistance = 40.0f;
	/** #7818: the estimated-effect icons' size under a plate, in percent of their original size, in 5% steps. */
	static constexpr float MinNameplateEffectIconSize = 75.0f;
	static constexpr float MaxNameplateEffectIconSize = 200.0f;
	static constexpr float DefaultNameplateEffectIconSize = 100.0f;
	static constexpr float NameplateEffectIconSizeStep = 5.0f;
	/** #2400: the low-health warning's threshold slider, percent of max health. */
	static constexpr float MinLowHealthWarningThreshold = 25.0f;
	static constexpr float MaxLowHealthWarningThreshold = 75.0f;
	static constexpr float DefaultLowHealthWarningThreshold = 50.0f;
	/**
	 * #8415: the follow camera's default distance in metres (the view-default key returns to it), the camera's zoom
	 * range (UAcBridgeInput::MinArmLengthCm..MaxArmLengthCm) in 0.2 m steps; 6 m is the distance it always had.
	 */
	static constexpr float MinDefaultCameraDistance = 1.2f;
	static constexpr float MaxDefaultCameraDistance = 12.0f;
	static constexpr float DefaultDefaultCameraDistance = 6.0f;
	static constexpr float DefaultCameraDistanceStep = 0.2f;
	/** The Brightness range in exposure stops (#1961): Validate's clamp and the Settings slider. */
	static constexpr float MinBrightnessEV = -1.0f;
	static constexpr float MaxBrightnessEV = 1.0f;

	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	EAcWeatherQuality WeatherQuality = EAcWeatherQuality::High;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bSurfaceDetailEnabled = true;
	/** ADR 0062 section 11: the season setting. Not exposed to Blueprint. */
	FAcSeasonSetting Season;
	/** Unknown saved season tokens; dropped once the season setting is changed or reset. */
	FAcSeasonPreservedTokens PreservedSeasonTokens;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bAutoExposureEnabled = true;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bDepthOfFieldEnabled = true;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	float BrightnessEV = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	EAcNightMode NightMode = EAcNightMode::Moody;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	EAcDungeonMode DungeonMode = EAcDungeonMode::Moody;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	EAcUnfocusedMode UnfocusedMode = EAcUnfocusedMode::Full;
	/** #9170: Graphics' Let the Screen Turn Off (off by default). */
	bool bLetScreenTurnOff = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	EAcBiomeDressingQuality BiomeDressingQuality = EAcBiomeDressingQuality::High;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	EAcWaterQuality WaterQuality = EAcWaterQuality::High;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	EAcCharacterDetail CharacterDetail = EAcCharacterDetail::High;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	EAcUpscaler Upscaler = EAcUpscaler::Auto;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	EAcLowLatencyMode LowLatencyMode = EAcLowLatencyMode::On;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	EAcDlssFrameGeneration DlssFrameGeneration = EAcDlssFrameGeneration::Off;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	EAcFsrFrameGeneration FsrFrameGeneration = EAcFsrFrameGeneration::Off;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	EAcXessFrameGeneration XessFrameGeneration = EAcXessFrameGeneration::Off;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	FMattekarRenditionSelection Renditions;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bReduceEnvironmentalMotion = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bReduceLightningFlashes = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	float UiScale = 1.0f;
	/** #10611: RynthCore plugin window size multiplier (MinRynthWindowSize to MaxRynthWindowSize). */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	float RynthWindowSize = DefaultRynthWindowSize;
	/** Retired (ADR 0046 P5-1): kept and saved, never applied; the HUD unlocks only in Edit HUD mode. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bHudLayoutLocked = true;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	EAcWorldTooltipAnchor WorldTooltipAnchor = EAcWorldTooltipAnchor::BottomRight;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	EAcChatFontSize OriginalViewChatFontSize = EAcChatFontSize::Small;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	EAcFloatingCombatText FloatingCombatText = EAcFloatingCombatText::Both;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bFloatingCombatTextMisses = true;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bItemTooltipComparison = false;
	/** #8701: Interface > Experimental's Examine Preview (off by default). */
	bool bExaminePreview = false;
	/** #8221: Interface > Experimental's Color Items by Cantrip (off by default). */
	bool bColorItemsByCantrip = false;
	/** #8553: Interface > Experimental's Show Recklessness on Missile (off by default). */
	bool bRecklessnessOnMissile = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	EAcExamineSpellDescriptions ExamineSpellDescriptions = EAcExamineSpellDescriptions::AtEnd;
	bool bDungeonMapRevealAll = false;
	/** #8743: Interface's Rotate Compass with Character (on by default: heading-up). */
	bool bRotateCompassWithCharacter = true;
	/** #8743: Interface's Enable Find Target (off by default). */
	bool bEnableFindTarget = false;
	/** #8743: Interface's Compass Impassable Terrain and Compass Contour Lines (both on by default). */
	bool bCompassImpassableTerrain = true;
	bool bCompassContourLines = true;
	bool bWindowDocking = false;
	/** #8672: Interface's Open Inventory When Looting (on by default). */
	bool bOpenInventoryWhenLooting = true;
	/** #10610: Interface's Allow Mods to Act on Protected Items (off by default: drop/give refused). */
	bool bAllowModsProtectedItems = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bFloatingCombatTextHideSelfEvades = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bFloatingCombatTextHideNoDamageTaken = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bFloatingCombatTextHideSelfResists = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bFloatingCombatTextHideTargetEvades = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bFloatingCombatTextHideNoDamageDealt = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bFloatingCombatTextHideTargetResists = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bNameplateHostiles = true;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bNameplatePlayers = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bNameplateNpcs = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	EAcNameplateVisibility NameplateVisibility = EAcNameplateVisibility::LineOfSightAndHurt;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	float NameplateDistance = DefaultNameplateDistance;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	EAcNameplateEstimatedEffects NameplateEstimatedEffects = EAcNameplateEstimatedEffects::Off;
	/** #7818: percent, MinNameplateEffectIconSize to MaxNameplateEffectIconSize. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	float NameplateEffectIconSize = DefaultNameplateEffectIconSize;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bLowHealthWarning = true;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	float LowHealthWarningThreshold = DefaultLowHealthWarningThreshold;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	float TextScale = 1.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	int32 CursorSizePercent = 100;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bHighContrastUi = false;
	/** #8413: the accessibility terrain highlights. C++ only. */
	bool bHighlightUnclimbableSlopes = false;
	bool bHighlightImpassableWater = false;
	float TerrainHighlightDistance = UMattekarPlayerSettings::DefaultTerrainHighlightDistance;
	EAcTerrainHighlightColor SlopeHighlightColor = UMattekarPlayerSettings::DefaultSlopeHighlightColor;
	EAcTerrainHighlightColor WaterHighlightColor = UMattekarPlayerSettings::DefaultWaterHighlightColor;
	float TerrainHighlightOpacity = UMattekarPlayerSettings::DefaultTerrainHighlightOpacity;
	/** #7636: the interface theme (value-initialized: Mattekar). C++ only. */
	EAcUiStyle UiStyle{};
	/** #8689: the ACUI theme's Background Color (default 3 = Oxblood, matching gvbz's standard). C++ only. */
	EAcUiGround AcuiGround = static_cast<EAcUiGround>(3);
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	float MattekarEffectsVolume = 1.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	float WorldVolume = 1.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	float AmbienceVolume = 0.25f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	float WeatherVolume = 1.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	float InterfaceVolume = 1.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	float MusicVolume = 1.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	EAcAudioFidelity AudioFidelity = EAcAudioFidelity::Modern;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bHeadphones3D = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bMonoDownmix = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bReducedDynamics = false;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bNormalizeEffects = true;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	float LookHorizontalSensitivity = 1.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	float LookVerticalSensitivity = 1.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	bool bInvertVerticalLook = false;
	/** #8415: metres, MinDefaultCameraDistance to MaxDefaultCameraDistance. Takes effect on Apply. */
	float DefaultCameraDistance = DefaultDefaultCameraDistance;
	/** #9506: what Settings > Controls shows of the gamepad while ac.Gamepad is on. */
	FAcGamepadSettings Gamepad;
	/** ADR 0060: each registered behaviour's switch. Takes effect on Apply; never previewed. */
	FMattekarModernSettings ModernSettings;

	static FMattekarLocalSettingsValues FromSettings(const UMattekarPlayerSettings& Settings);
	void ApplyTo(UMattekarPlayerSettings& Settings) const;
	void Validate();
	bool Equals(const FMattekarLocalSettingsValues& Other) const;
	/** The rows of Settings > Graphics held here, but for Brightness, which the first start itself asks for (#10112). */
	bool GraphicsEquals(const FMattekarLocalSettingsValues& Other) const;
};

/** Engine-owned display and scalability values mirrored into the settings transaction. */
USTRUCT(BlueprintType)
struct ACBRIDGE_API FMattekarEngineSettingsValues
{
	GENERATED_BODY()

	/** The size DisplayMode uses: the desktop's in Borderless, else the player's for that mode. Set with the two below. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings")
	FIntPoint Resolution = FIntPoint(1280, 720);
	/** EWindowMode::Type encoded as 0=Fullscreen, 1=Borderless, 2=Windowed. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings") int32 DisplayMode = 1;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings") bool bVSync = false;
	/** 0 is Unlimited, -1 (MattekarFrameRate::MatchDisplay) follows the display's refresh rate. */
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings") float FrameRateLimit = MattekarFrameRate::MatchDisplay;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings") float BackgroundFrameRateLimit = 0.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings") float ResolutionScale = 100.0f;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings") int32 ViewDistanceQuality = 2;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings") int32 AntiAliasingQuality = 2;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings") int32 ShadowQuality = 2;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings") int32 GlobalIlluminationQuality = 2;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings") int32 ReflectionQuality = 2;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings") int32 PostProcessQuality = 2;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings") int32 TextureQuality = 2;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings") int32 EffectsQuality = 2;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings") int32 FoliageQuality = 2;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings") int32 ShadingQuality = 2;
	UPROPERTY(BlueprintReadOnly, Category = "Mattekar|Settings") int32 LandscapeQuality = 2;

	/** What Resolution goes to in each mode: the player's last size there (zero is none yet) and the desktop's. */
	FIntPoint FullscreenResolution = FIntPoint(0, 0);
	FIntPoint WindowedResolution = FIntPoint(0, 0);
	FIntPoint DesktopResolution = FIntPoint(0, 0);

	static FMattekarEngineSettingsValues FromSettings(const UGameUserSettings& Settings);
	/** The mode, the sizes and the desktop as they are now; nothing else changes. */
	void ReadDisplay(const UGameUserSettings& Settings);
	void CopyDisplay(const FMattekarEngineSettingsValues& Other);
	bool IsBorderless() const { return DisplayMode == 1; }
	/** Goes to a mode and to its size (#9822). */
	void SetDisplayMode(int32 Value);
	/** The current mode's size; refused in Borderless, which always uses the desktop's, and for an unusable size. */
	bool SetResolution(FIntPoint Value);
	void ApplyNonResolution(UGameUserSettings& Settings) const;
	void ApplyResolution(UGameUserSettings& Settings) const;
	void Validate();
	bool Equals(const FMattekarEngineSettingsValues& Other) const;
	bool DisplayEquals(const FMattekarEngineSettingsValues& Other) const;
	int32 UniformQualityLevel() const;
	void SetQualityLevel(int32 Value);
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FOnAcSettingsModelChanged);

/** Additive Blueprint-facing read model for the settings transaction (version 1). */
UCLASS(BlueprintType)
class ACBRIDGE_API UAcSettingsModel final : public UObject
{
	GENERATED_BODY()

public:
	static constexpr int32 SettingsModelVersion = 8;

	UPROPERTY(BlueprintAssignable, Category = "Mattekar|Settings")
	FOnAcSettingsModelChanged OnSettingsChanged;

	UFUNCTION(BlueprintPure, Category = "Mattekar|Settings")
	int32 GetSettingsModelVersion() const { return SettingsModelVersion; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Settings")
	const FMattekarLocalSettingsValues& GetCommitted() const { return Committed; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Settings")
	const FMattekarLocalSettingsValues& GetDraft() const { return Draft; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Settings")
	const FMattekarEngineSettingsValues& GetCommittedEngine() const { return CommittedEngine; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Settings")
	const FMattekarEngineSettingsValues& GetDraftEngine() const { return DraftEngine; }
	const FAcInputBindingSet& GetCommittedBindings() const { return CommittedBindingProfiles.GetActive(); }
	const FAcInputBindingSet& GetDraftBindings() const { return DraftBindingProfiles.GetActive(); }
	const FAcInputBindingProfiles& GetCommittedBindingProfiles() const { return CommittedBindingProfiles; }
	const FAcInputBindingProfiles& GetDraftBindingProfiles() const { return DraftBindingProfiles; }
	bool HasPendingBindingChanges() const { return bBindingDraftDirty; }
	/** Moves whenever either binding set may have changed, so a reader can skip comparing them. */
	uint64 GetBindingsRevision() const { return BindingsRevision; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Settings")
	bool IsDirty() const { return bDirty; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Settings")
	bool IsGameplayAvailable() const { return bGameplayAvailable; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Settings")
	bool IsGameplayApplyPending() const { return bGameplayApplyPending; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Settings")
	FText GetStatusText() const { return StatusText; }
	/**
	 * True when the current status is a confirmation the player has already seen the
	 * result of, so the surface may dismiss it on its own. Failures are never transient:
	 * the reason has to stay on screen until something else replaces it.
	 */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Settings")
	bool IsStatusTransient() const { return bStatusTransient; }
	/**
	 * Bumped on every status assignment, including one that repeats the previous text.
	 * Presentation cannot use text equality to detect a new status: applying twice
	 * inside the dismissal window produces the same string, and treating that as
	 * "unchanged" would let the second confirmation inherit the first one's expiry.
	 */
	UFUNCTION(BlueprintPure, Category = "Mattekar|Settings")
	int32 GetStatusSerial() const { return StatusSerial; }
	/**
	 * True when a non-empty status has been assigned but never shown to the player -- an
	 * asynchronous apply confirmation that landed while the settings surface was closed.
	 * RestoreDraft preserves such a status instead of wiping it, so the player still
	 * learns the result of what they asked for on the next open (issue 435).
	 */
	bool HasUnpresentedStatus() const
	{
		return !StatusText.IsEmpty() && PresentedStatusSerial != StatusSerial;
	}
	/**
	 * Record that the current status has reached the screen. Called by the surface on a
	 * refresh where the status line is genuinely visible; a status set while the page is
	 * closed never reaches this and so survives the next RestoreDraft. Does not broadcast:
	 * presentation is an observation, not a model change.
	 */
	void MarkStatusPresented() { PresentedStatusSerial = StatusSerial; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Settings")
	FName GetSelectedCategory() const { return SelectedCategory; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Settings")
	FName GetSelectedSetting() const { return SelectedSetting; }

	void SetCommitted(const FMattekarLocalSettingsValues& Values);
	void SetEngineCommitted(const FMattekarEngineSettingsValues& Values);
	/** The game's display changed outside Settings: committed and drafted, unless the player has a display change pending. */
	void AdoptEngineDisplay(const FMattekarEngineSettingsValues& Values);
	void SetBindingsCommitted(const FAcInputBindingSet& Values);
	void SetBindingProfilesCommitted(FAcInputBindingProfiles Values);
	FMattekarLocalSettingsValues& EditDraft() { return Draft; }
	FMattekarEngineSettingsValues& EditDraftEngine() { return DraftEngine; }
	/** The draft bindings, for this call only: the revision moves after it, so no write can come later. */
	void EditDraftBindings(TFunctionRef<void(FAcInputBindingSet&)> Edit);
	void SelectDraftBindingProfile(int32 Index);
	void SelectDraftBindingPreset(EAcInputPreset Preset);
	bool SaveDraftBindingProfile(FString Name);
	int32 GetDraftOverallPreset() const;
	/**
	 * Set every owned quality group to the tier AND move the resolution scale to the tier's
	 * upscaler quality mode (ADR 0042: Low and Medium = Balanced, High and Epic = Quality;
	 * the engine's TSR fractions when no vendor upscaler will run). The
	 * scale stays a free override afterwards: moving the slider does not report Custom.
	 */
	void SetDraftOverallPreset(int32 Value);
	/** Whether a vendor upscaler (DLSS/FSR) will reconstruct for the draft's request. */
	bool DraftUsesVendorUpscaler() const;
	/** Machine facts the model needs to resolve Auto and to pick tier fractions. */
	void SetUpscalerSupport(bool bDlssSupported, bool bFsrSupported, bool bXessSupported = false,
		bool bXessPreferredByAuto = false)
	{
		bDlssSupportedOnThisMachine = bDlssSupported;
		bFsrSupportedOnThisMachine = bFsrSupported;
		bXessSupportedOnThisMachine = bXessSupported;
		bXessPreferredByAutoOnThisMachine = bXessPreferredByAuto;
	}
	EMattekarPresentationProfile GetDraftPresentationProfile() const
	{
		return Draft.Renditions.DeriveProfile();
	}
	bool SetDraftPresentationProfile(EMattekarPresentationProfile Value);
	void RefreshDirty();
	/**
	 * Reveal Whole Dungeon Maps changed (and saved) outside Settings, from the Map's settings menu: committed now, and in
	 * the draft too unless the player has a change of it pending there, so a later Apply does not put the old value back.
	 */
	void AdoptDungeonMapRevealAll(bool bValue);
	void RestoreDraft();
	void SetDefaultsDraft();
	void SetStatus(const FText& Value, bool bTransient = false);
	void SetDeepLink(FName CategoryId, FName SettingId);
	void SetGameplayApplyPending(bool bValue);
	void SetGameplaySnapshot(uint32 BridgeEpoch, uint32 PlayerEpoch,
		uint32 PlayerIid, uint64 Generation, uint64 SupportedBits,
		uint64 NativeValueBits, uint64 NativeDefaultBits);
	bool GetGameplayDraftValue(FName Id, bool& OutValue) const;
	bool GetGameplayCommittedValue(FName Id, bool& OutValue) const;
	bool GetGameplayDefaultValue(FName Id, bool& OutValue) const;
	bool SetGameplayDraftValue(FName Id, bool bValue);
	TArray<FName> GetChangedGameplayOptions() const;
	void CommitGameplayOption(FName Id, bool bValue);
	void ClearGameplaySnapshot();
	uint32 GetGameplayBridgeEpoch() const { return GameplayBridgeEpoch; }
	uint32 GetGameplayPlayerEpoch() const { return GameplayPlayerEpoch; }
	uint32 GetGameplayPlayerIid() const { return GameplayPlayerIid; }
	uint64 GetGameplayGeneration() const { return GameplayGeneration; }

private:
	UPROPERTY(Transient)
	FMattekarLocalSettingsValues Committed;
	UPROPERTY(Transient)
	FMattekarLocalSettingsValues Draft;
	UPROPERTY(Transient)
	FMattekarEngineSettingsValues CommittedEngine;
	UPROPERTY(Transient)
	FMattekarEngineSettingsValues DraftEngine;
	FAcInputBindingProfiles CommittedBindingProfiles;
	FAcInputBindingProfiles DraftBindingProfiles;
	uint64 BindingsRevision = 0;
	bool bBindingDraftDirty = false;
	void UpdateBindingDraftRevision();
	UPROPERTY(Transient)
	bool bDirty = false;
	bool bDlssSupportedOnThisMachine = false;
	bool bFsrSupportedOnThisMachine = false;
	bool bXessSupportedOnThisMachine = false;
	bool bXessPreferredByAutoOnThisMachine = false;
	UPROPERTY(Transient)
	bool bGameplayAvailable = false;
	UPROPERTY(Transient)
	bool bGameplayApplyPending = false;
	TMap<FName, bool> GameplayCommitted;
	TMap<FName, bool> GameplayDraft;
	TMap<FName, bool> GameplayDefaults;
	uint32 GameplayBridgeEpoch = 0u;
	uint32 GameplayPlayerEpoch = 0u;
	uint32 GameplayPlayerIid = 0u;
	uint64 GameplayGeneration = 0u;
	UPROPERTY(Transient)
	FText StatusText;
	bool bStatusTransient = false;
	int32 StatusSerial = 0;
	/** Serial of the last status the surface reported as shown; see MarkStatusPresented. */
	int32 PresentedStatusSerial = 0;
	void AssignStatus(const FText& Value, bool bTransient);
	UPROPERTY(Transient)
	FName SelectedCategory = TEXT("Interface");
	UPROPERTY(Transient)
	FName SelectedSetting;
};
