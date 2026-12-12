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
	NativeUiArt.Reset();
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
