#include "AcBridgeToolset.h"
#include "AcBridgeToolsetInternal.h"

#include "AcBridgeSubsystem.h"
#include "AcLegacyViewDomain.h"
#include "AcAudioDomain.h"
#include "AcOverlayComposite.h"
#include "AcTargetHud.h"

#include "Engine/World.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

using AcBridgeToolsetPrivate::RaiseError;
using AcBridgeToolsetPrivate::GetActiveWorld;
using AcBridgeToolsetPrivate::GetMirrorSubsystem;

FString UAcBridgeToolset::ControlOriginalView(const FString& Action, int32 CaptureWidth, int32 CaptureHeight)
{
	UAcBridgeSubsystem* Subsystem = GetMirrorSubsystem();
	UAcLegacyViewDomain* Legacy = Subsystem != nullptr
		? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	UAcAudioDomain* Audio = Subsystem != nullptr
		? Subsystem->GetDomain<UAcAudioDomain>() : nullptr;
	if (Legacy == nullptr)
	{
		RaiseError(TEXT("Original View domain not available."));
		return TEXT("ERROR: Original View domain not available");
	}
	const FString Normalized = Action.ToLower();
	bool bResult = true;
	FString ProofPath;
	if (Normalized == TEXT("enable")) Legacy->SetEnabled(true);
	else if (Normalized == TEXT("disable")) Legacy->SetEnabled(false);
	else if (Normalized == TEXT("enter")) bResult = Legacy->RequestEnter();
	else if (Normalized == TEXT("enter_emulation_capture"))
	{
		bResult = Legacy->RequestEmulationCapture(FIntPoint(CaptureWidth, CaptureHeight));
	}
	else if (Normalized == TEXT("exit")) Legacy->RequestExit(TEXT("tool_exit"));
	else if (Normalized == TEXT("exit_reenter_probe"))
	{
		Legacy->RequestExit(TEXT("tool_exit_reenter_probe"));
		bResult = Legacy->RequestEnter();
	}
	else if (Normalized == TEXT("toggle")) bResult = Legacy->RequestToggle();
	else if (Normalized == TEXT("ime_probe")) bResult = Legacy->RunImePayloadProbe();
	else if (Normalized == TEXT("g_probe")) bResult = Legacy->RunReservedToggleProbe();
	else if (Normalized == TEXT("coordinate_probe"))
		return Legacy->RunCoordinateMappingProbe();
	else if (Normalized == TEXT("reset_metrics")) Legacy->ResetPerformanceMetrics();
	else if (Normalized == TEXT("freeze"))
	{
		bResult = Legacy->SetCertificationFrozen(true) &&
			Legacy->SaveCertificationSource(TEXT("adr0022-p1-source"), ProofPath);
	}
	else if (Normalized == TEXT("resume"))
		bResult = Legacy->SetCertificationFrozen(false);
	else if (Normalized != TEXT("status"))
	{
		RaiseError(FString::Printf(TEXT("unknown Original View action '%s'."), *Action));
		return TEXT("ERROR: unknown action");
	}
	const TCHAR* Mode = TEXT("remastered");
	if (Legacy->GetMode() == EAcLegacyViewMode::WaitingForFreshFrame)
		Mode = TEXT("waiting_for_fresh_frame");
	else if (Legacy->GetMode() == EAcLegacyViewMode::Original)
		Mode = TEXT("original");
	return FString::Printf(
		TEXT("%s enabled=%d mode=%s source_kind=%s %s ready=%d input_ready=%d input_failure=%u ")
		TEXT("input_generation=%u cursor_did=0x%08X request=%u frame=%u source=%ux%u ")
		TEXT("prewarm=%u dropped=%u age_ms=%.3f fresh_fps=%.1f entry_p95_ms=%.3f ")
		TEXT("return_p95_ms=%.3f input_p95_ms=%.3f frame_age_p95_ms=%.3f ")
		TEXT("frame_interval_p95_ms=%.3f frame_stalls=%u ")
		TEXT("remastered_cpu_p95_ms=%.4f read_cpu_p95_ms=%.3f ")
		TEXT("upload_cpu_p95_ms=%.3f app_frame_p95_ms=%.3f ")
		TEXT("game_thread_p95_ms=%.3f render_thread_p95_ms=%.3f ")
		TEXT("gpu_frame_p95_ms=%.3f samples=%d reason=%s capability=%s proof=%s audio={%s}"),
		bResult ? TEXT("OK") : TEXT("REFUSED"),
		Legacy->IsEnabled() ? 1 : 0, Mode, Legacy->GetSourceKind(), *Legacy->DescribeEmulationCoverage(),
		Legacy->IsProducerReady() ? 1 : 0, Legacy->IsInputReady() ? 1 : 0,
		Legacy->GetInputFailure(), Legacy->GetInputModeGeneration(),
		Legacy->GetClientCursorDid(), Legacy->GetRequestSeq(),
		Legacy->GetFrameSequence(), Legacy->GetSourceWidth(), Legacy->GetSourceHeight(),
		Legacy->GetPrewarmCount(), Legacy->GetDroppedFrames(),
		Legacy->GetFrameAgeMs(), Legacy->GetFreshFramesPerSecond(),
		Legacy->GetEntryLatencyP95Ms(), Legacy->GetReturnLatencyP95Ms(),
		Legacy->GetInputLatencyP95Ms(), Legacy->GetFrameAgeP95Ms(),
		Legacy->GetFrameIntervalP95Ms(), Legacy->GetFrameStallCount(),
		Legacy->GetRemasteredCpuP95Ms(), Legacy->GetConsumerReadP95Ms(),
		Legacy->GetConsumerUploadP95Ms(), Legacy->GetAppFrameP95Ms(),
		Legacy->GetGameThreadP95Ms(), Legacy->GetRenderThreadP95Ms(),
		Legacy->GetGpuFrameP95Ms(), Legacy->GetPerformanceSampleCount(),
		*Legacy->GetLastReason(), *Legacy->GetCapabilitySummary(),
		ProofPath.IsEmpty() ? TEXT("none") : *ProofPath,
		Audio != nullptr ? *Audio->DescribeOwnershipReadiness() : TEXT("unavailable"));
}

FString UAcBridgeToolset::ControlAudioCertification(const FString& Action, int32 Count)
{
	UAcBridgeSubsystem* const Subsystem = GetMirrorSubsystem();
	UAcAudioDomain* const Audio = Subsystem != nullptr
		? Subsystem->GetDomain<UAcAudioDomain>() : nullptr;
	if (Audio == nullptr)
	{
		RaiseError(TEXT("Audio domain not available."));
		return TEXT("ERROR audio_domain_unavailable");
	}

	const FString Normalized = Action.TrimStartAndEnd().ToLower();
	int32 Attempted = 0;
	int32 Accepted = 0;
	if (Normalized == TEXT("interface_button"))
	{
		Attempted = FMath::Clamp(Count, 1, 64);
		for (int32 Index = 0; Index < Attempted; ++Index)
		{
			Accepted += Audio->PlayInterfaceSound(EAcInterfaceSoundCue::ButtonPress) ? 1 : 0;
		}
	}
	else if (Normalized == TEXT("begin_window"))
	{
		Attempted = 1;
		Audio->BeginCertificationWindow();
		Accepted = 1;
	}
	else if (Normalized == TEXT("boundary_late"))
	{
		Attempted = 1;
		Accepted = Audio->InjectCertificationBoundaryMatrix() ? 1 : 0;
	}
	else if (Normalized != TEXT("status"))
	{
		RaiseError(FString::Printf(TEXT("Unknown audio certification action '%s'."), *Action));
		return TEXT("ERROR unknown_action");
	}

	return FString::Printf(TEXT("OK action=%s attempted=%d accepted=%d audio={%s}"),
		*Normalized, Attempted, Accepted, *Audio->DescribeOwnershipReadiness());
}

FString UAcBridgeToolset::ControlOriginalViewLayoutProbe(
	const FString& Action, const FString& PanelId,
	bool bResize, float DeltaX, float DeltaY)
{
	UWorld* World = GetActiveWorld();
	if (World == nullptr)
	{
		RaiseError(TEXT("No active world."));
		return TEXT("ERROR no_active_world");
	}
	if (PanelId.IsEmpty())
	{
		RaiseError(TEXT("PanelId is required."));
		return TEXT("ERROR missing_panel_id");
	}
	const FString Normalized = Action.TrimStartAndEnd().ToLower();
	if (Normalized == TEXT("begin"))
	{
		return UAcHudPanel::BeginLayoutCancellationProbe(
			World, FName(*PanelId), bResize, FVector2D(DeltaX, DeltaY));
	}
	if (Normalized == TEXT("status"))
	{
		return UAcHudPanel::GetLayoutCancellationProbeState(World, FName(*PanelId));
	}
	RaiseError(TEXT("Unknown layout probe action."));
	return TEXT("ERROR unknown_action");
}
