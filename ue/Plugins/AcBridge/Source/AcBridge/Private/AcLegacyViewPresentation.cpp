// UAcLegacyViewDomain: the per-frame presentation tick, fresh-frame acceptance, stuck-frame and
// readiness diagnostics, certification capture and producer progress.
#include "AcLegacyViewDomain.h"

#include "AcLegacyViewParticipants.h"
#include "AcLegacyViewPerformance.h"
#include "AcLegacyViewSurface.h"
#include "AcLegacyViewUtilities.h"
#include "AcOriginalViewScene.h"

#include "AcAudioDomain.h"
#include "AcBridgeInput.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcTeleportGate.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderTimer.h"
#include "RenderingThread.h"
#include "UnrealClient.h"

THIRD_PARTY_INCLUDES_START
#include "ac_legacy_frame_policy.h"
THIRD_PARTY_INCLUDES_END

/** Entry's audio leg: once the frame is ready, how long entry waits for audio-presentation readiness. */
static constexpr double AudioEntryDeadlineSeconds = 1.0;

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
