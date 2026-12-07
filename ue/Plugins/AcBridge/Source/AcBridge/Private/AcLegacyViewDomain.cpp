#include "AcLegacyViewDomain.h"
#include "AcAppFocus.h"
#include "AcUiWindowManager.h"

#include "AcLegacyViewParticipants.h"
#include "AcLegacyViewPerformance.h"
#include "AcLegacyViewSurface.h"
#include "AcLegacyViewUtilities.h"
#include "AcOriginalViewScene.h"
#include "AcOriginalViewUiAppearance.h"

#include "AcBridgeInput.h"
#include "AcAudioDomain.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterDomain.h"
#include "AcCinematicCameraDomain.h"
#include "AcFrameContext.h"
#include "AcInventoryDomain.h"
#include "AcNotificationsDomain.h"
#include "AcOverlayComposite.h"
#include "AcTeleportGate.h"
#include "AcTargetHud.h"
#include "MattekarSettingsSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "UnrealClient.h"
#include "Engine/World.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "InputCoreTypes.h"
#include "RenderingThread.h"
#include "RenderTimer.h"
#include "DynamicRHI.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateBrush.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Text/STextBlock.h"

THIRD_PARTY_INCLUDES_START
#include "ac_legacy_frame_policy.h"
THIRD_PARTY_INCLUDES_END

DEFINE_LOG_CATEGORY(LogAcLegacyView);

#define LOCTEXT_NAMESPACE "AcLegacyView"

namespace
{
	TAutoConsoleVariable<int32> CVarLegacyViewEnable(
		TEXT("ac.LegacyView.Enable"), 1,
		TEXT("Enable ADR 0022 player-eligible interactive Original View."));
#if !UE_BUILD_SHIPPING
	TAutoConsoleVariable<int32> CVarOriginalViewEmulation(
		TEXT("ac.OriginalView.Emulation"), 1,
		TEXT("Original View source: 1 retail renderer emulation (every player's), 0 the retail client's frame ")
		TEXT("(developer oracle), 2 native UI only."), ECVF_Cheat);
#endif
	// The hidden client's radius must be restored before capture; terrain textures
	// can sharpen after entry. The budget includes radius setup and fresh readback,
	// still below the subsystem's three-second writer-stall quarantine.
	static_assert(AC_LEGACY_HIDDEN_CLIENT_RESTORE_DEADLINE_MS >=
		AC_LEGACY_ENTRY_DEADLINE_MS, "restore deadline must cover the base entry budget");
	// #1441/#1413: the entry frame-acquisition leg no longer expires on this flat
	// budget; it waits while the producer keeps advancing (progress-aware, see
	// AcLegacy_ShouldExitEntryForProgress), bounded by the absolute cap below. The cap
	// must still cover the restore budget and stay under the ~3 s writer-stall guard.
	static_assert(AC_LEGACY_ENTRY_ABSOLUTE_DEADLINE_MS >=
		AC_LEGACY_HIDDEN_CLIENT_RESTORE_DEADLINE_MS,
		"entry cap must cover the hidden-client restore budget");
	static_assert(AC_LEGACY_ENTRY_ABSOLUTE_DEADLINE_MS < 3000u,
		"entry cap must stay below the subsystem writer-stall quarantine");
	constexpr double AudioEntryDeadlineSeconds = 1.0;

	void RunLegacyViewControl(const TArray<FString>& Args, UWorld* World)
	{
		UAcBridgeSubsystem* Bridge = World
			? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		UAcLegacyViewDomain* Legacy = Bridge
			? Bridge->GetDomain<UAcLegacyViewDomain>() : nullptr;
		if (Legacy == nullptr || Args.Num() != 1)
		{
			UE_LOG(LogAcLegacyView, Error,
				TEXT("usage: ac.LegacyView.Control enable|disable|enter|exit|g_probe|reset_metrics|status"));
			return;
		}
		const FString Action = Args[0].ToLower();
		bool bAccepted = true;
		if (Action == TEXT("enable")) Legacy->SetEnabled(true);
		else if (Action == TEXT("disable")) Legacy->SetEnabled(false);
		// The console's own time stands in for a key press, so ac.OriginalView.SwitchTiming
		// can time a switch an automation client cannot press G for.
		else if (Action == TEXT("enter")) bAccepted = Legacy->RequestEnter(FPlatformTime::Seconds());
		else if (Action == TEXT("exit")) Legacy->RequestExit(TEXT("console_exit"), FPlatformTime::Seconds());
		else if (Action == TEXT("g_probe")) bAccepted = Legacy->RunReservedToggleProbe();
		else if (Action == TEXT("reset_metrics")) Legacy->ResetPerformanceMetrics();
		else if (Action != TEXT("status"))
		{
			UE_LOG(LogAcLegacyView, Error,
				TEXT("unknown control action '%s'"), *Action);
			return;
		}
		const TCHAR* Mode = Legacy->GetMode() == EAcLegacyViewMode::Original
			? TEXT("original")
			: (Legacy->GetMode() == EAcLegacyViewMode::WaitingForFreshFrame
				? TEXT("waiting") : TEXT("remastered"));
		UE_LOG(LogAcLegacyView, Display,
			TEXT("control=%s accepted=%d mode=%s source_kind=%s producer_ready=%d input_ready=%d ")
			TEXT("input_failure=%u generation=%u cursor=0x%08X reason=%s"),
			*Action, bAccepted ? 1 : 0, Mode, Legacy->GetSourceKind(),
			Legacy->IsProducerReady() ? 1 : 0,
			Legacy->IsInputReady() ? 1 : 0, Legacy->GetInputFailure(),
			Legacy->GetInputModeGeneration(), Legacy->GetClientCursorDid(),
			*Legacy->GetLastReason());
		UE_LOG(LogAcLegacyView, Display, TEXT("performance %s"),
			*Legacy->GetCapabilitySummary());
	}

	FAutoConsoleCommandWithWorldAndArgs GLegacyViewControlCommand(
		TEXT("ac.LegacyView.Control"),
		TEXT("ADR 0022 control: enable|disable|enter|exit|g_probe|reset_metrics|status."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&RunLegacyViewControl));

	// #564: read-only stuck-window snapshot. Logs a single nonce-tagged line describing why a
	// WaitingForFreshFrame entry has not accepted a legacy frame -- the consumer's request/
	// baseline/accepted state, the bridge's published descriptor, and the exact AcceptFreshFrame
	// rejection clause -- so a certified run can capture the stall over time before cleanup.
	void RunLegacyViewDumpStuckFrame(const TArray<FString>& Args, UWorld* World)
	{
		// Editor ExecConsole may hand us the editor world while PIE is active. Respect a
		// supplied play world (correct under multi-PIE); only when the passed world is not
		// a play world fall back to the first PIE world -- the one running the transport.
		if (World == nullptr || !World->IsPlayInEditor())
		{
			if (GEngine != nullptr)
			{
				for (const FWorldContext& Context : GEngine->GetWorldContexts())
				{
					if (Context.WorldType == EWorldType::PIE && Context.World() != nullptr)
					{
						World = Context.World();
						break;
					}
				}
			}
		}
		const FString Nonce = Args.Num() > 0 ? Args[0] : TEXT("0");
		UAcBridgeSubsystem* Bridge = World
			? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		UAcLegacyViewDomain* Legacy = Bridge
			? Bridge->GetDomain<UAcLegacyViewDomain>() : nullptr;
		if (Legacy == nullptr)
		{
			UE_LOG(LogAcLegacyView, Display,
				TEXT("AC_LEGACY_STUCK nonce=%s error=no_legacy_view_domain"), *Nonce);
			return;
		}
		UE_LOG(LogAcLegacyView, Display, TEXT("AC_LEGACY_STUCK nonce=%s %s"),
			*Nonce, *Legacy->DescribeStuckFrame());
	}

	FAutoConsoleCommandWithWorldAndArgs GLegacyViewDumpStuckFrameCommand(
		TEXT("ac.LegacyView.DumpStuckFrame"),
		TEXT("#564 read-only: log why a WaitingForFreshFrame entry has not accepted a frame."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&RunLegacyViewDumpStuckFrame));
}

// How long an accepted emulation entry may spend loading its scene before it gives up.
static constexpr double EmulationEntrySeconds = 10.0;

// How long a source change made while Original View was up may take to leave it before coming back in.
static constexpr double SourceSwitchReentrySeconds = 5.0;

int32 AcResolveOriginalViewSource(int32 Requested, bool bNativeBackend)
{
	// The retail client's frame exists only on the retail backend; native shows its emulation instead.
	return Requested == OriginalViewRetailFrame && bNativeBackend ? OriginalViewEmulation : Requested;
}

// Every player gets the emulation on either backend (ADR 0059 section 6, #5749). Development
// builds can still select the retail client's frame, the developer oracle, or the UI preview.
int32 UAcLegacyViewDomain::GetOriginalViewSource() const
{
#if UE_BUILD_SHIPPING
	return OriginalViewEmulation;
#else
	const FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	return AcResolveOriginalViewSource(CVarOriginalViewEmulation.GetValueOnGameThread(), Reader && Reader->IsNative());
#endif
}

void UAcLegacyViewDomain::TickSourceSwitch(double Now)
{
	const int32 Source = GetOriginalViewSource();
	const bool bChanged = bSourceObserved && Source != ObservedSource;
	ObservedSource = Source;
	bSourceObserved = true;
	if (bChanged && (Mode != EAcLegacyViewMode::Remastered || bEmulationEntryPending))
	{
		// #7121: the toolbar's OV source changed while Original View was up; leave it and come back on the new one.
		if (bEmulationEntryPending)
		{
			// The player chose this: drop the pending entry without reporting it as a failure.
			UE_LOG(LogAcLegacyView, Display, TEXT("emulation entry abandoned at source_changed"));
			bEmulationEntryPending = false;
			EmulationCaptureSize = FIntPoint::ZeroValue;
			LastReason = TEXT("source_changed");
		}
		else
		{
			SuspendPresentation(TEXT("source_changed"));
		}
		SourceSwitchReentryDeadline = Now + SourceSwitchReentrySeconds;
	}
	if (SourceSwitchReentryDeadline <= 0.0)
	{
		return;
	}
	if (Mode != EAcLegacyViewMode::Remastered || bEmulationEntryPending)
	{
		if (Now > SourceSwitchReentryDeadline)
		{
			SourceSwitchReentryDeadline = 0.0;
		}
		return;
	}
	// The retail frame's producer starts once this source is published, a tick or more after the switch: wait for
	// it quietly, and only at the deadline let the entry report why it cannot enter.
	FString Unready;
	if (Now <= SourceSwitchReentryDeadline && Source == OriginalViewRetailFrame && !CanEnterOriginalView(Unready))
	{
		return;
	}
	SourceSwitchReentryDeadline = 0.0;
	RequestEnter();
}

void UAcLegacyViewDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	InitializeSessionViewChoice(Owner);
	Performance = NewObject<UAcLegacyViewPerformance>(this);
	Surface = NewObject<UAcLegacyViewSurface>(this);
	Surface->Initialize(*this);
	Descriptor = new FAcLegacyFrameDescriptorState();
	FrameScratch = new FAcLegacyFrame();
	FrameReadScratch = new FAcLegacyFrame();
#if PLATFORM_WINDOWS
	ModeGeneration = static_cast<uint32>(GetTickCount());
#else
	ModeGeneration = static_cast<uint32>(FPlatformTime::Cycles());
#endif
	if (ModeGeneration == 0u) ModeGeneration = 1u;
}

void UAcLegacyViewDomain::Deinitialize()
{
#if !UE_BUILD_SHIPPING
	SyncViewSwitchTiming(nullptr);
#endif
	PendingInputExitReason.Reset();
	SuspendPresentation(TEXT("deinitialize"));
	Emulation.Reset();
	SetPresentationExclusive(false);
	UnregisterWindowsMessageHandler();
	if (UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		Input->PublishLegacyViewControl(false, false, 0u, false);
	}
	if (Surface) { Surface->RemoveWidget(); Surface->RemoveEmulationHint(); }
	delete FrameScratch;
	FrameScratch = nullptr;
	delete FrameReadScratch;
	FrameReadScratch = nullptr;
	delete Descriptor;
	Descriptor = nullptr;
	if (Performance) Performance->Reset();
	Subsystem = nullptr;
}

bool UAcLegacyViewDomain::NeedsNativeEntryFrame() const
{
	const int32 Source = GetOriginalViewSource();
	// This runs before the world copy. Entry validates the new frame during domain dispatch. An entry requested between
	// ticks (a console command, a tool) is already pending here and needs the same frame (#6113).
	if (Mode != EAcLegacyViewMode::Remastered || !IsEnabled() || Source == OriginalViewRetailFrame
		|| Source == OriginalViewUiOnly)
	{
		return false;
	}
	const UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	return bEmulationEntryPending || (Input && Input->HasActionPressed(AcLegacyViewPrivate::OriginalViewToggleAction));
}

bool UAcLegacyViewDomain::IsEnabled() const
{
	return CVarLegacyViewEnable.GetValueOnGameThread() != 0;
}

UTextureRenderTarget2D* UAcLegacyViewDomain::GetEmulatedPortalDestination() const
{
	return bEmulationActive && Emulation ? Emulation->GetReadyTarget() : nullptr;
}

const TCHAR* UAcLegacyViewDomain::GetSourceKind() const
{
	if (bUiPreviewActive)
	{
		return TEXT("native-ui-preview");
	}
	if (bEmulationActive)
	{
		return TEXT("emulation");
	}
	return Mode == EAcLegacyViewMode::Remastered ? TEXT("none") : TEXT("retail-frame");
}

FString UAcLegacyViewDomain::DescribeEmulationCoverage() const
{
	return bEmulationActive && Emulation ? Emulation->DescribeStaticCoverage() : TEXT("static_coverage=unavailable");
}

void UAcLegacyViewDomain::SetEnabled(bool bEnabled)
{
	CVarLegacyViewEnable->Set(bEnabled ? 1 : 0, ECVF_SetByConsole);
	if (!bEnabled)
	{
		ExitAfterFailure(TEXT("original_view_disabled"));
	}
}

bool UAcLegacyViewDomain::RequestToggle()
{
	// A toggle while the emulation is still building cancels the entry, as the key press does.
	if (Mode == EAcLegacyViewMode::Remastered && !bEmulationEntryPending) return RequestEnter();
	RequestExit(TEXT("toggle"));
	return true;
}

bool UAcLegacyViewDomain::IsProducerReady() const
{
	if (!Descriptor) return false;
	const AcLegacyFrameDescriptor Raw = AcLegacyViewPrivate::MakeRawDescriptor(*Descriptor);
	return AcLegacy_IsProducerReady(&Raw, CurrentBridgeEpoch) != 0;
}

bool UAcLegacyViewDomain::PrepareOriginalViewAudio(uint32 PresentationGeneration)
{
	UAcAudioDomain* const Audio = Subsystem != nullptr
		? Subsystem->GetDomain<UAcAudioDomain>() : nullptr;
	return Audio != nullptr && Audio->PrepareOriginalViewPresentation(PresentationGeneration);
}

bool UAcLegacyViewDomain::CommitOriginalViewAudio(uint32 PresentationGeneration)
{
	UAcAudioDomain* const Audio = Subsystem != nullptr
		? Subsystem->GetDomain<UAcAudioDomain>() : nullptr;
	return Audio != nullptr && Audio->CommitOriginalViewPresentation(PresentationGeneration);
}

void UAcLegacyViewDomain::CommitRemasteredAudio(uint32 PresentationGeneration)
{
	if (UAcAudioDomain* const Audio = Subsystem != nullptr
		? Subsystem->GetDomain<UAcAudioDomain>() : nullptr)
	{
		Audio->CommitRemasteredPresentation(PresentationGeneration);
	}
}

void UAcLegacyViewDomain::CommitEmulatedAudio()
{
	if (UAcAudioDomain* Audio = Subsystem ? Subsystem->GetDomain<UAcAudioDomain>() : nullptr)
	{
		ModeGeneration = ModeGeneration + 1u == 0u ? 1u : ModeGeneration + 1u;
		Audio->CommitEmulatedPresentation(Mode == EAcLegacyViewMode::Original
			? EAcAudioPresentation::OriginalView : EAcAudioPresentation::Remastered, ModeGeneration);
	}
}

TSharedPtr<const IAcOriginalViewUiAppearance> UAcLegacyViewDomain::GetNativeUiPreviewAppearance() const
{
	// Retail's own art from the player's DATs (#5142), or the stock look when they do not load.
	return UiPreviewAppearance ? UiPreviewAppearance
		: TSharedPtr<const IAcOriginalViewUiAppearance>(IAcOriginalViewUiAppearance::GetRetail());
}

void UAcLegacyViewDomain::SetNativeUiPreviewAppearance(TSharedPtr<const IAcOriginalViewUiAppearance> Appearance)
{
	UiPreviewAppearance = MoveTemp(Appearance);
}

bool UAcLegacyViewDomain::RequestEmulationCapture(const FIntPoint& RetailSize)
{
	if (GetOriginalViewSource() != OriginalViewEmulation || Mode != EAcLegacyViewMode::Remastered
		|| RetailSize.X <= 0 || RetailSize.X > static_cast<int32>(AC_LEGACY_FRAME_MAX_W)
		|| RetailSize.Y <= 0 || RetailSize.Y > static_cast<int32>(AC_LEGACY_FRAME_MAX_H))
	{
		LastReason = TEXT("invalid_emulation_capture_request");
		return false;
	}
	EmulationCaptureSize = RetailSize;
	return RequestEnter();
}

bool UAcLegacyViewDomain::RequestEnter(double SourcePressSeconds)
{
	const int32 Preview = GetOriginalViewSource();
	if (Preview == OriginalViewUiOnly)
	{
		if (!CanEnterOriginalView(LastReason))
		{
			return RefuseEntry(LastReason);
		}
		PrepareMattekarUiForEntry();
		Mode = EAcLegacyViewMode::Original;
		bUiPreviewActive = true;
		CommitEmulatedAudio();
		SyncOriginalViewBindings();
		SyncDecalOverlayLayer();
		LastReason = TEXT("native_ui_preview_ready");
		RememberSessionViewChoice(true);
		return true;
	}
	if (Preview != OriginalViewRetailFrame)
	{
		if (FindEntryBlocker(LastReason))
		{
			return RefuseEntry(LastReason);
		}
		if (Mode != EAcLegacyViewMode::Remastered || !bLatestInWorld || !IsEnabled() || !Subsystem)
		{
			LastReason = TEXT("emulation_scene_unavailable");
			ReportEntryRefusal(!IsEnabled() ? TEXT("original_view_disabled")
				: !bLatestInWorld ? TEXT("not_in_world") : LastReason);
			return false;
		}
		// The next ticks build the scene and enter once it is ready (TickDomain). Building it every
		// Remastered frame instead would cost every player a whole extra scene per frame.
		if (!bEmulationEntryPending)
		{
			BeginEmulationEntry(FPlatformTime::Seconds());
			EmulationEntryDeadline = FPlatformTime::Seconds() + EmulationEntrySeconds;
#if !UE_BUILD_SHIPPING
			BeginViewSwitchTiming(SourcePressSeconds, true);
#endif
		}
		LastReason = TEXT("emulation_preparing");
		RememberSessionViewChoice(true);
		return true;
	}
	FString EntryReadinessReason;
	if (!CanEnterOriginalView(EntryReadinessReason))
	{
		return RefuseEntry(MoveTemp(EntryReadinessReason));
	}
	RequestSeq = RequestSeq + 1u == 0u ? 1u : RequestSeq + 1u;
	const uint32 EntryGeneration = ModeGeneration + 1u == 0u ? 1u : ModeGeneration + 1u;
	bEnteredInWorld = bLatestInWorld;
	// In-world entry prepares the certified REPLAY audio handoff; a pre-world entry has no
	// UE audio ownership to transfer, so it carries no pending audio generation and the
	// WaitingForFreshFrame -> Original transition below cuts on the frame leg alone.
	if (bEnteredInWorld)
	{
		if (!PrepareOriginalViewAudio(EntryGeneration))
		{
			return RefuseEntry(TEXT("audio_presentation_prepare_failed"));
		}
		PendingAudioPresentationGeneration = EntryGeneration;
	}
	else
	{
		PendingAudioPresentationGeneration = 0u;
	}
	ModeGeneration = EntryGeneration;
	EntryBaselineFrameSequence = Descriptor->FrameSequence;
	EntryStartSeconds = FPlatformTime::Seconds();
	// #1441/#1413: measure the entry leg's producer progress from the press, so a
	// producer that sat idle in Remastered is not counted as already-stalled and the
	// leg gets its full grace to observe the request and pipeline the first frame.
	LastProducerSequence = Descriptor->FrameSequence;
	LastProducerProgressSeconds = EntryStartSeconds;
	// Baseline the consumer-acceptance watchdog at the press; the first real accept
	// (during WaitingForFreshFrame) overwrites it before Original mode is reached.
	LastFrameAcceptWallSeconds = EntryStartSeconds;
	EntryPressSeconds = SourcePressSeconds > 0.0
		? SourcePressSeconds : EntryStartSeconds;
	// Frame cadence is an active-mode metric. Do not classify the intentional
	// Remastered interval between sessions as a capture stall on re-entry.
	if (Performance) Performance->ResetFrameIntervalClock();
	bEntryFrameReady = false;
	bCertificationFrozen = false;
	Mode = EAcLegacyViewMode::WaitingForFreshFrame;
	LastReason = TEXT("waiting_for_fresh_frame");
	PrepareMattekarUiForEntry();
	SetPresentationExclusive(true);
	RegisterWindowsMessageHandler();
	bAppFocused = AcAppFocus::HasInputFocus();
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	if (Input == nullptr || !Input->PublishLegacyViewControl(true, true, RequestSeq, ShouldHideClientUi()))
	{
		ExitAfterFailure(TEXT("control_publish_failed"));
		return false;
	}
	// ADR 0031 P4A: entry is fully accepted only here, after every fallible step has succeeded.
	// Fire the pre-render Original-View fence for consumers (e.g. the Water underwater pass).
	if (OriginalViewEnterSink)
	{
		OriginalViewEnterSink();
	}
#if !UE_BUILD_SHIPPING
	BeginViewSwitchTiming(SourcePressSeconds, true);
#endif
	RememberSessionViewChoice(true);
	return true;
}

bool UAcLegacyViewDomain::CanResumeSessionView() const
{
	FString Reason;
	const int32 Source = GetOriginalViewSource();
	if (Source != OriginalViewRetailFrame && Source != OriginalViewUiOnly)
	{
		return Mode == EAcLegacyViewMode::Remastered && bLatestInWorld && IsEnabled() && Subsystem &&
			!FindEntryBlocker(Reason);
	}
	return CanEnterOriginalView(Reason);
}

bool UAcLegacyViewDomain::ShouldHideClientUi() const
{
	const UAcCinematicCameraDomain* Cinematic = Subsystem
		? Subsystem->GetDomain<UAcCinematicCameraDomain>() : nullptr;
	return Cinematic && Cinematic->IsCleanFeedActive();
}

bool UAcLegacyViewDomain::CanEnterOriginalView(FString& OutReason) const
{
	OutReason.Reset();
	if (GetOriginalViewSource() == OriginalViewUiOnly)
	{
		if (Mode != EAcLegacyViewMode::Remastered)
		{
			OutReason = TEXT("already_active");
		}
		else if (!bLatestInWorld || !IsEnabled())
		{
			OutReason = TEXT("not_available_in_current_context");
		}
		return OutReason.IsEmpty() && !FindEntryBlocker(OutReason);
	}
	if (Mode != EAcLegacyViewMode::Remastered)
		OutReason = TEXT("already_active");
	// ADR 0025: in-world, Original View starts and remains on certified REPLAY -- once its fresh
	// frame is ready the audio preparation commits the Faithful OriginalView route at the visual
	// cut, and the audio domain (which ticks before this one) exposes the complete readiness set
	// (assets + output + coherent AcAudioControl generation/epoch/flags). Fail before changing any
	// visual or input state. The audio handoff is purely an in-world concern: pre-world (at the
	// native character list) UE holds no audio ownership and the client emits nothing through the
	// bridge, so there is nothing to hand off -- gate on audio only when in-world.
	const UAcAudioDomain* const Audio = Subsystem != nullptr
		? Subsystem->GetDomain<UAcAudioDomain>() : nullptr;
	if (bLatestInWorld)
	{
		if (OutReason.IsEmpty() &&
			(Audio == nullptr || !Audio->IsOwnershipLatched() ||
				!Audio->IsReplayReadyForOriginalView()))
			OutReason = TEXT("audio_replay_not_ready");
		else if (OutReason.IsEmpty() && Audio->IsPresentationPreparePending())
			OutReason = TEXT("audio_presentation_busy");
	}
	if (OutReason.IsEmpty() && !IsEnabled())
		OutReason = TEXT("not_available_in_current_context");
	else if (OutReason.IsEmpty() && !IsProducerReady())
		OutReason = TEXT("producer_prewarming");
	else if (OutReason.IsEmpty() &&
		((InputStatusFlags & AC_LEGACY_INPUT_STATUS_READY) == 0u ||
			InputFailure != AC_LEGACY_INPUT_FAILURE_NONE))
		OutReason = TEXT("input_arbiter_not_ready");
	if (OutReason.IsEmpty()) FindEntryBlocker(OutReason);
	return OutReason.IsEmpty();
}

bool UAcLegacyViewDomain::FindEntryBlocker(FString& OutReason) const
{
	OutReason.Reset();
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	UMattekarSettingsSubsystem* Settings = GameInstance
		? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
	if (Settings && Settings->IsDisplayConfirmationPending())
		OutReason = TEXT("blocked:display_confirmation");
	else if (Settings && Settings->IsQuitRecoveryPending())
		OutReason = TEXT("blocked:quit_recovery");
	else if (const UAcCharacterDomain* Character = Subsystem
		? Subsystem->GetDomain<UAcCharacterDomain>() : nullptr;
		Character && Character->IsTrainConfirmationPending())
		OutReason = TEXT("blocked:character_training_confirmation");
	else if (const UAcInventoryDomain* Inventory = Subsystem
		? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr)
	{
		if (Inventory->GetCompactionStatus().State ==
			EAcInventoryCompactionState::Preview)
			OutReason = TEXT("blocked:inventory_compaction_preview");
		else if (Inventory->GetBulkMoveStatus().State ==
			EAcInventoryBulkMoveState::Preview)
			OutReason = TEXT("blocked:inventory_bulk_move_preview");
		else if (Inventory->GetVendorTransactionStatus().State ==
			EAcVendorTransactionState::AwaitingConfirmation)
			OutReason = TEXT("blocked:vendor_transaction_confirmation");
	}
	if (OutReason.IsEmpty() && FSlateApplication::IsInitialized() &&
		FSlateApplication::Get().GetActiveModalWindow().IsValid())
	{
		OutReason = TEXT("blocked:slate_modal_window");
	}
	return !OutReason.IsEmpty();
}

static FText OriginalViewRefusalMessage(const FString& Reason)
{
	if (Reason == TEXT("landscape"))
	{
		return LOCTEXT("RefusedLandscape", "Original View could not start. Its landscape is unavailable here.");
	}
	if (Reason == TEXT("indoor_views") || Reason == TEXT("viewer_room"))
	{
		return LOCTEXT("RefusedRoom", "Original View could not start. The room could not be loaded.");
	}
	if (Reason == TEXT("entity_content"))
	{
		return LOCTEXT("RefusedEntities", "Original View could not start. Its object content is unavailable.");
	}
	if (Reason == TEXT("not_in_world"))
	{
		return LOCTEXT("RefusedOutOfWorld", "Enter the world to use Original View.");
	}
	if (Reason.StartsWith(TEXT("blocked:")))
	{
		return LOCTEXT("RefusedByDialog", "Finish or close the open dialog before switching to Original View.");
	}
	if (Reason.StartsWith(TEXT("audio_")))
	{
		return LOCTEXT("RefusedAudio", "Original View could not start. Its audio is unavailable.");
	}
	if (Reason == TEXT("original_view_disabled") || Reason == TEXT("not_available_in_current_context"))
	{
		return LOCTEXT("RefusedDisabled", "Original View is unavailable right now.");
	}
	if (Reason == TEXT("bridge_disconnected") || Reason == TEXT("bridge_epoch_changed"))
	{
		return LOCTEXT("RefusedConnection", "Original View could not start because the connection changed.");
	}
	if (Reason == TEXT("no_view") || Reason == TEXT("no_viewport") || Reason == TEXT("empty_capture") ||
		Reason == TEXT("render_target"))
	{
		return LOCTEXT("RefusedViewport", "Original View could not start. Its viewport is unavailable.");
	}
	if (Reason == TEXT("input_arbiter_not_ready") || Reason == TEXT("input_arbiter_lost") ||
		Reason == TEXT("control_publish_failed"))
	{
		return LOCTEXT("RefusedInput", "Original View could not start. Its controls are unavailable.");
	}
	if (Reason == TEXT("entry_deadline"))
	{
		return LOCTEXT("RefusedDeadline", "Original View took too long to load. Try switching again.");
	}
	if (Reason == TEXT("already_active"))
	{
		return LOCTEXT("RefusedAlreadyActive", "Original View is already open.");
	}
	return LOCTEXT("RefusedFrame", "Original View could not prepare a frame. Try switching again.");
}

#undef LOCTEXT_NAMESPACE

void UAcLegacyViewDomain::ReportEntryRefusal(const FString& Reason) const
{
	if (UAcNotificationsDomain* Notifications = Subsystem ? Subsystem->GetDomain<UAcNotificationsDomain>() : nullptr)
	{
		const bool bShowOutsideWorld = !bLatestInWorld || Reason == TEXT("bridge_disconnected");
		Notifications->Post(OriginalViewRefusalMessage(Reason), EAcNotificationSeverity::Warning,
			bShowOutsideWorld);
	}
}

bool UAcLegacyViewDomain::RefuseEntry(FString Reason)
{
	LastReason = MoveTemp(Reason);
	ReportEntryRefusal(LastReason);
	return false;
}

void UAcLegacyViewDomain::AbandonEmulationEntry(const FString& Reason, const FString& Detail)
{
	UE_LOG(LogAcLegacyView, Display, TEXT("emulation entry abandoned at %s"), *Detail);
	bEmulationEntryPending = false;
	EmulationCaptureSize = FIntPoint::ZeroValue;
	LastReason = Reason;
	ReportEntryRefusal(Detail);
}

void UAcLegacyViewDomain::ExitAfterFailure(const FString& Reason)
{
	const bool bEntryFailed = bEmulationEntryPending || Mode == EAcLegacyViewMode::WaitingForFreshFrame;
	SuspendPresentation(Reason);
	if (bEntryFailed)
	{
		ReportEntryRefusal(Reason);
	}
}

void UAcLegacyViewDomain::PrepareMattekarUiForEntry()
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	UMattekarSettingsSubsystem* Settings = GameInstance
		? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
	const bool bClosedSystemMenu = Settings && Settings->IsSystemMenuOpen();
	if (bClosedSystemMenu) Settings->CloseSystemMenu();
	const int32 CancelledHudInteractions =
		UAcHudPanel::CancelAllLayoutInteractions(World);
	const bool bCancelledDrag = World && UAcUiWindowManager::CancelDragInWorld(*World);
	UAcUiWindowManager::DismissAllMenus();
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().ReleaseMouseCapture();
	}
	UE_LOG(LogAcLegacyView, Display,
		TEXT("entry UI cleanup system_menu=%d hud_interactions=%d drag_drop=%d"),
		bClosedSystemMenu ? 1 : 0, CancelledHudInteractions, bCancelledDrag ? 1 : 0);
}

void UAcLegacyViewDomain::ExitPresentation(const FString& Reason,
	double SourcePressSeconds)
{
#if !UE_BUILD_SHIPPING
	if (Mode == EAcLegacyViewMode::Original && !bUiPreviewActive)
	{
		BeginViewSwitchTiming(SourcePressSeconds, false);
	}
#endif
	PendingInputExitReason.Reset();
	EmulationCaptureSize = FIntPoint::ZeroValue;
	bEmulationEntryPending = false;
	if (IsEmulatingOriginalView())
	{
		if (const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr; World && Mode == EAcLegacyViewMode::Original)
		{
			UAcUiWindowManager::CancelDragInWorld(*World);
		}
		if (bEmulationActive && Emulation)
		{
			Emulation->Hide();
		}
		if (Surface) { Surface->RemoveEmulationHint(); }
		bEmulationActive = false;
		bUiPreviewActive = false;
		SyncOriginalViewBindings();
		SyncDecalOverlayLayer();
		bCertificationFrozen = false;
		Mode = EAcLegacyViewMode::Remastered;
		CommitEmulatedAudio();
		LastReason = Reason;
		return;
	}
	if (Mode == EAcLegacyViewMode::Remastered)
	{
		LastReason = Reason;
		return;
	}
	// Restore and immediately publish sustained semantic input before releasing
	// the native lane, so locomotion and charged jump keep one owner.
	SetPresentationExclusive(false);
	QueueReleaseAll(false);
	TracedInputSequences.Reset();
	TracedInputStartSeconds.Reset();
	PendingMouseLookSequence = 0u;
	bWorldMouseLook = false;
	// Every audio target receives its own newer generation. This also cancels an entry whose
	// preparation completed but whose fresh frame never committed.
	ModeGeneration = ModeGeneration + 1u == 0u ? 1u : ModeGeneration + 1u;
	CommitRemasteredAudio(ModeGeneration);
	PendingAudioPresentationGeneration = 0u;
	bEntryFrameReady = false;
	AudioReadinessGrace.Reset();
	Mode = EAcLegacyViewMode::Remastered;
	bCertificationFrozen = false;
	LastReason = Reason;
	UnregisterWindowsMessageHandler();
	if (Surface) { Surface->RemoveWidget(); }
	if (FrameScratch)
	{
		FrameScratch->Pixels.Reset();
		FrameScratch->Width = 0u;
		FrameScratch->Height = 0u;
		FrameScratch->Pitch = 0u;
		FrameScratch->CaptureTickMs = 0u;
	}
	if (UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		Input->PublishLegacyViewControl(IsEnabled(), false, 0u, false);
	}
	if (SourcePressSeconds > 0.0)
	{
		const float ReturnLatencyMs = static_cast<float>(
			(FPlatformTime::Seconds() - SourcePressSeconds) * 1000.0);
		if (Performance) Performance->RecordReturnLatency(ReturnLatencyMs);
		UE_LOG(LogAcLegacyView, Display,
			TEXT("Original View return latency_ms=%.3f generation=%u"),
			ReturnLatencyMs, ModeGeneration);
	}
	UE_LOG(LogAcLegacyView, Log, TEXT("Original View -> Remastered (%s)"), *Reason);
}

void UAcLegacyViewDomain::SyncOriginalViewBindings()
{
	if (UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		const FAcBridgeReader* Reader = Subsystem->GetReader();
		Input->SetOriginalViewBindingsActive(IsEmulatingOriginalView(), bEmulationActive && Reader && Reader->IsNative());
	}
}

void UAcLegacyViewDomain::SyncDecalOverlayLayer()
{
	const FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	if (!Reader || !Reader->IsNative())
	{
		return;
	}
	if (UAcOverlayComposite* Overlay = Subsystem->GetDomain<UAcOverlayComposite>())
	{
		Overlay->SetLegacyViewActive(IsEmulatingOriginalView());
	}
}

void UAcLegacyViewDomain::SetPresentationExclusive(bool bExclusive)
{
	if (UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		Input->SetLegacyViewInputBlocked(bExclusive);
	}
	if (UAcOverlayComposite* Overlay = Subsystem
		? Subsystem->GetDomain<UAcOverlayComposite>() : nullptr)
	{
		Overlay->SetLegacyViewActive(bExclusive);
	}
	if (bExclusive) RegisterExclusiveInput();
	else UnregisterExclusiveInput();
}

void UAcLegacyViewDomain::OnBridgeLost()
{
	// UAcBridgeSubsystem::DestroyAllMirrored() calls this on EVERY domain in two very different
	// situations: a genuine bridge loss (writer gone / stall teardown -- the reader is CLOSED
	// first), and the ordinary out-of-world char-select reap, which runs on the SAME live
	// connection so world-mirroring domains drop their actors. Original View is valid at the
	// native character list (a pre-world session), so the reap must NOT be mistaken for a loss:
	// zeroing the epoch here would tear down a live pre-world session every tick and prevent
	// entry. Only reset on a real disconnect; the TickDomain world-boundary guard already returns
	// an in-world session to Mattekar when the client leaves the world on a live connection.
	if (Subsystem != nullptr && Subsystem->IsBridgeConnected())
	{
		return;
	}
	ExitAfterFailure(TEXT("bridge_disconnected"));
	CurrentBridgeEpoch = 0u;
	AcceptedFrameSequence = 0u;
	EntryBaselineFrameSequence = 0u;
	bLatestInWorld = false;
	InputStatusFlags = 0u;
	InputFailure = AC_LEGACY_INPUT_FAILURE_NONE;
	// Not only on the next epoch mismatch: domains call this directly on reader loss,
	// and until a new epoch is observed HasSettledPlayerCapability() would keep
	// reporting a verdict measured by the client that just went away.
	ResetResolutionPerformance(0u, 0u);
}

// The game viewport's size in physical pixels; zero when there is no game viewport.
static FIntPoint GetGameViewportSize()
{
	if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
	{
		return GEngine->GameViewport->Viewport->GetSizeXY();
	}
	return FIntPoint::ZeroValue;
}

void UAcLegacyViewDomain::TickPresentation(const FAcFrameContextV2& Ctx, float Dt)
{
	const uint64 TickStartCycles = FPlatformTime::Cycles64();
	const double Now = FPlatformTime::Seconds();
	// #7142: the camera ticked before this domain, so a switch in this tick hands it over now (FinishCameraHandoff).
	const bool bEmulationShownAtStart = bEmulationActive;
	ON_SCOPE_EXIT { FinishCameraHandoff(Ctx, bEmulationShownAtStart); };
	if (Mode != EAcLegacyViewMode::Remastered && Performance)
	{
		Performance->RecordAppFrame(Dt * 1000.0f);
		Performance->RecordGameThread(
			FPlatformTime::ToMilliseconds(GGameThreadTime));
		Performance->RecordRenderThread(
			FPlatformTime::ToMilliseconds(GRenderThreadTime));
		Performance->RecordGpuFrame(
			FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles()));
	}
	if (!PendingInputExitReason.IsEmpty())
	{
		const FString Reason = PendingInputExitReason;
		PendingInputExitReason.Reset();
		ExitAfterFailure(Reason);
	}
	if (Ctx.BridgeEpoch != CurrentBridgeEpoch)
	{
		// Frame sequences are monotonic only within one bridge epoch. A hot
		// reload or client restart starts the producer sequence at zero.
		AcceptedFrameSequence = 0u;
		EntryBaselineFrameSequence = 0u;
		// #1441/#1413: the new producer's sequence is unrelated to the old one; reset
		// progress tracking and grant a fresh grace window so the epoch change itself
		// is never read as a producer stall.
		LastProducerSequence = 0u;
		LastProducerProgressSeconds = Now;
		LastFrameAcceptWallSeconds = Now;
		TracedInputSequences.Reset();
		TracedInputStartSeconds.Reset();
		PendingMouseLookSequence = 0u;
		// Performance samples describe the previous client process. Zeroing the
		// dimensions as well drops HasSettledPlayerCapability() back to false until the
		// new producer delivers a frame -- otherwise a restart at the same resolution
		// reports a settled verdict measured before it started.
		ResetResolutionPerformance(0u, 0u);
	}
	CurrentBridgeEpoch = Ctx.BridgeEpoch;
	const bool bEnteringWorld = Ctx.bInWorld && !bLatestInWorld;
	bLatestInWorld = Ctx.bInWorld;
	TickSessionViewChoice(Ctx.bInWorld, bEnteringWorld);
	TickSourceSwitch(Now);
	const int32 Preview = GetOriginalViewSource();
	if (bUiPreviewActive)
	{
		UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
		if (Preview != OriginalViewUiOnly || !Ctx.bInWorld || !IsEnabled())
		{
			SuspendPresentation(TEXT("native_ui_preview_disabled"));
		}
		else if (Input && Input->ConsumeActionPressed(AcLegacyViewPrivate::OriginalViewToggleAction))
		{
			RequestExit(TEXT("toggle"));
		}
		return;
	}
	const bool bEmulationSource = Preview != OriginalViewRetailFrame && Preview != OriginalViewUiOnly && IsEnabled()
		&& Subsystem;
	// Accept either direction before the scene update. A return can skip building
	// the Original View frame that the viewport is about to uncover.
	if (bEmulationSource && (Mode == EAcLegacyViewMode::Remastered || bEmulationActive))
	{
		UAcBridgeInput* Input = Subsystem->GetInputSource();
		double TogglePressSeconds = 0.0;
		if (Input && Input->ConsumeActionPressed(AcLegacyViewPrivate::OriginalViewToggleAction, &TogglePressSeconds))
		{
			if (bEmulationActive)
			{
				SceneLoss.Reset();
				RequestExit(TEXT("toggle"), TogglePressSeconds);
				return;
			}
			if (bEmulationEntryPending)
			{
				RequestToggle();
			}
			else
			{
				RequestEnter(TogglePressSeconds);
			}
		}
	}
	PrewarmEmulation(Ctx, bEmulationSource);
	if (bEmulationSource && (bEmulationActive || bEmulationEntryPending))
	{
		if (!Emulation)
		{
			Emulation = MakeShared<AcOriginalView::FScene>(*Subsystem);
		}
		const bool bEntryPoseWaiting = bEmulationEntryPending && !ApplyEntryCameraPose();
		const bool bSceneReady = bEmulationActive && bCertificationFrozen
			? Ctx.bInWorld : Emulation->Update(Ctx, EmulationCaptureSize);
		if (bEmulationEntryPending)
		{
			FString Blocker;
			if (FindEntryBlocker(Blocker))
			{
				// A confirmation or modal opened while the scene was building.
				AbandonEmulationEntry(Blocker, Blocker);
			}
			else if (Mode == EAcLegacyViewMode::Remastered && !bEntryPoseWaiting && bSceneReady && Emulation->HasEntitySource()
				&& (EmulationCaptureSize == FIntPoint::ZeroValue || Emulation->GetSize() == EmulationCaptureSize)
				&& !HoldEntryForContent(Now) && Emulation->Show())
			{
				bEmulationEntryPending = false;
				PrepareMattekarUiForEntry();
				Mode = EAcLegacyViewMode::Original;
				bEmulationActive = true;
				CommitEmulatedAudio();
				SyncOriginalViewBindings();
				SyncDecalOverlayLayer();
				LastReason = TEXT("emulation_ready");
				// The pre-render Original View fence (ADR 0031 P4A), as the retail-frame entry raises it.
				if (OriginalViewEnterSink)
				{
					OriginalViewEnterSink();
				}
				if (Surface) { Surface->ArmEmulationHint(Now); } // #7437: the "press G to return" line
			}
			else if (Mode != EAcLegacyViewMode::Remastered || !Ctx.bInWorld || Now >= EmulationEntryDeadline)
			{
				const TCHAR* Failure = Emulation->GetLastFailure();
				if (!Ctx.bInWorld)
				{
					Failure = TEXT("not_in_world");
				}
				else if (bSceneReady)
				{
					Failure = Emulation->HasEntitySource() ? TEXT("no_viewport") : TEXT("entity_content");
				}
				AbandonEmulationEntry(TEXT("emulation_scene_unavailable"), Failure);
			}
		}
		NoteEntryProgress(bEntryPoseWaiting, bSceneReady, Now);
		if (bEmulationActive)
		{
			if (Surface) { Surface->UpdateEmulationHint(Now); }
			const UAcTeleportGate* Gate = Subsystem->GetDomain<UAcTeleportGate>();
			const bool bPortalCover = Ctx.bInWorld && Gate && Gate->IsHolding();
			if (bPortalCover) { SceneLoss.Reset(); }
			// A certification freeze keeps no content to wait on: it is ready while in world.
			const bool bAwaitingContent = !bCertificationFrozen && Emulation->IsAwaitingContent();
			if (!bPortalCover && SceneLoss.Observe(bSceneReady, bAwaitingContent, Ctx.bInWorld, Now))
			{
				UE_LOG(LogAcLegacyView, Display, TEXT("emulation scene lost at %s after %.2f s"),
					!Ctx.bInWorld ? TEXT("not_in_world") : Emulation->GetLastFailure(), SceneLoss.GetLostSeconds(Now));
				SceneLoss.Reset();
				SuspendPresentation(TEXT("emulation_scene_lost"));
			}
			return;
		}
		SceneLoss.Reset();
	}
	else if (!bEmulationSource)
	{
		if (bEmulationEntryPending)
		{
			const FString Reason = TEXT("original_view_disabled");
			AbandonEmulationEntry(Reason, Reason);
		}
		if (bEmulationActive)
		{
			SuspendPresentation(TEXT("emulation_disabled"));
		}
		Emulation.Reset();
	}
	DrainInputResults();
	FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	if (Reader && Descriptor)
	{
		Reader->ReadLegacyFrameDescriptor(DescriptorLastSeq, *Descriptor);
	}
	UpdateProducerProgress(Now);
	const bool bEnabled = IsEnabled();
	if (!bEnabled && Mode != EAcLegacyViewMode::Remastered)
	{
		ExitAfterFailure(TEXT("original_view_disabled"));
	}
	// The REPLAY audio-loss watchdog applies only to an in-world session, which owns the audio
	// through the certified route. A pre-world session (native character list) holds no audio
	// ownership, so a "not ready" audio domain is its normal state, not a fault.
	if (Mode == EAcLegacyViewMode::Original && bEnteredInWorld)
	{
		const UAcAudioDomain* const Audio = Subsystem != nullptr
			? Subsystem->GetDomain<UAcAudioDomain>() : nullptr;
		if (AudioReadinessGrace.ShouldExit(Audio != nullptr && Audio->IsAudioReady(), Now))
		{
			SuspendPresentation(TEXT("audio_replay_lost"));
		}
	}
	if (UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		Input->SetLegacyViewClientTextMode(
			(InputStatusFlags & AC_LEGACY_INPUT_STATUS_TEXT_MODE) != 0u);
		double TogglePressSeconds = 0.0;
		if (!bEmulationSource && (bEnabled || Ctx.bInWorld) && Mode == EAcLegacyViewMode::Remastered &&
			Input->ConsumeActionPressed(AcLegacyViewPrivate::OriginalViewToggleAction,
				&TogglePressSeconds))
		{
			if (bEmulationEntryPending)
			{
				RequestToggle(); // A second press while the emulation is still building cancels the entry.
			}
			else if (RequestEnter(TogglePressSeconds) && bUiPreviewActive)
			{
				// The native UI preview has no retail client: none of the checks below apply to it.
				return;
			}
		}
		// Only the developer retail-frame source asks the client to prepare its frame capture.
		Input->PublishLegacyViewControl(bEnabled && Preview == OriginalViewRetailFrame,
			bEnabled && !IsEmulatingOriginalView() && Mode != EAcLegacyViewMode::Remastered,
			RequestSeq, ShouldHideClientUi());
		// #2836: both client-frame surfaces (this one and the Decal overlay) scale the client's
		// frame to the game viewport, so the bridge renders the client at the viewport's aspect.
		const FIntPoint ViewportSize = GetGameViewportSize();
		Input->PublishClientDisplaySize(static_cast<uint32>(ViewportSize.X),
			static_cast<uint32>(ViewportSize.Y));
	}
	if (Mode == EAcLegacyViewMode::Remastered)
	{
		if (Performance) Performance->RecordRemasteredCpu(static_cast<float>(
			FPlatformTime::ToMilliseconds64(
				FPlatformTime::Cycles64() - TickStartCycles)));
		return;
	}
	if ((InputStatusFlags & AC_LEGACY_INPUT_STATUS_READY) == 0u ||
		InputFailure != AC_LEGACY_INPUT_FAILURE_NONE)
	{
		ExitAfterFailure(TEXT("input_arbiter_lost"));
		return;
	}
	// Return to Mattekar when the client crosses the world boundary relative to how the
	// session was entered: an in-world session that leaves the world, or a pre-world
	// session (native character list) once the client enters the world. This preserves the
	// in-world contract exactly (bEnteredInWorld==true -> exit on !bInWorld) while keeping a
	// pre-world session stable at the character list.
	if (Ctx.bInWorld != bEnteredInWorld || !Descriptor ||
		Descriptor->BridgeEpoch != Ctx.BridgeEpoch)
	{
		ExitAfterFailure(TEXT("bridge_epoch_changed"));
		return;
	}
	if ((Descriptor->Flags & AC_LEGACY_FRAME_FAILED) != 0u)
	{
		ExitAfterFailure(TEXT("client_frame_failed"));
		return;
	}
	if (Mode == EAcLegacyViewMode::WaitingForFreshFrame)
	{
		if (!bEntryFrameReady && AcceptFreshFrame())
		{
			bEntryFrameReady = true;
			// Original View has two bounded readiness legs: acquire the fresh client frame, then
			// confirm the replay-owned presentation cut. Give the audio leg its own deadline instead of expiring on the frame leg's
			// final tick; EntryPressSeconds still measures the full player-visible latency.
			EntryStartSeconds = Now;
		}
		UAcAudioDomain* const Audio = Subsystem != nullptr
			? Subsystem->GetDomain<UAcAudioDomain>() : nullptr;
		// A pre-world session carries no pending audio generation: it cuts on the frame leg
		// alone. An in-world session additionally waits for the certified REPLAY presentation
		// to advance, then commits the Faithful route at the same visual cut.
		const bool bAudioLegReady = PendingAudioPresentationGeneration == 0u ||
			(Audio != nullptr &&
				Audio->AdvanceOriginalViewPresentation(PendingAudioPresentationGeneration));
		if (bEntryFrameReady && bAudioLegReady)
		{
			if (PendingAudioPresentationGeneration != 0u &&
				!CommitOriginalViewAudio(PendingAudioPresentationGeneration))
			{
				ExitAfterFailure(TEXT("audio_presentation_commit_failed"));
				return;
			}
			PendingAudioPresentationGeneration = 0u;
			Mode = EAcLegacyViewMode::Original;
			LastAcceptedSeconds = Now - GetAcceptedCaptureAgeSeconds();
			LastReason = TEXT("original_view_active");
			if (!Surface || !Surface->EnsureWidget())
			{
				SuspendPresentation(TEXT("no_viewport"));
				ReportEntryRefusal(TEXT("no_viewport"));
				return;
			}
			Surface->SetRootHitTestInvisible();
			const double CutSeconds = FPlatformTime::Seconds();
			const float EntryLatencyMs = static_cast<float>(
				(CutSeconds - EntryPressSeconds) * 1000.0);
			if (Performance) Performance->RecordEntryLatency(EntryLatencyMs);
			EntryPressSeconds = 0.0;
			Surface->ArmEntryHint(CutSeconds);
			UE_LOG(LogAcLegacyView, Log,
				TEXT("Remastered -> Original request=%u frame=%u %ux%u latency_ms=%.3f"),
				RequestSeq, AcceptedFrameSequence, GetSourceWidth(), GetSourceHeight(),
				EntryLatencyMs);
		}
		else
		{
			// The audio leg (after the frame is ready) keeps its own flat deadline; it
			// is gated on audio-presentation readiness, not on client frames. The frame
			// leg is progress-aware (#1441/#1413): it waits while the producer keeps
			// advancing under GPU contention and expires only on a real producer stall
			// or the absolute cap.
			bool bExpired;
			if (bEntryFrameReady)
			{
				bExpired = Now - EntryStartSeconds >= AudioEntryDeadlineSeconds;
			}
			else
			{
				const uint32 EntryElapsedMs = static_cast<uint32>(
					FMath::Max(0.0, Now - EntryStartSeconds) * 1000.0);
				const bool bAwaitingFirstPublish = LastProducerSequence == EntryBaselineFrameSequence;
				bExpired = AcLegacy_ShouldExitEntryForProgress(
					EntryElapsedMs, GetProducerNoProgressMs(Now), bAwaitingFirstPublish) != 0;
			}
			if (bExpired)
			{
				ExitAfterFailure(TEXT("entry_deadline"));
			}
		}
		return;
	}
	if (Surface) { Surface->UpdateWorldRenderingCover(); }
	if (AcceptFreshFrame())
		LastAcceptedSeconds = Now - GetAcceptedCaptureAgeSeconds();
	if (bCertificationFrozen)
	{
		if (Surface) { Surface->UpdateStatusSurface(Now); }
		return;
	}
	// #1441/#1413: gate the forcible exit on the producer's own forward progress, not
	// the accepted frame's capture age. Under GPU contention the two-phase capture
	// pipeline back-dates each accepted frame by ~2 slow EndScene calls, so accepted
	// age crosses the hard-stale threshold on a jitter spike while the producer is
	// still publishing ~every 330 ms. Progress age resets on each publish, so only a
	// genuinely wedged producer trips the exit.
	const UAcTeleportGate* Teleport = Subsystem != nullptr
		? Subsystem->GetDomain<UAcTeleportGate>() : nullptr;
	const bool bPortalHold = Teleport != nullptr && Teleport->IsHolding();
	if (AcLegacy_ShouldExitForFrameAge(GetProducerNoProgressMs(Now),
		bPortalHold ? 1 : 0))
	{
		SuspendPresentation(TEXT("client_frame_stalled"));
		return;
	}
	// #1441: consumer-acceptance watchdog. The producer-progress gate above keeps a
	// slow-but-alive producer up, but if the producer keeps publishing frames the
	// consumer cannot accept (persistent read/upload failure just above, or a sustained
	// request mismatch), the view would freeze forever. Exit when the producer is ahead
	// of the last accepted frame and no accept has landed for the stall window. Keyed on
	// an available-but-unconsumed frame, so a merely slow producer (consumed the same
	// tick it publishes) and a portal pause (no newer frame) never trip it.
	const bool bProducerAhead = AcLegacy_FrameSequenceAdvanced(
		Descriptor->FrameSequence, AcceptedFrameSequence) != 0;
	const uint32 NoAcceptMs = LastFrameAcceptWallSeconds > 0.0
		? static_cast<uint32>(FMath::Max(0.0, Now - LastFrameAcceptWallSeconds) * 1000.0)
		: 0u;
	if (AcLegacy_ShouldExitForConsumerStall(bProducerAhead ? 1 : 0, NoAcceptMs))
	{
		SuspendPresentation(TEXT("consumer_accept_stalled"));
		return;
	}
	if (Surface) { Surface->UpdateStatusSurface(Now); }
}

bool UAcLegacyViewDomain::AcceptFreshFrame()
{
	if (bCertificationFrozen || !Descriptor || !FrameScratch ||
		!FrameReadScratch || !Subsystem)
	{
		return false;
	}
	// The descriptor-driven acceptance clauses live in the shared policy so the
	// #564 stuck-window snapshot reports the exact predicate this path enforces.
	const AcLegacyFrameDescriptor Raw = AcLegacyViewPrivate::MakeRawDescriptor(*Descriptor);
	if (AcLegacy_ClassifyFreshFrame(&Raw, RequestSeq, EntryBaselineFrameSequence,
			AcceptedFrameSequence) != AC_LEGACY_FRESH_ACCEPT)
	{
		return false;
	}
	FString Error;
	const uint64 ReadStartCycles = FPlatformTime::Cycles64();
	if (!Subsystem->GetReader()->ReadLegacyFrame(*Descriptor, CurrentBridgeEpoch,
		RequestSeq, AcceptedFrameSequence, *FrameReadScratch, Error))
	{
		if (!Error.IsEmpty()) LastReason = Error;
		return false;
	}
	if (Performance) Performance->RecordConsumerRead(static_cast<float>(
		FPlatformTime::ToMilliseconds64(
			FPlatformTime::Cycles64() - ReadStartCycles)));
	Swap(FrameScratch, FrameReadScratch);
	if (Performance && (FrameScratch->Width != Performance->GetWidth() ||
		FrameScratch->Height != Performance->GetHeight()))
	{
		ResetResolutionPerformance(FrameScratch->Width, FrameScratch->Height);
	}
	const uint64 UploadStartCycles = FPlatformTime::Cycles64();
	if (!Surface || !Surface->UpdateTexture(*FrameScratch)) return false;
	if (Performance) Performance->RecordConsumerUpload(static_cast<float>(
		FPlatformTime::ToMilliseconds64(
			FPlatformTime::Cycles64() - UploadStartCycles)));
	AcceptedFrameSequence = FrameScratch->FrameSequence;
	const double AcceptedSeconds = FPlatformTime::Seconds();
	// #1441: record the accept-event wall time for the consumer-acceptance watchdog.
	LastFrameAcceptWallSeconds = AcceptedSeconds;
	if (Performance)
	{
		Performance->RecordFrameAge(static_cast<float>(
			GetAcceptedCaptureAgeSeconds() * 1000.0));
		Performance->RecordFrameInterval(AcceptedSeconds);
	}
	return true;
}

FString UAcLegacyViewDomain::DescribeStuckFrame() const
{
	const TCHAR* ModeName = Mode == EAcLegacyViewMode::Original
		? TEXT("original")
		: (Mode == EAcLegacyViewMode::WaitingForFreshFrame
			? TEXT("waiting") : TEXT("remastered"));
	AcLegacyFrameDescriptor Raw = {};
	const bool bHasDescriptor = Descriptor != nullptr;
	if (bHasDescriptor) Raw = AcLegacyViewPrivate::MakeRawDescriptor(*Descriptor);
	// Classify against the SAME inputs AcceptFreshFrame uses, so `reject` names the
	// literal clause that is holding the entry (or `accept` if the descriptor would be
	// taken and the wait is elsewhere -- e.g. a frozen consumer or a not-yet-run tick).
	const AcLegacyFreshFrameReason Reason = AcLegacy_ClassifyFreshFrame(
		bHasDescriptor ? &Raw : nullptr, RequestSeq, EntryBaselineFrameSequence,
		AcceptedFrameSequence);
	const double EntryAgeMs = (Mode == EAcLegacyViewMode::WaitingForFreshFrame &&
			EntryStartSeconds > 0.0)
		? (FPlatformTime::Seconds() - EntryStartSeconds) * 1000.0
		: 0.0;
	return FString::Printf(
		TEXT("mode=%s frozen=%d entry_age_ms=%.1f request_seq=%u accepted_seq=%u ")
		TEXT("baseline_seq=%u mode_gen=%u ue_epoch=%u producer_ready=%d input_ready=%d ")
		TEXT("input_failure=%u desc_present=%d desc_flags=0x%X desc_request_seq=%u ")
		TEXT("desc_frame_seq=%u desc_epoch=%u width=%u height=%u pitch=%u format=%u ")
		TEXT("failure=%u prewarm=%u dropped=%u reject=%s"),
		ModeName, bCertificationFrozen ? 1 : 0, EntryAgeMs,
		RequestSeq, AcceptedFrameSequence, EntryBaselineFrameSequence,
		ModeGeneration, CurrentBridgeEpoch, IsProducerReady() ? 1 : 0,
		IsInputReady() ? 1 : 0, InputFailure, bHasDescriptor ? 1 : 0,
		Raw.flags, Raw.request_seq, Raw.frame_sequence, Raw.bridge_epoch,
		Raw.width, Raw.height, Raw.pitch, Raw.format, Raw.failure,
		Raw.prewarm_count, Raw.dropped_frames,
		UTF8_TO_TCHAR(AcLegacy_FreshFrameReasonName(Reason)));
}

FString UAcLegacyViewDomain::DescribeEntryReadiness() const
{
	const UAcAudioDomain* const Audio = Subsystem != nullptr
		? Subsystem->GetDomain<UAcAudioDomain>() : nullptr;
	FString Reason;
	const bool bReady = CanEnterOriginalView(Reason);
	const TCHAR* ModeName = Mode == EAcLegacyViewMode::Original
		? TEXT("original")
		: (Mode == EAcLegacyViewMode::WaitingForFreshFrame
			? TEXT("waiting") : TEXT("remastered"));
	const FString AudioReadiness = Audio != nullptr
		? Audio->DescribeOwnershipReadiness()
		: TEXT("audio_assets=0 audio_ownership=unavailable");
	return FString::Printf(
		TEXT("ok=%d mode=%s source_kind=%s enabled=%d in_world=%d producer=%d input=%d input_failure=%u ")
		TEXT("audio_latched=%d audio_ready=%d audio_prepare_pending=%d %s reason=%s"),
		bReady ? 1 : 0, ModeName, GetSourceKind(), IsEnabled() ? 1 : 0, bLatestInWorld ? 1 : 0,
		IsProducerReady() ? 1 : 0, IsInputReady() ? 1 : 0, InputFailure,
		Audio != nullptr && Audio->IsOwnershipLatched() ? 1 : 0,
		Audio != nullptr && Audio->IsAudioReady() ? 1 : 0,
		Audio != nullptr && Audio->IsPresentationPreparePending() ? 1 : 0,
		*AudioReadiness,
		bReady ? TEXT("ready") : *Reason);
}

bool UAcLegacyViewDomain::SetCertificationFrozen(bool bFrozen)
{
	if (bFrozen && Mode != EAcLegacyViewMode::Original) return false;
	bCertificationFrozen = bFrozen;
	if (bFrozen && Surface) { Surface->NotifyCertificationFrozen(); }
	return true;
}

bool UAcLegacyViewDomain::SaveCertificationSource(
	const FString& FileStem, FString& OutPath) const
{
	OutPath.Reset();
	if (bUiPreviewActive)
	{
		return false;
	}
	if (bEmulationActive)
	{
		return bCertificationFrozen && Emulation->Capture(FileStem, OutPath);
	}
	if (!bCertificationFrozen || Mode != EAcLegacyViewMode::Original ||
		!FrameScratch || FrameScratch->Width == 0u || FrameScratch->Height == 0u ||
		FrameScratch->Pitch != FrameScratch->Width * 4u)
	{
		return false;
	}
	const FString CleanStem = FPaths::GetBaseFilename(FPaths::GetCleanFilename(FileStem));
	if (CleanStem.IsEmpty()) return false;
	const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(),
		TEXT("OriginalViewProof"));
	IFileManager::Get().MakeDirectory(*Directory, true);
	OutPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		Directory, CleanStem + TEXT(".ppm")));
	const FTCHARToUTF8 Header(*FString::Printf(TEXT("P6\n%u %u\n255\n"),
		FrameScratch->Width, FrameScratch->Height));
	TArray<uint8> Bytes;
	const uint32 PixelCount = FrameScratch->Width * FrameScratch->Height;
	Bytes.Reserve(Header.Length() + static_cast<int32>(PixelCount * 3u));
	Bytes.Append(reinterpret_cast<const uint8*>(Header.Get()), Header.Length());
	for (uint32 Index = 0; Index < PixelCount; ++Index)
	{
		const uint8* Pixel = FrameScratch->Pixels.GetData() + Index * 4u;
		Bytes.Add(Pixel[2]);
		Bytes.Add(Pixel[1]);
		Bytes.Add(Pixel[0]);
	}
	return FFileHelper::SaveArrayToFile(Bytes, *OutPath);
}

uint32 UAcLegacyViewDomain::GetSourceWidth() const
{
	if (bEmulationActive)
	{
		return static_cast<uint32>(Emulation->GetSize().X);
	}
	return FrameScratch ? FrameScratch->Width : 0u;
}
uint32 UAcLegacyViewDomain::GetSourceHeight() const
{
	if (bEmulationActive)
	{
		return static_cast<uint32>(Emulation->GetSize().Y);
	}
	return FrameScratch ? FrameScratch->Height : 0u;
}
uint32 UAcLegacyViewDomain::GetPrewarmCount() const
{
	return Descriptor ? Descriptor->PrewarmCount : 0u;
}
uint32 UAcLegacyViewDomain::GetDroppedFrames() const
{
	return Descriptor ? Descriptor->DroppedFrames : 0u;
}
float UAcLegacyViewDomain::GetFrameAgeMs() const
{
	return static_cast<float>(GetAcceptedCaptureAgeSeconds() * 1000.0);
}

void UAcLegacyViewDomain::UpdateProducerProgress(double Now)
{
	if (LastProducerProgressSeconds <= 0.0)
	{
		// First observation this session/epoch: start the clock now rather than at the
		// epoch default (0.0), so a just-opened descriptor is never read as an ancient stall.
		LastProducerProgressSeconds = Now;
	}
	if (Descriptor == nullptr) return;
	// Only the current epoch's sequence is comparable; the epoch-change path already
	// reset the baseline, so ignore a descriptor still carrying the previous epoch.
	if (Descriptor->BridgeEpoch != CurrentBridgeEpoch) return;
	if (AcLegacy_FrameSequenceAdvanced(Descriptor->FrameSequence, LastProducerSequence))
	{
		LastProducerSequence = Descriptor->FrameSequence;
		LastProducerProgressSeconds = Now;
	}
}

uint32 UAcLegacyViewDomain::GetProducerNoProgressMs(double Now) const
{
	if (LastProducerProgressSeconds <= 0.0) return 0u;
	const double DeltaMs = (Now - LastProducerProgressSeconds) * 1000.0;
	return DeltaMs <= 0.0 ? 0u : static_cast<uint32>(DeltaMs);
}

double UAcLegacyViewDomain::GetAcceptedCaptureAgeSeconds() const
{
#if PLATFORM_WINDOWS
	return FrameScratch && FrameScratch->CaptureTickMs != 0u
		? static_cast<double>(static_cast<uint32>(GetTickCount()) -
			FrameScratch->CaptureTickMs) / 1000.0
		: 0.0;
#else
	return 0.0;
#endif
}
