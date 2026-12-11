#pragma once

#include "CoreMinimal.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "AcBridgeToolset.generated.h"

class UToolCallAsyncResultString;

/** One mirrored AC object as UE actually spawned it. */
USTRUCT()
struct FAcMirroredActor
{
	GENERATED_BODY()

	/** AC object id, "0x........". */
	UPROPERTY()
	FString ObjectId;

	/** UE actor name. */
	UPROPERTY()
	FString ActorName;

	/** Static mesh UE applied -- "setup_0x........" for a real imported mesh, "Cube" for the fallback. */
	UPROPERTY()
	FString Mesh;

	/** True if a real imported mesh, false if the placeholder cube. */
	UPROPERTY()
	bool bRealMesh = false;

	UPROPERTY()
	FVector Location = FVector::ZeroVector;

	UPROPERTY()
	FRotator Rotation = FRotator::ZeroRotator;

	/** Last raw animation DID and observed generation posed by the mirror, including held poses. */
	UPROPERTY()
	FString PlaybackAnimId;

	UPROPERTY()
	int64 PlaybackSeq = -1;
};

/** Snapshot of UE-side mirror state for harness assertions. */
USTRUCT()
struct FAcMirrorStatus
{
	GENERATED_BODY()

	UPROPERTY() bool bConnected = false;
	UPROPERTY() bool bInWorld = false;
	UPROPERTY() FString WorldBackend;
	UPROPERTY() FString GameplayInputRoute;
	UPROPERTY() FString InventoryActionRoute;
	UPROPERTY() FString CombatActionRoute;
	UPROPERTY() FString CastingActionRoute;
	UPROPERTY() FString VendorActionRoute;
	UPROPERTY() FString TradeActionRoute;
	UPROPERTY() int32 NativePendingCommands = 0;
	UPROPERTY() int64 NativeLastActionSequence = 0;
	UPROPERTY() FString PlayerMovementSource;
	UPROPERTY() float NativeLastServerDistance = 0.0f;
	UPROPERTY() float NativeMaximumServerDistance = 0.0f;
	UPROPERTY() int64 NativeForceCorrections = 0;
	UPROPERTY() bool bPreWorldModelPresent = false;
	UPROPERTY() bool bPreWorldScreenPresent = false;
	UPROPERTY() bool bPreWorldConnected = false;
	UPROPERTY() bool bPreWorldValid = false;
	UPROPERTY() bool bPreWorldStale = false;
	UPROPERTY() FString PreWorldMode;
	UPROPERTY() int64 PreWorldGeneration = 0;
	UPROPERTY() FString PreWorldSelectedGid;
	UPROPERTY() int32 PreWorldAllowedCharacters = 0;
	UPROPERTY() int32 PreWorldRosterCount = 0;
	UPROPERTY() int32 PreWorldActiveCount = 0;
	UPROPERTY() int32 PreWorldDeletedCount = 0;
	UPROPERTY() bool bPreWorldCanCreate = false;
	UPROPERTY() bool bPreWorldCanDelete = false;
	UPROPERTY() FString PreWorldStatusMessage;
	UPROPERTY() FString SectionName;
	UPROPERTY() int64 FrameIndex = 0;
	UPROPERTY() FString PlayerObjectId;
	UPROPERTY() int32 PublishedObjects = 0;
	UPROPERTY() int32 MirroredActors = 0;
	UPROPERTY() int32 RealMeshActors = 0;
	UPROPERTY() int32 SkeletalActors = 0;
	UPROPERTY() int32 PlaceholderActors = 0;
	UPROPERTY() int32 TerrainActors = 0;
	UPROPERTY() int32 SceneActors = 0;
	UPROPERTY() int32 SceneryActors = 0;
	UPROPERTY() int32 EnvCellActors = 0;
	UPROPERTY() bool bOverlayPresent = false;
	UPROPERTY() bool bOverlayShellModalActive = false;
	UPROPERTY() int32 OverlayWidth = 0;
	UPROPERTY() int32 OverlayHeight = 0;
	UPROPERTY() bool bLegacyViewEnabled = false;
	UPROPERTY() bool bLegacyViewProducerReady = false;
	UPROPERTY() FString LegacyViewMode;
	UPROPERTY() FString LegacyViewReason;
	UPROPERTY() int32 LegacyViewRequestSeq = 0;
	UPROPERTY() int32 LegacyViewFrameSequence = 0;
	UPROPERTY() int32 LegacyViewWidth = 0;
	UPROPERTY() int32 LegacyViewHeight = 0;
	UPROPERTY() int32 LegacyViewPrewarmCount = 0;
	UPROPERTY() int32 LegacyViewDroppedFrames = 0;
	UPROPERTY() float LegacyViewFrameAgeMs = 0.0f;
	UPROPERTY() float LegacyViewFreshFps = 0.0f;
	UPROPERTY() float LegacyViewEntryP95Ms = 0.0f;
	UPROPERTY() float LegacyViewReturnP95Ms = 0.0f;
	UPROPERTY() float LegacyViewInputP95Ms = 0.0f;
	UPROPERTY() float LegacyViewFrameAgeP95Ms = 0.0f;
	UPROPERTY() float LegacyViewRemasteredCpuP95Ms = 0.0f;
	UPROPERTY() int32 LegacyViewPerformanceSamples = 0;
	UPROPERTY() FString LegacyViewCapability;
	UPROPERTY() int32 MarkerActors = 0;
	UPROPERTY() bool bRadarPresent = false;
	UPROPERTY() bool bRadarVisible = false;
	UPROPERTY() FString RadarClass;
	UPROPERTY() int32 RadarContacts = 0;
	UPROPERTY() int32 RadarSourceCount = 0;
	UPROPERTY() float RadarRange = 0.0f;
	UPROPERTY() float RadarHeadingDegrees = 0.0f;
	UPROPERTY() bool bRadarCoordinatesEnabled = false;
	UPROPERTY() bool bRadarCoordinatesValid = false;
	UPROPERTY() float RadarCoordinateEastWest = 0.0f;
	UPROPERTY() float RadarCoordinateNorthSouth = 0.0f;
	UPROPERTY() bool bActionBarPresent = false;
	UPROPERTY() bool bActionBarVisible = false;
	UPROPERTY() FString ActionBarClass;
	UPROPERTY() int32 ActionBarPresentation = 0;
	UPROPERTY() int32 ActionBarActiveTab = 0;
	UPROPERTY() int32 ActionBarTabCount = 0;
	UPROPERTY() int32 ActionBarActiveSpellCount = 0;
	UPROPERTY() FString ActionBarSelectedSpellId;
	UPROPERTY() FString ActionBarFirstIconId;
	UPROPERTY() int32 ActionBarFirstIconPowerLevel = 0;
	UPROPERTY() int32 ActionBarSecondIconPowerLevel = 0;
	UPROPERTY() bool bActionBarFirstSelfTargeted = false;
	UPROPERTY() bool bActionBarSecondSelfTargeted = false;
	UPROPERTY() float ActionBarSecondCooldownRemaining = 0.0f;
	UPROPERTY() bool bActionBarCombatValid = false;
	UPROPERTY() bool bActionBarCombatBuilding = false;
	UPROPERTY() bool bActionBarCombatRequestHeld = false;
	UPROPERTY() bool bActionBarAutoRepeatOption = false;
	UPROPERTY() bool bActionBarUseChargeOption = false;
	UPROPERTY() int32 ActionBarAttackHeight = 0;
	UPROPERTY() int32 ActionBarPowerBarMode = 0;
	UPROPERTY() float ActionBarDesiredPower = 0.0f;
	UPROPERTY() float ActionBarChargePower = 0.0f;
	UPROPERTY() float ActionBarRequestedPower = 0.0f;
	UPROPERTY() bool bVitalsPresent = false;
	UPROPERTY() bool bVitalsVisible = false;
	UPROPERTY() FString VitalsClass;
	UPROPERTY() bool bVitalsValid = false;
	UPROPERTY() int32 VitalsHealthCurrent = 0;
	UPROPERTY() int32 VitalsHealthMax = 0;
	UPROPERTY() bool bInventoryPresent = false;
	UPROPERTY() bool bInventoryVisible = false;
	UPROPERTY() FString InventoryClass;
	UPROPERTY() bool bInventoryValid = false;
	UPROPERTY() bool bInventoryComplete = false;
	UPROPERTY() int64 InventoryFlags = 0;
	UPROPERTY() int64 InventoryGeneration = 0;
	UPROPERTY() int32 InventoryItems = 0;
	UPROPERTY() int32 InventoryCurrentBurden = 0;
	UPROPERTY() int32 InventoryMaximumBurden = 0;
	UPROPERTY() int32 InventoryEquippedItems = 0;
	UPROPERTY() int32 InventoryMainPackFreeSlots = 0;
	UPROPERTY() int32 InventoryContainerFreeSlots = 0;
	UPROPERTY() bool bInventoryHeritageKnown = false;
	UPROPERTY() int32 InventoryHeritageGroup = 0;
	UPROPERTY() bool bInventoryAetheriaKnown = false;
	UPROPERTY() int32 InventoryAetheriaBitfield = 0;
	UPROPERTY() int32 InventoryGender = 0;
	UPROPERTY() int32 InventoryPlayerKillerStatus = 0;
	UPROPERTY() int32 InventoryOperationResults = 0;
	UPROPERTY() int64 InventoryLastOperationRequestId = 0;
	UPROPERTY() int32 InventoryLastOperationState = 0;
	UPROPERTY() int32 InventoryLastOperationError = 0;
	UPROPERTY() int32 InventorySelectedView = 0;
	UPROPERTY() int32 InventoryCompactionState = 0;
	UPROPERTY() int32 InventoryCompactionPlanned = 0;
	UPROPERTY() int32 InventoryCompactionCompleted = 0;
	UPROPERTY() FString InventoryCompactionMessage;
	// ADR 0017 P9a: applies counts ApplyModel invocations that reached the content gate;
	// rebuilds counts tab/grid reconstructions. ApplyModel runs from window toggles,
	// widget construction, palette refreshes and local annotation edits -- not only from
	// new snapshots -- so applies EXCEEDING rebuilds is the gate doing work, and both
	// staying flat is the inventory being idle.
	//
	// This deliberately does not count accepted snapshots. The live bridge skips
	// publishing an unchanged inventory snapshot (PublishInventoryV41 memcmps and
	// returns), so "a snapshot arrived without a rebuild" is not an event production can
	// produce, and asserting it would have measured a fiction.
	UPROPERTY() int64 InventoryContentApplies = 0;
	UPROPERTY() int64 InventoryContentRebuilds = 0;
	// ADR 0017 P9b1: proof the v60 detail channel reaches the UE model, not just the
	// shared region. ValueBits is the union of every cached record's presence mask, so
	// a slot that silently stops being populated shows up as a missing bit.
	UPROPERTY() int32 InventoryDetailsCached = 0;
	UPROPERTY() int32 InventoryDetailsKnown = 0;
	UPROPERTY() int32 InventoryDetailSpells = 0;
	UPROPERTY() int32 InventoryDetailValueBits = 0;
	UPROPERTY() int32 InventoryDetailTextChars = 0;
	UPROPERTY() int64 InventoryDetailOverflow = 0;
	// ADR 0017 P9b2: equipped-gear comparison for the REAL selected item (0/0/0 when nothing is
	// selected or it has no comparable data). Occupants = equipped items the selection could
	// replace (multi-slot); Comparable = those sharing a present delta stat; WeaponDamageDelta =
	// selected - first such occupant, proving the arithmetic and presence-gating end to end.
	UPROPERTY() int32 InventoryComparisonOccupants = 0;
	UPROPERTY() int32 InventoryComparisonComparable = 0;
	UPROPERTY() int32 InventoryComparisonWeaponDamageDelta = 0;
	UPROPERTY() bool bCharacterValid = false;
	UPROPERTY() bool bCharacterComplete = false;
	UPROPERTY() bool bCharacterCatalogValid = false;
	UPROPERTY() int32 CharacterModelVersion = 0;
	UPROPERTY() int32 CharacterLevel = 0;
	UPROPERTY() int64 CharacterAvailableXp = 0;
	UPROPERTY() int32 CharacterAvailableSkillCredits = 0;
	UPROPERTY() int32 CharacterSkills = 0;
	UPROPERTY() int32 CharacterAugmentations = 0;
	UPROPERTY() int32 CharacterFocusEffective = 0;
	UPROPERTY() bool bCharacterOperationResult = false;
	UPROPERTY() int32 CharacterOperation = 0;
	UPROPERTY() int32 CharacterTerminalState = 0;
	UPROPERTY() int32 CharacterAfterValue = 0;
	UPROPERTY() bool bCharacterSheetPresent = false;
	UPROPERTY() bool bCharacterSheetVisible = false;
	UPROPERTY() FString CharacterSheetClass;
	UPROPERTY() int32 CharacterSheetTab = -1;
	UPROPERTY() int32 CharacterSheetVisibleRows = 0;
	UPROPERTY() int32 CharacterSheetSelectedRow = 0;
	UPROPERTY() FString CharacterSheetSearch;
	UPROPERTY() int64 CharacterSnapshotApplies = 0;
	UPROPERTY() int64 CharacterSheetContentRebuilds = 0;
	UPROPERTY() float CharacterSheetWidth = 0.0f;
	UPROPERTY() float CharacterSheetHeight = 0.0f;
	UPROPERTY() bool bTargetHudPresent = false;
	UPROPERTY() FString TargetHudClass;
	UPROPERTY() int32 CombatHistoryCount = 0;
	UPROPERTY() bool bChatPresent = false;
	UPROPERTY() bool bCombatWindowPresent = false;
	UPROPERTY() FString ChatClass;
	UPROPERTY() int32 ChatHistoryCount = 0;
	UPROPERTY() int32 UiModConfigured = 0;
	UPROPERTY() int32 UiModLoaded = 0;
	UPROPERTY() bool bUiModPresent = false;
	UPROPERTY() TArray<FString> UiModClasses;
	/** Every text run the live mod widgets display (newline-joined) -- proves the sample
	 *  Blueprint consumed the model API, not merely that its class loaded. */
	UPROPERTY() FString UiModText;
	UPROPERTY() bool bSettingsMenuPresent = false;
	UPROPERTY() bool bSettingsPageVisible = false;
	UPROPERTY() bool bSettingsNativeFallback = false;
	UPROPERTY() bool bSettingsShellWorldCurrent = false;
	UPROPERTY() bool bSettingsAudioWorldCurrent = false;
	UPROPERTY() FString SettingsWidgetClass;
	UPROPERTY() FString SettingsCategory;
	UPROPERTY() bool bSettingsDirty = false;
	UPROPERTY() bool bSettingsGameplayAvailable = false;
	UPROPERTY() bool bSettingsGameplayPending = false;
	UPROPERTY() int64 SettingsGameplayGeneration = 0;
	UPROPERTY() FString SettingsGameplayValues;
	UPROPERTY() int32 SettingsGameplayCompleted = 0;
	UPROPERTY() int32 SettingsGameplayLastTerminalState = 0;
	UPROPERTY() bool bSettingsSafeZoneReady = false;
	UPROPERTY() bool bSettingsLayoutContained = false;
	UPROPERTY() bool bSettingsActionsVisible = false;
	UPROPERTY() float SettingsLocalWidth = 0.0f;
	UPROPERTY() float SettingsLocalHeight = 0.0f;
	UPROPERTY() int32 SettingsFocusableControls = 0;
	UPROPERTY() int32 SettingsAccessibleControls = 0;
	UPROPERTY() FString SettingsFocusedControl;
	UPROPERTY() int32 SettingsAnnouncementSerial = 0;
	UPROPERTY() FString SettingsLastAnnouncement;
	UPROPERTY() bool bSettingsDisplayConfirmationPending = false;
	UPROPERTY() int32 SettingsDisplayConfirmationSeconds = 0;
	UPROPERTY() int32 SettingsResolutionX = 0;
	UPROPERTY() int32 SettingsResolutionY = 0;
	UPROPERTY() int32 SettingsDisplayMode = 1;
	UPROPERTY() bool bSettingsVSync = false;
	UPROPERTY() float SettingsFrameRateLimit = 0.0f;
	UPROPERTY() float SettingsResolutionScale = 100.0f;
	UPROPERTY() int32 SettingsOverallQuality = -1;
	UPROPERTY() int32 SettingsWeatherQuality = 2;
	UPROPERTY() int32 SettingsViewDistanceQuality = 2;
	UPROPERTY() int32 SettingsAntiAliasingQuality = 2;
	UPROPERTY() int32 SettingsShadowQuality = 2;
	UPROPERTY() int32 SettingsGlobalIlluminationQuality = 2;
	UPROPERTY() int32 SettingsReflectionQuality = 2;
	UPROPERTY() int32 SettingsPostProcessQuality = 2;
	UPROPERTY() int32 SettingsTextureQuality = 2;
	UPROPERTY() int32 SettingsEffectsQuality = 2;
	UPROPERTY() int32 SettingsFoliageQuality = 2;
	UPROPERTY() int32 SettingsShadingQuality = 2;
	UPROPERTY() int32 SettingsLandscapeQuality = 2;
	UPROPERTY() float SettingsLookHorizontal = 1.0f;
	UPROPERTY() float SettingsLookVertical = 1.0f;
	UPROPERTY() bool bSettingsInvertVertical = false;
	UPROPERTY() FString SettingsBindingScope;
	UPROPERTY() int32 SettingsResolvedBindingSlots = 0;
	UPROPERTY() bool bSettingsQuitRecoveryPending = false;
	UPROPERTY() FString SettingsQuitStatus;
	UPROPERTY() bool bLiveHideModeHost = false;
	UPROPERTY() bool bInputModalBlocked = false;
	UPROPERTY() bool bInputGameplaySuppressed = false;
	UPROPERTY() int64 InputHeldButtons = 0;
	UPROPERTY() int32 InputDigitalReleaseGates = 0;
	UPROPERTY() int32 InputAnalogReleaseGates = 0;
	UPROPERTY() FString InputLastActivatedAction;
	UPROPERTY() int64 InputActionActivationSerial = 0;
	UPROPERTY() FString InputLastConsumedAction;
	UPROPERTY() int64 InputActionConsumptionSerial = 0;
	UPROPERTY() int64 InputStaleActionPressDrops = 0;
};

/** Renderer-facing mobility and shadow-cache diagnostics for the active world. */
USTRUCT()
struct FAcLightingMobilityStatus
{
	GENERATED_BODY()

	UPROPERTY() int32 StaticMirroredActors = 0;
	UPROPERTY() int32 MovableMirroredActors = 0;
	UPROPERTY() int64 StaticTransformCorrections = 0;
	UPROPERTY() int32 StaticPrimitiveComponents = 0;
	UPROPERTY() int32 StationaryPrimitiveComponents = 0;
	UPROPERTY() int32 MovablePrimitiveComponents = 0;
	UPROPERTY() int32 StaticShadowCasters = 0;
	UPROPERTY() int32 MovableShadowCasters = 0;
	UPROPERTY() int32 MovableShadowLocalLights = 0;
	/** Project shader policy, live toggle, and their effective conjunction. */
	UPROPERTY() bool bNaniteProjectEnabled = false;
	UPROPERTY() bool bNaniteRuntimeEnabled = false;
	UPROPERTY() bool bNaniteRenderingEnabled = false;
};

/**
 * Unreal MCP tools for inspecting what the AcBridge mirror spawned in the *live*
 * UE world -- the question the shared-memory bridge can't answer ("did UE spawn the
 * right mesh, at the right place, for each AC object?"). Editor / PIE only.
 */
UCLASS()
class UAcBridgeToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Lists every actor the AcBridge mirror has spawned in the active world (PIE if
	 * playing, else the editor world), with its AC object_id, the static mesh UE
	 * actually applied, whether that's a real imported mesh or the placeholder cube,
	 * and its world transform. Empty if the mirror subsystem isn't running yet (e.g.
	 * not in PIE, or no in-world frame received). Raises an error if no world.
	 * @return One entry per mirrored actor.
	 */
	UFUNCTION(meta = (AICallable), Category = "AcBridge")
	static TArray<FAcMirroredActor> DumpMirroredActors();

	/** Return current mirror/channel counts and presentation state used by harness assertions. */
	UFUNCTION(meta = (AICallable), Category = "AcBridge")
	static FAcMirrorStatus GetMirrorStatus();

	/**
	 * Inspect or drive pre-world actions through the production model gate.
	 * CharacterGid carries a GID for select, a requested name for submit, a
	 * zero-based field index for the bounded creation-adjustment probes, a page
	 * index for creation_page, "field,direction" for creation_step (the field's
	 * EAcPreWorldCreationField ordinal, 0 heritage), a start area for start_area,
	 * "dx,dy" (the preview's layout units) for
	 * preview_drag (turn) and preview_pan, wheel notches (positive zooms in)
	 * for preview_wheel, or a creator control's widget name for click
	 * (CreationSkill14Raise, CreationSkill14, CreationSectionTrained/Header).
	 * skills replies with the Skills page as it reads (the credits line, the
	 * selection, each row's section, score, costs and buttons) instead. The
	 * reply's preview_camera is yaw, distance, the two pan offsets and the
	 * render target's edge.
	 */
	UFUNCTION(meta = (AICallable), Category = "AcBridge|PreWorld")
	static FString ControlPreWorld(
		const FString& Action, const FString& CharacterGid,
		bool bConfirm = false);

	/** Exercise read-only ADR 0018 P1 presentation without any advancement request. */
	UFUNCTION(meta = (AICallable), Category = "AcBridge|Character")
	static FString ConfigureCharacterSheetPresentation(
		bool bVisible, int32 Tab, const FString& SearchText);

	/** Inspect or drive ADR 0038 through the production housing domain gate. */
	UFUNCTION(meta = (AICallable), Category = "AcBridge|Housing")
	static FString ControlHousing(
		const FString& Action, const FString& PlayerName, bool bValue = false);

	/** Drive the product settings model through typed actions for editor verification. */
	UFUNCTION(meta = (AICallable), Category = "AcBridge|Settings")
	static FString ControlSettings(
		const FString& Action, const FString& Category,
		const FString& Setting, float Value = 0.0f);

	/** Drive ADR 0022 Original View: enable, disable, enter, exit, toggle,
	 * exit_reenter_probe, status, freeze, resume, reset_metrics, or the bounded
	 * input/coordinate probes. enter_emulation_capture renders at the supplied
	 * retail frame dimensions until exit.
	 * Freeze writes the exact accepted RGB
	 * source to Saved/OriginalViewProof for the 1:1 presentation comparison. */
	UFUNCTION(meta = (AICallable), Category = "AcBridge|OriginalView")
	static FString ControlOriginalView(const FString& Action, int32 CaptureWidth = 0, int32 CaptureHeight = 0);

	/** Drive bounded P5 audio certification actions: status, interface_button,
	 * begin_window, or the live boundary_late ambient/interface matrix. */
	UFUNCTION(meta = (AICallable), Category = "AcBridge|Audio")
	static FString ControlAudioCertification(const FString& Action, int32 Count = 1);

	/** Begin or inspect a controlled live HUD layout rollback probe. */
	UFUNCTION(meta = (AICallable), Category = "AcBridge|OriginalView")
	static FString ControlOriginalViewLayoutProbe(
		const FString& Action, const FString& PanelId,
		bool bResize = false, float DeltaX = 100.0f, float DeltaY = 75.0f);

	/** Submit one non-mutating P0 transport probe; used only by the live harness. */
	static bool SubmitInventoryTransportProbe();

	/** ADR 0017 P9b2: select the synthetic fixture two-hander so the mirror samples the comparison
	 *  against a REAL selection (no hard-coded iid in GetMirrorStatus). Harness-only. */
	static bool SelectSyntheticComparisonItem();

	/** Submit one ADR 0017 operation through the production inventory domain. */
	UFUNCTION(meta = (AICallable), Category = "AcBridge|Inventory")
	static FString SubmitInventoryOperation(int32 Action, const FString& SourceIid,
		const FString& TargetIid, const FString& DestinationIid,
		int32 OrdinalOrWieldLocation, int32 Quantity);

	/** Preview, start, or cancel the P3 serialized Compaction workflow. */
	UFUNCTION(meta = (AICallable), Category = "AcBridge|Inventory")
	static FString ControlInventoryCompaction(const FString& Command,
		const FString& ContainerIid, bool bExcludeFavorites = true);

	/** Report the mobility mix that determines movable-light shadow-cache eligibility. */
	UFUNCTION(meta = (AICallable), Category = "AcBridge|Lighting")
	static FAcLightingMobilityStatus GetLightingMobilityStatus();

	/**
	 * Point the next PIE bridge reader at an explicit Harness namespace, or clear the override.
	 * Refuses production-looking names. Must be called before PIE starts.
	 */
	UFUNCTION(meta = (AICallable), Category = "AcBridge|Harness")
	static FString SetHarnessSection(const FString& SectionName);

	/** The Harness namespace the next PIE bridge reader will open; empty when no override is set. */
	UFUNCTION(meta = (AICallable), Category = "AcBridge|Harness")
	static FString GetHarnessSection();

	/**
	 * The account token this editor's play sessions keep their local files under
	 * (Saved/Mattekar/Accounts/<token>/: the Journal's pages, the layout profile): LocalDefault
	 * for a manual or editor launch, else the launch's MATTEKAR_ACCOUNT_SCOPE. Empty when that
	 * scope is invalid, and so those stores read-only. Read-only itself, and answered with no play
	 * session, so a harness can stage a file there before PIE starts (the UI gallery does).
	 */
	UFUNCTION(meta = (AICallable), Category = "AcBridge|Harness")
	static FString GetLocalAccountScope();

	/** Assert exact current counts. Pass -1 for any count/dimension that should be ignored. */
	UFUNCTION(meta = (AICallable), Category = "AcBridge")
	static FString AssertMirrorState(
		int32 ExpectedPublishedObjects,
		int32 ExpectedMirroredActors,
		int32 ExpectedTerrainActors,
		int32 ExpectedEnvCellActors,
		int32 ExpectedMarkerActors,
		int32 ExpectedOverlayWidth,
		int32 ExpectedOverlayHeight);

	/** Assert that one object exists and has the expected applied raw animation DID and observed generation. */
	UFUNCTION(meta = (AICallable), Category = "AcBridge")
	static FString AssertMirroredActor(
		const FString& ObjectId,
		const FString& ExpectedPlaybackAnimId,
		int64 ExpectedPlaybackSeq);

	/**
	 * Returns the mirrored UE actor for a given AC object_id, or raises an error if
	 * there is no mirrored actor with that id.
	 * @param ObjectId AC object id, decimal or 0x-hex (e.g. "0x50000012").
	 * @return The actor.
	 */
	UFUNCTION(meta = (AICallable), Category = "AcBridge")
	static AActor* GetActorForObjectId(const FString& ObjectId);

	/**
	 * Returns the world transform of the Phase-6 follow camera, or raises an error if
	 * it isn't active (no local player mirrored yet).
	 * @return The camera's world transform.
	 */
	UFUNCTION(meta = (AICallable), Category = "AcBridge")
	static FTransform GetFollowCamera();

	/**
	 * Dev: spawn one persistent marker of every D3DService shape (arrow/varrow/ring/cylinder/
	 * sphere/cube/tilted-cube) in a row in front of the follow camera, decoupled from Decal --
	 * to verify the regenerated B2d marker meshes without the live plugin's transient arrows.
	 * Requires PIE running with a mirrored player. Returns a status string.
	 * @return Status (how many shapes were spawned).
	 */
	UFUNCTION(meta = (AICallable), Category = "AcBridge")
	static FString SpawnTestMarkers();

	/**
	 * Drive ADR 0030's editor-only acceptance seam. Contract, dry-shoreline, and
	 * SceneryGen slices use the pre-provider basic-shape route; remastered uses the
	 * project-authored R2B clean-room profile. Actions: load,
	 * status, stream_out, stream_in, rebase, clear. Landblock is optional 0x-hex; empty means all.
	 */
	UFUNCTION(meta = (AICallable), Category = "AcBridge|Biome")
	static FString ControlBiomeP1B(
		const FString& Action, const FString& Slice, const FString& Landblock);

	/**
	 * Runs a console command in the active world (PIE if playing, else the editor world)
	 * and returns any text the command printed. Primary use: setting console variables
	 * live for calibration without a rebuild -- e.g. "ac.ExposureEV 2", "ac.SunLux 0.25",
	 * "ac.SkyRigAtmosphereLux 20000". CVar sets echo "name = value", which is returned so
	 * the caller can confirm the new value took. Returns "ok" when the command prints
	 * nothing. Work runs at frame end, outside the MCP/core ticker; the request stays
	 * pending until execution finishes. Unknown commands and Python failures return errors.
	 * Editor/PIE only.
	 * @param Command The console command line to execute (e.g. "ac.ExposureEV 2").
	 * @return Captured console output, or "ok" if the command printed nothing.
	 */
	UFUNCTION(meta = (AICallable), Category = "AcBridge")
	static UToolCallAsyncResultString* ExecConsole(const FString& Command);

	/** Shared creature review. Actions: open, status, close, set, undo, reset, baseline,
	 * freeze, side (0 left / 1 right), mode (Property hand/grip), point, camera, copy.
	 * Open uses ObjectId or the current selection. Set uses Property and Value; status
	 * lists all properties. Camera Property: front/right/left/back/above/body/close/free/normal.
	 * Contrast Property: normal/objects/slots/regions; regions requires an authored mask.
	 * Status includes mode, color legend, and unavailable-mask messages.
	 * Capture (Property world/neutral) starts five isolated 1024px views; poll status
	 * for capture_state and labeled capture_views paths. cancel_capture restores pose.
	 * Play/pause/step/seek/live review an in-memory recording; step/seek use Value.
	 * Status reports frame_count, zero-based frame_index, playback and equipment_changed.
	 * Forced retail clips: clips lists the creature's own Local clips (status.clips); clip
	 * (Property an id, next or previous) forces one on the live creature and plays it;
	 * clip_play/clip_pause, clip_seek and clip_step (Value frames at 30 fps), clip_speed
	 * (Value -4..4), clip_loop (Value 0/1); clip_off or live return to live playback.
	 * Status reports clip, clip_frame, clip_frames (once posed), clip_playing, clip_partial.
	 * measure returns, for the current pose, each fitted hand's offset (cm) and rotation (deg)
	 * from its Local hand, the hand spread error, and per held item the fist centre in the
	 * item's axes with the grips.json position that would seat it (origin and mid-band grip).
	 * Preview only: close restores starting values; apply keeps edits on the live instance
	 * and closes for gameplay; copy exports authored parameters. No assets are saved. */
	UFUNCTION(meta = (AICallable), Category = "AcBridge|Creatures")
	static FString ControlCreatureReview(const FString& Action, const FString& ObjectId,
		const FString& Property, double Value);

	/** Reference capture for any live creature, with or without an authored replacement:
	 * five orthographic 1024px views (front/back/left/right/above) at one shared scale and
	 * one pose, plus posed, rest and with-equipment visual extents in metres, rig part
	 * count, setup and weenie class. ObjectId empty uses the selection; Mode is neutral
	 * (flat unlit, default) or world. Writes PNGs and reference.json under
	 * Saved/CreatureReference and returns the same JSON. Physics height/radius: datpipe inspect. */
	UFUNCTION(meta = (AICallable), Category = "AcBridge|Creatures")
	static FString CaptureCreatureReference(const FString& ObjectId, const FString& Mode);

	/** The in-PIE light slot editor (#2928, ADR 0041 "Priority light slots"); PIE only. Actions:
	 * open, close, status, save, undo; focus {cell:"0xA9B40155"} picks the room being edited;
	 * add {kind:"wall_torch"|"oil_lamp"|"fixture", setup?, chain?:"medium"|"long", location:[x,y,z], yaw?, priority?, required?, id?}
	 * in prefab-local cm; select {id}; move {id?, location?, yaw?}; nudge {delta:[x,y,z], yaw?};
	 * set {id?, priority?, required?, covers_cm?}; delete {id?}; minimum {value|delta};
	 * new_room {name?} from the focused cell; add_cell / remove_cell for the focused cell (a dungeon
	 * cell keys its room by shape and finish, #3356); exposure {range_ev?, bias_ev?, clear?} sets a
	 * dungeon room's auto-exposure profile;
	 * tool {name: select|torch|oil-lamp|lantern|iron-lantern|chandelier|chandelier-medium|chandelier-long|chandelier-extra-long} and click {origin, direction}
	 * (world) place like a mouse click; snap {id?, origin, direction} moves a slot onto the surface
	 * under that ray (into that surface's room), as a mouse drag would. ArgsJson is a JSON object. Every edit previews live in each
	 * streamed copy; save writes Resources/Lighting/prefab_light_slots_v1.json; closing unsaved
	 * reverts. Returns the status JSON: the room, its light count and minimum, each slot's state. */
	UFUNCTION(meta = (AICallable), Category = "AcBridge|Lighting")
	static FString ControlLightSlots(const FString& Action, const FString& ArgsJson);

	/** Open, close, or inspect ADR 0023's CEF Custom-slot claimant proof window. */
	UFUNCTION(meta = (AICallable), Category = "AcBridge")
	static FString ControlCursorP0Browser(const FString& Action);
};
