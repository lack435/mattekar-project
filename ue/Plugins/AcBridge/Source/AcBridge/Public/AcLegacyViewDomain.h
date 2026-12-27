#pragma once

#include "CoreMinimal.h"
#include "AcDomain.h"
#include "AcAudioPresentationPolicy.h"
#include "AcOriginalViewSceneLoss.h"
#include "AcLegacyViewDomain.generated.h"

class FAcLegacyViewInputPreprocessor;
class FAcLegacyViewWindowsMessageHandler;
class FAcViewSwitchTiming;
class IAcOriginalViewUiAppearance;
class SImage;
class STextBlock;
class UAcBridgeSubsystem;
class UAcLegacyViewPerformance;
class UAcLegacyViewSurface;
class UMattekarSettingsSubsystem;

/** #7121: the Original View source a request names (ac.OriginalView.Emulation) resolves to on this backend. */
int32 AcResolveOriginalViewSource(int32 Requested, bool bNativeBackend);
class UTexture2D;
struct FKey;
struct FKeyEvent;
struct AcLegacyInputEvent;
namespace AcOriginalView { class FScene; class FUiAppearanceCache; }

UENUM()
enum class EAcLegacyViewMode : uint8
{
	Remastered,
	WaitingForFreshFrame,
	Original,
};

enum class EAcNativeSelectionViewEvent : uint8;

/** ADR 0022 Original View owner. The ADR 0021 catalog owns its binding; while
 * active, ordered client results arbitrate every input before ownership changes. */
class UAcCameraDomain;
UCLASS()
class ACBRIDGE_API UAcLegacyViewDomain : public UAcDomain
{
	GENERATED_BODY()

public:
	virtual void Initialize(UAcBridgeSubsystem& Owner) override;
	virtual void Deinitialize() override;
	virtual void TickDomain(const FAcFrameContextV2& Ctx, float Dt) override;
	virtual void OnBridgeLost() override;

	bool HandleExclusivePhysicalKey(const FKey& Key, bool bDown);
	bool HandleClientKey(const FKeyEvent& Event, bool bDown);
	bool HandleClientMouseButton(const struct FPointerEvent& Event,
		bool bDown, bool bDoubleClick);
	bool HandleClientMouseMove(const struct FPointerEvent& Event);
	bool HandleClientMouseWheel(const struct FPointerEvent& Event);
	void HandleNativeTextMessage(void* WindowHandle, uint32 Message,
		uint64 WParam, int64 LParam);
	void HandleFocusState(bool bFocused);
	bool RequestToggle();
	bool RequestEnter(double SourcePressSeconds = 0.0);
	bool RequestEmulationCapture(const FIntPoint& RetailSize);
	// ADR 0031 P4A: fired synchronously at the END of a fully-successful RequestEnter (after every
	// fallible entry step, including PublishLegacyViewControl), before the domain-tick/render phase.
	// Never fired on a failure path or from SetEnabled. UAcWaterDomain uses it as the pre-render
	// Original-View suppression fence for its underwater pass.
	void SetOriginalViewEnterSink(TFunction<void()> Sink) { OriginalViewEnterSink = MoveTemp(Sink); }
	void ClearOriginalViewEnterSink() { OriginalViewEnterSink = {}; }
	void RequestExit(const FString& Reason, double SourcePressSeconds = 0.0);
	void SetEnabled(bool bEnabled);
	bool SetCertificationFrozen(bool bFrozen);
	bool SaveCertificationSource(const FString& FileStem, FString& OutPath) const;
	bool RunImePayloadProbe();
	bool RunReservedToggleProbe();
	FString RunCoordinateMappingProbe() const;
	void ResetPerformanceMetrics();

	EAcLegacyViewMode GetMode() const { return Mode; }
	bool IsNativeUiPreviewActive() const { return bUiPreviewActive; }
	/**
	 * The preview borrows these visuals while the normal window owns geometry, state and input: the
	 * retail appearance unless one was set.
	 */
	TSharedPtr<const IAcOriginalViewUiAppearance> GetNativeUiPreviewAppearance() const;
	void SetNativeUiPreviewAppearance(TSharedPtr<const IAcOriginalViewUiAppearance> Appearance);
	/** Mode used by the native world presentation gates (the UI preview keeps the Remastered world). */
	EAcLegacyViewMode GetNativePresentationMode() const
	{
		return bUiPreviewActive ? EAcLegacyViewMode::Remastered : Mode;
	}
	/**
	 * Mode used by Mattekar's HUD: Original View shows none of it in any mode (#5387); retail's own UI stands in its
	 * place, natively in the emulated modes (IsRetailUiHosted) and inside retail's frame otherwise.
	 */
	EAcLegacyViewMode GetHudPresentationMode() const { return Mode; }
	/**
	 * The player is in Original View, or it waits for them: chosen in this running game, and now before the world or on
	 * the way back into it, where the view itself is Remastered (#9808).
	 */
	bool IsOriginalViewStanding() const;
	/** Whether Original View draws retail's UI natively: the emulated renderer or the UI-only preview. */
	bool IsRetailUiHosted() const { return Mode == EAcLegacyViewMode::Original && IsEmulatingOriginalView(); }
	bool IsSceneEmulationActive() const { return bEmulationActive; }
	/** #7142: the emulated Original View is building its first frame; the camera readies its pose meanwhile. */
	bool IsEmulationEntryPending() const { return bEmulationEntryPending && Mode == EAcLegacyViewMode::Remastered; }
	/**
	 * #6113: the camera keeps Original View's native viewer running in Remastered, so an entry has its pose on the frame
	 * it is requested instead of waiting for the viewer to start. Native backend, emulated Original View, in world, no
	 * teleport hold.
	 */
	bool ShouldWarmEntryPose() const;
	/** #7229: why a pending entry has not shown yet (camera_pose, a scene stage, entity_content, capture_size,
	 *  "content_hold for <kind>" or show) and how long it has waited; false when no entry is pending. */
	bool DescribeEntryWait(FString& OutReason, double& OutWaitSeconds) const
	{
		// Only this request's record: an abandoned entry's stays until the new one's first progress update.
		const bool bCurrent = IsEmulationEntryPending() && EntryProgress.RequestFrame == EmulationEntryRequestFrame;
		OutReason = bCurrent ? EntryProgress.WaitReason : FString();
		OutWaitSeconds = bCurrent ? EntryProgress.WaitSeconds : 0.0;
		return !OutReason.IsEmpty();
	}
	bool UsesEmulatedWorldPicking() const { return Mode == EAcLegacyViewMode::Original && bEmulationActive; }
	uint32 PickEmulatedWorldObject(FVector2D ViewportFraction, TFunctionRef<bool(uint32)> IsCandidate) const;
	class UTextureRenderTarget2D* GetEmulatedPortalDestination() const;
#if WITH_DEV_AUTOMATION_TESTS
	bool OwnsOriginalViewViewportSurface(const class SWidget& Widget) const;
	void AppendUnexpectedWorldAssets(TArray<FString>& OutAssets) const;
#endif
	const TCHAR* GetSourceKind() const;
	FString DescribeEmulationCoverage() const;
	/** Cells for the latest ready emulated frame. A viewer cell of zero denotes an outdoor view. */
	bool CopyOriginalViewRoomVisibility(uint32& OutViewerCell, TArray<uint32>& OutVisibleCells,
		TArray<uint32>& OutDrawnCells) const;
	bool IsEnabled() const;
	bool NeedsNativeEntryFrame() const;
	bool IsProducerReady() const;
	bool IsInputReady() const
	{
		return (InputStatusFlags & 1u) != 0u && InputFailure == 0u;
	}
	uint32 GetInputFailure() const { return InputFailure; }
	uint32 GetInputModeGeneration() const { return ModeGeneration; }
	uint32 GetClientCursorDid() const { return ClientCursorDid; }
	uint32 GetRequestSeq() const { return RequestSeq; }
	uint32 GetFrameSequence() const { return AcceptedFrameSequence; }
	uint32 GetEntryBaselineFrameSequence() const { return EntryBaselineFrameSequence; }
	/**
	 * A read-only, single-line snapshot of why a WaitingForFreshFrame entry has not
	 * yet accepted a legacy frame: the consumer's request/baseline/accepted state, the
	 * bridge's published descriptor, and the exact AcceptFreshFrame rejection clause
	 * (issue #564). Never mutates state; safe to call from a diagnostic console command.
	 */
	FString DescribeStuckFrame() const;
	/** Read-only, machine-parseable snapshot of every RequestEnter prerequisite. */
	FString DescribeEntryReadiness() const;
	uint32 GetSourceWidth() const;
	uint32 GetSourceHeight() const;
	uint32 GetPrewarmCount() const;
	uint32 GetDroppedFrames() const;
	float GetFrameAgeMs() const;
	float GetFreshFramesPerSecond() const;
	float GetEntryLatencyP95Ms() const;
	float GetReturnLatencyP95Ms() const;
	float GetInputLatencyP95Ms() const;
	float GetFrameAgeP95Ms() const;
	float GetFrameIntervalP95Ms() const;
	float GetRemasteredCpuP95Ms() const;
	float GetConsumerReadP95Ms() const;
	float GetConsumerUploadP95Ms() const;
	float GetAppFrameP95Ms() const;
	float GetGameThreadP95Ms() const;
	float GetRenderThreadP95Ms() const;
	float GetGpuFrameP95Ms() const;
	uint32 GetFrameStallCount() const;
	int32 GetPerformanceSampleCount() const;
	FString GetCapabilitySummary() const;
	FText GetPlayerCapabilitySummary() const;
	/**
	 * True once the summary carries a verdict rather than a progress note. The pending
	 * and measuring states describe the bridge warming up, which is a fact about our
	 * plumbing and not something a player can act on; only the settled ready/below-target
	 * results name a resolution and belong on a player-facing surface.
	 */
	bool HasSettledPlayerCapability() const;
	const FString& GetLastReason() const { return LastReason; }

private:
	friend class AcOriginalView::FScene;
	void ObserveSelectionView(EAcNativeSelectionViewEvent Event) const;
	friend class UAcLegacyViewSurface;
	friend class FAcOriginalViewBrightnessOwnershipTest;
	friend class FAcOriginalViewDragPresentationTest;
	friend class FAcOriginalViewMenuCleanupTest;
	friend class FAcOriginalViewNativePresentationTest;
	friend class FAcCameraEntryPoseTest;
	friend class FAcOriginalViewRetailKeysTest;
	friend class FAcOriginalViewRetailKeysReuseTest;
	friend class FAcOriginalViewCustomToggleTest;
	friend class FAcOriginalViewEntryRefusalTest;
	friend class FAcOriginalViewEmulationHintTest;
	friend class FAcOriginalViewSessionChoiceTest;

	bool IsEmulatingOriginalView() const { return bEmulationActive || bUiPreviewActive; }
	/**
	 * #5940: Original View's keys are live exactly while it is emulated (the emulation, the UI preview), where
	 * Mattekar's catalog reads the keys; the retail client's frame hands them to the client instead.
	 */
	void SyncOriginalViewBindings();
	/** #6684: the native backend's emulated Original View draws no Decal, so the sidecar's overlay rises above its retail UI. */
	void SyncDecalOverlayLayer();
	void TickPresentation(const FAcFrameContextV2& Ctx, float Dt);
	void InitializeSessionViewChoice(UAcBridgeSubsystem& Owner);
	void RememberSessionViewChoice(bool bOriginal);
	void TickSessionViewChoice(bool bInWorld, bool bEnteringWorld);
	bool CanResumeSessionView() const;
	/** The Original View source in effect: ac.OriginalView.Emulation, with the client frame only on the retail backend. */
	int32 GetOriginalViewSource() const;
	/** #7121: a source change while Original View is up leaves it and re-enters on the new source. */
	void TickSourceSwitch(double Now);
	void SuspendPresentation(const FString& Reason, double SourcePressSeconds = 0.0);
#if !UE_BUILD_SHIPPING
	void SyncViewSwitchTiming(UWorld* World);
	void BeginViewSwitchTiming(double PressSeconds, bool bEnteringOriginal);
	void SubmitViewSwitchTiming() const;
#endif
	void ExitPresentation(const FString& Reason, double SourcePressSeconds);
	/**
	 * #7142: the camera ticks before this domain. A pending entry puts the camera's Original View pose on for the frame
	 * it may show (false while the native viewer has none); FinishCameraHandoff then puts the Remastered pose back if
	 * the entry did not show, or resolves the Remastered view again after an exit in this tick.
	 */
	bool ApplyEntryCameraPose();
	/**
	 * bTeleportHolding: a teleport, portal-space or logoff hold. The portal covers the world through it, so a pending
	 * entry goes ahead without a pose rather than wait the hold out (#7449; the pose may predate the move, #6113).
	 */
	bool ApplyEntryCameraPose(UAcCameraDomain& Camera, double Now, bool bTeleportHolding = false);
	void FinishCameraHandoff(const FAcFrameContextV2& Ctx, bool bEmulationShownAtStart);
	/** #7157: log why an emulated entry is still waiting, the frame time from its Show to the next frame, and the
	 *  scene's coverage at Show and shortly after. */
	void NoteEntryProgress(bool bEntryPoseWaiting, bool bSceneReady, double Now);
	/** #7157: whether a ready entry keeps the Remastered view up because its frame is still mostly streaming, until
	 *  the hold's cap. */
	bool HoldEntryForContent(double Now);
	/** Starts an emulated entry's wait for its camera pose and its content hold. */
	void BeginEmulationEntry(double Now);
	/** #7157: in world, opens what the first entry would wait for; out of world, releases the scene. */
	void PrewarmEmulation(const FAcFrameContextV2& Ctx, bool bEmulationSource);
	void SyncOriginalViewBrightness(UWorld* World);
	void RegisterExclusiveInput();
	void UnregisterExclusiveInput();
	void SetPresentationExclusive(bool bExclusive);
	bool AcceptFreshFrame();
	// #1441/#1413: refresh LastProducerSequence/LastProducerProgressSeconds from the
	// current descriptor, and report how long the producer has published nothing new.
	void UpdateProducerProgress(double Now);
	uint32 GetProducerNoProgressMs(double Now) const;
	double GetAcceptedCaptureAgeSeconds() const;
	void ResetResolutionPerformance(uint32 Width, uint32 Height);
	bool QueueLegacyEvent(struct AcLegacyInputEvent Event, uint32* OutSequence = nullptr);
	void DrainInputResults();
	void QueueReleaseAll(bool bHardRelease = false);
	bool ScreenToClient(const FVector2D& Screen, int32& OutX, int32& OutY,
		bool bRequireInside) const;
	void RegisterWindowsMessageHandler();
	void UnregisterWindowsMessageHandler();
	bool PrepareOriginalViewAudio(uint32 PresentationGeneration);
	bool CommitOriginalViewAudio(uint32 PresentationGeneration);
	void CommitRemasteredAudio(uint32 PresentationGeneration);
	void CommitEmulatedAudio();
	bool CanEnterOriginalView(FString& OutReason) const;
	bool FindEntryBlocker(FString& OutReason) const;
	bool RefuseEntry(FString Reason);
	void ReportEntryRefusal(const FString& Reason) const;
	void AbandonEmulationEntry(const FString& Reason, const FString& Detail);
	void ExitAfterFailure(const FString& Reason);
	void PrepareMattekarUiForEntry();
	void RequestDeferredInputExit(const TCHAR* Reason);
	/** The cinematic clean feed is on, so the client's frame is asked for without its own UI (v155). */
	bool ShouldHideClientUi() const;

	UPROPERTY(Transient) TObjectPtr<UAcBridgeSubsystem> Subsystem;
	UPROPERTY(Transient) TObjectPtr<UMattekarSettingsSubsystem> SessionSettings = nullptr;
	bool bResumeSessionViewPending = false;
	/** The entry being built is the choice coming back, not a press. */
	bool bResumingSessionView = false;
	/** ADR 0022 on-screen surface: owns the frame texture, the Slate frame/status widget and the entry
	 *  hint. UpdateTexture / EnsureWidget / RemoveWidget / UpdateStatusSurface delegate here; the frame
	 *  descriptor + accept/mode state machine stay on this domain. */
	UPROPERTY(Transient) TObjectPtr<UAcLegacyViewSurface> Surface;
	TSharedPtr<FAcLegacyViewInputPreprocessor> ExclusiveInput;
	TSharedPtr<AcOriginalView::FScene> Emulation;
#if !UE_BUILD_SHIPPING
	TSharedPtr<FAcViewSwitchTiming> ViewSwitchTiming;
#endif
	FIntPoint EmulationCaptureSize = FIntPoint::ZeroValue;
	TSharedPtr<const IAcOriginalViewUiAppearance> UiPreviewAppearance;
	mutable TSharedPtr<AcOriginalView::FUiAppearanceCache> NativeUiArt;
	bool bEmulationActive = false;
	// An accepted emulation entry whose scene is still being built. The scene is built only while
	// entering or active; in Remastered it only opens its indoor DATs ahead of an entry (#7157).
	bool bEmulationEntryPending = false;
	bool bEntryCameraPoseApplied = false;
	/** GFrameCounter when the entry was requested: the camera, which ticks first, has not seen it on that frame. */
	uint64 EmulationEntryRequestFrame = 0;
	/** When the entry began waiting for the camera's pose: 0 not waiting, -1 gave up (the wait is capped). */
	double EntryPoseWaitStartSeconds = 0.0;
	/** NoteEntryProgress's record of one entry, keyed by its request frame. */
	struct FEntryProgress
	{
		uint64 RequestFrame = 0;
		double StartSeconds = 0.0;
		bool bWaitReported = false;
		/** What the pending entry waits for, as its log line says, and for how long; empty when nothing waits. */
		FString WaitReason;
		double WaitSeconds = 0.0;
		uint64 ShownFrame = 0;
		double ShownSeconds = 0.0;
		bool bShownReported = false;
		bool bSettledReported = false;
		FString ShownCoverage;
	};
	FEntryProgress EntryProgress;
	double EmulationEntryDeadline = 0.0;
	/** Until when an entry keeps the Remastered view up while its frame is mostly still streaming (#7157). */
	double EntryContentHoldDeadline = 0.0;
	/** The content the entry is holding for, for the log: empty when it is not holding. */
	const TCHAR* EntryContentGap = TEXT("");
	bool bUiPreviewActive = false;
	int32 ObservedSource = 0;
	bool bSourceObserved = false;
	double SourceSwitchReentryDeadline = 0.0;
	FAcLegacyViewWindowsMessageHandler* WindowsMessageHandler = nullptr;
	TFunction<void()> OriginalViewEnterSink;

	struct FAcLegacyFrameDescriptorState* Descriptor = nullptr;
	struct FAcLegacyFrame* FrameScratch = nullptr;
	struct FAcLegacyFrame* FrameReadScratch = nullptr;
	uint32 DescriptorLastSeq = 0;
	uint32 RequestSeq = 0;
	uint32 EntryBaselineFrameSequence = 0;
	uint32 AcceptedFrameSequence = 0;
	// #1441/#1413: the producer's last-observed published frame_sequence and the
	// wall-clock time it last advanced. Entry and stall gates measure the producer's
	// own forward progress against this, not a flat deadline, so a healthy-but-slow
	// producer under GPU contention is not mistaken for a wedged one.
	uint32 LastProducerSequence = 0;
	double LastProducerProgressSeconds = 0.0;
	// #1441: wall-clock time of the last successful frame acceptance. The consumer-
	// acceptance watchdog uses it to catch a producer-advancing-but-consumer-stuck
	// freeze that the producer-progress gate cannot see. This is the accept-event time,
	// not the capture-age-backdated LastAcceptedSeconds the status surface reads.
	double LastFrameAcceptWallSeconds = 0.0;
	uint32 CurrentBridgeEpoch = 0;
	uint32 ModeGeneration = 0;
	uint32 InputStatusFlags = 0;
	uint32 InputFailure = 0;
	uint32 ClientCursorDid = 0;
	uint32 ClientCursorSeq = 0;
	uint32 HeldMouseButtons = 0;
	uint32 PendingMouseLookSequence = 0;
	TSet<uint32> TracedInputSequences;
	uint32 PendingAudioPresentationGeneration = 0;
	EAcLegacyViewMode Mode = EAcLegacyViewMode::Remastered;
	double EntryStartSeconds = 0.0;
	double LastAcceptedSeconds = 0.0;
	FAcAudioReadinessGracePolicy AudioReadinessGrace;
	bool bLatestInWorld = false;
	// ADR 0022 / 0020: whether the active Original View session was entered in-world.
	// In-world entry hands the UE-owned audio back to the certified REPLAY route; a
	// pre-world entry (at the native character list) has no UE audio ownership to
	// transfer, so it skips the audio handoff entirely. Also arbitrates the active-mode
	// exit: crossing the world boundary relative to entry returns to Mattekar.
	bool bEnteredInWorld = false;
	bool bEntryFrameReady = false;
	bool bCertificationFrozen = false;
	// #5734: a short gap in the scene keeps the last frame up; a lasting one returns to Mattekar.
	AcOriginalView::FSceneLossGrace SceneLoss;
	bool bAppFocused = true;
	bool bWorldMouseLook = false;
	bool bMouseLookDeltaTraced = false;
	FString LastReason;
	FString PendingInputExitReason;
	TMap<uint32, double> TracedInputStartSeconds;
	double EntryPressSeconds = 0.0;

	// ADR 0022 performance-metrics service: owns the sample buffers, the
	// frame-interval clock and stall counter, the measured client resolution, and
	// the p95 / budget / capability derivations. The metric methods delegate to it.
	UPROPERTY(Transient) TObjectPtr<UAcLegacyViewPerformance> Performance;
};
