#pragma once

#include "CoreMinimal.h"
#include "AcSeasonTypes.h"
#include "AcSettingsModel.h"
#include "AcInputBindingStore.h"
#include "AcUpscalerPolicy.h"
#include "AudioDeviceHandle.h"
#include "Containers/Ticker.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "UObject/SoftObjectPtr.h"
#include "MattekarSettingsSubsystem.generated.h"

class UAcSettingsWidget;
class UAcBridgeInput;
class UAcBridgeSubsystem;
class UGameViewportClient;
class UWorld;
class APlayerController;
class USoundClass;
class USoundMix;
class USoundSubmix;
class UAcAudioAccessibilityPreset;
class FAcFullScreenKey;
class FAcGamepadFocusGate;
class FAcSettingsInputPreprocessor;
class FAcUiFocusGuard;
class FMattekarQuietGpuCheck;
class SWidget;
class UAcUiWindowManager;
struct FAcUiEscapeStep;
enum class EMattekarRenditionCause : uint8;
namespace AcKeybindPresetPrompt
{
	enum class EAnswer : uint8;
}
struct FMattekarRenditionRequestVector;

/** What the last UMattekarSettingsSubsystem::HandleEscape did (ADR 0046 P1 tooling). */
enum class EAcEscapeOutcome : uint8
{
	None,
	/** A registered surface or a window dismissed itself (or its Close hook closed it). */
	Surface,
	/** A Slate drag-drop was in progress: Escape was left to Slate, which cancels it. */
	DragDropPassed,
	/** An open menu or popup was dismissed. */
	MenusDismissed,
	/** The open System Menu took the key. */
	SystemMenuHandled,
	/** Nothing consumed it, so the System Menu opened. */
	SystemMenuOpened,
	/** Nothing consumed it and the System Menu could not open. */
	SystemMenuNotOpened,
};

/** Bridge-independent owner of the system shell and local settings transaction. */
UCLASS(Config = Game, DefaultConfig)
class ACBRIDGE_API UMattekarSettingsSubsystem final : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	UMattekarSettingsSubsystem();
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	/** Running game's view choice; never written to settings or a layout profile. */
	bool IsOriginalViewSelectedForSession() const { return bOriginalViewSelectedForSession; }
	void SetOriginalViewSelectedForSession(bool bOriginal) { bOriginalViewSelectedForSession = bOriginal; }

	UFUNCTION(BlueprintPure, Category = "Mattekar|Settings")
	UAcSettingsModel* GetSettingsModel() const { return SettingsModel; }

	/**
	 * Typed deep link used by the roster and future window-local settings controls.
	 * bDirectEntry means the settings page was opened as its own destination (a deep link
	 * or a pre-world entry), so Escape closes the whole menu; the in-world system menu
	 * passes false so its own Settings button returns to the menu root instead.
	 * A None CategoryId is a general open: it shows the page last shown this session
	 * (Interface the first time, #2974); a named category is a deep link and keeps it.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	bool OpenSettings(FName CategoryId, FName SettingId, bool bDirectEntry = true);

	/** Open or close the bridge-independent system shell. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	bool OpenSystemMenu();
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void CloseSystemMenu();
	/** The system menu, on its Credits page (#1809). */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	bool OpenCredits();
	/** Close the topmost thing open, else open the System menu (or, when it may not, return false). TakeWindowStep has each
	 *  window's step before the window does, and returns true when it did it. */
	bool HandleEscape(bool bMayOpenSystemMenu = true, bool bFromStart = false,
		const TFunction<bool(const FAcUiEscapeStep&)>& TakeWindowStep = {});
	bool IsSystemMenuOpen() const { return SettingsWidget != nullptr; }
	bool IsSettingsPageOpen() const;
	FString GetResolvedWidgetClassPath() const;
	bool IsUsingNativeFallback() const;
	bool IsShellBoundToCurrentWorld() const;
	bool IsAudioRoutingBoundToCurrentWorld() const;
	bool HasSettingsCertificationLayout() const;
	bool IsSettingsCertificationLayoutContainedInSafeZone() const;
	bool AreSettingsCertificationActionsVisible() const;
	FVector2D GetSettingsCertificationLocalSize() const;
	int32 GetSettingsCertificationFocusableControlCount() const;
	int32 GetSettingsCertificationAccessibleControlCount() const;
	FString GetSettingsCertificationFocusedControl() const;
	uint32 GetSettingsAccessibilityAnnouncementSerial() const;
	FText GetLastSettingsAccessibilityAnnouncement() const;

	/**
	 * Ordered weak registry of the non-window surfaces plain Escape tries before the windows
	 * (chat entry, pre-world). Windows are not registered: the window manager derives their
	 * Escape order from its stack (ADR 0046 section 7).
	 */
	void RegisterEscapeDismissable(UObject* Surface);
	void UnregisterEscapeDismissable(UObject* Surface);
	/** ADR 0046 P1 tooling: the live registered surfaces, the one Escape tries first at [0]. */
	void GetEscapeConsumersTopFirst(TArray<UObject*>& OutConsumers) const;
	/**
	 * The order Escape tries things now (AcUiEscape::BuildEscapePlan), and the registered
	 * surfaces its Surface steps index. HandleEscape walks it; the panel snapshot reports it.
	 */
	void BuildEscapePlan(TArray<FAcUiEscapeStep>& OutSteps, TArray<UObject*>& OutSurfaces) const;
	/** ADR 0046 P1 tooling: the last Escape's outcome; OutSurface is the consumer for Surface. */
	EAcEscapeOutcome GetLastEscapeOutcome(UObject*& OutSurface) const;

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	bool ApplyDraft();
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void CancelDraft();
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void ResetDraftToDefaults();
	/**
	 * Schedule the hardware benchmark; when it finishes the draft's Overall Quality holds
	 * the tier it recommends for this PC, for the player to review and apply. The
	 * benchmark blocks for several seconds, so it runs a couple of frames later, once the
	 * "measuring" status has been drawn. False when the draft cannot change now.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	bool DetectRecommendedGraphics();
	bool IsGraphicsDetectionPending() const { return DetectBenchmarkFrame != 0; }

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	/**
	 * Hold the live preview while a control is being dragged, then apply once on
	 * release. UI Scale and Text Scale both change the geometry of the very row being
	 * dragged: previewing per value change moved the slider out from under the cursor,
	 * which produced another value change, which moved it again. The draft still tracks
	 * the drag, so the numeric readout stays live -- only the runtime apply waits.
	 */
	void SetPreviewSuspended(bool bSuspended);
	bool IsPreviewSuspended() const { return bPreviewSuspended; }
	void SetDraftUiScale(float Value);
	/** #10611: RynthCore plugin window size multiplier, clamped; previews at once. */
	void SetDraftRynthWindowSize(float Value);
	void SetDraftSurfaceDetailEnabled(bool bValue);
	/** ADR 0062: the Winter choice; like the quality tiers it waits for Apply. */
	/** The Season choice (#8025); clears any preserved unknown token. */
	void SetDraftSeason(const FAcSeasonSetting& Value);
	void SetDraftAutoExposureEnabled(bool bValue);
	void SetDraftDepthOfFieldEnabled(bool bValue);
	/** #1961: the Brightness exposure offset in stops, clamped; previews at once. */
	void SetDraftBrightnessEV(float Value);
	/**
	 * True while the draft equals the committed values and nothing is pending (no display
	 * confirmation, no gameplay apply, no System Menu): the first-run brightness calibration
	 * only opens, and only answers, then.
	 */
	bool IsDraftSettled() const;
	/**
	 * #1961 part 2: the first-run calibration's answer. Continue saves BrightnessEV; both mark
	 * the calibration answered. Saves through ApplyDraft. False, saving nothing, when the draft
	 * is not settled or the save fails.
	 */
	bool AnswerBrightnessCalibration(bool bContinue, float BrightnessEV);
	/**
	 * #3699: the first-run keybind prompt's answer. Modern or Classic becomes the machine's preset and the account's
	 * bindings; Keep leaves both. Each marks the prompt answered. Saves through ApplyDraft. False, saving nothing,
	 * when the draft is not settled or the save fails.
	 */
	bool AnswerKeybindPreset(AcKeybindPresetPrompt::EAnswer Answer);
	/** #3700: the prompt's Import: the keymap's bindings (Imported) for the account, the Classic preset for the machine. */
	bool AnswerKeybindPreset(AcKeybindPresetPrompt::EAnswer Answer, const FAcInputBindingSet& Imported);
	/**
	 * #7636: the first-run theme picker's answer. Continue saves Style as the interface theme; Skip keeps the theme;
	 * both mark the picker answered. Saves through ApplyDraft. False, saving nothing, when the draft is not settled or
	 * the save fails.
	 */
	bool AnswerUiStyle(bool bContinue, EAcUiStyle Style);
	/** #7636: Settings > Interface > Theme (the theme picker's Continue): previews at once, Apply keeps it. */
	void SetDraftUiStyle(EAcUiStyle Value);
	/** #3699: Settings > Controls' Reset to Modern / Reset to Classic: the preset's bindings in the draft. */
	void ResetDraftBindingsToPreset(EAcInputPreset Preset);
	/** #9506: Settings > Gamepad's reset: the pad's settings and every pad button in the draft; the keys stay. */
	void ResetDraftGamepad();
	/**
	 * #3700: Settings > Controls' import of a retail keymap (AcRetailKeymap): its bindings in the draft, for Apply to
	 * keep, and what was imported and skipped on the status line. A file that cannot be imported changes nothing and
	 * says why. True when the draft took the import.
	 */
	bool ImportKeymapIntoDraft(const FString& Path);
	bool SetDraftPresentationProfile(EMattekarPresentationProfile Value);
	bool SetDraftRendition(FName SettingId, EMattekarRendition Value);
	void SetDraftReduceEnvironmentalMotion(bool bValue);
	/**
	 * Retired by ADR 0046 P5-1 (#2304, the user's Q3(a)): the value is still kept and saved, but nothing locks
	 * or unlocks the HUD by it any more (Edit HUD mode does). Kept so the additive Blueprint API never shrinks.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void SetDraftHudLayoutLocked(bool bValue);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void SetDraftReduceLightningFlashes(bool bValue);
	/** #2341 S2: interface.floating_combat_text_misses. Like the world tooltip, it waits for Apply. */
	void SetDraftFloatingCombatTextMisses(bool bValue);
	/** The item tooltip's "Compared with" section (off by default). It waits for Apply too. */
	void SetDraftItemTooltipComparison(bool bValue);
	void SetDraftExaminePreview(bool bValue);
	/** #8221: Interface > Experimental's Color Items by Cantrip (off by default). It waits for Apply too. */
	void SetDraftColorItemsByCantrip(bool bValue);
	/** #8553: Interface > Experimental's Show Recklessness on Missile (off by default). It waits for Apply too. */
	void SetDraftRecklessnessOnMissile(bool bValue);
	/** ADR 0060: tick or clear a registered Modern Behaviour box in the draft. */
	void SetDraftModernBehaviour(FName Id, bool bTicked);
	void SetDraftDungeonMapRevealAll(bool bValue);
	/** #8743: Rotate Compass with Character (Settings > Interface): heading-up, else north-up. Waits for Apply. */
	void SetDraftRotateCompassWithCharacter(bool bValue);
	/** #8743: Enable Find Target (Settings > Interface). Waits for Apply. */
	void SetDraftEnableFindTarget(bool bValue);
	/** #8743: Compass Impassable Terrain and Compass Contour Lines (Settings > Interface). Wait for Apply. */
	void SetDraftCompassImpassableTerrain(bool bValue);
	void SetDraftCompassContourLines(bool bValue);
	/** Window Docking (Settings > Interface): contextual windows dock to the Inventory. Waits for Apply. */
	void SetDraftLetScreenTurnOff(bool bValue);
	void SetDraftWindowDocking(bool bValue);
	void SetDraftOpenInventoryWhenLooting(bool bValue);
	void SetDraftAllowModsProtectedItems(bool bValue);
	/** The Map's settings menu changed Reveal Whole Dungeon Maps: Settings takes it as committed (UAcSettingsModel). */
	void AdoptDungeonMapRevealAll(bool bValue);
	/** #2409: the three filters for numbers on you (evades, hits for nothing, resists). They wait for Apply. */
	void SetDraftFloatingCombatTextHideSelfEvades(bool bValue);
	void SetDraftFloatingCombatTextHideNoDamageTaken(bool bValue);
	void SetDraftFloatingCombatTextHideSelfResists(bool bValue);
	void SetDraftFloatingCombatTextHideTargetEvades(bool bValue);
	void SetDraftFloatingCombatTextHideNoDamageDealt(bool bValue);
	void SetDraftFloatingCombatTextHideTargetResists(bool bValue);
	/** #2340: the nameplate rows (who, when, how far). Like the floating combat text, they wait for Apply. */
	void SetDraftNameplateHostiles(bool bValue);
	void SetDraftNameplatePlayers(bool bValue);
	void SetDraftNameplateNpcs(bool bValue);
	void SetDraftNameplateDistance(float Value);
	void SetDraftNameplateEffectIconSize(float Value);
	/** #2400: the low-health warning and its threshold (percent). They wait for Apply too. */
	void SetDraftLowHealthWarning(bool bValue);
	void SetDraftLowHealthWarningThreshold(float Value);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void SetDraftTextScale(float Value);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void SetDraftCursorSizePercent(int32 Value);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void SetDraftHighContrastUi(bool bValue);
	/** #8413: the accessibility terrain highlights. */
	void SetDraftHighlightUnclimbableSlopes(bool bValue);
	void SetDraftHighlightImpassableWater(bool bValue);
	void SetDraftTerrainHighlightDistance(float Value);
	void SetDraftTerrainHighlightOpacity(float Value);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void SetDraftMattekarEffectsVolume(float Value);
	void SetDraftWorldVolume(float Value);
	void SetDraftAmbienceVolume(float Value);
	void SetDraftWeatherVolume(float Value);
	void SetDraftInterfaceVolume(float Value);
	void SetDraftMusicVolume(float Value);
	void SetDraftAudioFidelity(EAcAudioFidelity Value);
	void SetDraftHeadphones3D(bool bValue);
	void SetDraftNormalizeEffects(bool bValue);
	void SetDraftMonoDownmix(bool bValue);
	void SetDraftReducedDynamics(bool bValue);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void SetDraftVSync(bool bValue);
	/** The Original View Options page's display rows: a mode (0 Fullscreen, 1 Borderless, 2 Windowed) and a size. */
	void SetDraftDisplayMode(int32 Value);
	void SetDraftResolution(FIntPoint Value);
	/** 0 is Unlimited, -1 (MattekarFrameRate::MatchDisplay) follows the display's refresh rate. */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void SetDraftFrameRateLimit(float Value);
	/** The limit Match display means now, for the display the game window is on. */
	float GetMatchDisplayFrameRate() const;
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void SetDraftBackgroundFrameRateLimit(float Value);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void SetDraftResolutionScale(float Value);
	void SetDraftLookHorizontalSensitivity(float Value);
	void SetDraftLookVerticalSensitivity(float Value);
	void SetDraftInvertVerticalLook(bool bValue);
	void SetDraftGamepad(const FAcGamepadSettings& Value);
	/** #8415: the follow camera's default distance (metres), snapped to its 0.2 m steps; applied with Apply. */
	void SetDraftDefaultCameraDistance(float Metres);
	/** #8415: the Remastered follow camera's distance now (metres); false with no camera, in first person or map mode, or in Original View. */
	bool GetCurrentCameraDistance(float& OutMetres) const;
	// Sets the size and previews it, for Original View's Options page; the Settings page's choice row steps it and
	// waits for Apply.
	void SetDraftOriginalViewChatFontSize(EAcChatFontSize Value);
	bool SetDraftGameplayOption(FName SettingId, bool bValue);
	bool TrySetDraftBinding(FName ActionId, EAcInputBindingDevice Device,
		EAcInputBindingSlot Slot, const FAcInputChord& Chord,
		FName& OutConflictAction, EAcInputBindingDevice& OutConflictDevice,
		EAcInputBindingSlot& OutConflictSlot);
	bool ReplaceDraftBinding(FName ActionId, EAcInputBindingDevice Device,
		EAcInputBindingSlot Slot, const FAcInputChord& Chord);
	FString DescribeResolvedBindings() const;
	const FAcLocalAccountScope& GetAccountBindingScope() const
	{
		return InputBindingStore.GetScope();
	}
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void AdjustDraftChoice(FName SettingId, int32 Delta);
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	bool ConfirmDisplayChanges();
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	bool RevertDisplayChanges();
	UFUNCTION(BlueprintPure, Category = "Mattekar|Settings")
	bool IsDisplayConfirmationPending() const { return bDisplayConfirmationPending; }
	UFUNCTION(BlueprintPure, Category = "Mattekar|Settings")
	int32 GetDisplayConfirmationSecondsRemaining() const;
	const TArray<FIntPoint>& GetAvailableResolutions() const { return AvailableResolutions; }
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	bool ResetHudLayout();
	/**
	 * ADR 0042: what the installed upscaler / latency / frame-generation plugins can do here.
	 * Nothing is queried before engine-loop init completes, so until then this is the empty
	 * default (every vendor feature reads unsupported).
	 */
	const AcUpscalerPolicy::FAvailability& GetUpscalerAvailability();
	/** The upscaler a request resolves to here (never Auto). */
	EAcUpscaler ResolveUpscaler(EAcUpscaler Requested);
	/**
	 * What a draft would run on this machine: upscaler, frame-generation level, and what the
	 * plugins force in consequence (Reflex on, VSync off). The menu shows this, not the raw
	 * draft, so a row says what Apply will do.
	 */
	AcUpscalerPolicy::FResolved ResolveDraft(const FMattekarLocalSettingsValues& Local,
		const FMattekarEngineSettingsValues& Engine);
	/** What the last runtime apply left active. */
	const AcUpscalerPolicy::FResolved& GetEffectivePolicy() const { return EffectivePolicy; }
	/** The upscaler the last runtime apply left active. */
	EAcUpscaler GetEffectiveUpscaler() const { return EffectivePolicy.Upscaler; }
	/** Re-apply the upscaler and MegaLights policies from committed settings (e.g. after hibernation, #8437). */
	void ReapplyGraphicsPolicies();

#if WITH_DEV_AUTOMATION_TESTS
	using FBeforeRenditionRequestForProof = TFunction<void(
		const FMattekarRenditionRequestVector&, EMattekarRenditionCause)>;
	/** One-shot observer at the durable-save -> rendition-request boundary. */
	void SetBeforeRenditionRequestForProof(FBeforeRenditionRequestForProof Observer)
	{
		BeforeRenditionRequestForProof = MoveTemp(Observer);
	}
#endif

	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void RequestReturnToCharacterSelect();
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void RequestQuitDesktop();
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void RetryQuitDesktop();
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void ResumeAfterQuitFailure();
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Settings")
	void ExitAnyway();
	/** Called by the pre-world owner after its accepted shutdown loses the client. */
	void CompleteGracefulClientShutdown();
	bool IsQuitRecoveryPending() const;
	FText GetQuitStatusText() const;
	bool IsLiveHideModeHost() const;
#if WITH_EDITOR
	void SimulateQuitFailureForVerification();
#endif

	/** Dedicated class for every Unreal-authored effect in ADR 0021's audio scope. */
	USoundClass* GetMattekarEffectsSoundClass();

private:
	bool bOriginalViewSelectedForSession = false;
#if WITH_DEV_AUTOMATION_TESTS
	friend class FMattekarSettingsUntouchedProfileTest;
	friend class FMattekarSettingsDefaultCameraDistanceKeyTest;
	friend struct FAcSettingsWidgetTestAccess;
#endif
	/** ADR 0046 section 5: convert [Mattekar.HudLayout] into the layout-profile seed, once. */
	void MigrateLegacyHudLayout();
	void BeginGameplayApplyPlanIfNeeded();
	bool TickCore(float DeltaTime);
	void SetShellInputBlocked(bool bBlocked);
	void BindWindowCloseDelegate();
	bool HandleWindowCloseRequested();
	void HandleApplicationActivationChanged(bool bActive);
	void HandleWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);
	void BeginQuit(bool bFromWindowClose);
	void EnterQuitRecovery(const FText& ExactState);
	void ExitWithUnavailableClientWarning(const FText& ExactState);
	void RequestApplicationExit();
	static bool TryDismissRegisteredSurface(UObject* Surface);
	UAcUiWindowManager* FindEscapeWindowManager() const;
	void ApplyPreviewValues();
	void ApplyValuesAndRuntime(const FMattekarLocalSettingsValues& Values);
	void ApplyRuntimeValues();
	/**
	 * The committed values the bridge's domains take: water quality, Surface Detail, Character Detail, and the
	 * committed Season choice (passed in: Apply pushes the draft before saving and must not move the season for a
	 * choice that never saved).
	 */
	static void ApplyBridgeRuntimeValues(UAcBridgeSubsystem& Bridge, const FAcSeasonSetting& CommittedSeason);
	void ApplyUpscalerPolicy();
	/** Engine init finished (plugins initialised): take the availability query and apply. */
	void HandleEngineLoopInitComplete();
	/** Cycle the Frame Generation row; false when the row is disabled on this machine. */
	bool AdjustDraftFrameGeneration(int32 Delta);
	void ApplyInputRuntimeValues(class UAcBridgeInput* Input);
	void InitializeEngineModel();
	/**
	 * Commits the tier for what StartupGpuCheck measured, while nothing of the world is on the screen: at the first frames,
	 * else behind a loading picture.
	 */
	void TickStartupBenchmark();
	/** Nothing of the 3D world shows, so its settings can change unseen. */
	bool IsWorldUnseen() const;
	void ApplyStartupBenchmark(int32 RecommendedTier);
	/** The deferred half of DetectRecommendedGraphics. */
	void RunDetectBenchmark();
	class UMattekarGameUserSettings* GetEngineSettings() const;
	bool IsPreWorldScreenPresent() const;
	/** The refresh rate of the display the game window is on, 0 when unknown; unset where nothing is drawn. */
	TOptional<float> PollDisplayRefreshRate();
	TOptional<float> GetUnfocusedFrameRateLimit(bool bHasFocus) const;
	void RefreshAvailableResolutions();
	bool CommitDraftValues(
		const FMattekarLocalSettingsValues& DesiredLocal,
		const FMattekarEngineSettingsValues& DesiredEngine);
	bool BeginDisplayConfirmation(
		const FMattekarEngineSettingsValues& DesiredEngine);
	void RollbackDisplayTransaction(const FText& Status);
	/** Returns true when this call already reapplied mix values after a world/mix transition. */
	bool EnsureAudioRouting();
	void ReleaseAudioBindings();
	void ApplyAudioMixValues();
	void ReconcileWorldBindings();
	/** Sets World's shell-modal and modal-input flags to whether the System Menu is open there (#3381). */
	void ReconcileShellInputOwnership(UWorld* World);
	void SetShellInputBlockedForWorld(UWorld* World, bool bBlocked);
	bool ValidateDeepLink(FName& CategoryId, FName& SettingId) const;

	UPROPERTY(Transient)
	TObjectPtr<UAcSettingsModel> SettingsModel;
	UPROPERTY(Transient)
	TObjectPtr<UAcSettingsWidget> SettingsWidget;
	/**
	 * #2425: the System Menu the last close took off the viewport, kept so the next open in the same world and for the
	 * same player shows it again instead of building its tree anew (ClosedSettingsWorld is that world).
	 */
	UPROPERTY(Transient)
	TObjectPtr<UAcSettingsWidget> ClosedSettingsWidget = nullptr;
	TWeakObjectPtr<UWorld> ClosedSettingsWorld;
	UPROPERTY(Transient)
	TObjectPtr<USoundClass> EffectsSoundClass;
	UPROPERTY(Transient)
	TObjectPtr<USoundMix> EffectsSoundMix;
	UPROPERTY(Transient)
	TMap<FName, TObjectPtr<USoundClass>> AudioBusSoundClasses;
	UPROPERTY(Transient)
	TArray<TObjectPtr<USoundSubmix>> AccessibilitySubmixes;
	UPROPERTY(Transient)
	TObjectPtr<UAcAudioAccessibilityPreset> AudioAccessibilityPreset;

	UPROPERTY(Config, EditAnywhere, Category = "Presentation")
	TSoftClassPtr<UAcSettingsWidget> SettingsWidgetClass;

	FTSTicker::FDelegateHandle CoreTicker;
	TOptional<float> CachedDisplayRefreshRate;
	double NextDisplayRefreshRateCheck = 0.0;
	/** Reading the display asks the platform, so not every frame. */
	double NextDisplayReadSeconds = 0.0;
	FDelegateHandle ActivationChangedHandle;
	FDelegateHandle WorldCleanupHandle;
	FDelegateHandle EngineInitHandle;
	/** ADR 0054: the lobby's login changed the account scope; the bindings are that account's. */
	FDelegateHandle AccountScopeChangedHandle;
	void HandleAccountScopeChanged();
	TSharedPtr<FAcSettingsInputPreprocessor> ShellInputPreprocessor;
	/** #9732: the pad is the game's only while its window is in front. */
	TSharedPtr<FAcGamepadFocusGate> GamepadFocusGate;
	/** #10490: takes Alt+Enter before any widget. */
	TSharedPtr<FAcFullScreenKey> FullScreenKey;
	bool HasGamepadFocus() const;
	/** Alt+Enter goes to the game viewport, which switches full screen; false when the game does not have the keyboard. */
	bool SendFullScreenKey() const;
	/** ADR 0046 focus policy: returns HUD-held keyboard focus to gameplay; Tab never navigates. */
	TSharedPtr<FAcUiFocusGuard> FocusGuard;
	TWeakObjectPtr<APlayerController> CapturedPlayerController;
	TWeakObjectPtr<UGameViewportClient> CapturedViewport;
	TWeakObjectPtr<UWorld> ShellWorld;
	TWeakObjectPtr<UWorld> AudioWorld;
	// The device the Effects mix and the accessibility chain are bound on (AcUtil::AcNoAudioDevice
	// while unbound); it can differ from AudioWorld's current device, so it is tracked on its own.
	Audio::FDeviceId AudioDeviceId = static_cast<Audio::FDeviceId>(INDEX_NONE);
	TWeakObjectPtr<UWorld> ObservedWorld;
	TWeakObjectPtr<UAcBridgeInput> AppliedInputSource;
	TWeakPtr<SWidget> CapturedKeyboardFocus;
	TWeakObjectPtr<UGameViewportClient> WindowCloseViewport;
	TArray<TWeakObjectPtr<UObject>> EscapeDismissables;
	TWeakObjectPtr<UObject> LastEscapeSurface;
	EAcEscapeOutcome LastEscapeOutcome = EAcEscapeOutcome::None;
	TArray<FIntPoint> AvailableResolutions;
	AcUpscalerPolicy::FAvailability UpscalerAvailability;
	AcUpscalerPolicy::FResolved EffectivePolicy;
	bool bUpscalerAvailabilityQueried = false;
	double QuitDeadlineSeconds = 0.0;
	double DisplayConfirmationDeadlineSeconds = 0.0;
	int32 DisplayPreviewPromptStatusSerial = 0;
	FText QuitStatusText;
	bool bQuitWaitingForPreWorld = false;
	bool bShutdownRequestPublished = false;
	bool bQuitRecoveryPending = false;
	bool bQuitFromWindowClose = false;
	bool bAllowWindowClose = false;
	bool bWindowCloseBound = false;
	bool bAudioMixPushed = false;
	bool bAudioAccessibilityBound = false;
	bool bAudioRoutingAssetsResolved = false;
	bool bAudioAccessibilitySettingsApplied = false;
	bool bAppliedMonoDownmix = false;
	bool bAppliedReducedDynamics = false;
	bool bEngineClassChecked = false;
	bool bEngineModelInitialized = false;
	/** Measures the graphics card while the game loads: on a fresh engine profile, and again while checks are left (#10112). */
	TSharedPtr<FMattekarQuietGpuCheck> StartupGpuCheck;
	/** GFrameCounter when Detect was requested; 0 when none is pending. */
	uint64 DetectBenchmarkFrame = 0;
	bool bDisplayConfirmationPending = false;
	bool bPreviewSuspended = false;
	/**
	 * A draft preview is on the runtime: the player settings and runtime differ from the committed values
	 * until a commit, rollback or Cancel re-applies them. Cancel skips that re-apply when it is false (#2502).
	 */
	bool bDraftPreviewApplied = false;
	bool bApplyingPreview = false;
#if WITH_DEV_AUTOMATION_TESTS
	FBeforeRenditionRequestForProof BeforeRenditionRequestForProof;
#endif
	FAcInputBindingStore InputBindingStore;
};
